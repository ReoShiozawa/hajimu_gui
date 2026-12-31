#ifndef HJP_PIXEL_PANE_H
#define HJP_PIXEL_PANE_H
/* 他のSDL/OpenGLエンジンと名前空間を共有しない。
 * CPU RGBA8 (I32の要素配列)をGUIの所有テクスチャへ転送し、
 * コンテキストが異なる場合も利用できる。GPUゼロコピーではない。 */
static GuiPixelPane *pixel_find(const char*id){
    for(int i=0;i<8;i++)if(g_cur->pixel_panes[i].image&&!strcmp(g_cur->pixel_panes[i].id,id))return &g_cur->pixel_panes[i];
    return NULL;
}
static bool pixel_current(void){
    if(!g_cur||!g_cur->window||!g_cur->gl||!g_cur->vg||g_cur->closing)return false;
    hjp_gl_make_current(g_cur->window,g_cur->gl);return true;
}
static Value fn_pixel_context(int argc,Value*argv){(void)argc;(void)argv;return hajimu_bool(pixel_current());}
static Value fn_pixel_upload(int argc,Value*argv){
    if(!pixel_current()||argc!=5||!vt_text(argv[0],127)||!*argv[0].string.data||
      !vt_integer(argv[1],1,4096)||!vt_integer(argv[2],1,4096)||argv[1].number*argv[2].number>4194304||
      argv[3].type!=VALUE_NUMERIC_ARRAY||argv[3].numeric_array.dtype!=NUMERIC_DTYPE_I32||!argv[3].numeric_array.data||
      argv[4].type!=VALUE_NUMBER||!isfinite(argv[4].number)||argv[4].number<0||
      argv[4].number>9007199254740991.||floor(argv[4].number)!=argv[4].number)return hajimu_bool(false);
    int w=(int)argv[1].number,h=(int)argv[2].number,n=w*h*4;
    if(argv[3].numeric_array.length!=n)return hajimu_bool(false);
    double revision=argv[4].number;GuiPixelPane*p=pixel_find(argv[0].string.data);
    /* 同じ版の再転送を省略する。版の生成は元の描画エンジン/文書が担当。 */
    if(p&&p->revision==revision&&p->width==w&&p->height==h)return hajimu_bool(true);
    if(p&&p->last_draw==g_frame_count)return hajimu_bool(false);
    if(!p)for(int i=0;i<8&&!p;i++)if(!g_cur->pixel_panes[i].image)p=&g_cur->pixel_panes[i];
    if(!p)return hajimu_bool(false);
    size_t budget=(size_t)w*h;
    for(int i=0;i<8;i++)if(&g_cur->pixel_panes[i]!=p&&g_cur->pixel_panes[i].image)
        budget+=(size_t)g_cur->pixel_panes[i].width*g_cur->pixel_panes[i].height;
    if(budget>8388608)return hajimu_bool(false);
    GLint limit=0;glGetIntegerv(GL_MAX_TEXTURE_SIZE,&limit);
    if(w>limit||h>limit)return hajimu_bool(false);
    uint8_t *data=malloc((size_t)n);if(!data)return hajimu_bool(false);
    const int32_t*src=(const int32_t*)argv[3].numeric_array.data;
    for(int i=0;i<n;i++){if(src[i]<0||src[i]>255){free(data);return hajimu_bool(false);}data[i]=(uint8_t)src[i];}
    /* 描画直前に元コンテキストへ復帰済み。更新中は他のフレーム/子窓から参照させない。 */
    bool replace=!p->image||p->width!=w||p->height!=h;int image=p->image;
    if(replace)image=hjpCreateImageRGBA(g_cur->vg,w,h,0,data);
    else hjpUpdateImage(g_cur->vg,image,data);
    free(data);
    GLenum error=glGetError();
    if(image<=0||error!=GL_NO_ERROR){if(replace&&image>0)hjpDeleteImage(g_cur->vg,image);return hajimu_bool(false);}
    if(replace&&p->image)hjpDeleteImage(g_cur->vg,p->image);
    if(replace){snprintf(p->id,sizeof(p->id),"%s",argv[0].string.data);p->last_draw=-1;}
    p->image=image;p->width=w;p->height=h;p->revision=revision;return hajimu_bool(true);
}
static Value fn_pixel_release(int argc,Value*argv){
    if(!pixel_current()||argc!=1||!vt_text(argv[0],127))return hajimu_bool(false);
    GuiPixelPane*p=pixel_find(argv[0].string.data);
    if(!p||p->last_draw==g_frame_count)return hajimu_bool(false);
    hjpDeleteImage(g_cur->vg,p->image);memset(p,0,sizeof(*p));return hajimu_bool(true);
}
static Value fn_pixel_draw(int argc,Value*argv){
    if(!pixel_current()||argc!=3||!vt_text(argv[0],127)||!vt_integer(argv[1],0,8192)||!vt_integer(argv[2],1,8192))return hajimu_null();
    GuiPixelPane*p=pixel_find(argv[0].string.data);if(!p)return hajimu_null();
    float x,y,w;gui_pos(&x,&y,&w);if(argv[1].number>0)w=fminf(w,(float)argv[1].number);
    float h=(float)argv[2].number;if(w<=0)return hajimu_null();
    float scale=fminf(w/p->width,h/p->height),iw=p->width*scale,ih=p->height*scale;
    float ix=x+(w-iw)*.5f,iy=y+(h-ih)*.5f,cx=ix,cy=iy,cw=iw,ch=ih;
    bool visible=gui_visible_rect(&cx,&cy,&cw,&ch);
    bool enabled=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);
    uint32_t id=collection_ax_id(gui_hash(argv[0].string.data),0,0,0,7);bool focus=gui_nav_register(id,ix,iy,iw,ih);
    GuiInput*in=&g_cur->in;
    bool before=g_cur->active==id,hover=false,pressed=false;
    bool completed=gui_widget_logic(id,ix,iy,iw,ih,&hover,&pressed);
    float px=(in->mx-ix)/scale,py=(in->my-iy)/scale;
    bool capture=enabled&&(g_cur->active==id||before);
    int wheel=enabled&&hover?in->scroll_y:0;if(wheel)in->scroll_y=0;
    if(visible){
        Hjpcontext*vg=g_cur->vg;hjpSave(vg);hjpIntersectScissor(vg,x,y,w,h);
        hjpBeginPath(vg);hjpRect(vg,x,y,w,h);hjpFillColor(vg,TH_WIDGET_BG);hjpFill(vg);
        hjpBeginPath(vg);hjpRect(vg,ix,iy,iw,ih);Hjppaint paint=hjpImagePattern(vg,ix,iy,iw,ih,0,p->image,1);
        hjpFillPaint(vg,paint);hjpFill(vg);p->last_draw=g_frame_count;
        if(focus){hjpBeginPath(vg);hjpRect(vg,ix,iy,iw,ih);hjpStrokeWidth(vg,2);hjpStrokeColor(vg,TH_ACCENT);hjpStroke(vg);}
        hjpRestore(vg);
    }
    g_cur->last=(GuiLastWidget){x,y,w,h,hover};gui_advance(h);
    Value d=make_dict();
    dict_set(&d,"X",hajimu_number(px));dict_set(&d,"Y",hajimu_number(py));
    dict_set(&d,"画素X",hajimu_number(hover?fmax(0,fmin(p->width-1,floor(px))):-1));
    dict_set(&d,"画素Y",hajimu_number(hover?fmax(0,fmin(p->height-1,floor(py))):-1));
    dict_set(&d,"ホバー",hajimu_bool(hover));dict_set(&d,"押下開始",hajimu_bool(enabled&&hover&&in->clicked));
    dict_set(&d,"押下中",hajimu_bool(capture&&in->down));dict_set(&d,"離した",hajimu_bool(enabled&&before&&in->released));
    dict_set(&d,"クリック",hajimu_bool(completed));dict_set(&d,"ホイール",hajimu_number(wheel));
    dict_set(&d,"右クリック",hajimu_bool(enabled&&hover&&in->mouse_right_clicked));dict_set(&d,"中央",hajimu_bool(enabled&&hover&&in->mouse_middle));
    dict_set(&d,"フォーカス",hajimu_bool(focus));dict_set(&d,"版",hajimu_number(p->revision));
    return d;
}
#endif
