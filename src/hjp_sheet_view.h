#ifndef HJP_SHEET_VIEW_H
#define HJP_SHEET_VIEW_H
/* 図面のページごとのモデル座標を保存し、表示用カメラだけを変更。
 * 選択は線の安定IDとして返す。描画の縮尺は元の寸法に影響しない。 */
enum { SV_SLOTS=4,SV_PAGES=64,SV_LINES=100000 };
typedef struct {double x1,y1,x2,y2;int id;} SvLine;
typedef struct {double width,height,zoom,panx,pany;int n;SvLine *line;} SvPage;
typedef struct {int handle,n,current,selected,drag;SvPage*pages;double prevx,prevy;} Sv;
static Sv sv_pool[SV_SLOTS];static int sv_serial;
static Sv *sv_find(Value v){
    if(!vt_integer(v,1,INT_MAX))return NULL;
    for(int i=0;i<SV_SLOTS;i++)if(sv_pool[i].handle==(int)v.number)return &sv_pool[i];
    return NULL;
}
static void sv_free(Sv*s){
    if(s->pages)for(int i=0;i<s->n;i++)free(s->pages[i].line);
    free(s->pages);memset(s,0,sizeof(*s));
}
static bool sv_coord(Value v){return v.type==VALUE_NUMBER&&isfinite(v.number)&&fabs(v.number)<=1e6;}
static Value fn_sv_create(int argc,Value*argv){
    if(argc!=1||argv[0].type!=VALUE_ARRAY||argv[0].array.length<1||argv[0].array.length>SV_PAGES||sv_serial==INT_MAX)return hajimu_number(-1);
    Sv*s=NULL;for(int i=0;i<SV_SLOTS&&!s;i++)if(!sv_pool[i].handle)s=&sv_pool[i];if(!s)return hajimu_number(-1);
    *s=(Sv){.n=argv[0].array.length,.selected=-1};
    s->pages=calloc(s->n,sizeof(SvPage));if(!s->pages)goto bad;
    int total=0;
    for(int i=0;i<s->n;i++){
        Value d=argv[0].array.elements[i],w=gui_dict_lookup(d,"幅"),h=gui_dict_lookup(d,"高さ"),lines=gui_dict_lookup(d,"線");
        if(!sv_coord(w)||!sv_coord(h)||w.number<1||h.number<1||lines.type!=VALUE_ARRAY||lines.array.length<0||lines.array.length>SV_LINES-total)goto bad;
        SvPage*p=&s->pages[i];p->width=w.number;p->height=h.number;p->zoom=1;p->n=lines.array.length;total+=p->n;
        if(p->n&&!(p->line=calloc((size_t)p->n,sizeof(*p->line))))goto bad;
        for(int j=0;j<p->n;j++){
            Value row=lines.array.elements[j];
            if(row.type!=VALUE_ARRAY||row.array.length!=5||!vt_integer(row.array.elements[4],0,INT_MAX))goto bad;
            for(int k=0;k<4;k++)if(!sv_coord(row.array.elements[k]))goto bad;
            p->line[j]=(SvLine){row.array.elements[0].number,row.array.elements[1].number,row.array.elements[2].number,row.array.elements[3].number,(int)row.array.elements[4].number};
        }
    }
    s->handle=++sv_serial;return hajimu_number(s->handle);
bad:sv_free(s);return hajimu_number(-1);
}
static Value fn_sv_release(int argc,Value*argv){Sv*s=argc==1?sv_find(argv[0]):NULL;if(!s)return hajimu_bool(false);sv_free(s);return hajimu_bool(true);}
static Value fn_sv_page(int argc,Value*argv){
    Sv*s=argc==2?sv_find(argv[0]):NULL;
    if(!s||!vt_integer(argv[1],0,s->n-1))return hajimu_bool(false);
    s->current=(int)argv[1].number;s->selected=-1;s->drag=0;return hajimu_bool(true);
}
static Value fn_sv_camera(int argc,Value*argv){
    Sv*s=argc==4?sv_find(argv[0]):NULL;
    if(!s||argv[1].type!=VALUE_NUMBER||!isfinite(argv[1].number)||argv[1].number<.01||argv[1].number>100||
       !sv_coord(argv[2])||!sv_coord(argv[3]))return hajimu_bool(false);
    SvPage*p=&s->pages[s->current];p->zoom=argv[1].number;p->panx=argv[2].number;p->pany=argv[3].number;return hajimu_bool(true);
}
/* fitは現在の論理px/mm。panは画面中心からの論理px。dpiや印刷縮尺を変更しない。 */
static double sv_fit(SvPage*p,double w,double h){return fmax(.0000001,fmin(fmax(1,w-24)/p->width,fmax(1,h-24)/p->height));}
static void sv_transform(SvPage*p,double w,double h,double*scale,double*x,double*y){
    *scale=sv_fit(p,w,h)*p->zoom;*x=(w-p->width**scale)*.5+p->panx;*y=(h-p->height**scale)*.5+p->pany;
}
static Value fn_sv_transform(int argc,Value*argv){
    Sv*s=argc==6?sv_find(argv[0]):NULL;
    if(!s||!sv_coord(argv[1])||!sv_coord(argv[2])||argv[1].number<1||argv[2].number<1||!sv_coord(argv[3])||!sv_coord(argv[4])||argv[5].type!=VALUE_BOOL)return hajimu_null();
    SvPage*p=&s->pages[s->current];double scale,x,y;sv_transform(p,argv[1].number,argv[2].number,&scale,&x,&y);
    double px=argv[3].number,py=argv[4].number;
    Value out=hajimu_array();
    hajimu_array_push(&out,hajimu_number(argv[5].boolean?(px-x)/scale:x+px*scale));
    hajimu_array_push(&out,hajimu_number(argv[5].boolean?(py-y)/scale:y+py*scale));return out;
}
/* Liang-Barsky: GPUに画面外の巨大な座標を渡さず、画面との交点まで切る。 */
static bool sv_clip(SvLine*l,double left,double top,double right,double bottom,SvLine*out){
    if(left>right||top>bottom)return false;
    double dx=l->x2-l->x1,dy=l->y2-l->y1,a=0,b=1;
    double p[]={-dx,dx,-dy,dy},q[]={l->x1-left,right-l->x1,l->y1-top,bottom-l->y1};
    for(int i=0;i<4;i++){
        if(p[i]==0){if(q[i]<0)return false;continue;}
        double t=q[i]/p[i];if(p[i]<0)a=fmax(a,t);else b=fmin(b,t);if(a>b)return false;
    }*out=(SvLine){l->x1+dx*a,l->y1+dy*a,l->x1+dx*b,l->y1+dy*b,l->id};return true;
}
static double sv_distance(SvLine*l,double x,double y){
    double dx=l->x2-l->x1,dy=l->y2-l->y1,mag=dx*dx+dy*dy;
    double t=mag?fmax(0,fmin(1,((x-l->x1)*dx+(y-l->y1)*dy)/mag)):0;
    return hypot(x-l->x1-t*dx,y-l->y1-t*dy);
}
static void sv_zoom_at(SvPage*p,double w,double h,double x,double y,double factor){
    double old,ox,oy;sv_transform(p,w,h,&old,&ox,&oy);
    double a=(x-ox)/old,b=(y-oy)/old;
    p->zoom=fmax(.01,fmin(100,p->zoom*factor));
    double now,nx,ny;sv_transform(p,w,h,&now,&nx,&ny);
    p->panx=fmax(-1e6,fmin(1e6,p->panx+x-nx-a*now));p->pany=fmax(-1e6,fmin(1e6,p->pany+y-ny-b*now));
}
static Value fn_sv_select(int argc,Value*argv){
    Sv*s=argc==2?sv_find(argv[0]):NULL;
    if(!s||!vt_integer(argv[1],-1,INT_MAX))return hajimu_bool(false);
    int id=(int)argv[1].number;SvPage*p=&s->pages[s->current];
    if(id<0){s->selected=-1;return hajimu_bool(true);}
    for(int i=0;i<p->n;i++)if(p->line[i].id==id){s->selected=id;return hajimu_bool(true);}
    return hajimu_bool(false);
}
static Value fn_sv_state(int argc,Value*argv){
    Sv*s=argc==1?sv_find(argv[0]):NULL;if(!s)return hajimu_null();
    SvPage*p=&s->pages[s->current];Value out=make_dict();
    dict_set(&out,"ページ",hajimu_number(s->current));dict_set(&out,"総ページ",hajimu_number(s->n));
    dict_set(&out,"倍率",hajimu_number(p->zoom));dict_set(&out,"X",hajimu_number(p->panx));dict_set(&out,"Y",hajimu_number(p->pany));
    dict_set(&out,"選択",hajimu_number(s->selected));dict_set(&out,"図面幅",hajimu_number(p->width));dict_set(&out,"図面高さ",hajimu_number(p->height));return out;
}
static Value fn_sv_snap(int argc,Value*argv){
    Sv*s=argc==4?sv_find(argv[0]):NULL;
    if(!s||!sv_coord(argv[1])||!sv_coord(argv[2])||!sv_coord(argv[3])||argv[3].number<=0)return hajimu_null();
    /* 端点へsnap。半径はモデル座標の単位。 */
    SvPage*p=&s->pages[s->current];double x=argv[1].number,y=argv[2].number,best=argv[3].number,bx=x,by=y;int id=-1;
    for(int i=0;i<p->n;i++){
        SvLine*l=&p->line[i];double d=hypot(x-l->x1,y-l->y1);
        if(d<best){best=d;bx=l->x1;by=l->y1;id=l->id;}
        d=hypot(x-l->x2,y-l->y2);if(d<best){best=d;bx=l->x2;by=l->y2;id=l->id;}
    }
    Value ret=hajimu_array();hajimu_array_push(&ret,hajimu_number(bx));hajimu_array_push(&ret,hajimu_number(by));hajimu_array_push(&ret,hajimu_number(id));return ret;
}
static Value fn_sv_draw(int argc,Value*argv){
    Sv*s=argc==3?sv_find(argv[0]):NULL;
    if(!s||!g_cur||!gui_scroll_name_valid(argv[1])||!vt_integer(argv[2],80,8192))return hajimu_bool(false);
    float x,y,w;gui_pos(&x,&y,&w);float h=(float)argv[2].number,cx=x,cy=y,cw=w,ch=h;
    if(w<=0)return hajimu_bool(false);
    bool visible=gui_visible_rect(&cx,&cy,&cw,&ch),active=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);
    bool focus=gui_nav_register(gui_hash(argv[1].string.data),x,y,w,h);
    GuiInput*in=&g_cur->in;SvPage*p=&s->pages[s->current];
    double mx=in->mx-x,my=in->my-y,scale,ox,oy;sv_transform(p,w,h,&scale,&ox,&oy);
    bool pointer=active&&visible&&gui_hit(in->mx,in->my,cx,cy,cw,ch);
    if(!active){s->drag=0;}
    if(s->drag&&active){
        if(in->down||in->released||in->mouse_middle){p->panx=fmax(-1e6,fmin(1e6,p->panx+mx-s->prevx));p->pany=fmax(-1e6,fmin(1e6,p->pany+my-s->prevy));}
        if(!in->down&&!in->mouse_middle)s->drag=0;
    }
    if(pointer&&in->scroll_y){sv_zoom_at(p,w,h,mx,my,pow(1.15,fmax(-10,fmin(10,in->scroll_y))));in->scroll_y=0;}
    if(focus&&active&&!g_cur->composition[0]&&!g_cur->focused){
        if(in->key_home){p->zoom=1;p->panx=p->pany=0;in->key_home=false;}
        if(in->key_left){p->panx+=20;in->key_left=false;}if(in->key_right){p->panx-=20;in->key_right=false;}
        if(in->key_up){p->pany+=20;in->key_up=false;}if(in->key_down){p->pany-=20;in->key_down=false;}
        p->panx=fmax(-1e6,fmin(1e6,p->panx));p->pany=fmax(-1e6,fmin(1e6,p->pany));
    }
    sv_transform(p,w,h,&scale,&ox,&oy);
    if(pointer&&(in->clicked||in->mouse_middle)&&!s->drag&&!(mx<64&&my<32)){
        if(in->mouse_middle){s->drag=1;}
        else{
            double best=6/scale,px=(mx-ox)/scale,py=(my-oy)/scale;s->selected=-1;
            if(px>=0&&px<=p->width&&py>=0&&py<=p->height)for(int i=0;i<p->n;i++){
                SvLine clipped;if(!sv_clip(&p->line[i],0,0,p->width,p->height,&clipped))continue;
                double d=sv_distance(&clipped,px,py);if(d<best){best=d;s->selected=clipped.id;}
            }
            if(s->selected<0)s->drag=1;
        }
    }
    s->prevx=mx;s->prevy=my;
    /* ズーム／リセットは通常キーでも操作可。AXではフィットへ戻す操作を公開。 */
    bool fit_press=collection_ax(collection_ax_id(gui_hash(argv[1].string.data),s->handle,s->current,0,6),
        "図面ビューを全体表示","現在の頁の表示倍率とパンをリセット",x,y,fminf(w,64),fminf(h,32),active);
    if(fit_press || (pointer&&in->clicked&&mx<64&&my<32)){s->drag=0;
        p->zoom=1;p->panx=p->pany=0;sv_transform(p,w,h,&scale,&ox,&oy);}
    if(visible){
        Hjpcontext*vg=g_cur->vg;hjpSave(vg);hjpIntersectScissor(vg,x,y,w,h);
        hjpBeginPath(vg);hjpRect(vg,x,y,w,h);hjpFillColor(vg,TH_WIDGET_BG);hjpFill(vg);
        hjpBeginPath(vg);hjpRect(vg,x+(float)ox,y+(float)oy,(float)(p->width*scale),(float)(p->height*scale));hjpFillColor(vg,hjpRGBA(250,250,247,255));hjpFill(vg);
        /* 狭い交差領域に絞る。float化される前の座標はdoubleのまま。 */
        double left=(cx-x-ox)/scale,right=(cx+cw-x-ox)/scale,top=(cy-y-oy)/scale,bottom=(cy+ch-y-oy)/scale;
        for(int i=0;i<p->n;i++){
            SvLine clipped,*l=&clipped;if(!sv_clip(&p->line[i],fmax(0,left),fmax(0,top),fmin(p->width,right),fmin(p->height,bottom),&clipped))continue;
            hjpBeginPath(vg);hjpMoveTo(vg,(float)(x+ox+scale*l->x1),(float)(y+oy+scale*l->y1));hjpLineTo(vg,(float)(x+ox+scale*l->x2),(float)(y+oy+scale*l->y2));
            hjpStrokeColor(vg,s->selected==l->id?hjpRGBA(20,95,215,255):hjpRGBA(30,32,36,255));hjpStrokeWidth(vg,s->selected==l->id?2.5f:1.f);hjpStroke(vg);
        }
        /* ミニマップは同じページ座標に現在の表示窓を重ねる。 */
        float mw=fminf(120,w*.25f),mh=fminf(86,h*.25f),mini=fminf(mw/(float)p->width,mh/(float)p->height);
        if(mw>40&&mh>25){
            float ax=x+w-mw-5,ay=y+h-mh-5;hjpBeginPath(vg);hjpRect(vg,ax,ay,mw,mh);hjpFillColor(vg,TH_BG);hjpFill(vg);
            hjpSave(vg);hjpIntersectScissor(vg,ax,ay,mw,mh);
            hjpBeginPath(vg);hjpRect(vg,ax,ay,(float)p->width*mini,(float)p->height*mini);hjpFillColor(vg,hjpRGBA(250,250,247,255));hjpFill(vg);
            float a=(float)fmax(0,left),b=(float)fmax(0,top),r=(float)fmin(p->width,right),bt=(float)fmin(p->height,bottom);
            if(r>a&&bt>b){hjpBeginPath(vg);hjpRect(vg,ax+a*mini,ay+b*mini,(r-a)*mini,(bt-b)*mini);hjpStrokeColor(vg,TH_ACCENT);hjpStrokeWidth(vg,2);hjpStroke(vg);}
            hjpRestore(vg);
        }
        hjpBeginPath(vg);hjpRoundedRect(vg,x+2,y+2,60,28,4);hjpFillColor(vg,TH_WIDGET_ACTIVE);hjpFill(vg);
        hjpFontFaceId(vg,g_cur->font_id);hjpFontSize(vg,13);hjpTextAlign(vg,HJP_ALIGN_CENTER|HJP_ALIGN_MIDDLE);
        hjpFillColor(vg,TH_TEXT);hjpText(vg,x+32,y+16,"全体表示",NULL);
        hjpRestore(vg);
    }
    g_cur->last=(GuiLastWidget){x,y,w,h,false};gui_advance(h);return hajimu_bool(true);
}
#endif
