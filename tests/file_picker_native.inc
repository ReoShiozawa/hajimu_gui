static int choose_calls,choose_mode,choose_result;
static int control_choose(HjpWindow*window,int mode,const char*const*ext,int count,char**path){
    (void)window;choose_mode=mode;choose_calls++;
    assert(count==1&&!strcmp(ext[0],"hjm"));
    *path=choose_result==1?strdup("/tmp/日本語 project.hjm"):NULL;return choose_result;
}
static void check_file_picker(void){
    Value ext=hajimu_array();hajimu_array_push(&ext,hajimu_string("hjm"));
    Value args[]={hajimu_string("保存"),ext};Value d;
    frame(false,false,500);g_cur->in.last_key='s';g_cur->in.clicked=true;
    choose_result=1;d=fn_native_picker(2,args);assert(choose_calls==1&&choose_mode==1);
    assert(!strcmp(gui_dict_lookup(d,"状態").string.data,"選択")&&!strcmp(gui_dict_lookup(d,"パス").string.data,"/tmp/日本語 project.hjm"));
    assert(!g_cur->in.last_key&&!g_cur->in.clicked);
    choose_result=0;d=fn_native_picker(2,args);assert(!strcmp(gui_dict_lookup(d,"状態").string.data,"取消"));
    choose_result=-1;d=fn_native_picker(2,args);assert(!strcmp(gui_dict_lookup(d,"状態").string.data,"失敗"));
    g_disabled=true;d=fn_native_picker(2,args);g_disabled=false;assert(choose_calls==3);
    args[0]=hajimu_string("unknown");d=fn_native_picker(2,args);assert(choose_calls==3);
    args[0]=hajimu_string("フォルダ");d=fn_native_picker(2,args);assert(choose_calls==3);
    args[0]=hajimu_string("開く");ext.array.elements[0]=hajimu_string("a; rm");args[1]=ext;
    d=fn_native_picker(2,args);assert(choose_calls==3);
}
