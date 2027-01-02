/* GUIの実装と同じC関数を使用。利用者のOSクリップボード/実ウィンドウには触れない。 */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static const char *mock_paste;
static char *mock_copy;
static int clipboard_reads;
static char *collection_clip_get(void){clipboard_reads++;return mock_paste?strdup(mock_paste):NULL;}
static void collection_clip_set(const char*s){free(mock_copy);mock_copy=strdup(s);}
#define HJP_VTABLE_CLIP_GET collection_clip_get
#define HJP_VTABLE_CLIP_SET collection_clip_set
#include "../src/hjp_platform.h"
static HjpWindow *hidden_collection_window(const char*t,int x,int y,int w,int h,uint32_t flags){
    return hjp_window_create(t,x,y,w,h,flags&~HJP_WINDOW_SHOWN);
}
#define hjp_window_create hidden_collection_window
#include "../src/hajimu_gui.c"

static double milliseconds(void){
    struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000.0+ts.tv_nsec/1e6;
}
static Value values3(Value a,Value b,Value c){
    Value row=hajimu_array();hajimu_array_push(&row,a);hajimu_array_push(&row,b);hajimu_array_push(&row,c);return row;
}
static Value table_with(int count){
    Value names=values3(hajimu_string("番号"),hajimu_string("数値"),hajimu_string("名前")),rows=hajimu_array();
    for(int i=0;i<count;i++)hajimu_array_push(&rows,values3(hajimu_number(i),hajimu_number(count-i),hajimu_string("同名")));
    Value args[]={names,rows};
    return fn_vtable_create(2,args);
}
static void test_keys(void){
    static GuiApp app;
    g_cur=&app;app.composition=app.composition_inline;app.composition_capacity=sizeof(app.composition_inline);
    Value id=table_with(10);Vtb*t=vtb_get(id);assert(t);
    assert(vtb_select(t,0,1,false));
    mock_paste="20.125\t001\r\n19\t日本";
    g_cur->in.key_v=true;
    vtb_keyboard(t,true,6);assert(clipboard_reads==1&&!g_cur->in.key_v);
    assert(vtb_cell(t,0,1)->number==20.125&&!strcmp(vtb_cell(t,0,2)->text,"001"));
    assert(vtb_cell(t,1,1)->number==19&&!strcmp(vtb_cell(t,1,2)->text,"日本"));
    uint64_t rev=vtb_cell(t,0,1)->version;
    mock_paste="13\tx\n=1+2\ty";g_cur->in.key_v=true;vtb_keyboard(t,true,6);
    assert(t->paste_failed&&vtb_cell(t,0,1)->version==rev&&vtb_cell(t,0,1)->number==20.125);
    mock_paste="25\t候補";g_cur->in.key_v=true;strcpy(g_cur->composition,"変換中");
    vtb_keyboard(t,true,6);assert(clipboard_reads==2&&g_cur->in.key_v);
    g_cur->composition[0]=0;g_cur->in.ime_committed=true;vtb_keyboard(t,true,6);assert(clipboard_reads==2);
    g_cur->in.ime_committed=false;g_cur->focused=777;vtb_keyboard(t,true,6);assert(clipboard_reads==2);
    g_cur->focused=0;vtb_keyboard(t,false,6);assert(clipboard_reads==2);
    g_cur->in.key_v=false;
    assert(vtb_select(t,0,1,false)&&vtb_select(t,1,2,true));
    g_cur->in.key_c=true;vtb_keyboard(t,true,6);
    assert(mock_copy&&!strcmp(mock_copy,"20.125\t001\n19\t日本"));
    free(mock_copy);mock_copy=NULL;
    assert(fn_vtable_release(1,&id).boolean);
    g_cur=NULL;
}
static void test_large_batch(void){
    enum { N=10000,PATCH=500 };
    Value old=table_with(N),bulk=table_with(N);Vtb*a=vtb_get(old),*b=vtb_get(bulk);assert(a&&b);
    Value sort[]={old,hajimu_number(1),hajimu_bool(true)};
    assert(fn_vtable_sort(3,sort).boolean);sort[0]=bulk;assert(fn_vtable_sort(3,sort).boolean);
    vtb_project(a);vtb_project(b);
    Value changes=hajimu_array();
    for(int i=0;i<PATCH;i++)hajimu_array_push(&changes,values3(hajimu_number(i*19),hajimu_number(1),hajimu_number(i+.125)));
    double old_start=milliseconds();
    for(int i=0;i<PATCH;i++){
        Value row=changes.array.elements[i],params[]={old,row.array.elements[0],row.array.elements[1],row.array.elements[2]};
        assert(fn_vtable_set(4,params).boolean);vtb_project(a);
    }
    double old_ms=milliseconds()-old_start;
    double bulk_start=milliseconds();
    Value params[]={bulk,changes};assert(fn_vtable_batch_set(2,params).boolean);vtb_project(b);
    double bulk_ms=milliseconds()-bulk_start;
    assert(a->bytes==b->bytes&&a->count==b->count);
    for(int i=0;i<N;i++){
        assert(a->order[i]==b->order[i]&&a->rank[i]==b->rank[i]);
        assert(vtb_same(vtb_cell(a,i,1),vtb_cell(b,i,1)));
        assert(vtb_cell(a,i,1)->version==vtb_cell(b,i,1)->version);
    }
    /* 重複IDの最後の1件で失敗しても全セル不変。 */
    Value duplicate=hajimu_array();
    hajimu_array_push(&duplicate,values3(hajimu_number(0),hajimu_number(1),hajimu_number(10)));
    hajimu_array_push(&duplicate,values3(hajimu_number(0),hajimu_number(1),hajimu_number(20)));
    params[1]=duplicate;
    uint64_t rev=vtb_cell(b,0,1)->version;
    assert(!fn_vtable_batch_set(2,params).boolean&&vtb_cell(b,0,1)->version==rev);
    printf("10000 rows 500 edits: direct C repeated projection %.3f ms, one batch %.3f ms (identical ranks and values)\n",old_ms,bulk_ms);
    fn_vtable_release(1,&old);fn_vtable_release(1,&bulk);
}
/* 隠しCocoa/OpenGLの実描画経路へ合成イベントを渡す。通常のmacOS操作は行わない。 */
static void frame(bool down,bool released,int mx){
    g_cur->lay=(GuiLayout){0};g_cur->lay.w=300;
    g_cur->in=(GuiInput){0};g_cur->in.mx=mx;g_cur->in.my=10;
    g_cur->in.clicked=down;g_cur->in.released=released;g_next_widget_w=0;
    hjpBeginFrame(g_cur->vg,640,400,1);
}
#include "virtual_tree_native.inc"
#include "virtual_table_native.inc"
#include "action_search_native.inc"
#include "inspector_native.inc"
#include "dock_workspace_native.inc"
#include "display_environment_native.inc"
#include "node_graph_native.inc"
#include "keyframes_native.inc"
#include "sheet_view_native.inc"

static void check_paste_draw(void){
    Value id=table_with(10000);Vtb*t=vtb_get(id);assert(t);
    Value draw[]={id,hajimu_string("table-paste-native"),hajimu_number(160)};
    g_cur->nav_enabled=true;g_cur->nav_focus=gui_hash("table-paste-native");g_cur->focused=0;
    assert(vtb_select(t,9998,1,false));
    frame(false,false,500);gui_nav_begin();assert(fn_vtable_draw(3,draw).boolean);gui_nav_end();
    assert(t->drawn<=6&&t->row==9998);
    mock_paste="12.34\t同名\r\n23.45\t新";
    frame(false,false,500);g_cur->in.key_v=true;gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();
    assert(!t->paste_failed&&vtb_cell(t,9998,1)->number==12.34&&vtb_cell(t,9999,1)->number==23.45);
    int reads=clipboard_reads;
    mock_paste="90\t候補";
    frame(false,false,500);g_cur->in.key_v=true;strcpy(g_cur->composition,"変換");
    gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();g_cur->composition[0]=0;
    assert(clipboard_reads==reads&&vtb_cell(t,9998,1)->number==12.34);
    frame(false,false,500);g_cur->in.key_v=true;g_cur->in.ime_committed=true;
    gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();
    assert(clipboard_reads==reads);
    frame(false,false,500);g_cur->in.key_v=true;g_disabled=true;
    gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();g_disabled=false;
    assert(clipboard_reads==reads&&vtb_cell(t,9998,1)->number==12.34);
    assert(vtb_select(t,9998,1,false)&&vtb_select(t,9999,2,true));
    frame(false,false,500);g_cur->nav_focus=gui_hash("table-paste-native");g_cur->in.key_c=true;gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();
    assert(mock_copy&&strstr(mock_copy,"同名")&&strstr(mock_copy,"新"));
    fn_vtable_release(1,&id);g_cur->nav_focus=0;g_cur->nav_enabled=false;
    free(mock_copy);mock_copy=NULL;
}

static void test_hidden_draw(void){
    Value args[]={hajimu_string("Hidden collection regression"),hajimu_number(640),hajimu_number(400)};
    Value app=fn_app_create(3,args);assert(app.type==VALUE_NUMBER);
    g_cur=&g_apps[(int)app.number];
    check_virtual_tree();puts("native virtual tree 50,000 cap, keyboard/AX/scroll PASS");
    check_virtual_table();puts("native virtual table 10,000 rows, fixed columns, edit/IME PASS");
    check_paste_draw();puts("native draw keyboard paste/copy, hidden/focus/IME gates PASS");
    check_action_search();puts("native action search/disabled reason PASS");
    check_inspector_edit();puts("native inspector proof/units/commit PASS");
    check_dock_workspace();puts("native dock drag, undo, compact layout PASS");
    check_display_environment();puts("native touch size/layout flags PASS");
    check_node_graph();puts("native node graph PASS");
    check_keyframes();puts("native keyframe history PASS");
    check_sheet_view();puts("native sheet view PASS");
    fn_app_quit(1,&app);
}
int main(void){
    test_keys();test_large_batch();puts("collection batch and keyboard gates passed");
    const char*draw=getenv("COLLECTION_DRAW");
    if(draw&&strcmp(draw,"0"))test_hidden_draw();
}
