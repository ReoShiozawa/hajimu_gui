static void check_pixel_pane(void){
    int32_t rgba[]={255,0,0,255,0,255,0,255,0,0,255,255,255,255,0,255};
    Value data={0};data.type=VALUE_NUMERIC_ARRAY;data.numeric_array.dtype=NUMERIC_DTYPE_I32;
    data.numeric_array.data=rgba;data.numeric_array.length=data.numeric_array.capacity=16;
    Value up[]={hajimu_string("native-pane-test"),hajimu_number(2),hajimu_number(2),data,hajimu_number(1)};
    Value draw[]={up[0],hajimu_number(100),hajimu_number(100)};
    ++g_frame_count;frame(true,false,GUI_PADDING+25);g_cur->in.my=25;g_cur->in.down=true;gui_nav_begin();
    assert(fn_pixel_upload(5,up).boolean);GuiPixelPane*p=pixel_find(up[0].string.data);assert(p);
    Value result=fn_pixel_draw(3,draw);assert(gui_dict_lookup(result,"画素X").number==0&&gui_dict_lookup(result,"画素Y").number==0);
    assert(gui_dict_lookup(result,"押下開始").boolean&&gui_dict_lookup(result,"押下中").boolean);
    up[4]=hajimu_number(2);assert(!fn_pixel_upload(5,up).boolean&&!fn_pixel_release(1,up).boolean);
    gui_nav_end();
    ++g_frame_count;frame(false,true,500);gui_nav_begin();
    assert(fn_pixel_upload(5,up).boolean&&p->revision==2);
    result=fn_pixel_draw(3,draw);assert(gui_dict_lookup(result,"離した").boolean&&!gui_dict_lookup(result,"ホバー").boolean);
    gui_nav_end();
    ++g_frame_count;frame(false,false,500);gui_nav_begin();
    rgba[0]=256;up[4]=hajimu_number(3);assert(!fn_pixel_upload(5,up).boolean&&p->revision==2);
    assert(fn_pixel_release(1,up).boolean&&!pixel_find(up[0].string.data));
    gui_nav_end();
}
