static void check_action_search(void) {
    Value batch=hajimu_array();
    for(int i=0;i<200;i++){
        Value d=make_dict(),opts=make_dict();char id[24];
        snprintf(id,sizeof(id),"cmd-%d",i);
        dict_set(&d,"ID",hajimu_string(id));dict_set(&d,"名前",hajimu_string(i==199?"面取り":"部品編集"));
        dict_set(&opts,"検索語",hajimu_string(i==199?"chamfer edge":"part"));
        if(i<2 || i==199) {
            dict_set(&opts,"キー",hajimu_string(i==199?"e":"S"));
            dict_set(&opts,"修飾",hajimu_string(i==1?"Cmd":"Ctrl"));
        }
        if(i==198){dict_set(&opts,"有効",hajimu_bool(false));dict_set(&opts,"無効理由",hajimu_string("面がありません"));}
        dict_set(&d,"設定",opts);hajimu_array_push(&batch,d);
    }
    frame(false,false,500);gui_nav_begin();g_cur->in.last_key='s';g_cur->in.mod_ctrl=true;
    assert(fn_action_batch(1,&batch).boolean&&g_cur->action_count==200);
    Value cmd[]={hajimu_string("cmd-0")};
    assert(!fn_action_take(1,cmd).boolean&&g_cur->actions[0].conflict&&g_cur->actions[1].conflict);
    Value q[]={hajimu_string("ＣＨＡＭＦＥＲ edge")};
    Value result=fn_action_search(1,q);assert(result.array.length==1);
    assert(!strcmp(gui_dict_lookup(result.array.elements[0],"ID").string.data,"cmd-199"));
    cmd[0]=hajimu_string("cmd-198");assert(!fn_action_trigger(1,cmd).boolean);
    q[0]=hajimu_string("cmd-198");result=fn_action_search(1,q);
    assert(!strcmp(gui_dict_lookup(result.array.elements[0],"無効理由").string.data,"面がありません"));
    frame(false,false,500);gui_nav_begin();g_cur->in.last_key='e';g_cur->in.mod_ctrl=true;
    assert(fn_action_batch(1,&batch).boolean);
    cmd[0]=hajimu_string("cmd-199");assert(fn_action_take(1,cmd).boolean&&!fn_action_take(1,cmd).boolean);
    frame(false,false,500);gui_nav_begin();assert(fn_action_batch(1,&batch).boolean);
    g_cur->nav_enabled=true;g_cur->nav_focus=gui_hash("candidate-list");g_cur->in.key_end=true;
    Value draw[]={hajimu_string(""),hajimu_string("candidate-list"),hajimu_number(140),hajimu_string("cmd-0")};
    result=fn_action_results_draw(4,draw);gui_nav_end();assert(!strcmp(result.string.data,"cmd-199"));
    draw[3]=result;
    frame(false,false,500);gui_nav_begin();fn_action_batch(1,&batch);g_cur->in.key_return=true;
    fn_action_results_draw(4,draw);gui_nav_end();assert(fn_action_take(1,cmd).boolean);
    g_cur->nav_enabled=false;g_cur->nav_focus=0;
}
