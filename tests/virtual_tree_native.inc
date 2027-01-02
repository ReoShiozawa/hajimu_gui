/* 本物のCocoa/OpenGL描画経路へ合成入力を配送する。OSキーイベント自体の試験ではない。 */
static void check_virtual_tree(void) {
    Value root = make_dict(), small = make_dict(), large = make_dict(), list = hajimu_array();
    dict_set(&root, "名前", hajimu_string("架台")); dict_set(&root, "親", hajimu_number(-1));
    dict_set(&root, "展開", hajimu_bool(true));
    dict_set(&small, "名前", hajimu_string("支柱")); dict_set(&small, "親", hajimu_number(0));
    dict_set(&small, "高さ", hajimu_number(25));
    dict_set(&large, "名前", hajimu_string("板")); dict_set(&large, "補足", hajimu_string("点検"));
    dict_set(&large, "親", hajimu_number(0)); dict_set(&large, "高さ", hajimu_number(55));
    hajimu_array_push(&list, root);
    for (int i=1; i<=10000; ++i) hajimu_array_push(&list, (i & 1) ? small : large);
    Value handle = fn_vtree_create(1, &list); HjpVirtualTree *t = vt_lookup(handle); assert(t);
    Value a[] = {handle,hajimu_string("virtual-tree-test"),hajimu_number(96)};
    Value sel[] = {handle,hajimu_number(9999)};
    Value q[] = {handle,hajimu_string("点検")};
    assert(t->count == 10001 && t->top[t->count] == 400028);
    assert(vt_rank_at(t, 27.99) == 0 && vt_rank_at(t, 28) == 1 && vt_rank_at(t, 53) == 2);
    g_cur->nav_enabled = true; g_cur->nav_focus = gui_hash("virtual-tree-test"); g_cur->focused = 0;
    frame(false,false,500); gui_nav_begin(); assert(fn_vtree_draw(3,a).number == -1);
    gui_nav_end(); assert(t->drawn == 3 && t->scroll == 0);
    frame(false,false,500); g_cur->in.key_end = true; gui_nav_begin();
    assert(fn_vtree_draw(3,a).number == 10000); gui_nav_end();
    assert(t->drawn <= 5 && t->scroll == 400028-96);
    frame(false,false,500); g_cur->in.last_key = HJPK_PAGEUP; gui_nav_begin();
    assert(fn_vtree_draw(3,a).number < 10000 && t->selected > 9990 && !g_cur->in.last_key); gui_nav_end();
    assert(fn_vtree_select(2,sel).boolean); frame(false,false,500); gui_nav_begin();
    assert(fn_vtree_draw(3,a).number == 9999); gui_nav_end(); assert(t->scroll > 399800);
    assert(fn_vtree_filter(2,q).boolean);
    frame(false,false,500); gui_nav_begin(); assert(fn_vtree_draw(3,a).number == 9999); gui_nav_end();
    assert(t->count == 5001 && t->drawn <= 4 && t->rows[9999].rank == -1);
    frame(false,false,500); g_cur->in.key_home = true; strcpy(g_cur->composition, "入力"); gui_nav_begin();
    fn_vtree_draw(3,a); gui_nav_end(); assert(t->selected == 9999 && g_cur->in.key_home); g_cur->composition[0]=0;
    frame(false,false,500); g_cur->in.key_home = true; gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end();
    assert(t->selected == 0 && t->scroll == 0);
    q[1] = hajimu_string(""); assert(fn_vtree_filter(2,q).boolean);
    frame(false,false,500); g_cur->in.key_left = true; gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end();
    assert(t->count == 1 && t->drawn == 1);
    frame(false,false,500); g_cur->in.key_right = true; gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end();
    assert(t->count == 10001);
    frame(false,false,500); g_cur->in.key_right = true; gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end();
    assert(t->selected == 1);
    /* 先頭行の途中で絞り込んでも、同じ行・同じ行内位置が帰ってくる。 */
    sel[1] = hajimu_number(5001); assert(fn_vtree_select(2,sel).boolean);
    frame(false,false,500); gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end();
    int old_anchor = t->anchor, old_intra = t->intra;
    assert(old_anchor > 4900 && old_anchor < 5100);
    q[1] = hajimu_string((old_anchor & 1) ? "支柱" : "点検");
    assert(fn_vtree_filter(2,q).boolean);
    /* 状態APIを描画前に呼んでも、位置復元要求は描画側に残ること。 */
    assert(gui_dict_lookup(fn_vtree_state(1,&handle), "表示件数").number == 5001);
    frame(false,false,500); gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end();
    assert(t->anchor == old_anchor && t->intra == old_intra);
    /* 対象外のクリックやIME操作が選択を変更しないこと。 */
    frame(true,false,500); gui_nav_begin(); fn_vtree_draw(3,a); gui_nav_end(); assert(t->selected == 5001);
    q[1]=hajimu_string("");fn_vtree_filter(2,q);
    Value multi[]={handle,hajimu_bool(true)};assert(fn_vtree_multi(2,multi).boolean);
    sel[1]=hajimu_number(9999);assert(fn_vtree_select(2,sel).boolean);
    g_cur->nav_focus=gui_hash("virtual-tree-test");
    frame(false,false,500);g_cur->in.key_end=true;g_cur->in.mod_shift=true;gui_nav_begin();fn_vtree_draw(3,a);gui_nav_end();
    assert(t->chosen_count==2&&t->rows[9999].chosen&&t->rows[10000].chosen);
    frame(false,false,500);g_cur->in.last_key=' ';gui_nav_begin();fn_vtree_draw(3,a);gui_nav_end();assert(t->chosen_count==1&&!t->rows[10000].chosen);
    /* AXの可視行押下から実選択に配送、同フレームで消費。 */
    sel[1]=hajimu_number(0);fn_vtree_select(2,sel);
    frame(false,false,500);gui_nav_begin();fn_vtree_draw(3,a);gui_nav_end();
    frame(false,false,500);g_cur->nav_focus=0;
    g_cur->in.accessibility_press=collection_ax_id(gui_hash("virtual-tree-test"),t->handle,1,0,1);
    gui_nav_begin();fn_vtree_draw(3,a);gui_nav_end();
    assert(t->selected==1&&!g_cur->in.accessibility_press&&g_cur->nav_focus==gui_hash("virtual-tree-test"));
    frame(false,false,500);g_cur->in.accessibility_press=collection_ax_id(gui_hash("virtual-tree-test"),t->handle,10000,0,1);
    gui_nav_begin();fn_vtree_draw(3,a);gui_nav_end();assert(t->selected==1);
    assert(fn_vtree_release(1,&handle).boolean && !fn_vtree_release(1,&handle).boolean);
    while (list.array.length < VT_ROWS) hajimu_array_push(&list,small);
    Value limit = fn_vtree_create(1,&list); assert(vt_lookup(limit) && vt_lookup(limit)->count == VT_ROWS);
    assert(fn_vtree_release(1,&limit).boolean);
    hajimu_array_push(&list,small); assert(fn_vtree_create(1,&list).number == -1);
    g_cur->nav_enabled = false; g_cur->nav_focus = 0;
}
