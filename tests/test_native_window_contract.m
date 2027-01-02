/* 本人の操作・クリップボードを使わず、実Cocoaの文書/ウィンドウ/ファイルURL契約を検査。 */
#include "../src/hjp_platform_macos.m"
#include <assert.h>
#import <ApplicationServices/ApplicationServices.h>

// Hidden windows are not in AXWindows. Export only the fixture view at the app root.
@interface FixtureApplication : NSApplication
@property(strong) NSView *fixture;
@end
@implementation FixtureApplication
- (NSArray *)accessibilityChildren {
    return self.fixture ? @[self.fixture] : [super accessibilityChildren];
}
@end

static id attr(id element, NSString *key) {
    CFTypeRef value=NULL;
    AXError err=AXUIElementCopyAttributeValue((__bridge AXUIElementRef)element,
        (__bridge CFStringRef)key,&value);
    if(err) fprintf(stderr,"%s: AX error %d\n",key.UTF8String,err);
    assert(!err && value);
    return CFBridgingRelease(value);
}
static BOOL offers_press(id element) {
    CFArrayRef actions=NULL;
    assert(AXUIElementCopyActionNames((__bridge AXUIElementRef)element,&actions)==kAXErrorSuccess);
    NSArray *names=CFBridgingRelease(actions);
    return [names containsObject:@"AXPress"];
}
static void inspect_parent(BOOL outline) {
    id app=CFBridgingRelease(AXUIElementCreateApplication(getppid()));
    id view=[attr(app,@"AXChildren") firstObject];
    assert([attr(view,@"AXRole") isEqual:@"AXGroup"]);
    id collection=[attr(view,@"AXChildren") firstObject];
    assert([attr(collection,@"AXRole") isEqual: (outline ? @"AXOutline" : @"AXTable")]);
    NSArray *rows=attr(collection,@"AXRows");
    assert(rows.count==1 && [attr(rows[0],@"AXRole") isEqual:@"AXRow"]);
    assert([attr(rows[0],@"AXParent") isEqual:collection]);
    assert([attr(collection,@"AXSelectedRows") isEqual:rows]);
    assert(!offers_press(collection) && !offers_press(rows[0]));
    if(outline) {
        assert([attr(rows[0],@"AXDisclosureLevel") integerValue]==3);
        assert([attr(rows[0],@"AXDisclosing") boolValue]);
        return;
    }
    assert([attr(collection,@"AXRowCount") integerValue]==10000);
    assert([attr(collection,@"AXColumnCount") integerValue]==12);
    NSArray *cells=attr(rows[0],@"AXChildren");
    assert(cells.count==2 && [attr(cells[1],@"AXRole") isEqual:@"AXCell"]);
    assert([attr(collection,@"AXSelectedCells") isEqual:@[cells[1]]]);
    assert(offers_press(cells[1]));
    assert([attr(cells[1],@"AXDescription") isEqual:@"見本"]);
    assert(AXUIElementPerformAction((__bridge AXUIElementRef)cells[1],kAXPressAction)==kAXErrorSuccess);
}
static void external_ax(NSView *view,BOOL outline) {
    if(!getenv("HJP_EXTERNAL_AX")) return;
    FixtureApplication *app=(FixtureApplication *)NSApp;
    app.fixture=view;
    NSTask *client=[NSTask new];
    client.executableURL=[NSURL fileURLWithPath:NSProcessInfo.processInfo.arguments[0]];
    client.arguments=@[outline ? @"outline" : @"table"];
    assert([client launchAndReturnError:nil]);
    NSDate *limit=[NSDate dateWithTimeIntervalSinceNow:10];
    while(client.running && limit.timeIntervalSinceNow>0)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
    assert(!client.running && client.terminationStatus==0);
    app.fixture=nil;
    puts(outline ? "External AX outline PASS" : "External AX table PASS");
}

@interface HjpFakeDrag : NSObject
@property(nonatomic,strong) NSPasteboard *draggingPasteboard;
@property(nonatomic) NSDragOperation draggingSourceOperationMask;
@end
@implementation HjpFakeDrag
@end
static void drain(void) {
    HjpEvent e;
    while(hjp__popEvent(&e)) hjp_native_dispose(&e);
}
static int take(HjpWindow *owner, int type, HjpEvent *e) {
    while(hjp__popEvent(e)) {
        assert(e->source.window == owner && e->source.generation == owner->windowId);
        if(e->type == type) return 1;
        hjp_native_dispose(e);
    }
    return 0;
}
static void text_contexts(HjpWindow *a, HjpWindow *b) {
    HjpOpenGLView *av=a->glview,*bv=b->glview;
    assert(av && bv);
    hjp_set_text_input_context(a, 101, "A日本語", 1, 7, 1024);
    hjp_set_text_input_context(b, 101, "B😀世界", 5, 11, 1024); // 同じIDでも別文書
    [av setMarkedText:@"にほん" selectedRange:NSMakeRange(1,2) replacementRange:NSMakeRange(NSNotFound,0)];
    [bv setMarkedText:@"せかい" selectedRange:NSMakeRange(2,1) replacementRange:NSMakeRange(NSNotFound,0)];
    assert(av.hasMarkedText && bv.hasMarkedText);
    assert(NSEqualRanges(av.markedRange,NSMakeRange(1,3)));
    assert(NSEqualRanges(bv.markedRange,NSMakeRange(3,3)));
    drain();
    hjp_stop_text_input_window(a);
    assert(!av.hasMarkedText && !av.documentID);
    assert(bv.hasMarkedText && bv.documentID==101 && [bv.inputDocument isEqualToString:@"B😀世界"]);
    HjpEvent e;
    assert(take(a,HJP_EVENT_TEXTEDITING,&e));
    assert(!e.text.text[0]);hjp_native_dispose(&e);
    assert(!hjp__popEvent(&e));
    [av insertText:@"取消後" replacementRange:NSMakeRange(NSNotFound,0)];
    [av setMarkedText:@"取消後候補" selectedRange:NSMakeRange(0,0) replacementRange:NSMakeRange(NSNotFound,0)];
    assert(!hjp__popEvent(&e) && !av.hasMarkedText);

    [bv insertText:@"世界語" replacementRange:NSMakeRange(NSNotFound,0)];
    assert(take(b,HJP_EVENT_TEXTREPLACE,&e));
    assert(e.edit.id==101 && e.edit.start==5 && e.edit.end==11 && !strcmp(hjp_document_text(&e),"世界語"));
    hjp_native_dispose(&e);
    assert(take(b,HJP_EVENT_TEXTEDITING,&e));hjp_native_dispose(&e);
    assert([bv.inputDocument isEqualToString:@"B😀世界語"]);

    hjp_set_text_input_context(a, 101, "A日本語", 1, 7, 1024);
    [av setMarkedText:@"候補" selectedRange:NSMakeRange(2,0) replacementRange:NSMakeRange(NSNotFound,0)];
    drain();
    [NSNotificationCenter.defaultCenter postNotificationName:NSWindowDidResignKeyNotification object:a->nswin];
    assert(av.nativeFocusLost && !av.hasMarkedText && !av.documentID);
    drain();
    [av insertText:@"遅延確定" replacementRange:NSMakeRange(NSNotFound,0)];
    [av setMarkedText:@"遅延候補" selectedRange:NSMakeRange(0,0) replacementRange:NSMakeRange(NSNotFound,0)];
    [av unmarkText];
    hjp_set_text_input_context(a, 101, "A日本語",1,7,1024);
    assert(!hjp__popEvent(&e) && !av.documentID && !av.hasMarkedText);
    [NSNotificationCenter.defaultCenter postNotificationName:NSWindowDidBecomeKeyNotification object:a->nswin];drain();
    assert(!av.nativeFocusLost);
    hjp_set_text_input_context(a, 101, "A日本語",1,7,1024);
    [av setMarkedText:@"にほん" selectedRange:NSMakeRange(1,1) replacementRange:NSMakeRange(NSNotFound,0)];
    drain();
    [av unmarkText];
    assert(take(a,HJP_EVENT_TEXTREPLACE,&e) && !strcmp(hjp_document_text(&e),"にほん"));
    assert(e.edit.start==1 && e.edit.end==7);hjp_native_dispose(&e);drain();
    assert([av.inputDocument isEqualToString:@"Aにほん語"] && [bv.inputDocument isEqualToString:@"B😀世界語"]);
    /* 本文をOSへ公開しない欄でも、確定イベントを明示する。 */
    hjp_stop_text_input_window(a);drain();
    hjp_start_text_input_window(a);
    [av setMarkedText:@"語" selectedRange:NSMakeRange(1,0) replacementRange:NSMakeRange(NSNotFound,0)];drain();
    [av unmarkText];
    assert(take(a,HJP_EVENT_TEXTINPUT,&e) && e.text.ime_result && !strcmp(hjp_input_text(&e),"語"));hjp_native_dispose(&e);drain();
    puts("Cocoa two-window IME: document ID/range isolated, explicit cancel, delayed callbacks rejected, regain/reconversion PASS");
}
static void dispatch_key(HjpWindow *a,HjpWindow *b) {
    HjpOpenGLView *view=a->glview;
    assert([a->nswin makeFirstResponder:view] && view.inputContext);
    hjp_set_text_input_context(a,102,"A😀語",5,5,1024);
    NSString *other=b->glview.inputDocument;
    drain();
    NSEvent *key=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
        modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
        windowNumber:a->nswin.windowNumber context:nil characters:@"\177"
        charactersIgnoringModifiers:@"\177" isARepeat:NO keyCode:51];
    [a->nswin sendEvent:key];
    HjpEvent e;
    assert(take(a,HJP_EVENT_TEXTREPLACE,&e));
    assert(e.edit.id==102 && e.edit.start==1 && e.edit.end==5 && !*hjp_document_text(&e));
    hjp_native_dispose(&e);
    assert([view.inputDocument isEqual:@"A語"] && [other isEqual:b->glview.inputDocument]);
    assert(!hjp__popEvent(&e));
    puts("NSWindow key -> text input client: composed deletion PASS");
}
static void file_urls(HjpWindow *a,HjpWindow *b) {
    HjpFakeDrag *fake=[HjpFakeDrag new];
    fake.draggingPasteboard=[NSPasteboard pasteboardWithUniqueName];
    fake.draggingSourceOperationMask=NSDragOperationCopy;
    NSString *longName=[@"/private/tmp/" stringByAppendingString:[@"日" stringByPaddingToLength:250 withString:@"本" startingAtIndex:0]];
    NSURL *u=[NSURL fileURLWithPath:longName],*v=[NSURL fileURLWithPath:@"/private/tmp/見本 2.hjm"];
    [fake.draggingPasteboard clearContents];
    assert([a->glview.registeredDraggedTypes containsObject:NSPasteboardTypeFileURL]);
    NSDraggingItem *first=[[NSDraggingItem alloc] initWithPasteboardWriter:u];
    NSDraggingItem *second=[[NSDraggingItem alloc] initWithPasteboardWriter:v];
    assert(([fake.draggingPasteboard writeObjects:@[first.item,second.item]]));
    NSEvent *drag=[NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
        location:NSMakePoint(60,80) modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
        windowNumber:a->nswin.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
    NSView *root=drag.window.contentView;
    NSView *target=[root hitTest:[root.superview convertPoint:drag.locationInWindow fromView:nil]];
    assert(target==a->glview);
    [target mouseDragged:drag];
    HjpEvent e;
    assert(take(a,HJP_EVENT_MOUSEMOTION,&e) && e.motion.x==60 && e.motion.y==160);
    hjp_native_dispose(&e);
    assert([target draggingEntered:(id)fake]==NSDragOperationCopy);
    assert([target draggingUpdated:(id)fake]==NSDragOperationCopy);
    assert([target prepareForDragOperation:(id)fake]);
    assert([target performDragOperation:(id)fake]);
    assert(take(a,HJP_EVENT_DROPFILE,&e) && strlen(e.drop.file)>512 && !strcmp(e.drop.file,u.path.UTF8String));hjp_native_dispose(&e);
    assert(take(a,HJP_EVENT_DROPFILE,&e) && !strcmp(e.drop.file,v.path.UTF8String));hjp_native_dispose(&e);
    assert(!hjp__popEvent(&e));
    fake.draggingSourceOperationMask=NSDragOperationMove;
    assert(![b->glview performDragOperation:(id)fake] && !hjp__popEvent(&e));
    fake.draggingSourceOperationMask=NSDragOperationCopy;
    [fake.draggingPasteboard clearContents];assert([fake.draggingPasteboard writeObjects:@[[NSURL URLWithString:@"https://example.invalid/file"]]]);
    assert([b->glview draggingEntered:(id)fake]==NSDragOperationNone && ![b->glview performDragOperation:(id)fake]);
    NSMutableArray *many=[NSMutableArray array];for(int i=0;i<HJP_DROP_FILES_MAX+1;i++) [many addObject:[NSURL fileURLWithPath:[NSString stringWithFormat:@"/private/tmp/fiction-%d",i]]];
    [fake.draggingPasteboard clearContents];assert([fake.draggingPasteboard writeObjects:many]);
    assert(![b->glview performDragOperation:(id)fake] && !hjp__popEvent(&e));
    [fake.draggingPasteboard clearContents];assert(([fake.draggingPasteboard writeObjects:@[u,v]]));
    HjpEvent busy={.type=HJP_EVENT_KEYDOWN};for(int i=0;i<HJP_NATIVE_EVENTS-2;i++) hjp__pushWindowEvent(a,&busy);
    assert(![b->glview performDragOperation:(id)fake]);
    drain();assert([b->glview performDragOperation:(id)fake]);
    assert(take(b,HJP_EVENT_DROPFILE,&e)&&!strcmp(e.drop.file,u.path.UTF8String));hjp_native_dispose(&e);drain();
    [fake.draggingPasteboard releaseGlobally];
    puts("Cocoa isolated pasteboard: file-URL only, >512 bytes exact, two owners, copy-only, batch cap and full queue PASS");
}
static void panel_contract(void) {
    NSPanel *parent=[[NSPanel alloc] initWithContentRect:NSMakeRect(-30000,-30000,320,200)
        styleMask:NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:NO];
    parent.alphaValue=0;
    parent.ignoresMouseEvents=YES;
    parent.excludedFromWindowsMenu=YES;
    const char *ext[]={"hjm","step"};
    NSOpenPanel *open=(NSOpenPanel*)hjp__filePanel(0,ext,2);
    assert(open && open.canChooseFiles && !open.canChooseDirectories && !open.allowsMultipleSelection);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    assert(([open.allowedFileTypes isEqualToArray:@[@"hjm",@"step"]]));
    NSOpenPanel *dir=(NSOpenPanel*)hjp__filePanel(2,NULL,0);
    assert(dir && !dir.canChooseFiles && dir.canChooseDirectories && !dir.allowedFileTypes.count);
    NSSavePanel *save=hjp__filePanel(1,NULL,0);assert(save && save.canCreateDirectories && !save.allowedFileTypes.count);
    save.directoryURL=[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
    save.nameFieldStringValue=@"未保存 2.hjm";
    assert([save.nameFieldStringValue isEqual:@"未保存 2.hjm"]);
    for (NSSavePanel *panel in @[open,dir,save]) {
        assert(!parent.visible && !panel.visible);
        panel.alphaValue=0;
        panel.ignoresMouseEvents=YES;
        __block NSInteger result=NSIntegerMax;
        [panel beginSheetModalForWindow:parent completionHandler:^(NSModalResponse response){
            result=response;
        }];
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.15]];
        assert([NSApp sendAction:@selector(cancel:) to:panel from:nil]);
        NSDate *limit=[NSDate dateWithTimeIntervalSinceNow:2];
        while((result==NSIntegerMax || panel.visible) && limit.timeIntervalSinceNow>0)
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
        [parent orderOut:nil];
        assert(result==NSModalResponseCancel && !parent.visible && !panel.visible && !NSApp.active);
    }
#pragma clang diagnostic pop
    const char *bad[]={"*.hjm"};
    assert(!hjp__filePanel(4,NULL,0) && !hjp__filePanel(2,ext,2) && !hjp__filePanel(0,bad,1));
    NSURL *u=[NSURL fileURLWithPath:@"/private/tmp/未保存の見本.hjm"];
    char *p=NULL;
    assert(hjp__filePanelResult(NSModalResponseCancel,u,&p)==0&&!p);
    assert(hjp__filePanelResult(NSModalResponseAbort,u,&p)==-1&&!p);
    assert(hjp__filePanelResult(NSModalResponseOK,[NSURL URLWithString:@"https://example.invalid/"],&p)==-1&&!p);
    assert(hjp__filePanelResult(NSModalResponseOK,u,&p)==1&&!strcmp(p,u.path.UTF8String));free(p);
    puts("Cocoa sheets: open/directory/save cancellation, filters and no-write URL projection PASS");
}
static void ax_contract(HjpWindow *a,HjpWindow *b) {
    hjp_accessibility_begin(a);hjp_accessibility_begin(b);
    for(unsigned id=1;id<=7;id++)
        assert(hjp_accessibility_add(a,id,"見本","",0,10,10+id*20,100,20,true,false));
    assert(hjp_accessibility_structure(a,1,0,HJP_AX_TABLE,-1,-1,0,10000,12,false,false));
    assert(hjp_accessibility_structure(a,2,1,HJP_AX_ROW,9998,-1,0,0,0,true,false));
    assert(hjp_accessibility_structure(a,3,2,HJP_AX_CELL,9998,3,0,0,0,true,false));
    assert(hjp_accessibility_structure(a,4,2,HJP_AX_CELL,9998,0,0,0,0,false,false));
    assert(hjp_accessibility_structure(a,5,1,HJP_AX_HEADER,-1,-1,0,0,0,false,false));
    assert(hjp_accessibility_structure(a,6,5,HJP_AX_PLAIN,-1,3,0,0,0,false,false));
    assert(hjp_accessibility_structure(a,7,0,HJP_AX_HEADING,-1,-1,2,0,0,false,false));
    assert(!hjp_accessibility_structure(a,1,2,HJP_AX_TABLE,-1,-1,0,0,0,false,false));
    assert(!hjp_accessibility_structure(b,3,2,HJP_AX_CELL,0,0,0,0,0,false,false));
    hjp_accessibility_end(a);hjp_accessibility_end(b);
    HjpOpenGLView *view=a->glview;
    assert(view.accessibilityChildren.count==2&&b->glview.accessibilityChildren.count==0);
    HjpAccessibilityElement *table=view.accessibleCache[@1],*row=view.accessibleCache[@2],*cell=view.accessibleCache[@3],*head=view.accessibleCache[@5];
    assert([table.accessibilityRole isEqual:NSAccessibilityTableRole]);
    assert(table.accessibilityRowCount==10000&&table.accessibilityColumnCount==12);
    assert(table.accessibilityRows.count==1&&table.accessibilitySelectedRows[0]==row&&table.accessibilityHeader==head);
    assert(row.accessibilityParent==table&&cell.accessibilityParent==row&&[cell.accessibilityRole isEqual:NSAccessibilityCellRole]);
    assert(row.accessibilityChildren[0]==view.accessibleCache[@4]&&row.accessibilityChildren[1]==cell);
    assert(cell.accessibilityRowIndexRange.location==9998&&cell.accessibilityColumnIndexRange.location==3&&cell.isAccessibilitySelected);
    assert(table.accessibilitySelectedCells.count==1&&table.accessibilitySelectedCells[0]==cell);
    assert([table accessibilityCellForColumn:3 row:9998]==cell&&![table accessibilityCellForColumn:3 row:0]);
    assert(![table accessibilityPerformPress]&&![row accessibilityPerformPress]&&[cell accessibilityPerformPress]);
    HjpEvent e;assert(take(a,HJP_EVENT_ACCESSIBILITY_PRESS,&e)&&e.accessibility.id==3);hjp_native_dispose(&e);
    HjpAccessibilityElement *heading=view.accessibleCache[@7];
    assert(heading.accessibilityHeadingLevel==2&&![heading accessibilityPerformPress]);
    external_ax(view,NO);
    if(getenv("HJP_EXTERNAL_AX")) {
        assert(take(a,HJP_EVENT_ACCESSIBILITY_PRESS,&e)&&e.accessibility.id==3);
        hjp_native_dispose(&e);
    }
    hjp_accessibility_begin(a);
    assert(hjp_accessibility_add(a,1,"見本","",0,10,10,100,20,true,false));
    assert(hjp_accessibility_structure(a,1,0,HJP_AX_OUTLINE,-1,-1,0,400,1,false,false));
    assert(hjp_accessibility_add(a,2,"枝","",0,10,30,100,20,true,false));
    assert(hjp_accessibility_structure(a,2,1,HJP_AX_ROW,12,-1,3,0,0,true,true));
    hjp_accessibility_end(a);
    assert(view.accessibilityChildren.count==1&&view.accessibilityChildren[0]==table);
    assert(table.accessibilityRows[0]==row&&row.accessibilityDisclosureLevel==3&&row.isAccessibilityDisclosed);
    assert(!cell.live&&![cell accessibilityPerformPress]&&row.accessibilityChildren.count==0);
    external_ax(view,YES);
    puts("Cocoa AX semantics: visible table/outline rows, header, sorted cells, heading, selection, stale/foreign/cycle refusal PASS");
}
int main(int argc,char **argv) {
    @autoreleasepool {
        if(getenv("HJP_EXTERNAL_AX")) {
            if(!AXIsProcessTrusted()) { fputs("External AX NOT RUN: no permission\n",stderr); return 77; }
            if(argc==2) { inspect_parent(!strcmp(argv[1],"outline")); return 0; }
            [FixtureApplication sharedApplication];
        }
        assert(hjp_init());
        HjpWindow *a=hjp_window_create("Window test A",0,0,360,240,HJP_WINDOW_OPENGL);
        HjpWindow *b=hjp_window_create("Window test B",0,0,400,300,HJP_WINDOW_OPENGL);
        assert(a&&b&&a->glview&&b->glview&&a->windowId!=b->windowId);
        assert(!a->nswin.visible&&!b->nswin.visible);
        drain();text_contexts(a,b);dispatch_key(a,b);file_urls(a,b);panel_contract();ax_contract(a,b);
        hjp_window_destroy(a);hjp_window_destroy(b);hjp_quit();
    }
}
