static void check_display_environment(void){
    Value touch[]={hajimu_bool(true)},button[]={hajimu_string("短")};
    frame(false,false,500);gui_nav_begin();
    assert(fn_display_density(1,touch).boolean);
    fn_button(1,button);assert(g_cur->last.h>=44&&g_cur->last.w>=44);
    Value input[]={hajimu_string("項目"),hajimu_string("初期")};
    fn_text_input(2,input);assert(g_cur->last.h>=44);
    Value state=fn_display_environment(0,NULL);assert(gui_dict_lookup(state,"タッチ用").boolean);
    assert(gui_dict_lookup(state,"幅").number==g_cur->win_w);
    GuiScrollRegion saved=g_scrolls[0];g_scrolls[0]=(GuiScrollRegion){.active=true,.x=0,.y=20,.w=80,.h=80};
    g_cur->lay.x=0;g_cur->lay.y=0;g_cur->lay.w=300;
    state=fn_display_environment(0,NULL);Value rect=gui_dict_lookup(state,"可視領域");
    assert(rect.array.elements[1].number==20&&rect.array.elements[2].number==80);
    g_scrolls[0]=saved;
    touch[0]=hajimu_bool(false);assert(fn_display_density(1,touch).boolean);gui_nav_end();
    frame(false,false,500);gui_nav_begin();fn_button(1,button);assert(g_cur->last.h==34);gui_nav_end();
    /* 公開バインディングでは呼出先が借用引数を保持しないことを明示する。 */
    assert(hajimu_plugin_borrows_arguments(fn_vtree_create)&&hajimu_plugin_borrows_arguments(fn_vtable_draw)&&
           hajimu_plugin_borrows_arguments(fn_action_batch)&&hajimu_plugin_borrows_arguments(fn_sv_create)&&
           hajimu_plugin_borrows_arguments(fn_inspect_begin)&&hajimu_plugin_borrows_arguments(fn_ng_create));
}
