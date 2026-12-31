static void check_virtual_table(void) {
    Value header=hajimu_array(), rows=hajimu_array();
    hajimu_array_push(&header,hajimu_string("番号"));
    hajimu_array_push(&header,hajimu_string("重量"));
    hajimu_array_push(&header,hajimu_string("材料"));
    for(int i=0;i<10000;i++){
        Value r=hajimu_array();
        hajimu_array_push(&r,hajimu_number(i));
        hajimu_array_push(&r,hajimu_number(10000-i));hajimu_array_push(&r,hajimu_string("木材"));
        hajimu_array_push(&rows,r);
    }
    Value args[]={header,rows};
    Value id=fn_vtable_create(2,args);Vtb*t=vtb_get(id);assert(t&&t->count==10000);
    Value width=hajimu_array();hajimu_array_push(&width,hajimu_number(80));
    hajimu_array_push(&width,hajimu_number(220));hajimu_array_push(&width,hajimu_number(300));
    Value cols[]={id,width,hajimu_number(1)};assert(fn_vtable_columns(3,cols).boolean);
    Value draw[]={id,hajimu_string("vtable-native"),hajimu_number(140)};
    g_cur->nav_enabled=true;g_cur->nav_focus=gui_hash("vtable-native");
    frame(false,false,500);gui_nav_begin();assert(fn_vtable_draw(3,draw).boolean);gui_nav_end();
    assert(t->drawn>1&&t->drawn<=5&&t->max_horizontal>300);
    frame(false,false,500);g_cur->in.key_end=true;gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();assert(t->row==9999&&t->drawn<=5);
    frame(false,false,500);g_cur->in.key_up=true;g_cur->in.mod_shift=true;gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();
    assert(t->row==9998&&t->first_row==9999);
    frame(false,false,500);g_cur->in.key_right=true;g_cur->in.mod_shift=true;gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();
    assert(t->col==1&&t->first_col==0&&t->horizontal>0);
    Value sort[]={id,hajimu_number(1),hajimu_bool(true)};assert(fn_vtable_sort(3,sort).boolean);
    vtb_project(t);assert(t->order[0]==9999&&t->order[t->count-1]==0);
    frame(false,false,500);gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();assert(t->row==9998);
    /* 可視の列見出しへのAX押下が整列方向を変える。 */
    frame(false,false,500);g_cur->in.accessibility_press=collection_ax_id(gui_hash("vtable-native"),t->handle,-1,0,3);
    gui_nav_begin();fn_vtable_draw(3,draw);gui_nav_end();assert(t->column==0&&!g_cur->in.accessibility_press);
    assert(fn_vtable_release(1,&id).boolean&&!vtb_get(id));
    g_cur->nav_enabled=false;g_cur->nav_focus=0;
}
