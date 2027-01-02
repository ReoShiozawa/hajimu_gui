/***********************************************************************
 * hjp_platform_macos.m — はじむGUI macOS プラットフォーム実装
 *
 * SDL2 の完全ドロップイン代替。
 * Cocoa + CoreText + ImageIO + OpenGL を使用。
 *
 * Copyright (c) 2026 Reo Shiozawa — MIT License
 ***********************************************************************/

#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>
#import <OpenGL/gl3.h>
#import <mach/mach_time.h>

// CocoaオブジェクトはARCで管理する。MRCビルドでの描画ごとのリークを防ぐ。
#if !__has_feature(objc_arc)
#error "hjp_platform_macos.m requires -fobjc-arc"
#endif

#include "hjp_platform.h"
#include "hjp_native_queue.h"
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <limits.h>

/* =====================================================================
 * 内部型
 * ===================================================================*/

@class HjpNSWindow;
@class HjpOpenGLView;
@class HjpAppDelegate;
@class HjpWindowDelegate;

#define HJP_MAX_EVENTS HJP_NATIVE_EVENTS
#define HJP_MAX_KEYS   512

struct HjpWindow {
    HjpNSWindow  *nswin;
    HjpOpenGLView *glview;
    NSOpenGLContext *glctx;
    HjpWindowDelegate *delegate;
    int windowId;
    bool closed;
};

/* グローバル */
static struct {
    bool initialized;
    HjpAppDelegate *appDelegate;
    int nextWindowId;
    mach_timebase_info_data_t timebase;
    uint64_t startTime;

    /* イベントキュー (リングバッファ) */
    HjpNativeQueue queue;

    /* キーボード状態 */
    uint8_t keys[HJP_MAX_KEYS];

    /* マウス状態 */
    int mouseX, mouseY;
    uint32_t mouseButtons;

    HjpWindow *mainWindow;
} g_hjp = {0};

static bool hjp__pushEvent(HjpEvent *e) {
    if (!e->source.window && e->type == HJP_EVENT_ACCESSIBILITY_PRESS) {
        e->source.window = e->accessibility.window; e->source.generation = e->accessibility.generation;
    } else if (!e->source.window && (e->type == HJP_EVENT_TEXTREPLACE || e->type == HJP_EVENT_TEXTSELECTION ||
        e->type == HJP_EVENT_ACCESSIBILITY_FOCUS || e->type == HJP_EVENT_ACCESSIBILITY_TEXTREPLACE || e->type == HJP_EVENT_ACCESSIBILITY_TEXTSELECTION)) {
        e->source.window = e->edit.window; e->source.generation = e->edit.generation;
    }
    return hjp_native_push(&g_hjp.queue, e);
}
static void hjp__pushWindowEvent(HjpWindow *window, HjpEvent *event) {
    if (!window) { hjp_native_dispose(event); return; }
    event->source.window = window;
    event->source.generation = window->windowId;
    hjp__pushEvent(event);
}

static bool hjp__popEvent(HjpEvent *e) {
    return hjp_native_pop(&g_hjp.queue, e);
}
#ifdef HJP_TEST_NATIVE_QUEUE
/* 回帰試験専用。配布バイナリには入力注入経路を含めない。 */
void hjp_test_native_event(HjpEvent *event) { hjp__pushEvent(event); }
#endif

/* =====================================================================
 * ネイティブメニューバー
 * ===================================================================*/
@interface HjpMenuTarget : NSObject
- (void)menuAction:(id)sender;
@end

static HjpMenuTarget *g_menuTarget = nil;
static volatile uint32_t g_menuClickedTag = 0;
static NSMenu *g_buildingSubMenu = nil;

@implementation HjpMenuTarget
- (void)menuAction:(id)sender {
    NSMenuItem *item = (NSMenuItem *)sender;
    g_menuClickedTag = (uint32_t)item.tag;
}
@end

void hjp_native_menubar_init(void) {
    @autoreleasepool {
        if (!g_menuTarget) g_menuTarget = [[HjpMenuTarget alloc] init];
        NSMenu *mainMenu = [NSApp mainMenu];
        /* Keep app menu (index 0), remove rest */
        while ([mainMenu numberOfItems] > 1) {
            [mainMenu removeItemAtIndex:1];
        }
        g_buildingSubMenu = nil;
    }
}

void hjp_native_menubar_begin_menu(const char *title) {
    @autoreleasepool {
        NSString *t = [NSString stringWithUTF8String:title];
        NSMenuItem *menuItem = [[NSMenuItem alloc] initWithTitle:t
                                                         action:nil
                                                  keyEquivalent:@""];
        g_buildingSubMenu = [[NSMenu alloc] initWithTitle:t];
        g_buildingSubMenu.autoenablesItems = NO;
        [menuItem setSubmenu:g_buildingSubMenu];
        [[NSApp mainMenu] addItem:menuItem];
    }
}

static void hjp__enable_menu_item(NSMenu *menu, uint32_t tag, bool enabled) {
    // 毎フレームの有効状態更新で、メニュー全体の配列コピーを作らない。
    for (NSInteger i = 0; i < menu.numberOfItems; ++i) {
        NSMenuItem *item = [menu itemAtIndex:i];
        if ((uint32_t)item.tag == tag && item.action == @selector(menuAction:)) item.enabled = enabled;
        if (item.submenu) hjp__enable_menu_item(item.submenu, tag, enabled);
    }
}
void hjp_native_menubar_enable_item(uint32_t tag, bool enabled) {
    @autoreleasepool { hjp__enable_menu_item(NSApp.mainMenu, tag, enabled); }
}

void hjp_native_menubar_add_item(const char *title, const char *shortcut, uint32_t tag) {
    if (!g_buildingSubMenu) return;
    @autoreleasepool {
        NSString *t = [NSString stringWithUTF8String:title];
        NSString *key = @"";
        NSUInteger mask = 0;

        if (shortcut && *shortcut) {
            const char *rest = shortcut;
            /* Parse modifiers: Ctrl+/Cmd+/Shift+/Alt+ */
            while (1) {
                if (strncmp(rest, "Ctrl+", 5) == 0) {
                    mask |= NSEventModifierFlagCommand; rest += 5;
                } else if (strncmp(rest, "Cmd+", 4) == 0) {
                    mask |= NSEventModifierFlagCommand; rest += 4;
                } else if (strncmp(rest, "Shift+", 6) == 0) {
                    mask |= NSEventModifierFlagShift; rest += 6;
                } else if (strncmp(rest, "Alt+", 4) == 0) {
                    mask |= NSEventModifierFlagOption; rest += 4;
                } else break;
            }
            /* Parse key */
            if (rest[0] == 'F' && rest[1] >= '1' && rest[1] <= '9') {
                int fn = atoi(rest + 1);
                if (fn >= 1 && fn <= 15) {
                    unichar fkey = NSF1FunctionKey + (fn - 1);
                    key = [NSString stringWithCharacters:&fkey length:1];
                    /* Function keys: modifier なし (system items only) */
                    mask = 0;
                }
            } else if (*rest) {
                char lower = tolower(*rest);
                key = [NSString stringWithFormat:@"%c", lower];
            }
        }

        NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:t
                                                      action:@selector(menuAction:)
                                               keyEquivalent:key];
        [item setKeyEquivalentModifierMask:mask];
        [item setTarget:g_menuTarget];
        [item setTag:(NSInteger)tag];
        [g_buildingSubMenu addItem:item];
    }
}

void hjp_native_menubar_add_separator(void) {
    if (!g_buildingSubMenu) return;
    @autoreleasepool {
        [g_buildingSubMenu addItem:[NSMenuItem separatorItem]];
    }
}

void hjp_native_menubar_end_menu(void) {
    g_buildingSubMenu = nil;
}

uint32_t hjp_native_menubar_poll_clicked(void) {
    uint32_t tag = g_menuClickedTag;
    g_menuClickedTag = 0;
    return tag;
}

/* =====================================================================
 * キーコード変換
 * ===================================================================*/
static HjpKeycode hjp__macKeyToHjp(unsigned short keyCode) {
    switch (keyCode) {
    case 0x00: return HJPK_a;
    case 0x08: return HJPK_c;
    case 0x09: return HJPK_v;
    case 0x07: return HJPK_x;
    case 0x24: return HJPK_RETURN;
    case 0x4C: return HJPK_KP_ENTER;
    case 0x35: return HJPK_ESCAPE;
    case 0x33: return HJPK_BACKSPACE;
    case 0x30: return HJPK_TAB;
    case 0x75: return HJPK_DELETE;
    case 0x7B: return HJPK_LEFT;
    case 0x7C: return HJPK_RIGHT;
    case 0x7D: return HJPK_DOWN;
    case 0x7E: return HJPK_UP;
    case 0x73: return HJPK_HOME;
    case 0x74: return HJPK_PAGEUP;
    case 0x79: return HJPK_PAGEDOWN;
    case 0x77: return HJPK_END;
    default: break;
    }
    /* ASCII 文字 — characters を使う (呼び出し側で設定) */
    return HJPK_UNKNOWN;
}

static HjpKeymod hjp__macModToHjp(NSUInteger modFlags) {
    HjpKeymod mod = HJP_KMOD_NONE;
    if (modFlags & NSEventModifierFlagShift)   mod |= HJP_KMOD_SHIFT;
    if (modFlags & NSEventModifierFlagControl) mod |= HJP_KMOD_CTRL;
    if (modFlags & NSEventModifierFlagOption)  mod |= HJP_KMOD_ALT;
    if (modFlags & NSEventModifierFlagCommand) mod |= HJP_KMOD_GUI;
    return mod;
}

static int hjp__macKeyToScancode(unsigned short keyCode) {
    switch (keyCode) {
    case 0x24: return HJP_SCANCODE_RETURN;
    case 0x35: return HJP_SCANCODE_ESCAPE;
    case 0x33: return HJP_SCANCODE_BACKSPACE;
    case 0x30: return HJP_SCANCODE_TAB;
    case 0x7E: return HJP_SCANCODE_UP;
    case 0x7D: return HJP_SCANCODE_DOWN;
    case 0x7B: return HJP_SCANCODE_LEFT;
    case 0x7C: return HJP_SCANCODE_RIGHT;
    default: return -1;
    }
}

/* =====================================================================
 * NSOpenGLView サブクラス
 * ===================================================================*/
@class HjpAccessibilityElement;
@interface HjpOpenGLView : NSOpenGLView <NSTextInputClient>
{
    NSTrackingArea *trackingArea;
}
@property(nonatomic, copy) NSString *composition;
@property(nonatomic) NSRange compositionSelection;
@property(nonatomic, copy) NSString *inputDocument;
@property(nonatomic) NSRange documentSelection;
@property(nonatomic) NSRange compositionBase;
@property(nonatomic) uint32_t documentID;
@property(nonatomic) int documentCapacity;
@property(nonatomic) NSUInteger documentAnchor;
@property(nonatomic) NSUInteger documentCursor;
@property(nonatomic) BOOL handledTextCommand;
@property(nonatomic) BOOL nativeFocusLost;
@property(nonatomic) BOOL textInputStopped;
@property(nonatomic) BOOL suppressTextCallbacks;
- (void)cancelTextContext;
- (void)clearComposition;
@property(nonatomic) NSRect inputRect;
@property(nonatomic, assign) HjpWindow *ownerWindow;
@property(nonatomic, strong) NSMutableDictionary<NSNumber *, HjpAccessibilityElement *> *accessibleCache;
@property(nonatomic, strong) NSMutableArray<HjpAccessibilityElement *> *accessibleFrame;
@property(nonatomic, copy) NSArray<HjpAccessibilityElement *> *accessiblePublished;
@end

@interface HjpAccessibilityElement : NSAccessibilityElement
@property(nonatomic, weak) HjpOpenGLView *ownerView;
@property(nonatomic) uint32_t widgetID;
@property(nonatomic) BOOL live;
@property(nonatomic) int semantic;
@property(nonatomic) NSInteger rowIndex,columnIndex,level,rowCount,columnCount;
@property(nonatomic) BOOL semanticSelected,semanticDisclosed;
@property(nonatomic,weak) HjpAccessibilityElement *semanticParent;
@property(nonatomic,strong) NSMutableArray<HjpAccessibilityElement *> *semanticChildren;
@property(nonatomic) uint32_t previousParent;
@property(nonatomic) int previousSemantic;
@property(nonatomic) NSInteger previousRow,previousColumn;
@property(nonatomic) BOOL previousSelected,previousDisclosed;
@end

@interface HjpAccessibilityTextElement : HjpAccessibilityElement
@property(nonatomic, copy) NSString *snapshotText;
@property(nonatomic) NSRange snapshotSelection;
@property(nonatomic) BOOL snapshotFocused;
@property(nonatomic) BOOL secure;
@end
@implementation HjpAccessibilityElement
- (id)accessibilityParent { return self.semanticParent ?: self.ownerView; }
- (NSArray *)accessibilityChildren { return self.live ? [self.semanticChildren copy] ?: @[] : @[]; }
- (NSArray *)accessibilityRows {
    if (!self.live || (self.semantic != HJP_AX_TABLE && self.semantic != HJP_AX_OUTLINE)) return @[];
    NSMutableArray *rows=[NSMutableArray array];
    for(HjpAccessibilityElement *child in self.semanticChildren) if(child.semantic==HJP_AX_ROW) [rows addObject:child];
    return rows;
}
- (NSArray *)accessibilityVisibleRows { return [self accessibilityRows]; }
- (NSArray *)accessibilitySelectedRows {
    NSMutableArray *rows=[NSMutableArray array];
    for(HjpAccessibilityElement *row in [self accessibilityRows]) if(row.semanticSelected) [rows addObject:row];
    return rows;
}
- (NSArray *)accessibilitySelectedCells {
    NSMutableArray *cells=[NSMutableArray array];
    for(HjpAccessibilityElement *row in [self accessibilityRows])
        for(HjpAccessibilityElement *cell in row.semanticChildren)
            if(cell.semantic==HJP_AX_CELL&&cell.semanticSelected)[cells addObject:cell];
    return cells;
}
- (id)accessibilityCellForColumn:(NSInteger)column row:(NSInteger)row {
    if(column<0||row<0)return nil;
    for(HjpAccessibilityElement *item in [self accessibilityRows])if(item.rowIndex==row)
        for(HjpAccessibilityElement *cell in item.semanticChildren)
            if(cell.semantic==HJP_AX_CELL&&cell.columnIndex==column)return cell;
    return nil; /* 仮想化: 画面外の行を作成したり勝手にスクロールしない。 */
}
- (id)accessibilityHeader {
    if (!self.live) return nil;
    for(HjpAccessibilityElement *child in self.semanticChildren) if(child.semantic==HJP_AX_HEADER) return child;
    return nil;
}
- (NSInteger)accessibilityIndex { return self.rowIndex; }
- (NSInteger)accessibilityRowCount { return self.rowCount; }
- (NSInteger)accessibilityColumnCount { return self.columnCount; }
- (NSInteger)accessibilityDisclosureLevel { return self.level; }
- (NSInteger)accessibilityHeadingLevel { return self.level; }
- (BOOL)isAccessibilityDisclosed { return self.semanticDisclosed; }
- (BOOL)isAccessibilitySelected { return self.semanticSelected; }
- (NSRange)accessibilityRowIndexRange { return NSMakeRange(self.rowIndex<0?NSNotFound:(NSUInteger)self.rowIndex,self.rowIndex<0?0:1); }
- (NSRange)accessibilityColumnIndexRange { return NSMakeRange(self.columnIndex<0?NSNotFound:(NSUInteger)self.columnIndex,self.columnIndex<0?0:1); }

- (NSRect)accessibilityFrame {
    HjpOpenGLView *view = self.ownerView;
    if (!view.window) return NSZeroRect;
    return [view.window convertRectToScreen:[view convertRect:self.accessibilityFrameInParentSpace toView:nil]];
}
- (BOOL)canPressWidget {
    return self.live && self.accessibilityEnabled && self.ownerView.ownerWindow &&
        (self.semantic == HJP_AX_PLAIN || self.semantic == HJP_AX_CELL);
}
- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
    if (selector == @selector(accessibilityPerformPress)) return [self canPressWidget];
    return [super isAccessibilitySelectorAllowed:selector];
}
- (BOOL)accessibilityPerformPress {
    HjpOpenGLView *view = self.ownerView;
    if (![self canPressWidget]) return NO;
    HjpEvent e = {0};
    e.type = HJP_EVENT_ACCESSIBILITY_PRESS;
    e.accessibility.window = view.ownerWindow;
    e.accessibility.id = self.widgetID;
    e.accessibility.generation = view.ownerWindow->windowId;
    return hjp__pushEvent(&e);
}
@end

@implementation HjpAccessibilityTextElement
- (BOOL)editableSnapshot {
    HjpOpenGLView *view = self.ownerView;
    return self.live && self.accessibilityEnabled && !self.secure && view.ownerWindow &&
        !view.hasMarkedText && (view.documentID != self.widgetID || [view.inputDocument isEqualToString:self.snapshotText]);
}
- (BOOL)queueFocus {
    HjpOpenGLView *view = self.ownerView;
    if (!self.live || !self.accessibilityEnabled || !view.ownerWindow ||
        (view.hasMarkedText && view.documentID != self.widgetID)) return NO;
    if (!hjp_native_free(&g_hjp.queue)) return NO;
    HjpEvent event = {0};
    event.type = HJP_EVENT_ACCESSIBILITY_FOCUS;
    event.edit.window = view.ownerWindow; event.edit.generation = view.ownerWindow->windowId;
    event.edit.id = self.widgetID;
    event.edit.cursor = 1;
    hjp__pushEvent(&event);
    if (self.secure && view.documentID) hjp_set_text_input_context(view.ownerWindow, 0, "", 0, 0, 0);
    else if (!self.secure && view.documentID != self.widgetID) {
        int start = (int)[[self.snapshotText substringToIndex:self.snapshotSelection.location] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
        int end = start + (int)[[self.snapshotText substringWithRange:self.snapshotSelection] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
        hjp_set_text_input_context(view.ownerWindow, self.widgetID, self.snapshotText.UTF8String, start, end, HJP_TEXT_DOCUMENT_LIMIT);
    }
    [view.window makeKeyWindow];
    [view.window makeFirstResponder:view];
    return YES;
}
- (BOOL)isAccessibilityFocused { return self.live && self.accessibilityEnabled && self.snapshotFocused && self.ownerView.window.isKeyWindow; }
- (void)setAccessibilityFocused:(BOOL)focused {
    if (focused) { [self queueFocus]; return; }
    HjpOpenGLView *view = self.ownerView;
    if (!self.live || !self.accessibilityEnabled || !view.ownerWindow || view.hasMarkedText ||
        !hjp_native_free(&g_hjp.queue)) return;
    HjpEvent event = {0}; event.type = HJP_EVENT_ACCESSIBILITY_FOCUS;
    event.edit.window = view.ownerWindow; event.edit.generation = view.ownerWindow->windowId;
    event.edit.id = self.widgetID;
    hjp__pushEvent(&event);
    if (view.documentID == self.widgetID) hjp_set_text_input_context(view.ownerWindow, 0, "", 0, 0, 0);
}
- (BOOL)accessibilityPerformPress { return NO; }
- (id)accessibilityValue { return self.live && !self.secure ? self.snapshotText : nil; }
- (NSInteger)accessibilityNumberOfCharacters { return self.live && !self.secure ? (NSInteger)self.snapshotText.length : 0; }
- (NSRange)accessibilitySelectedTextRange {
    return self.live && !self.secure ? self.snapshotSelection : NSMakeRange(NSNotFound, 0);
}
- (NSString *)accessibilitySelectedText {
    return self.live && !self.secure ? [self.snapshotText substringWithRange:self.snapshotSelection] : nil;
}
- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector {
    if (selector == @selector(setAccessibilityValue:) || selector == @selector(setAccessibilitySelectedTextRange:) ||
        selector == @selector(setAccessibilitySelectedText:)) return [self editableSnapshot];
    if (selector == @selector(setAccessibilityFocused:)) return self.live && self.accessibilityEnabled;
    if (selector == @selector(accessibilityPerformPress)) return NO;
    return [super isAccessibilitySelectorAllowed:selector];
}
- (void)setAccessibilityValue:(id)value {
    if (![self editableSnapshot] || ![value isKindOfClass:NSString.class]) return;
    NSData *data = [value dataUsingEncoding:NSUTF8StringEncoding];
    if (!data || data.length >= HJP_TEXT_DOCUMENT_LIMIT) return;
    HjpEvent event = {0};
    event.type = HJP_EVENT_ACCESSIBILITY_TEXTREPLACE;
    event.edit.window = self.ownerView.ownerWindow;
    event.edit.generation = self.ownerView.ownerWindow->windowId;
    event.edit.id = self.widgetID;
    event.edit.end = -1;
    if (hjp_native_free(&g_hjp.queue) < 2 || !hjp_document_set_text(&event, [value UTF8String])) return;
    if (![self queueFocus]) { hjp_document_dispose(&event); return; }
    if (!hjp__pushEvent(&event)) return;
    hjp_set_text_input_context(self.ownerView.ownerWindow, self.widgetID, [value UTF8String], (int)data.length, (int)data.length, HJP_TEXT_DOCUMENT_LIMIT);
}
- (void)setAccessibilitySelectedTextRange:(NSRange)range {
    if (![self editableSnapshot] || range.location > self.snapshotText.length ||
        range.length > self.snapshotText.length - range.location) return;
    NSData *prefix = [[self.snapshotText substringToIndex:range.location] dataUsingEncoding:NSUTF8StringEncoding];
    NSData *selected = [[self.snapshotText substringWithRange:range] dataUsingEncoding:NSUTF8StringEncoding];
    if (!prefix || !selected) return;
    int freeEvents = (int)hjp_native_free(&g_hjp.queue);
    if (freeEvents < 2 || ![self queueFocus]) return;
    HjpEvent event = {0};
    event.type = HJP_EVENT_ACCESSIBILITY_TEXTSELECTION;
    event.edit.window = self.ownerView.ownerWindow; event.edit.generation = self.ownerView.ownerWindow->windowId;
    event.edit.id = self.widgetID;
    event.edit.start = (int)prefix.length;
    event.edit.end = event.edit.cursor = (int)(prefix.length + selected.length);
    hjp__pushEvent(&event);
    hjp_set_text_input_context(self.ownerView.ownerWindow, self.widgetID, self.snapshotText.UTF8String,
                               event.edit.start, event.edit.end, HJP_TEXT_DOCUMENT_LIMIT);
}
- (void)setAccessibilitySelectedText:(NSString *)text {
    if (![self editableSnapshot] || ![text isKindOfClass:NSString.class]) return;
    NSString *next = [self.snapshotText stringByReplacingCharactersInRange:self.snapshotSelection withString:text];
    [self setAccessibilityValue:next];
}
@end

@implementation HjpOpenGLView

- (BOOL)isAccessibilityElement { return YES; }
- (NSString *)accessibilityRole { return NSAccessibilityGroupRole; }
- (NSArray *)accessibilityChildren {
    NSMutableArray *roots=[NSMutableArray array];
    for(HjpAccessibilityElement *node in self.accessiblePublished) if(node.live && !node.semanticParent) [roots addObject:node];
    return roots;
}
- (id)accessibilityFocusedUIElement {
    for (HjpAccessibilityElement *element in self.accessiblePublished)
        if ([element isKindOfClass:HjpAccessibilityTextElement.class] && [(HjpAccessibilityTextElement *)element isAccessibilityFocused]) return element;
    return self;
}
- (id)accessibilityHitTest:(NSPoint)point {
    for (HjpAccessibilityElement *element in [self.accessiblePublished reverseObjectEnumerator])
        if (element.live && NSPointInRect(point, element.accessibilityFrame)) return element;
    return self;
}

/* ファイルURLだけを受け付ける。実体の読込・作成・移動は行わない。 */
- (NSArray<NSURL *> *)hjpDroppedURLs:(id<NSDraggingInfo>)sender {
    if (!self.ownerWindow || !(sender.draggingSourceOperationMask & NSDragOperationCopy)) return nil;
    NSArray<NSURL *> *urls = [sender.draggingPasteboard readObjectsForClasses:@[NSURL.class]
        options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
    if (!urls.count || urls.count > HJP_DROP_FILES_MAX) return nil;
    for (NSURL *url in urls) {
        const char *path = url.path.UTF8String;
        if (!url.isFileURL || !path || !*path || strnlen(path,HJP_DROP_PATH_MAX) >= HJP_DROP_PATH_MAX) return nil;
    }
    return urls;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    return [self hjpDroppedURLs:sender] ? NSDragOperationCopy : NSDragOperationNone;
}
- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
    return [self draggingEntered:sender];
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSArray<NSURL *> *urls = [self hjpDroppedURLs:sender];
    if (!urls || hjp_native_free(&g_hjp.queue) < urls.count) return NO;
    /* 全パス確保後に登録。メモリ不足で一部分だけのドロップを発生させない。 */
    char *paths[HJP_DROP_FILES_MAX] = {0};
    for (NSUInteger i = 0; i < urls.count; i++) {
        paths[i] = strdup(urls[i].path.UTF8String);
        if (!paths[i]) {
            for (NSUInteger j = 0; j < i; j++) free(paths[j]);
            return NO;
        }
    }
    for (NSUInteger i = 0; i < urls.count; i++) {
        HjpEvent event = {.type=HJP_EVENT_DROPFILE};
        event.drop.file = paths[i];
        hjp__pushWindowEvent(self.ownerWindow, &event);
    }
    return YES;
}
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)canBecomeKeyView { return YES; }

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (trackingArea) [self removeTrackingArea:trackingArea];
    trackingArea = [[NSTrackingArea alloc]
        initWithRect:self.bounds
        options:(NSTrackingMouseMoved|NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect)
        owner:self userInfo:nil];
    [self addTrackingArea:trackingArea];
}

/* --- マウスイベント --- */
- (void)mouseMoved:(NSEvent *)event { [self handleMouseMove:event]; }
- (void)mouseDragged:(NSEvent *)event { [self handleMouseMove:event]; }
- (void)rightMouseDragged:(NSEvent *)event { [self handleMouseMove:event]; }
- (void)otherMouseDragged:(NSEvent *)event { [self handleMouseMove:event]; }

- (void)handleMouseMove:(NSEvent *)event {
    NSPoint loc = [self convertPoint:[event locationInWindow] fromView:nil];
    loc.y = self.bounds.size.height - loc.y; /* flip Y */
    g_hjp.mouseX = (int)loc.x;
    g_hjp.mouseY = (int)loc.y;
    HjpEvent e = {0};
    e.type = HJP_EVENT_MOUSEMOTION;
    e.motion.x = (int)loc.x;
    e.motion.y = (int)loc.y;
    hjp__pushWindowEvent(self.ownerWindow, &e);
}

- (void)mouseDown:(NSEvent *)event { [self handleMouseBtn:event btn:HJP_BUTTON_LEFT down:YES]; }
- (void)mouseUp:(NSEvent *)event   { [self handleMouseBtn:event btn:HJP_BUTTON_LEFT down:NO]; }
- (void)rightMouseDown:(NSEvent *)event { [self handleMouseBtn:event btn:HJP_BUTTON_RIGHT down:YES]; }
- (void)rightMouseUp:(NSEvent *)event   { [self handleMouseBtn:event btn:HJP_BUTTON_RIGHT down:NO]; }
- (void)otherMouseDown:(NSEvent *)event { [self handleMouseBtn:event btn:HJP_BUTTON_MIDDLE down:YES]; }
- (void)otherMouseUp:(NSEvent *)event   { [self handleMouseBtn:event btn:HJP_BUTTON_MIDDLE down:NO]; }

- (void)handleMouseBtn:(NSEvent *)event btn:(int)btn down:(BOOL)down {
    NSPoint loc = [self convertPoint:[event locationInWindow] fromView:nil];
    loc.y = self.bounds.size.height - loc.y;
    HjpEvent e = {0};
    e.type = down ? HJP_EVENT_MOUSEBUTTONDOWN : HJP_EVENT_MOUSEBUTTONUP;
    e.button.button = btn;
    e.button.mod = hjp__macModToHjp(event.modifierFlags);
    e.button.x = (int)loc.x;
    e.button.y = (int)loc.y;
    hjp__pushWindowEvent(self.ownerWindow, &e);
    if (down) g_hjp.mouseButtons |= HJP_BUTTON(btn);
    else g_hjp.mouseButtons &= ~HJP_BUTTON(btn);
}

- (void)scrollWheel:(NSEvent *)event {
    HjpEvent e = {0};
    e.type = HJP_EVENT_MOUSEWHEEL;
    e.wheel.x = (int)[event scrollingDeltaX];
    e.wheel.y = (int)[event scrollingDeltaY];
    /* Normal scroll → discrete */
    if (![event hasPreciseScrollingDeltas]) {
        e.wheel.x = (int)[event deltaX];
        e.wheel.y = (int)[event deltaY];
    }
    hjp__pushWindowEvent(self.ownerWindow, &e);
}

/* --- キーイベント --- */
- (void)keyDown:(NSEvent *)event {
    HjpKeycode sym = hjp__macKeyToHjp([event keyCode]);
    if (sym == HJPK_UNKNOWN && [[event characters] length] > 0) {
        unichar ch = [[event characters] characterAtIndex:0];
        if (ch < 128) sym = (HjpKeycode)ch;
    }
    int sc = hjp__macKeyToScancode([event keyCode]);
    if (sc >= 0 && sc < HJP_MAX_KEYS) g_hjp.keys[sc] = 1;

    HjpEvent e = {0};
    e.type = HJP_EVENT_KEYDOWN;
    e.key.sym = sym;
    e.key.mod = hjp__macModToHjp([event modifierFlags]);
    BOOL wasMarked = self.hasMarkedText;
    self.handledTextCommand = NO;
    /* 確定本文を持つ場合、標準の編集操作をOS側の文書状態へ先に反映する。 */
    if (self.documentID && !wasMarked && (event.modifierFlags & NSEventModifierFlagCommand)) {
        if (sym == HJPK_a) {
            [self doCommandBySelector:@selector(selectAll:)];
        } else if (sym == HJPK_c || sym == HJPK_x) {
            NSString *selected = [self.inputDocument substringWithRange:self.documentSelection];
            if (selected.length) {
                hjp_set_clipboard_text(selected.UTF8String);
                if (sym == HJPK_x) [self insertText:@"" replacementRange:self.documentSelection];
            }
            self.handledTextCommand = YES;
        } else if (sym == HJPK_v) {
            char *clip = hjp_get_clipboard_text();
            if (clip) {
                NSString *pasted = [[NSString alloc] initWithUTF8String:clip];
                if (pasted.length) [self insertText:pasted replacementRange:NSMakeRange(NSNotFound, 0)];
                hjp_free(clip);
            }
            self.handledTextCommand = YES;
        }
    }
    /* テキスト入力 (interpretKeyEvents を通す)。変換中の操作を二重配送しない。 */
    if (!self.handledTextCommand) [self interpretKeyEvents:@[event]];
    if (!wasMarked && !self.handledTextCommand) hjp__pushWindowEvent(self.ownerWindow, &e);
}
- (void)keyUp:(NSEvent *)event {
    HjpKeycode sym = hjp__macKeyToHjp([event keyCode]);
    if (sym == HJPK_UNKNOWN && [[event characters] length] > 0) {
        unichar ch = [[event characters] characterAtIndex:0];
        if (ch < 128) sym = (HjpKeycode)ch;
    }
    int sc = hjp__macKeyToScancode([event keyCode]);
    if (sc >= 0 && sc < HJP_MAX_KEYS) g_hjp.keys[sc] = 0;

    HjpEvent e = {0};
    e.type = HJP_EVENT_KEYUP;
    e.key.sym = sym;
    e.key.mod = hjp__macModToHjp([event modifierFlags]);
    hjp__pushWindowEvent(self.ownerWindow, &e);
}

/* --- NSTextInputClient --- */
- (NSString *)documentWithComposition {
    NSString *document = self.inputDocument ?: @"";
    if (![self hasMarkedText]) return document;
    return [document stringByReplacingCharactersInRange:self.compositionBase withString:self.composition];
}

/* OSの仮想文書上の範囲を、未確定文字を除く確定本文へ戻す。 */
- (NSRange)committedRange:(NSRange)range {
    NSString *document = self.inputDocument ?: @"";
    if (range.location == NSNotFound)
        return [self hasMarkedText] ? self.compositionBase : self.documentSelection;
    NSUInteger total = [self documentWithComposition].length;
    if (range.location > total || range.length > total - range.location) return NSMakeRange(NSNotFound, 0);
    if (![self hasMarkedText]) return range;
    NSUInteger a = self.compositionBase.location, b = a + self.composition.length;
    NSUInteger start = range.location, end = NSMaxRange(range);
    start = start <= a ? start : start >= b ? start - self.composition.length + self.compositionBase.length : a;
    end = end <= a ? end : end >= b ? end - self.composition.length + self.compositionBase.length : NSMaxRange(self.compositionBase);
    if (start > document.length || end > document.length || start > end) return NSMakeRange(NSNotFound, 0);
    return NSMakeRange(start, end - start);
}

- (BOOL)emitDocumentEdit:(NSRange)range text:(NSString *)text selectionOnly:(BOOL)selectionOnly {
    NSString *document = self.inputDocument ?: @"";
    if (!self.ownerWindow || !self.documentID || range.location == NSNotFound ||
        range.location > document.length || range.length > document.length - range.location) return NO;
    NSData *prefix = [[document substringToIndex:range.location] dataUsingEncoding:NSUTF8StringEncoding];
    NSData *removed = [[document substringWithRange:range] dataUsingEncoding:NSUTF8StringEncoding];
    if (!prefix || !removed) return NO; /* UTF-16サロゲートの途中を拒否する。 */
    const char *utf8 = text.UTF8String;
    if (!utf8) return NO;
    int freeEvents = (int)hjp_native_free(&g_hjp.queue);
    /* 後続の未確定状態通知も含め、置換の一部だけを配送しない。 */
    if (freeEvents < 2) return NO;
    HjpEvent event = {0};
    event.type = selectionOnly ? HJP_EVENT_TEXTSELECTION : HJP_EVENT_TEXTREPLACE;
    event.edit.window = self.ownerWindow;
    event.edit.generation = self.ownerWindow->windowId;
    event.edit.id = self.documentID;
    event.edit.start = (int)prefix.length;
    event.edit.end = event.edit.start + (int)removed.length;
    event.edit.cursor = event.edit.end;
    if (!selectionOnly && !hjp_document_set_text(&event, utf8)) return NO;
    return hjp__pushEvent(&event);
}

- (void)insertText:(id)aString replacementRange:(NSRange)replacementRange {
    if (!self.ownerWindow || self.nativeFocusLost || self.textInputStopped || self.suppressTextCallbacks) return;
    NSString *str = ([aString isKindOfClass:[NSAttributedString class]])
                    ? [aString string] : aString;
    if (self.documentID) {
        NSRange range = [self committedRange:replacementRange];
        NSString *document = self.inputDocument ?: @"";
        if (range.location == NSNotFound) return;
        NSUInteger retained = [document lengthOfBytesUsingEncoding:NSUTF8StringEncoding] -
            [[document substringWithRange:range] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
        NSUInteger available = (NSUInteger)MAX(0, self.documentCapacity - 1) > retained ? self.documentCapacity - 1 - retained : 0;
        const char *bytes = str.UTF8String;
        if (!bytes) return;
        if (strlen(bytes) > available) return;
        if (![self emitDocumentEdit:range text:str selectionOnly:NO]) return;
        self.inputDocument = [document stringByReplacingCharactersInRange:range withString:str];
        self.documentSelection = NSMakeRange(range.location + str.length, 0);
        self.documentAnchor = self.documentCursor = self.documentSelection.location;
        [self clearComposition];
        return;
    }
    const char *utf8 = [str UTF8String];
    if (hjp_native_free(&g_hjp.queue) < ([self hasMarkedText] ? 2u : 1u)) return;
    HjpEvent e = {0}; e.type = HJP_EVENT_TEXTINPUT;
    if (!hjp_input_set_text(&e, utf8)) return;
    e.text.ime_result = [self hasMarkedText];
    if (e.text.ime_result) [self clearComposition];
    hjp__pushWindowEvent(self.ownerWindow, &e);
}
- (void)doCommandBySelector:(SEL)aSelector {
    if (!self.documentID || self.hasMarkedText || self.nativeFocusLost || self.textInputStopped || self.suppressTextCallbacks) return;
    NSString *name = NSStringFromSelector(aSelector);
    BOOL extend = [name hasSuffix:@"AndModifySelection:"];
    BOOL left = [name isEqualToString:@"moveLeft:"] || [name isEqualToString:@"moveLeftAndModifySelection:"];
    BOOL right = [name isEqualToString:@"moveRight:"] || [name isEqualToString:@"moveRightAndModifySelection:"];
    BOOL home = [name isEqualToString:@"moveToBeginningOfDocument:"] || [name isEqualToString:@"moveToBeginningOfDocumentAndModifySelection:"];
    BOOL end = [name isEqualToString:@"moveToEndOfDocument:"] || [name isEqualToString:@"moveToEndOfDocumentAndModifySelection:"];
    BOOL all = [name isEqualToString:@"selectAll:"];
    if ([name isEqualToString:@"deleteBackward:"] || [name isEqualToString:@"deleteForward:"]) {
        NSRange range = self.documentSelection;
        if (!range.length) {
            if ([name isEqualToString:@"deleteBackward:"] && range.location)
                range = [self.inputDocument rangeOfComposedCharacterSequenceAtIndex:range.location - 1];
            else if ([name isEqualToString:@"deleteForward:"] && range.location < self.inputDocument.length)
                range = [self.inputDocument rangeOfComposedCharacterSequenceAtIndex:range.location];
        }
        [self insertText:@"" replacementRange:range];
        self.handledTextCommand = YES;
        return;
    }
    if (left || right || home || end || all) {
        NSUInteger cursor = self.documentCursor, anchor = self.documentAnchor;
        if (all) { anchor = 0; cursor = self.inputDocument.length; }
        else if (left) cursor = !extend && self.documentSelection.length ? self.documentSelection.location :
            cursor ? [self.inputDocument rangeOfComposedCharacterSequenceAtIndex:cursor - 1].location : 0;
        else if (right) cursor = !extend && self.documentSelection.length ? NSMaxRange(self.documentSelection) :
            cursor < self.inputDocument.length ? NSMaxRange([self.inputDocument rangeOfComposedCharacterSequenceAtIndex:cursor]) : cursor;
        else cursor = home ? 0 : self.inputDocument.length;
        if (!all && !extend) anchor = cursor;
        NSRange range = NSMakeRange(MIN(anchor, cursor), MAX(anchor, cursor) - MIN(anchor, cursor));
        if ([self emitDocumentEdit:range text:@"" selectionOnly:YES]) {
            unsigned latest = (g_hjp.queue.head + HJP_MAX_EVENTS - 1) % HJP_MAX_EVENTS;
            g_hjp.queue.events[latest].edit.cursor = (int)[[self.inputDocument substringToIndex:cursor] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
            self.documentSelection = range;
            self.documentAnchor = anchor; self.documentCursor = cursor;
        }
        self.handledTextCommand = YES;
        return;
    }
    /* 折返し上下移動などGUI側で処理する操作の後は、次の描画まで範囲指定を使わない。 */
    self.documentID = 0;
    self.inputDocument = @"";
}
- (void)setMarkedText:(id)aString selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange {
    if (!self.ownerWindow || self.nativeFocusLost || self.textInputStopped || self.suppressTextCallbacks) return;
    NSRange range = self.documentID ? [self committedRange:replacementRange] : NSMakeRange(0, 0);
    if (range.location == NSNotFound) return;
    NSString *next = [aString isKindOfClass:[NSAttributedString class]] ? [aString string] : aString;
    if (![next isKindOfClass:NSString.class]) return;
    NSUInteger start = MIN(selectedRange.location, next.length);
    NSRange selection = NSMakeRange(start, MIN(selectedRange.length, next.length - start));
    NSData *prefix = [[next substringToIndex:start] dataUsingEncoding:NSUTF8StringEncoding];
    NSData *selected = [[next substringWithRange:selection] dataUsingEncoding:NSUTF8StringEncoding];
    if (!prefix || !selected) return;
    HjpEvent e = {0}; e.type = HJP_EVENT_TEXTEDITING;
    if (!hjp_composition_set_text(&e, next.UTF8String)) return;
    e.text.has_selection = true;
    e.text.selection_start = (int)prefix.length;
    e.text.selection_end = (int)(prefix.length + selected.length);
    if (self.documentID && ![self emitDocumentEdit:range text:@"" selectionOnly:YES]) {
        hjp_document_dispose(&e); return;
    }
    self.compositionBase = range;
    self.documentSelection = range;
    self.documentAnchor = range.location;
    self.documentCursor = NSMaxRange(range);
    self.composition = next;
    self.compositionSelection = selection;
    hjp__pushWindowEvent(self.ownerWindow, &e);
}
- (void)clearComposition {
    BOOL hadComposition = self.hasMarkedText;
    self.composition = @"";
    self.compositionSelection = NSMakeRange(0, 0);
    if (hadComposition) {
        HjpEvent e = {0}; e.type = HJP_EVENT_TEXTEDITING; hjp__pushWindowEvent(self.ownerWindow, &e);
    }
}
- (void)cancelTextContext {
    /* discardMarkedTextが同期で確定通知を返しても本文に混ぜない。 */
    self.suppressTextCallbacks = YES;
    [self clearComposition];
    self.documentID = 0;
    self.inputDocument = @"";
    self.documentSelection = NSMakeRange(0, 0);
    self.documentCursor = self.documentAnchor = 0;
    self.documentCapacity = 0;
    [self.inputContext discardMarkedText];
    self.suppressTextCallbacks = NO;
}
- (void)unmarkText {
    if ([self hasMarkedText]) [self insertText:self.composition replacementRange:NSMakeRange(NSNotFound, 0)];
}
- (NSRange)selectedRange {
    if ([self hasMarkedText]) return NSMakeRange(self.compositionBase.location + self.compositionSelection.location, self.compositionSelection.length);
    return self.documentID ? self.documentSelection : NSMakeRange(NSNotFound, 0);
}
- (NSRange)markedRange { return [self hasMarkedText] ? NSMakeRange(self.compositionBase.location, self.composition.length) : NSMakeRange(NSNotFound, 0); }
- (BOOL)hasMarkedText { return self.composition.length > 0; }
- (NSAttributedString *)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    NSString *document = [self documentWithComposition];
    if (range.location > document.length) return nil;
    NSRange valid = NSMakeRange(range.location, MIN(range.length, document.length - range.location));
    if (actualRange) *actualRange = valid;
    return [[NSAttributedString alloc] initWithString:[document substringWithRange:valid]];
}
- (NSArray *)validAttributesForMarkedText { return @[]; }
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (actualRange) *actualRange = range;
    NSRect rect = [self convertRect:self.inputRect toView:nil];
    return self.window ? [self.window convertRectToScreen:rect] : NSZeroRect;
}
- (NSUInteger)characterIndexForPoint:(NSPoint)point { (void)point; return NSNotFound; }

@end

/* =====================================================================
 * NSWindow サブクラス
 * ===================================================================*/
@interface HjpNSWindow : NSWindow
@end

@implementation HjpNSWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

/* =====================================================================
 * NSWindowDelegate
 * ===================================================================*/
@interface HjpWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic, assign) HjpWindow *ownerWindow;
@end

@implementation HjpWindowDelegate

- (BOOL)windowShouldClose:(id)sender {
    (void)sender;
    HjpEvent e = {0};
    e.type = HJP_EVENT_QUIT;
    hjp__pushWindowEvent(self.ownerWindow, &e);
    return NO;
}
- (void)windowDidResize:(NSNotification *)notification {
    HjpEvent e = {0};
    e.type = HJP_EVENT_WINDOWEVENT;
    e.window.event = HJP_WINDOWEVENT_SIZE_CHANGED;
    NSView *view = [(NSWindow *)notification.object contentView];
    e.window.data1 = (int)view.bounds.size.width;
    e.window.data2 = (int)view.bounds.size.height;
    hjp__pushWindowEvent(self.ownerWindow, &e);
}
- (void)windowDidBecomeKey:(NSNotification *)notification {
    (void)notification;
    if (!self.ownerWindow) return;
    self.ownerWindow->glview.nativeFocusLost = NO;
    HjpEvent e = {0};
    e.type = HJP_EVENT_WINDOWEVENT;
    e.window.event = HJP_WINDOWEVENT_FOCUS_GAINED;
    hjp__pushWindowEvent(self.ownerWindow, &e);
}
- (void)windowDidResignKey:(NSNotification *)notification {
    (void)notification;
    if (!self.ownerWindow) return;
    self.ownerWindow->glview.nativeFocusLost = YES;
    [self.ownerWindow->glview cancelTextContext];
    HjpEvent e = {0};
    e.type = HJP_EVENT_WINDOWEVENT;
    e.window.event = HJP_WINDOWEVENT_FOCUS_LOST;
    hjp__pushWindowEvent(self.ownerWindow, &e);
}
@end

/* =====================================================================
 * NSApplicationDelegate
 * ===================================================================*/
@interface HjpAppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation HjpAppDelegate
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
#ifndef HJP_TEST_HIDDEN_NATIVE
    [[NSRunningApplication currentApplication]
        activateWithOptions:NSApplicationActivateIgnoringOtherApps];
#endif
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    (void)sender;
    HjpEvent e = {0};
    e.type = HJP_EVENT_QUIT;
    hjp__pushEvent(&e);
    return NSTerminateCancel;
}
@end

/* =====================================================================
 * 初期化/終了
 * ===================================================================*/
bool hjp_init(void) {
    if (g_hjp.initialized) return true;
    @autoreleasepool {
        [NSApplication sharedApplication];
        /* activationPolicy は finishLaunching より前に設定する必要がある (macOS 10.14+) */
#ifdef HJP_TEST_HIDDEN_NATIVE
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
#else
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
#endif
        g_hjp.appDelegate = [[HjpAppDelegate alloc] init];
        [NSApp setDelegate:g_hjp.appDelegate];
        /* メニューバー */
        NSMenu *menubar = [[NSMenu alloc] init];
        NSMenuItem *appMenuItem = [[NSMenuItem alloc] init];
        [menubar addItem:appMenuItem];
        [NSApp setMainMenu:menubar];
        NSMenu *appMenu = [[NSMenu alloc] init];
        [appMenu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
        [appMenuItem setSubmenu:appMenu];
        /* Finish launching */
        [NSApp finishLaunching];
        /* macOS 15: finishLaunching 後にrunloopを回して初期化を完了させる */
        {
            NSEvent *ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                            untilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]
                                               inMode:NSDefaultRunLoopMode
                                              dequeue:YES];
            if (ev) [NSApp sendEvent:ev];
            [NSApp updateWindows];
        }
        mach_timebase_info(&g_hjp.timebase);
        g_hjp.startTime = mach_absolute_time();
        g_hjp.initialized = true;
    }
    return true;
}

void hjp_quit(void) {
    hjp_native_clear(&g_hjp.queue);
    g_hjp.initialized = false;
}

/* =====================================================================
 * ウィンドウ
 * ===================================================================*/
HjpWindow *hjp_window_create(const char *title, int x, int y, int w, int h, uint32_t flags) {
    @autoreleasepool {
        if (g_hjp.nextWindowId == INT_MAX) return NULL;
        HjpWindow *win = (HjpWindow*)calloc(1, sizeof(HjpWindow));
        if (!win) return NULL;
        win->windowId = ++g_hjp.nextWindowId;
        if (!hjp_native_register(&g_hjp.queue, win, win->windowId)) { free(win); return NULL; }

        NSUInteger style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable;
        if (flags & HJP_WINDOW_RESIZABLE) style |= NSWindowStyleMaskResizable;
        if (flags & HJP_WINDOW_BORDERLESS) style = NSWindowStyleMaskBorderless;

        NSRect frame;
        if (x == HJP_WINDOWPOS_CENTERED || y == HJP_WINDOWPOS_CENTERED) {
            NSScreen *screen = [NSScreen mainScreen];
            CGFloat sw = screen.frame.size.width, sh = screen.frame.size.height;
            frame = NSMakeRect((sw-w)/2, (sh-h)/2, w, h);
        } else {
            frame = NSMakeRect(x, y, w, h);
        }

        win->nswin = [[HjpNSWindow alloc]
            initWithContentRect:frame
            styleMask:style
            backing:NSBackingStoreBuffered
            defer:NO];
        if (!win->nswin) { hjp_native_unregister(&g_hjp.queue, win); free(win); return NULL; }

        win->delegate = [[HjpWindowDelegate alloc] init];
        win->delegate.ownerWindow = win;
        [win->nswin setDelegate:win->delegate];
        [win->nswin setReleasedWhenClosed:NO];
        [win->nswin setTitle:[NSString stringWithUTF8String:title ? title : ""]];
        [win->nswin setAcceptsMouseMovedEvents:YES];

        /* OpenGL view */
        if (flags & HJP_WINDOW_OPENGL) {
            NSOpenGLPixelFormatAttribute attrs[] = {
                NSOpenGLPFAOpenGLProfile, NSOpenGLProfileVersion3_2Core,
                NSOpenGLPFAColorSize, 24,
                NSOpenGLPFAAlphaSize, 8,
                NSOpenGLPFADepthSize, 24,
                NSOpenGLPFAStencilSize, 8,
                NSOpenGLPFADoubleBuffer,
                NSOpenGLPFAAccelerated,
                0
            };
            if (flags & HJP_WINDOW_HIGHDPI) {
                /* wantsBestResolutionOpenGLSurface is set later */
            }
            NSOpenGLPixelFormat *pf = [[NSOpenGLPixelFormat alloc] initWithAttributes:attrs];
            win->glview = [[HjpOpenGLView alloc] initWithFrame:[[win->nswin contentView] bounds]
                                                   pixelFormat:pf];
            [win->glview setAutoresizingMask:NSViewWidthSizable|NSViewHeightSizable];
            if (flags & HJP_WINDOW_HIGHDPI)
                [win->glview setWantsBestResolutionOpenGLSurface:YES];
            win->glview.ownerWindow = win;
            [win->glview registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
            [[win->nswin contentView] addSubview:win->glview];
            win->glctx = [win->glview openGLContext];
        }

        if (flags & HJP_WINDOW_SHOWN) {
            /* macOS 15 Sequoia: orderFrontRegardless でフォーカス制限を迂回 */
            [win->nswin setLevel:NSNormalWindowLevel];
            [win->nswin makeKeyAndOrderFront:nil];
            [win->nswin orderFrontRegardless];
            [win->nswin display];
            [[NSRunningApplication currentApplication]
                activateWithOptions:NSApplicationActivateIgnoringOtherApps];
            /* runloop を数回ポンプして Cocoa にウィンドウを描画させる */
            for (int _i = 0; _i < 5; _i++) {
                NSEvent *_ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                 untilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]
                                                    inMode:NSDefaultRunLoopMode
                                                   dequeue:YES];
                if (_ev) [NSApp sendEvent:_ev];
                [NSApp updateWindows];
            }
        }

        g_hjp.mainWindow = win;
        win->glview.ownerWindow = win;
        return win;
    }
}

void hjp_window_destroy(HjpWindow *win) {
    if (!win) return;
    hjp_native_unregister(&g_hjp.queue, win);
    @autoreleasepool {
        for (HjpAccessibilityElement *element in win->glview.accessibleCache.allValues) element.live = NO;
        win->glview.ownerWindow = NULL;
        [win->nswin setDelegate:nil];
        if ([NSOpenGLContext currentContext] == win->glctx)
            [NSOpenGLContext clearCurrentContext];
        [win->glctx clearDrawable];
        [win->nswin close];
        // calloc/freeで管理する構造体のstrongフィールドは明示的に解放する。
        win->glctx = nil;
        win->glview = nil;
        win->nswin = nil;
        win->delegate.ownerWindow = NULL;
        win->delegate = nil;
    }
    if (g_hjp.mainWindow == win) g_hjp.mainWindow = NULL;
    free(win);
}

void hjp_window_set_title(HjpWindow *win, const char *title) {
    @autoreleasepool { [win->nswin setTitle:[NSString stringWithUTF8String:title]]; }
}
void hjp_window_set_size(HjpWindow *win, int w, int h) {
    if (!win || w <= 0 || h <= 0) return;
    /* 作成/取得と同じく内容領域の寸法。外枠指定ではタイトルバー分が欠ける。 */
    [win->nswin setContentSize:NSMakeSize(w, h)];
}
void hjp_window_get_size(HjpWindow *win, int *w, int *h) {
    NSRect f = [[win->nswin contentView] frame];
    if (w) *w = (int)f.size.width;
    if (h) *h = (int)f.size.height;
}
void hjp_window_set_position(HjpWindow *win, int x, int y) {
    [win->nswin setFrameOrigin:NSMakePoint(x, y)];
}
void hjp_window_maximize(HjpWindow *win) { [win->nswin zoom:nil]; }
void hjp_window_minimize(HjpWindow *win) { [win->nswin miniaturize:nil]; }
void hjp_window_set_fullscreen(HjpWindow *win, bool on) {
    BOOL isFS = ([win->nswin styleMask] & NSWindowStyleMaskFullScreen) != 0;
    if ((on && !isFS) || (!on && isFS)) [win->nswin toggleFullScreen:nil];
}
void hjp_window_set_opacity(HjpWindow *win, float op) { [win->nswin setAlphaValue:op]; }
void hjp_window_set_bordered(HjpWindow *win, bool on) {
    (void)win; (void)on;
    /* 動的にボーダー切り替えはmacOSでは制限あり */
}
void hjp_window_set_always_on_top(HjpWindow *win, bool on) {
    [win->nswin setLevel:on ? NSFloatingWindowLevel : NSNormalWindowLevel];
}
int hjp_window_get_id(HjpWindow *win) { return win->windowId; }

/* =====================================================================
 * OpenGL コンテキスト
 * ===================================================================*/
HjpGLContext hjp_gl_create_context(HjpWindow *win) {
    if (!win || !win->glctx) return NULL;
    [win->glctx makeCurrentContext];
    return (__bridge HjpGLContext)win->glctx;
}

void hjp_gl_delete_context(HjpGLContext ctx) {
    (void)ctx; /* NSOpenGLContext は ARC/autorelease で管理 */
}

void hjp_gl_make_current(HjpWindow *win, HjpGLContext ctx) {
    (void)ctx;
    if (win && win->glctx) [win->glctx makeCurrentContext];
}

void hjp_gl_set_swap_interval(int interval) {
    if (g_hjp.mainWindow && g_hjp.mainWindow->glctx) {
        GLint val = interval;
        [g_hjp.mainWindow->glctx setValues:&val forParameter:NSOpenGLContextParameterSwapInterval];
    }
}

void hjp_gl_swap_window(HjpWindow *win) {
    if (win && win->glctx) [win->glctx flushBuffer];
}

void hjp_gl_get_drawable_size(HjpWindow *win, int *w, int *h) {
    if (!win || !win->glview) {
        if (w) *w = 0; if (h) *h = 0; return;
    }
    NSRect bp = [win->glview convertRectToBacking:[win->glview bounds]];
    if (w) *w = (int)bp.size.width;
    if (h) *h = (int)bp.size.height;
}

/* =====================================================================
 * イベント
 * ===================================================================*/
void hjp_pump_events(void) {
    @autoreleasepool {
        /* まず Cocoa イベントをポンプ */
        NSEvent *nsev;
        unsigned pumped = 0;
        while (pumped++ < HJP_NATIVE_EVENTS && (nsev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                          untilDate:nil
                                             inMode:NSDefaultRunLoopMode
                                            dequeue:YES])) {
            [NSApp sendEvent:nsev];
            [NSApp updateWindows];
        }
    }
}
bool hjp_poll_queued_event(HjpEvent *event) { return hjp__popEvent(event); }
bool hjp_poll_event(HjpEvent *event) {
    hjp_pump_events();
    return hjp_poll_queued_event(event);
}

/* =====================================================================
 * タイマー
 * ===================================================================*/
HjpTicks hjp_get_ticks(void) {
    uint64_t elapsed = mach_absolute_time() - g_hjp.startTime;
    uint64_t ns = elapsed * g_hjp.timebase.numer / g_hjp.timebase.denom;
    return (HjpTicks)(ns / 1000000ULL);
}

void hjp_delay(uint32_t ms) {
    struct timespec ts = { .tv_sec = ms / 1000, .tv_nsec = (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

/* =====================================================================
 * クリップボード
 * ===================================================================*/
char *hjp_get_clipboard_text(void) {
    @autoreleasepool {
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        NSString *str = [pb stringForType:NSPasteboardTypeString];
        if (!str) return NULL;
        const char *utf8 = [str UTF8String];
        return utf8 ? strdup(utf8) : NULL;
    }
}

void hjp_set_clipboard_text(const char *text) {
    @autoreleasepool {
        NSPasteboard *pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        [pb setString:[NSString stringWithUTF8String:text] forType:NSPasteboardTypeString];
    }
}

/* =====================================================================
 * テキスト入力
 * ===================================================================*/
void hjp_start_text_input(void) {
    /* macOS では常にテキスト入力可能、特別な処理なし */
}
void hjp_reset_input(HjpWindow *window) {
    memset(g_hjp.keys, 0, sizeof(g_hjp.keys));
    g_hjp.mouseButtons = 0;
    hjp_set_text_input_context(window, 0, "", 0, 0, 0);
}
void hjp_start_text_input_window(HjpWindow *window) {
    if (window && !window->glview.nativeFocusLost) window->glview.textInputStopped = NO;
}
void hjp_stop_text_input_window(HjpWindow *window) {
    if (window) {
        window->glview.textInputStopped = YES;
        [window->glview cancelTextContext];
    }
}
void hjp_stop_text_input(void) {
    /* 旧APIの互換用。明示された所有者を使う新しいGUI経路を推奨する。 */
    NSWindow *key = NSApp.keyWindow;
    for (unsigned i = 0; key && i < HJP_NATIVE_WINDOWS; i++) {
        HjpWindow *window = g_hjp.queue.lanes[i].window;
        if (window && window->nswin == key) { hjp_stop_text_input_window(window); break; }
    }
}

void hjp_set_text_input_context(HjpWindow *window, uint32_t id, const char *text,
                               int start, int end, int capacity) {
    HjpOpenGLView *view = window ? window->glview : nil;
    if (!view) return;
    if (!id) {
        if (view.documentID || view.hasMarkedText) [view cancelTextContext];
        return;
    }
    if (!text || view.nativeFocusLost) return;
    size_t length = strlen(text);
    if (start < 0 || end < 0 || (size_t)start > length || (size_t)end > length || capacity <= 0 || length >= (size_t)capacity) return;
    NSString *document = [[NSString alloc] initWithUTF8String:text];
    NSString *prefix = [[NSString alloc] initWithBytes:text length:start encoding:NSUTF8StringEncoding];
    NSString *finish = [[NSString alloc] initWithBytes:text length:end encoding:NSUTF8StringEncoding];
    if (!document || !prefix || !finish) return;
    if (view.documentID != id || ![view.inputDocument isEqualToString:document]) {
        if (view.hasMarkedText) [view cancelTextContext];
        view.inputDocument = document;
    }
    view.textInputStopped = NO;
    view.documentID = id;
    view.documentCapacity = capacity;
    view.documentAnchor = prefix.length; view.documentCursor = finish.length;
    view.documentSelection = NSMakeRange(MIN(prefix.length, finish.length),
        MAX(prefix.length, finish.length) - MIN(prefix.length, finish.length));
}

void hjp_set_text_input_rect(HjpWindow *window, float x, float y, float w, float h) {
    if (!window || !window->glview) return;
    HjpOpenGLView *view = window->glview;
    float local_y = view.isFlipped ? y : view.bounds.size.height - y - h;
    view.inputRect = NSMakeRect(x, local_y, w, h);
    [view.inputContext invalidateCharacterCoordinates];
}

void hjp_accessibility_begin(HjpWindow *window) {
    @autoreleasepool {
        HjpOpenGLView *view = window ? window->glview : nil;
        if (!view) return;
        if (!view.accessibleCache) view.accessibleCache = [NSMutableDictionary dictionary];
        if (!view.accessibleFrame) view.accessibleFrame = [NSMutableArray array];
        [view.accessibleFrame removeAllObjects];
        for (HjpAccessibilityElement *element in view.accessibleCache.allValues) {
            element.live = NO;
            element.accessibilityEnabled = NO;
            element.previousParent = element.semanticParent.widgetID;
            element.previousSemantic = element.semantic;
            element.previousRow = element.rowIndex; element.previousColumn = element.columnIndex;
            element.previousSelected = element.semanticSelected;
            element.previousDisclosed = element.semanticDisclosed;
            element.semanticParent = nil;
            [element.semanticChildren removeAllObjects];
            element.semantic = HJP_AX_PLAIN;
            element.rowIndex = element.columnIndex = -1;
            element.rowCount = element.columnCount = 0;
            element.level = 0;
            element.semanticSelected = element.semanticDisclosed = NO;
        }
    }
}
int hjp_accessibility_window_id(HjpWindow *window) {
    return window ? window->windowId : -1;
}
bool hjp_accessibility_announce(HjpWindow *window, const char *text) {
    @autoreleasepool {
        if (!window || !window->glview || !text || !*text) return false;
        NSString *message = [NSString stringWithUTF8String:text];
        if (!message) return false;
        NSAccessibilityPostNotificationWithUserInfo(NSApp, NSAccessibilityAnnouncementRequestedNotification,
            @{NSAccessibilityAnnouncementKey: message, NSAccessibilityPriorityKey: @(NSAccessibilityPriorityMedium)});
        return true;
    }
}
bool hjp_accessibility_add(HjpWindow *window, uint32_t id, const char *name, const char *help,
    int role, float x, float y, float w, float h, bool enabled, bool selected) {
    @autoreleasepool {
        HjpOpenGLView *view = window ? window->glview : nil;
        if (!view || !view.accessibleCache || w <= 0 || h <= 0 || !isfinite(x) || !isfinite(y) || !isfinite(w) || !isfinite(h)) return false;
        NSNumber *key = @(id);
        HjpAccessibilityElement *element = view.accessibleCache[key];
        if (element && ((role >= 3) != [element isKindOfClass:HjpAccessibilityTextElement.class])) {
            element.live = NO;
            [view.accessibleCache removeObjectForKey:key];
            [view.accessibleFrame removeObject:element];
            element = nil;
        }
        if (!element) {
            if (view.accessibleCache.count >= 512) {
                for (NSNumber *old in view.accessibleCache.allKeys) if (!view.accessibleCache[old].live) {
                    [view.accessibleCache removeObjectForKey:old]; break;
                }
            }
            if (view.accessibleCache.count >= 512) return false;
            element = role >= 3 ? [[HjpAccessibilityTextElement alloc] init] : [[HjpAccessibilityElement alloc] init];
            element.widgetID = id;
            element.ownerView = view;
            view.accessibleCache[key] = element;
        }
        if (!element.live) [view.accessibleFrame addObject:element];
        element.live = YES;
        element.accessibilityElement = YES;
        element.accessibilityRole = role == 1 ? NSAccessibilityCheckBoxRole : role == 2 ? NSAccessibilityRadioButtonRole :
            role == 4 ? NSAccessibilityTextAreaRole : role >= 3 ? NSAccessibilityTextFieldRole : NSAccessibilityButtonRole;
        element.accessibilityLabel = (name ? [NSString stringWithUTF8String:name] : nil) ?: @"";
        element.accessibilityHelp = (help ? [NSString stringWithUTF8String:help] : nil) ?: @"";
        element.accessibilityEnabled = enabled;
        if (role < 3) element.accessibilityValue = role == 1 || role == 2 ? @(selected) : nil;
        element.accessibilityFrameInParentSpace = NSMakeRect(x, view.isFlipped ? y : view.bounds.size.height - y - h, w, h);
        return true;
    }
}
/* 親と子を同一ウィンドウの今フレームの所有要素に限定する。
 * Table/Outlineは可視行のみを公開し、全件数は別に返す。 */
bool hjp_accessibility_structure(HjpWindow *window,uint32_t id,uint32_t parent,int kind,
    int row,int column,int level,int rows,int columns,bool selected,bool disclosed) {
    @autoreleasepool {
        HjpOpenGLView *view=window?window->glview:nil;
        HjpAccessibilityElement *node=view.accessibleCache[@(id)];
        HjpAccessibilityElement *owner=parent?view.accessibleCache[@(parent)]:nil;
        if(!node.live||kind<HJP_AX_PLAIN||kind>HJP_AX_HEADING||node==owner||
           (parent&&(!owner.live||owner.semantic==HJP_AX_PLAIN||owner.semantic==HJP_AX_CELL||owner.semantic==HJP_AX_HEADING))||
           row < -1 || column < -1 || level < 0 || rows < 0 || columns < 0) return false;
        /* 親の種類を制限し、祖先をたどって循環も拒否する。 */
        if ((kind==HJP_AX_TABLE||kind==HJP_AX_OUTLINE||kind==HJP_AX_HEADING)&&owner) return false;
        if ((kind==HJP_AX_HEADER||kind==HJP_AX_ROW)&&(!owner||(owner.semantic!=HJP_AX_TABLE&&owner.semantic!=HJP_AX_OUTLINE))) return false;
        if (kind==HJP_AX_CELL&&(!owner||(owner.semantic!=HJP_AX_ROW&&owner.semantic!=HJP_AX_HEADER))) return false;
        if (kind==HJP_AX_PLAIN&&owner&&owner.semantic!=HJP_AX_ROW&&owner.semantic!=HJP_AX_HEADER) return false;
        for(HjpAccessibilityElement *p=owner;p;p=p.semanticParent)if(p==node)return false;
        if(node.semanticParent!=owner)[node.semanticParent.semanticChildren removeObjectIdenticalTo:node];
        node.semanticParent=owner;
        if(owner) {
            if(!owner.semanticChildren)owner.semanticChildren=[NSMutableArray array];
            if(![owner.semanticChildren containsObject:node])[owner.semanticChildren addObject:node];
        }
        node.semantic=kind;node.rowIndex=row;node.columnIndex=column;node.level=level;
        node.rowCount=rows;node.columnCount=columns;node.semanticSelected=selected;node.semanticDisclosed=disclosed;
        switch(kind){
            case HJP_AX_TABLE:node.accessibilityRole=NSAccessibilityTableRole;break;
            case HJP_AX_OUTLINE:node.accessibilityRole=NSAccessibilityOutlineRole;break;
            case HJP_AX_ROW:node.accessibilityRole=NSAccessibilityRowRole;break;
            case HJP_AX_CELL:node.accessibilityRole=NSAccessibilityCellRole;break;
            case HJP_AX_HEADER:node.accessibilityRole=NSAccessibilityGroupRole;break;
            case HJP_AX_HEADING:
                /* macOS 26以前のSDKでもビルドできるよう、定数の公開名を利用する。 */
                if(@available(macOS 26.0,*))node.accessibilityRole=@"AXHeading";
                else node.accessibilityRole=NSAccessibilityStaticTextRole;
                break;
            default:break;
        }
        return true;
    }
}
#ifdef HJP_TEST_NATIVE_QUEUE
bool hjp_test_ax_structure(HjpWindow *window,uint32_t id,uint32_t parent,int kind,int row,int column) {
    HjpAccessibilityElement *node=window->glview.accessibleCache[@(id)];
    return node.live&&node.semanticParent.widgetID==parent&&node.semantic==kind&&node.rowIndex==row&&node.columnIndex==column;
}
#endif
bool hjp_accessibility_text(HjpWindow *window, uint32_t id, const char *name, const char *help,
    const char *text, int start, int end, float x, float y, float w, float h,
    bool enabled, bool focused, bool secure, bool multiline) {
    @autoreleasepool {
        NSString *value = secure ? @"" : (text ? [NSString stringWithUTF8String:text] : nil);
        if (!value || start < 0 || end < start || (size_t)end > strlen(text ? text : "")) return false;
        NSString *prefix = secure ? @"" : [[NSString alloc] initWithBytes:text length:start encoding:NSUTF8StringEncoding];
        NSString *selection = secure ? @"" : [[NSString alloc] initWithBytes:text + start length:end - start encoding:NSUTF8StringEncoding];
        if (!prefix || !selection) return false;
        if (!hjp_accessibility_add(window, id, name, help, multiline ? 4 : 3, x, y, w, h, enabled, false)) return false;
        HjpAccessibilityTextElement *element = (HjpAccessibilityTextElement *)window->glview.accessibleCache[@(id)];
        BOOL changedFocus = element.snapshotFocused != focused;
        BOOL changedValue = element.snapshotText && ![element.snapshotText isEqualToString:value];
        NSRange range = NSMakeRange(prefix.length, selection.length);
        BOOL changedSelection = !NSEqualRanges(element.snapshotSelection, range);
        element.secure = secure;
        element.accessibilitySubrole = secure ? NSAccessibilitySecureTextFieldSubrole : nil;
        element.accessibilityProtectedContent = secure;
        element.snapshotText = value;
        element.snapshotSelection = range;
        element.snapshotFocused = focused;
        if (changedFocus) NSAccessibilityPostNotification(element, NSAccessibilityFocusedUIElementChangedNotification);
        if (changedValue && !secure) NSAccessibilityPostNotification(element, NSAccessibilityValueChangedNotification);
        if (changedSelection && !secure) NSAccessibilityPostNotification(element, NSAccessibilitySelectedTextChangedNotification);
        return true;
    }
}
void hjp_accessibility_end(HjpWindow *window) {
    @autoreleasepool {
        HjpOpenGLView *view = window ? window->glview : nil;
        if (!view) return;
        for (NSNumber *key in [view.accessibleCache.allKeys copy])
            if (!view.accessibleCache[key].live) [view.accessibleCache removeObjectForKey:key];
        NSArray *next = [view.accessibleFrame copy];
        BOOL changed = ![view.accessiblePublished isEqualToArray:next];
        NSMutableSet<HjpAccessibilityElement *> *rowChanges=nil,*cellChanges=nil;
        for(HjpAccessibilityElement *node in next) {
            if(node.previousParent!=node.semanticParent.widgetID || node.previousSemantic!=node.semantic ||
               (node.semantic!=HJP_AX_PLAIN&&(node.previousRow!=node.rowIndex || node.previousColumn!=node.columnIndex ||
                node.previousDisclosed!=node.semanticDisclosed)))changed=YES;
            if(node.semanticSelected!=node.previousSelected && node.semanticParent){
                HjpAccessibilityElement *owner=node.semanticParent;
                if(node.semantic==HJP_AX_ROW){
                    if(!rowChanges)rowChanges=[NSMutableSet set];
                    [rowChanges addObject:owner];
                } else if(node.semantic==HJP_AX_CELL&&owner.semanticParent){
                    if(!cellChanges)cellChanges=[NSMutableSet set];
                    [cellChanges addObject:owner.semanticParent];
                }
            }
            /* 固定列を後で描いても、支援技術の読む順番は左から右。 */
            [node.semanticChildren sortUsingComparator:^NSComparisonResult(HjpAccessibilityElement *a,HjpAccessibilityElement *b){
                NSInteger x=(node.semantic==HJP_AX_TABLE||node.semantic==HJP_AX_OUTLINE)?a.rowIndex:a.columnIndex;
                NSInteger y=(node.semantic==HJP_AX_TABLE||node.semantic==HJP_AX_OUTLINE)?b.rowIndex:b.columnIndex;
                if(x<y)return NSOrderedAscending;if(x>y)return NSOrderedDescending;return NSOrderedSame;
            }];
        }
        view.accessiblePublished = next;
        if (changed) NSAccessibilityPostNotification(view, NSAccessibilityLayoutChangedNotification);
        /* 1表につき各1回。大きな範囲選択でOS通知を列挙しない。 */
        for(HjpAccessibilityElement *node in rowChanges)NSAccessibilityPostNotification(node,NSAccessibilitySelectedRowsChangedNotification);
        for(HjpAccessibilityElement *node in cellChanges)NSAccessibilityPostNotification(node,NSAccessibilitySelectedCellsChangedNotification);
    }
}

/* =====================================================================
 * キーボード/マウス状態
 * ===================================================================*/
const uint8_t *hjp_get_keyboard_state(int *numkeys) {
    if (numkeys) *numkeys = HJP_MAX_KEYS;
    return g_hjp.keys;
}

uint32_t hjp_get_mouse_state(int *x, int *y) {
    if (x) *x = g_hjp.mouseX;
    if (y) *y = g_hjp.mouseY;
    return g_hjp.mouseButtons;
}

/* =====================================================================
 * カーソル
 * ===================================================================*/
HjpCursor hjp_create_system_cursor(int id) {
    @autoreleasepool {
        NSCursor *c = nil;
        switch (id) {
        case HJP_CURSOR_ARROW:     c = [NSCursor arrowCursor]; break;
        case HJP_CURSOR_HAND:      c = [NSCursor pointingHandCursor]; break;
        case HJP_CURSOR_IBEAM:     c = [NSCursor IBeamCursor]; break;
        case HJP_CURSOR_CROSSHAIR: c = [NSCursor crosshairCursor]; break;
        case HJP_CURSOR_SIZEALL:   c = [NSCursor openHandCursor]; break;
        case HJP_CURSOR_SIZEWE:    c = [NSCursor resizeLeftRightCursor]; break;
        case HJP_CURSOR_SIZENS:    c = [NSCursor resizeUpDownCursor]; break;
        default: c = [NSCursor arrowCursor]; break;
        }
#if __has_feature(objc_arc)
        return (__bridge_retained HjpCursor)c;
#else
        return (HjpCursor)[c retain];
#endif
    }
}

void hjp_set_cursor(HjpCursor cursor) {
    if (!cursor) return;
    NSCursor *c = (__bridge NSCursor *)cursor;
    [c set];
}

void hjp_free_cursor(HjpCursor cursor) {
    if (!cursor) return;
#if __has_feature(objc_arc)
    NSCursor *c = (__bridge_transfer NSCursor *)cursor;
    (void)c;
#else
    [(NSCursor *)cursor release];
#endif
}

/* =====================================================================
 * ディスプレイ
 * ===================================================================*/
int hjp_get_num_displays(void) {
    return (int)[[NSScreen screens] count];
}

void hjp_get_current_display_mode(int display_index, HjpDisplayMode *mode) {
    @autoreleasepool {
        NSArray *screens = [NSScreen screens];
        if (display_index < 0 || display_index >= (int)[screens count]) {
            if (mode) { mode->w = 0; mode->h = 0; mode->refresh_rate = 0; }
            return;
        }
        NSScreen *scr = screens[display_index];
        NSRect f = [scr frame];
        mode->w = (int)f.size.width;
        mode->h = (int)f.size.height;
        /* Refresh rate from CGDisplayMode */
        CGDirectDisplayID displayID = [[[scr deviceDescription] objectForKey:@"NSScreenNumber"] unsignedIntValue];
        CGDisplayModeRef dm = CGDisplayCopyDisplayMode(displayID);
        mode->refresh_rate = dm ? (int)CGDisplayModeGetRefreshRate(dm) : 60;
        if (dm) CGDisplayModeRelease(dm);
    }
}

void hjp_get_display_dpi(int display_index, float *ddpi, float *hdpi, float *vdpi) {
    @autoreleasepool {
        NSArray *screens = [NSScreen screens];
        if (display_index < 0 || display_index >= (int)[screens count]) {
            if (ddpi) *ddpi = 72.0f;
            if (hdpi) *hdpi = 72.0f;
            if (vdpi) *vdpi = 72.0f;
            return;
        }
        NSScreen *scr = screens[display_index];
        CGFloat bf = [scr backingScaleFactor];
        float dpi = 72.0f * (float)bf;
        if (ddpi) *ddpi = dpi;
        if (hdpi) *hdpi = dpi;
        if (vdpi) *vdpi = dpi;
    }
}

/* =====================================================================
 * メモリ
 * ===================================================================*/
void hjp_free(void *ptr) { free(ptr); }

/* =====================================================================
 * フォントレンダリング (CoreText)
 * ===================================================================*/

/* 内部フォントデータ */
typedef struct HjpFontData {
    CTFontDescriptorRef descriptor;
    CGDataProviderRef dataProvider;
    CGFontRef cgFont;
} HjpFontData;

HjpFont hjp_font_create_from_file(const char *path) {
    @autoreleasepool {
        NSString *nspath = [NSString stringWithUTF8String:path];
        NSURL *url = [NSURL fileURLWithPath:nspath];
        CGDataProviderRef dp = CGDataProviderCreateWithURL((__bridge CFURLRef)url);
        if (!dp) return NULL;
        CGFontRef cgFont = CGFontCreateWithDataProvider(dp);
        if (!cgFont) { CGDataProviderRelease(dp); return NULL; }
        CTFontDescriptorRef desc = CTFontManagerCreateFontDescriptorFromData(
            (__bridge CFDataRef)[NSData dataWithContentsOfURL:url]);
        HjpFontData *fd = (HjpFontData*)calloc(1, sizeof(HjpFontData));
        fd->dataProvider = dp;
        fd->cgFont = cgFont;
        fd->descriptor = desc;
        return (HjpFont)fd;
    }
}

HjpFont hjp_font_create_from_mem(const unsigned char *data, int ndata) {
    @autoreleasepool {
        CFDataRef cfdata = CFDataCreate(NULL, data, ndata);
        if (!cfdata) return NULL;
        CGDataProviderRef dp = CGDataProviderCreateWithCFData(cfdata);
        CGFontRef cgFont = CGFontCreateWithDataProvider(dp);
        CFRelease(cfdata);
        if (!cgFont) { CGDataProviderRelease(dp); return NULL; }
        CTFontDescriptorRef desc = CTFontManagerCreateFontDescriptorFromData(
            (__bridge CFDataRef)[NSData dataWithBytes:data length:ndata]);
        HjpFontData *fd = (HjpFontData*)calloc(1, sizeof(HjpFontData));
        fd->dataProvider = dp;
        fd->cgFont = cgFont;
        fd->descriptor = desc;
        return (HjpFont)fd;
    }
}

void hjp_font_destroy(HjpFont font) {
    if (!font) return;
    HjpFontData *fd = (HjpFontData*)font;
    if (fd->descriptor) CFRelease(fd->descriptor);
    if (fd->cgFont) CGFontRelease(fd->cgFont);
    if (fd->dataProvider) CGDataProviderRelease(fd->dataProvider);
    free(fd);
}

int hjp_font_get_glyph(HjpFont font, float size, uint32_t codepoint,
                        unsigned char **bitmap, int *w, int *h,
                        int *xoff, int *yoff, float *advance) {
    @autoreleasepool {
        if (!font) return 0;
        HjpFontData *fd = (HjpFontData*)font;
        CTFontRef ctFont = CTFontCreateWithGraphicsFont(fd->cgFont, size, NULL, fd->descriptor);
        if (!ctFont) return 0;

        /* コードポイント → グリフ */
        UniChar chars[2]; CGGlyph glyphs[2]; int charCount = 1;
        if (codepoint > 0xFFFF) {
            codepoint -= 0x10000;
            chars[0] = (UniChar)(0xD800 + (codepoint >> 10));
            chars[1] = (UniChar)(0xDC00 + (codepoint & 0x3FF));
            charCount = 2;
        } else {
            chars[0] = (UniChar)codepoint;
        }
        if (!CTFontGetGlyphsForCharacters(ctFont, chars, glyphs, charCount)) {
            CFRelease(ctFont);
            return 0;
        }

        CGGlyph glyph = glyphs[0];
        CGRect bbox = CTFontGetBoundingRectsForGlyphs(ctFont, kCTFontOrientationDefault, &glyph, NULL, 1);
        CGSize adv;
        CTFontGetAdvancesForGlyphs(ctFont, kCTFontOrientationDefault, &glyph, &adv, 1);

        int gw = (int)ceilf(bbox.size.width) + 2;
        int gh = (int)ceilf(bbox.size.height) + 2;
        if (gw < 1) gw = 1;
        if (gh < 1) gh = 1;

        /* ビットマップ描画 (グレースケール) */
        unsigned char *buf = (unsigned char*)calloc(1, gw * gh);
        CGColorSpaceRef grayCS = CGColorSpaceCreateDeviceGray();
        CGContextRef cgctx = CGBitmapContextCreate(buf, gw, gh, 8, gw, grayCS,
                                                    kCGImageAlphaNone);
        CGColorSpaceRelease(grayCS);
        if (!cgctx) { free(buf); CFRelease(ctFont); return 0; }

        CGContextSetGrayFillColor(cgctx, 1.0, 1.0);
        CGContextSetAllowsFontSmoothing(cgctx, false);
        CGContextSetShouldSmoothFonts(cgctx, false);
        CGContextSetAllowsAntialiasing(cgctx, true);
        CGContextSetShouldAntialias(cgctx, true);

        /* CTFontDrawGlyphs は macOS 14 で deprecated のため
         * CTFontCreatePathForGlyph でパスを取得してフィル (CG の Y-up 座標系) */
        CGPoint pos = CGPointMake(-bbox.origin.x + 1, -bbox.origin.y + 1);
        CGContextTranslateCTM(cgctx, pos.x, pos.y);
        CGPathRef glyphPath = CTFontCreatePathForGlyph(ctFont, glyph, NULL);
        if (glyphPath) {
            CGContextAddPath(cgctx, glyphPath);
            CGContextFillPath(cgctx);
            CGPathRelease(glyphPath);
        }

        /* CoreGraphics は Y-up → 上下反転して Y-down ビットマップに */
        unsigned char *flipped = (unsigned char*)malloc(gw * gh);
        for (int row = 0; row < gh; row++)
            memcpy(flipped + row * gw, buf + (gh - 1 - row) * gw, gw);

        CGContextRelease(cgctx);
        free(buf);
        CFRelease(ctFont);

        *bitmap = flipped;
        *w = gw; *h = gh;
        *xoff = (int)floorf(bbox.origin.x) - 1;
        *yoff = -(int)ceilf(bbox.origin.y + bbox.size.height) - 1;
        *advance = (float)adv.width;
        return 1;
    }
}

void hjp_font_metrics(HjpFont font, float size,
                      float *ascent, float *descent, float *line_gap) {
    @autoreleasepool {
        if (!font) {
            if (ascent) *ascent = size * 0.8f;
            if (descent) *descent = -size * 0.2f;
            if (line_gap) *line_gap = size * 0.2f;
            return;
        }
        HjpFontData *fd = (HjpFontData*)font;
        CTFontRef ctFont = CTFontCreateWithGraphicsFont(fd->cgFont, size, NULL, fd->descriptor);
        if (!ctFont) {
            if (ascent) *ascent = size * 0.8f;
            if (descent) *descent = -size * 0.2f;
            if (line_gap) *line_gap = size * 0.2f;
            return;
        }
        if (ascent) *ascent = (float)CTFontGetAscent(ctFont);
        if (descent) *descent = -(float)CTFontGetDescent(ctFont);
        if (line_gap) *line_gap = (float)CTFontGetLeading(ctFont);
        CFRelease(ctFont);
    }
}

float hjp_font_text_width(HjpFont font, float size, const char *str, const char *end) {
    @autoreleasepool {
        if (!font || !str) return 0;
        HjpFontData *fd = (HjpFontData*)font;
        CTFontRef ctFont = CTFontCreateWithGraphicsFont(fd->cgFont, size, NULL, fd->descriptor);
        if (!ctFont) return 0;

        size_t len = end ? (size_t)(end - str) : strlen(str);
        NSString *nsstr = [[NSString alloc] initWithBytes:str length:len encoding:NSUTF8StringEncoding];
        if (!nsstr) { CFRelease(ctFont); return 0; }

        NSDictionary *attrs = @{(__bridge id)kCTFontAttributeName: (__bridge id)ctFont};
        NSAttributedString *attrStr = [[NSAttributedString alloc] initWithString:nsstr attributes:attrs];
        CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attrStr);
        double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
        CFRelease(line);
        CFRelease(ctFont);
        return (float)width;
    }
}

/* =====================================================================
 * 画像読み込み (ImageIO)
 * ===================================================================*/
unsigned char *hjp_image_load_mem(const unsigned char *data, int ndata, int *w, int *h) {
    @autoreleasepool {
        CFDataRef cfdata = CFDataCreate(NULL, data, ndata);
        if (!cfdata) return NULL;
        CGImageSourceRef src = CGImageSourceCreateWithData(cfdata, NULL);
        CFRelease(cfdata);
        if (!src) return NULL;

        CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, NULL);
        CFRelease(src);
        if (!img) return NULL;

        size_t iw = CGImageGetWidth(img);
        size_t ih = CGImageGetHeight(img);
        *w = (int)iw; *h = (int)ih;

        unsigned char *pixels = (unsigned char*)malloc(iw * ih * 4);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef cgctx = CGBitmapContextCreate(pixels, iw, ih, 8, iw*4, cs,
            kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
        CGColorSpaceRelease(cs);
        if (!cgctx) { free(pixels); CGImageRelease(img); return NULL; }

        CGContextDrawImage(cgctx, CGRectMake(0, 0, iw, ih), img);
        CGContextRelease(cgctx);
        CGImageRelease(img);
        return pixels;
    }
}

void hjp_image_free(unsigned char *pixels) {
    free(pixels);
}


/* パネルの構築・応答の解釈を分離し、テストは実パネルを開かずに検証可能にする。 */
static NSSavePanel *hjp__filePanel(int mode,const char *const *extension,int count) {
    if (mode < 0 || mode > 2 || count < 0 || count > 16 || (count && (!extension || mode == 2))) return nil;
    NSMutableArray<NSString *> *types = [NSMutableArray arrayWithCapacity:(NSUInteger)count];
    for (int i = 0; i < count; i++) {
        const char *ext = extension[i];
        if (!ext || !*ext || strnlen(ext,13) > 12) return nil;
        for (const char *c=ext; *c; c++)
            if (!( (*c>='a' && *c<='z') || (*c>='A' && *c<='Z') || (*c>='0' && *c<='9') )) return nil;
        NSString *type = [NSString stringWithUTF8String:ext];
        if (!type) return nil;
        [types addObject:type];
    }
    NSSavePanel *panel;
    if (mode == 1) {
        panel = [NSSavePanel savePanel];
        panel.canCreateDirectories = YES;
    } else {
        NSOpenPanel *open = [NSOpenPanel openPanel];
        open.canChooseFiles = mode == 0; open.canChooseDirectories = mode == 2;
        open.allowsMultipleSelection = NO;
        panel = open;
    }
    if (!panel) return nil;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    /* 拡張子なしの次回要求に、以前のフィルターを残さない。 */
    panel.allowedFileTypes = count ? types : nil;
#pragma clang diagnostic pop
    return panel;
}
static int hjp__filePanelResult(NSModalResponse response, NSURL *url, char **path) {
    if (!path) return -1;
    *path = NULL;
    if (response == NSModalResponseCancel) return 0;
    if (response != NSModalResponseOK || !url.isFileURL) return -1;
    const char *utf8 = url.path.UTF8String;
    if (!utf8 || !*utf8 || strnlen(utf8,HJP_DROP_PATH_MAX) >= HJP_DROP_PATH_MAX) return -1;
    *path = strdup(utf8);
    return *path ? 1 : -1;
}
int hjp_choose_file(HjpWindow *window,int mode,const char *const *extension,int count,char **path) {
    if (!path) return -1;
    *path = NULL;
    if (!window || ![NSThread isMainThread]) return -1;
    @autoreleasepool {
        NSSavePanel *panel = hjp__filePanel(mode,extension,count);
        if (!panel) return -1;
        /* 既存ファイルの確認はNSSavePanel。ここではパス取得のみで書込禁止。 */
        NSModalResponse response = [panel runModal];
        return hjp__filePanelResult(response,response == NSModalResponseOK ? panel.URL : nil,path);
    }
}
