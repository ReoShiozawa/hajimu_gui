#ifndef HJP_ACTION_SEARCH_H
#define HJP_ACTION_SEARCH_H
/* ASCII/fullwidth ASCIIを同一視。日本語はUTF-8のまま比較。
 * 読みやローマ字との対応は呼出元が明示的に検索語へ入れる。 */
static void action_fold(const char*s,char*d,size_t cap) {
    size_t n=0;
    while(*s && n+1<cap){
        unsigned char c=(unsigned char)*s++;
        if(c==0xef && (unsigned char)s[0]==0xbc && (unsigned char)s[1]>=0x81 && (unsigned char)s[1]<=0xbf){
            c=(unsigned char)s[1]-0x60;s+=2;
        }else if(c==0xef && (unsigned char)s[0]==0xbd && (unsigned char)s[1]>=0x80 && (unsigned char)s[1]<=0x9e){
            c=(unsigned char)s[1]-0x20;s+=2;
        }else if(c==0xe3 && (unsigned char)s[0]==0x80 && (unsigned char)s[1]==0x80){
            c=' ';s+=2;
        }
        if(c>='A'&&c<='Z')c+=32;
        d[n++]=(char)c;
    }d[n]=0;
}
static bool action_match(int i,const char*query) {
    char raw[1000],folded[1000],q[384];
    snprintf(raw,sizeof(raw),"%s %s %s %s",g_cur->actions[i].id,g_cur->actions[i].label,g_cur->actions[i].aliases,g_cur->actions[i].shortcut);
    action_fold(raw,folded,sizeof(folded));action_fold(query,q,sizeof(q));
    for(char*p=q;*p;){
        while(*p==' ')p++;
        if(!*p)break;
        char*end=strchr(p,' ');if(end)*end=0;
        if(!strstr(folded,p))return false;
        if(!end)break;
        p=end+1;
    }return true;
}
static bool action_collision(int a,int b) {
    if(!g_cur->actions[a].key[0]||!g_cur->actions[b].key[0])return false;
    char ak[32],bk[32],am[32],bm[32];
    action_fold(g_cur->actions[a].key,ak,sizeof(ak));action_fold(g_cur->actions[b].key,bk,sizeof(bk));
    action_fold(g_cur->actions[a].modifiers,am,sizeof(am));action_fold(g_cur->actions[b].modifiers,bm,sizeof(bm));
    bool ac=strstr(am,"ctrl")||strstr(am,"cmd"),bc=strstr(bm,"ctrl")||strstr(bm,"cmd");
    bool as=strstr(am,"shift")!=NULL,bs=strstr(bm,"shift")!=NULL;
    return !strcmp(ak,bk)&&ac==bc&&as==bs;
}
static bool action_has_conflict(int a) {
    if (g_cur->batch_action_keys) return g_cur->actions[a].conflict;
    if (!g_cur->actions[a].key[0]) return false;
    for(int b=0;b<g_cur->action_count;b++)if(a!=b&&action_collision(a,b))return true;
    return false;
}
/* 新APIは全コマンドが揃ってから押下を配送する。先登録順で競合を実行しない。
 * 従来APIの逐次登録は互換性のため変更しない。 */
static Value fn_action_batch(int argc,Value*argv) {
    if(!g_cur||argc!=1||argv[0].type!=VALUE_ARRAY||argv[0].array.length<0||argv[0].array.length>256||
       g_cur->action_count)return hajimu_bool(false);
    g_cur->defer_action_keys=true;
    for(int i=0;i<argv[0].array.length;i++){
        Value data=argv[0].array.elements[i],a[]={gui_dict_lookup(data,"ID"),gui_dict_lookup(data,"名前"),gui_dict_lookup(data,"設定")};
        if(!vt_text(a[0],127)||!*a[0].string.data||!vt_text(a[1],255)||!*a[1].string.data||
           (a[2].type!=VALUE_NULL&&a[2].type!=VALUE_DICT)||gui_action_index(a[0].string.data)>=0) goto invalid;
        if(a[2].type==VALUE_DICT) for(int k=0;k<a[2].dict.length;k++){
            const char*name=a[2].dict.keys[k];Value val=a[2].dict.values[k];
            if(!strcmp(name,"キー")||!strcmp(name,"修飾")){if(!vt_text(val,31))goto invalid;}
            else if(!strcmp(name,"検索語")){if(!vt_text(val,383))goto invalid;}
            else if(!strcmp(name,"無効理由")){if(!vt_text(val,255))goto invalid;}
            else if(!strcmp(name,"有効")||!strcmp(name,"入力中")){if(val.type!=VALUE_BOOL)goto invalid;}
            else goto invalid;
            if(!strcmp(name,"修飾")){
                char m[32];action_fold(val.string.data,m,sizeof(m));
                static const char*accepted[]={"","ctrl","cmd","shift","ctrl+shift","cmd+shift","shift+ctrl","shift+cmd"};
                bool ok=false;for(size_t j=0;j<sizeof(accepted)/sizeof(*accepted);j++) if(!strcmp(m,accepted[j]))ok=true;
                if(!ok)goto invalid;
            }
            if(!strcmp(name,"キー")){
                char k[32];action_fold(val.string.data,k,sizeof(k));
                if(*k&&!((!k[1]&&((k[0]>='a'&&k[0]<='z')||(k[0]>='0'&&k[0]<='9')))||
                      !strcmp(k,"スペース")||!strcmp(k,"エンター")||!strcmp(k,"エスケープ")||
                      !strcmp(k,"タブ")||!strcmp(k,"上")||!strcmp(k,"下")||!strcmp(k,"左")||!strcmp(k,"右")))goto invalid;
            }
        }
        if(!fn_action_register(3,a).boolean)goto invalid;
    }
    g_cur->defer_action_keys=false;
    g_cur->batch_action_keys=true;
    for(int i=0;i<g_cur->action_count;i++) if(g_cur->actions[i].key[0])
        for(int j=i+1;j<g_cur->action_count;j++) if(action_collision(i,j))
            g_cur->actions[i].conflict=g_cur->actions[j].conflict=true;
    for(int i=0;i<g_cur->action_count;i++){
        if(!gui_action_allowed(i)||(g_cur->focused&&!g_cur->actions[i].input_allowed)||!g_cur->actions[i].key[0]||action_has_conflict(i))continue;
        char key[32],mods[32];
        action_fold(g_cur->actions[i].key,key,sizeof(key));action_fold(g_cur->actions[i].modifiers,mods,sizeof(mods));
        Value keys[]={hajimu_string(key),hajimu_string(mods)};
        bool shift=strstr(mods,"shift")!=NULL;
        bool pressed=*key&&fn_shortcut(2,keys).boolean&&g_cur->in.mod_shift==shift;
        free(keys[0].string.data);free(keys[1].string.data);
        if(pressed){g_cur->actions[i].pending=true;g_cur->in.last_key=0;}
    }return hajimu_bool(true);
invalid:
    g_cur->action_count=0;g_cur->defer_action_keys=false;return hajimu_bool(false);
}
static Value fn_action_search(int argc,Value*argv) {
    Value out=hajimu_array();
    if(!g_cur||argc!=1||!vt_text(argv[0],383))return out;
    for(int i=0;i<g_cur->action_count;i++)if(action_match(i,argv[0].string.data)){
        Value d=make_dict();dict_set(&d,"ID",hajimu_string(g_cur->actions[i].id));
        dict_set(&d,"名前",hajimu_string(g_cur->actions[i].label));
        dict_set(&d,"有効",hajimu_bool(gui_action_allowed(i)));
        dict_set(&d,"無効理由",hajimu_string(gui_action_allowed(i)?"":g_cur->actions[i].reason));
        dict_set(&d,"キー",hajimu_string(g_cur->actions[i].shortcut));
        dict_set(&d,"競合",hajimu_bool(action_has_conflict(i)));hajimu_array_push(&out,d);
    }return out;
}
static Value fn_action_trigger(int argc,Value*argv){
    if(!g_cur||argc!=1||!vt_text(argv[0],127))return hajimu_bool(false);
    int i=gui_action_index(argv[0].string.data);
    if(!gui_action_allowed(i)||g_cur->actions[i].consumed)return hajimu_bool(false);
    g_cur->actions[i].pending=true;return hajimu_bool(true);
}
/* ネイティブの描画・スクロール・IME入力欄を利用。外部で保持するIDを受け取り、
 * 検索や登録順の変化でも同一のアクションを保持。選択と実行を分ける。 */
static Value fn_action_results_draw(int argc,Value*argv){
    if(!g_cur||argc!=4||!vt_text(argv[0],383)||!gui_scroll_name_valid(argv[1])||
       !vt_integer(argv[2],48,8192)||!vt_text(argv[3],127))return hajimu_string("");
    int rows[256],n=0,current=-1;
    for(int i=0;i<g_cur->action_count;i++)if(action_match(i,argv[0].string.data)){
        if(!strcmp(argv[3].string.data,g_cur->actions[i].id))current=n;
        rows[n++]=i;
    }
    Value area[]={hajimu_number(0),argv[2],argv[1]},slot=fn_scroll_begin(3,area);
    if(slot.type!=VALUE_NUMBER||slot.number<0)return hajimu_string("");
    GuiScrollRegion*sr=&g_scrolls[(int)slot.number];
    float x=sr->x,y=sr->y,w=fmaxf(0,sr->w-GUI_SCROLLBAR_W),h=sr->h;
    float cx=x,cy=y,cw=w,ch=h;
    bool visible=gui_visible_rect(&cx,&cy,&cw,&ch),focus=gui_nav_register(gui_hash(argv[1].string.data),x,y,w,h);
    bool active=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);
    if (focus&&active){
        int before=current;current=gui_nav_index(current,n);
        if(current!=before&&current>=0){
            float p=current*46;sr->scroll_y=fminf(p,fmaxf(sr->scroll_y,p+46-h));
        }
        if (current>=0&&g_cur->in.key_return&&!g_cur->focused&&!g_cur->composition[0]) {
            int i=rows[current];if(gui_action_allowed(i))g_cur->actions[i].pending=true;
            g_cur->in.key_return=false;g_cur->in.last_key=0;
        }
    }
    sr->scroll_y=fmaxf(0,fminf(sr->scroll_y,n*46-h));float origin=y-sr->scroll_y;
    for(int k=(int)fmax(0,floor((cy-origin)/46));visible&&k<n&&origin+k*46<cy+ch;k++){
        int i=rows[k];float ry=origin+k*46;
        bool hover=active&&gui_hit(g_cur->in.mx,g_cur->in.my,cx,cy,cw,ch)&&g_cur->in.my>=ry&&g_cur->in.my<ry+46;
        uint32_t id=collection_ax_id(gui_hash(argv[1].string.data),0,(int)(gui_hash(g_cur->actions[i].id)&0x7fffffff),0,5);
        bool ax_press=collection_ax(id,g_cur->actions[i].label,gui_action_allowed(i)?g_cur->actions[i].shortcut:g_cur->actions[i].reason,x,ry,w,46,gui_action_allowed(i));
        if(ax_press||(hover&&g_cur->in.clicked)){current=k;if(gui_action_allowed(i))g_cur->actions[i].pending=true;}
        VTreeRow row={.label=g_cur->actions[i].label,.detail=gui_action_allowed(i)?g_cur->actions[i].shortcut:g_cur->actions[i].reason,.height=46,.child=-1};
        vt_draw_row(&row,current==k,hover,false,x,ry,w);
    }
    g_cur->lay.y=origin+n*46;fn_scroll_end(1,&slot);
    return hajimu_string(current>=0?g_cur->actions[rows[current]].id:"");
}
#endif
