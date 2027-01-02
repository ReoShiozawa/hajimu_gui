/* 2つの非表示GUIアプリを作り、実イベント輪と描画コールバックを経由する。 */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../src/hjp_platform.h"
static HjpWindow*hidden_window(const char*t,int x,int y,int w,int h,uint32_t flags){
    return hjp_window_create(t,x,y,w,h,flags&~HJP_WINDOW_SHOWN);
}
#define hjp_window_create hidden_window
#include "../src/hajimu_gui.c"

extern void hjp_test_native_event(HjpEvent *event);
static Value appA,appB;
static int callbacksA,callbacksB;
static char longPath[1024];
static uint32_t editor;
static HjpEvent event_of(GuiApp*owner,int type){
    HjpEvent e={.type=type};e.source.window=owner->window;
    e.source.generation=hjp_window_get_id(owner->window);return e;
}
static void post_drop(GuiApp*app,const char*path){
    HjpEvent e=event_of(app,HJP_EVENT_DROPFILE);e.drop.file=strdup(path);assert(e.drop.file);
    hjp_test_native_event(&e);
}
static void post_edit(GuiApp*app,const char*text,int start,int end){
    HjpEvent e=event_of(app,HJP_EVENT_TEXTREPLACE);e.edit.window=app->window;e.edit.generation=e.source.generation;
    e.edit.id=editor;e.edit.start=start;e.edit.end=end;
    assert(hjp_document_set_text(&e,text));hjp_test_native_event(&e);
}
static void post_focus(GuiApp*app,int type){
    HjpEvent e=event_of(app,HJP_EVENT_WINDOWEVENT);e.window.event=type;hjp_test_native_event(&e);
}
static Value callback(Value*fn,int argc,Value*argv){
    (void)fn;(void)argv;assert(argc==0);
    GuiApp*a=&g_apps[(int)appA.number],*b=&g_apps[(int)appB.number];
    Value drops=fn_file_drop_get(0,NULL);assert(drops.type==VALUE_ARRAY);
    if(g_cur==a){
        callbacksA++;
        assert(callbacksA==1&&!callbacksB);
        assert(drops.array.length==32);
        assert(!strcmp(drops.array.elements[0].string.data,longPath));
        assert(!strcmp(drops.array.elements[1].string.data,"/private/tmp/見本-A"));
        assert(g_cur->drop_rejected==2); // malformed UTF-8 と上限超過
        assert(a->native_focus_lost&&!a->composition[0]);
        assert(!strcmp(a->text_bufs[0].buf,"A正"));
        assert(!a->in.ime_committed&&!a->in.text_input_len);
        // Bのイベントは消費されるまで保留。別ループの再入でAの描画状態を壊さない。
        unsigned count=b->events.count;assert(count>0&&b->drop_file_count==0);
        const GuiLayout layout=a->lay;
        Value draw[]={appB,{.type=VALUE_FUNCTION}};
        assert(fn_draw_loop(2,draw).type==VALUE_NULL&&g_cur==a&&b->events.count==count);
        assert(!memcmp(&a->lay,&layout,sizeof(layout)));
        fn_app_quit(1,&appA);
    } else {
        assert(g_cur==b);
        callbacksB++;assert(callbacksA==1&&callbacksB==1);
        assert(drops.array.length==1&&!strcmp(drops.array.elements[0].string.data,"/private/tmp/見本-B"));
        assert(!strcmp(b->text_bufs[0].buf,"B語")&&b->drop_rejected==0);
        fn_app_quit(1,&appB);
    }
    /* コピーした戻り値はフレームのdrop所有領域を閉じても不変。 */
    assert(drops.array.elements[0].string.data[0]=='/');
    return hajimu_null();
}
int main(void){
    Value aargs[]={hajimu_string("hidden input A"),hajimu_number(320),hajimu_number(240)};
    Value bargs[]={hajimu_string("hidden input B"),hajimu_number(400),hajimu_number(300)};
    appA=fn_app_create(3,aargs);appB=fn_app_create(3,bargs);
    assert(appA.type==VALUE_NUMBER&&appB.type==VALUE_NUMBER);
    GuiApp*a=&g_apps[(int)appA.number],*b=&g_apps[(int)appB.number];assert(a!=b&&a->window!=b->window);
    HjpEvent e;while(hjp_poll_event(&e))hjp_event_dispose(&e);
    editor=gui_hash("same-editor");
    g_cur=a;a->focused=editor;assert(gui_get_text_buf(editor,"A"));
    g_cur=b;b->focused=editor;assert(gui_get_text_buf(editor,"B"));
    g_cur=NULL;
    // AとBへ同じ欄IDで交錯配送。
    post_edit(a,"正",1,1);
    post_edit(b,"語",1,1);
    e=event_of(a,HJP_EVENT_TEXTEDITING);assert(hjp_composition_set_text(&e,"未確定"));hjp_test_native_event(&e);
    post_focus(a,HJP_WINDOWEVENT_FOCUS_LOST);
    post_edit(a,"遅延",1,1);
    e=event_of(a,HJP_EVENT_TEXTINPUT);assert(hjp_input_set_text(&e,"遅延"));e.text.ime_result=true;hjp_test_native_event(&e);
    e=event_of(a,HJP_EVENT_TEXTEDITING);assert(hjp_composition_set_text(&e,"遅延候補"));hjp_test_native_event(&e);
    const char prefix[]="/private/tmp/";strcpy(longPath,prefix);
    for(int i=0;i<240;i++)strcat(longPath,"日");
    assert(strlen(longPath)>512);
    post_drop(a,longPath);
    post_drop(b,"/private/tmp/見本-B");
    post_drop(a,"/private/tmp/見本-A");
    post_drop(a,"/invalid/\xc0\xaf");
    for(int i=0;i<31;i++)post_drop(a,"/private/tmp/複数");
    // 古いwindow generationとpayload不一致は受理しない。
    e=event_of(b,HJP_EVENT_DROPFILE);e.source.generation++;
    e.drop.file=strdup("/bad-generation");hjp_test_native_event(&e);
    HajimuRuntime runtime={.call=callback};__hajimu_runtime=&runtime;
    Value draw[]={appA,{.type=VALUE_FUNCTION}};
    fn_draw_loop(2,draw);assert(callbacksA==1&&callbacksB==0);
    assert(!a->drop_file_count&&!g_cur);fn_app_quit(1,&appA);
    draw[0]=appB;fn_draw_loop(2,draw);assert(callbacksB==1&&!b->drop_file_count);
    fn_app_quit(1,&appB);__hajimu_runtime=NULL;
    assert(fn_file_drop_get(0,NULL).array.length==0);
    puts("native C draw: 2 actual hidden windows, stale IME/ID collision/drop ownership/nested-loop refusal PASS");
}
