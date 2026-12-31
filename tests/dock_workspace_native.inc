static void check_dock_workspace(void){
    Value panes=hajimu_array();
    for(int i=0;i<2;i++){
        Value p=make_dict();dict_set(&p,"ID",hajimu_string(i?"view":"parts"));dict_set(&p,"名前",hajimu_string(i?"作図":"部品"));
        dict_set(&p,"位置",hajimu_string(i?"中央":"左"));dict_set(&p,"固定",hajimu_bool(i==1));
        hajimu_array_push(&panes,p);
    }
    Value handle=fn_dock_create(1,&panes);Dk*d=dk_find(handle);assert(d);
    Value a[]={handle,hajimu_string("dock-native"),hajimu_number(330)},child[]={handle,hajimu_string("parts")};
    frame(true,false,30);g_cur->lay.w=640;g_cur->in.my=12;g_cur->in.down=true;gui_nav_begin();
    assert(fn_dock_start(3,a).boolean&&d->drag==0&&!d->compact);
    assert(fn_dock_child_start(2,child).boolean);assert(g_cur->lay.x<200);
    assert(fn_dock_child_end(1,&handle).boolean&&fn_dock_end(1,&handle).boolean);gui_nav_end();
    frame(false,false,590);g_cur->lay.w=640;g_cur->in.my=150;g_cur->in.down=true;gui_nav_begin();
    assert(fn_dock_start(3,a).boolean&&d->moving&&d->drop==DK_RIGHT);
    assert(fn_dock_end(1,&handle).boolean);gui_nav_end();
    frame(false,true,590);g_cur->lay.w=640;g_cur->in.my=150;gui_nav_begin();
    assert(fn_dock_start(3,a).boolean&&d->state.zone[0]==DK_RIGHT&&!d->moving);
    assert(fn_dock_child_start(2,child).boolean&&g_cur->lay.x>400);
    assert(fn_dock_child_end(1,&handle).boolean&&fn_dock_end(1,&handle).boolean);
    assert(g_cur->lay.x==0&&g_cur->lay.y>330);gui_nav_end();
    Value undo[]={handle,hajimu_bool(false)};assert(fn_dock_undo(2,undo).boolean&&d->state.zone[0]==DK_LEFT);
    frame(false,false,500);gui_nav_begin();assert(fn_dock_start(3,a).boolean&&d->compact);fn_dock_end(1,&handle);gui_nav_end();
    assert(d->state.zone[0]==DK_LEFT&&fn_dock_release(1,&handle).boolean);
}
