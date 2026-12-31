static void check_node_graph(void) {
    Value ports=hajimu_array(),p=make_dict(),nodes=hajimu_array(),empty=hajimu_array();
    dict_set(&p,"名前",hajimu_string("信号"));dict_set(&p,"型",hajimu_string("number"));hajimu_array_push(&ports,p);
    for(int i=0;i<2;i++){
        Value n=make_dict();dict_set(&n,"名前",hajimu_string("ノード"));dict_set(&n,"X",hajimu_number(i?200:10));dict_set(&n,"Y",hajimu_number(45));
        dict_set(&n,"入力",ports);dict_set(&n,"出力",ports);hajimu_array_push(&nodes,n);
    }
    Value args[]={nodes,empty};Value handle=fn_ng_create(2,args);NgGraph*g=ng_find(handle);assert(g);
    Value draw[]={handle,hajimu_string("graph-native"),hajimu_number(220)};
    frame(true,false,GUI_PADDING+168);g_cur->in.my=84;g_cur->in.down=true;gui_nav_begin();fn_ng_draw(3,draw);gui_nav_end();assert(g->src==0);
    frame(true,false,GUI_PADDING+200);g_cur->in.my=84;g_cur->in.down=true;gui_nav_begin();fn_ng_draw(3,draw);gui_nav_end();assert(g->edges==1&&g->edge[0].to==1);
    frame(true,false,GUI_PADDING+30);g_cur->in.my=58;g_cur->in.down=true;gui_nav_begin();fn_ng_draw(3,draw);gui_nav_end();assert(g->drag==0);
    frame(false,false,GUI_PADDING+72);g_cur->in.my=98;g_cur->in.down=true;gui_nav_begin();fn_ng_draw(3,draw);gui_nav_end();assert(g->node[0].x==10&&g->preview_x==52);
    frame(false,true,GUI_PADDING+80);g_cur->in.my=110;gui_nav_begin();fn_ng_draw(3,draw);gui_nav_end();assert(g->node[0].x==60&&g->node[0].y==97&&g->drag==-1);
    Value undo[]={handle,hajimu_bool(false)};assert(fn_ng_undo(2,undo).boolean&&g->node[0].x==10);
    assert(fn_ng_undo(2,undo).boolean&&g->edges==0);
    assert(fn_ng_release(1,&handle).boolean);
}
