#ifndef HJP_FILE_PICKER_H
#define HJP_FILE_PICKER_H
/* 既存のファイルダイアログとは異なり、取消と失敗を区別する。
 * 選んだパスを返すのみ。まだファイルを作成・更新・読込しない。 */
#ifndef HJP_GUI_FILE_PICKER
#define HJP_GUI_FILE_PICKER hjp_choose_file
#endif
static Value picker_status(const char*status,const char*path,const char*reason){
    Value d=make_dict();dict_set(&d,"状態",hajimu_string(status));dict_set(&d,"パス",hajimu_string(path?path:""));
    dict_set(&d,"理由",hajimu_string(reason?reason:""));return d;
}
static Value fn_native_picker(int argc,Value*argv){
    if(argc<1||argc>2||!vt_text(argv[0],32))return picker_status("失敗",NULL,"選択モードが不正です");
    int mode=!strcmp(argv[0].string.data,"開く")?0:!strcmp(argv[0].string.data,"保存")?1:!strcmp(argv[0].string.data,"フォルダ")?2:-1;
    if(mode<0)return picker_status("失敗",NULL,"選択モードが不正です");
    const char*ext[16];int count=0;
    if(argc==2){
        Value list=argv[1];if(list.type!=VALUE_ARRAY||list.array.length<0||list.array.length>16||(mode==2&&list.array.length))
            return picker_status("失敗",NULL,"拡張子配列が不正です");
        count=list.array.length;
        for(int i=0;i<count;i++){
            Value v=list.array.elements[i];
            if(!vt_text(v,12)||!*v.string.data)return picker_status("失敗",NULL,"拡張子には英数字を指定します");
            for(const char*p=v.string.data;*p;p++)if(!((*p>='0'&&*p<='9')||(*p>='A'&&*p<='Z')||(*p>='a'&&*p<='z')))
                return picker_status("失敗",NULL,"拡張子には英数字を指定します");
            ext[i]=v.string.data;
        }
    }
    if(!g_cur||g_cur->closing||g_disabled||(g_cur->modal_title[0]&&!g_cur->modal_entered))
        return picker_status("失敗",NULL,"選択できない状態です");
    char*path=NULL;int status=HJP_GUI_FILE_PICKER(g_cur?g_cur->window:NULL,mode,ext,count,&path);
    /* ネイティブモーダルを閉じたキー/クリックを元画面の操作へ配送しない。 */
    if(g_cur){gui_modal_mask_input(&g_cur->in);g_cur->active=0;}
    Value result=status==1&&path&&*path?picker_status("選択",path,NULL):status==0?picker_status("取消",NULL,NULL):picker_status("失敗",NULL,"OSのダイアログでパスを取得できません");
    free(path);return result;
}
#endif
