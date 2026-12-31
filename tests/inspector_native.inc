static void check_inspector_edit(void) {
    Value args[]={hajimu_string("width"),hajimu_string("plate"),hajimu_number(1),hajimu_number(20),hajimu_string("mm"),hajimu_number(1),hajimu_number(1000)};
    Value id=fn_inspect_begin(7,args);
    Value edit[]={id,hajimu_string("2cm + 5mm")};
    Value commit[]={id,args[1],args[2]};
    assert(gui_dict_lookup(fn_inspect_input(2,edit),"値").number==25);
    frame(false,false,500);gui_nav_begin();strcpy(g_cur->composition,"変換");
    assert(!gui_dict_lookup(fn_inspect_commit(3,commit),"成功").boolean);
    g_cur->composition[0]=0;
    assert(gui_dict_lookup(fn_inspect_commit(3,commit),"成功").boolean);
    assert(!gui_dict_lookup(fn_inspect_commit(3,commit),"成功").boolean);
    char deep[300];memset(deep,'(',140);deep[140]='1';memset(deep+141,')',140);deep[281]=0;
    Value expr[]={hajimu_string(deep),hajimu_string("mm")};
    assert(!gui_dict_lookup(fn_inspect_expression(2,expr),"成功").boolean);
    gui_nav_end();
}
