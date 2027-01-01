#include <assert.h>
#include "../src/hjp_platform.h"
static HjpWindow*hidden_window(const char*t,int x,int y,int w,int h,uint32_t flags){
    return hjp_window_create(t,x,y,w,h,flags&~HJP_WINDOW_SHOWN);
}
#define hjp_window_create hidden_window
#include "../src/hajimu_gui.c"
extern bool hjp_test_ax_structure(HjpWindow*,uint32_t,uint32_t,int,int,int);
static void frame(void){
    g_cur->lay=(GuiLayout){0,GUI_PADDING,640,0};
    g_cur->in=(GuiInput){0};
    hjpBeginFrame(g_cur->vg,640,480,1);
    gui_nav_begin();
}
int main(void){
    Value args[]={hajimu_string("hidden semantic draw"),hajimu_number(640),hajimu_number(480)};
    Value app=fn_app_create(3,args);assert(app.type==VALUE_NUMBER);
    g_cur=&g_apps[(int)app.number];GuiApp*owner=g_cur;
    Value rows=hajimu_array();
    for(int i=0;i<50000;i++){
        Value d=make_dict();dict_set(&d,"名前",hajimu_string("同名"));
        dict_set(&d,"親",hajimu_number(i?0:-1));dict_set(&d,"展開",hajimu_bool(true));
        hajimu_array_push(&rows,d);
    }
    Value tree=fn_vtree_create(1,&rows);assert(tree.number>0);
    Value td[]={tree,hajimu_string("tree-view"),hajimu_number(240)};
    frame();
    Value heading[]={hajimu_string("資料"),hajimu_number(2)};fn_heading(2,heading);
    fn_vtree_draw(3,td);gui_nav_end();
    uint32_t view=gui_hash("tree-view"),root=collection_ax_id(view,(int)tree.number,-1,-1,10);
    uint32_t first=collection_ax_id(view,(int)tree.number,0,-1,11),last=collection_ax_id(view,(int)tree.number,49999,-1,11);
    uint32_t leaf=collection_ax_id(view,(int)tree.number,0,0,1);
    assert(hjp_test_ax_structure(owner->window,root,0,HJP_AX_OUTLINE,-1,-1));
    assert(hjp_test_ax_structure(owner->window,first,root,HJP_AX_ROW,0,-1));
    assert(hjp_test_ax_structure(owner->window,leaf,first,HJP_AX_PLAIN,0,0));
    assert(!hjp_test_ax_structure(owner->window,last,root,HJP_AX_ROW,49999,-1));
    char key[96];snprintf(key,sizeof(key),"heading:%u:%u",1u,gui_hash("資料"));
    assert(hjp_test_ax_structure(owner->window,gui_hash(key),0,HJP_AX_HEADING,-1,-1));
    hjpEndFrame(owner->vg);
    Value select[]={tree,hajimu_number(49999)};assert(fn_vtree_select(2,select).boolean);
    frame();fn_vtree_draw(3,td);gui_nav_end();
    assert(hjp_test_ax_structure(owner->window,last,root,HJP_AX_ROW,49999,-1));
    assert(!hjp_test_ax_structure(owner->window,first,root,HJP_AX_ROW,0,-1));
    hjpEndFrame(owner->vg);
    Value header=hajimu_array(),tableRows=hajimu_array();
    hajimu_array_push(&header,hajimu_string("番号"));hajimu_array_push(&header,hajimu_string("名前"));
    for(int i=0;i<10000;i++){
        Value row=hajimu_array();hajimu_array_push(&row,hajimu_number(i));hajimu_array_push(&row,hajimu_string("同名"));
        hajimu_array_push(&tableRows,row);
    }
    Value create[]={header,tableRows};Value table=fn_vtable_create(2,create);assert(table.number>0);
    Value draw[]={table,hajimu_string("table-view"),hajimu_number(170)};
    frame();fn_vtable_draw(3,draw);gui_nav_end();
    view=gui_hash("table-view");root=collection_ax_id(view,(int)table.number,-1,-1,12);
    uint32_t headerId=collection_ax_id(view,(int)table.number,-1,-1,13);
    first=collection_ax_id(view,(int)table.number,0,-1,14);
    leaf=collection_ax_id(view,(int)table.number,0,1,4);
    assert(hjp_test_ax_structure(owner->window,root,0,HJP_AX_TABLE,-1,-1));
    assert(hjp_test_ax_structure(owner->window,headerId,root,HJP_AX_HEADER,-1,-1));
    assert(hjp_test_ax_structure(owner->window,first,root,HJP_AX_ROW,0,-1));
    assert(hjp_test_ax_structure(owner->window,leaf,first,HJP_AX_CELL,0,1));
    hjpEndFrame(owner->vg);
    fn_vtable_release(1,&table);fn_vtree_release(1,&tree);g_cur=NULL;fn_app_quit(1,&app);
    puts("native draw AX semantics: virtual 50k tree/10k table, visible rows, offscreen lifetime, heading and cell parent PASS");
}
