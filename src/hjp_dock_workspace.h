#ifndef HJP_DOCK_WORKSPACE_H
#define HJP_DOCK_WORKSPACE_H
/* ネイティブの子領域へ実コンテンツを描くタブ式ドック。
 * データ配列をコピーし、モデルへの変更は行わず配置だけUndoできる。 */
enum { DK_SLOTS=4,DK_PANES=24,DK_HISTORY=32,DK_ZONES=5 };
enum { DK_CENTER,DK_LEFT,DK_RIGHT,DK_TOP,DK_BOTTOM };
typedef struct {float x,y,w,h;} DkRect;
typedef struct {char id[64],name[96];} DkPane;
typedef struct {int zone[DK_PANES],order[DK_PANES],active[DK_ZONES];bool visible[DK_PANES],pinned[DK_PANES];} DkState;
typedef struct {
    int handle,n,hist,pos,drag,drop,compact_active;float sx,sy;bool compact,moving;
    DkPane pane[DK_PANES];DkState state,history[DK_HISTORY+1];
    DkRect rect[DK_ZONES];int selected[DK_ZONES];
} Dk;
static Dk dk_pool[DK_SLOTS];static int dk_serial;
static const char*dk_zone_name[DK_ZONES]={"中央","左","右","上","下"};
static int dk_zone(Value v){
    if(!vt_text(v,15))return -1;
    for(int i=0;i<DK_ZONES;i++)if(!strcmp(v.string.data,dk_zone_name[i]))return i;
    return -1;
}
static Dk*dk_find(Value v){if(!vt_integer(v,1,INT_MAX))return NULL;for(int i=0;i<DK_SLOTS;i++)if(dk_pool[i].handle==(int)v.number)return &dk_pool[i];return NULL;}
static int dk_id(Dk*d,Value v){if(!vt_text(v,63))return -1;for(int i=0;i<d->n;i++)if(!strcmp(v.string.data,d->pane[i].id))return i;return -1;}
static bool dk_equal(DkState*a,DkState*b,int n){
    for(int i=0;i<n;i++)if(a->zone[i]!=b->zone[i]||a->order[i]!=b->order[i]||a->visible[i]!=b->visible[i]||a->pinned[i]!=b->pinned[i])return false;
    return !memcmp(a->active,b->active,sizeof(a->active));
}
static void dk_record(Dk*d,DkState next){
    if(dk_equal(&next,&d->state,d->n))return;
    d->hist=d->pos;if(d->hist==DK_HISTORY){memmove(d->history,d->history+1,DK_HISTORY*sizeof(DkState));d->hist--;}
    d->history[++d->hist]=next;d->pos=d->hist;d->state=next;
}
static void dk_normalize(Dk*d,DkState*s){
    for(int z=0;z<DK_ZONES;z++){
        int a=s->active[z];
        if(a>=0&&a<d->n&&s->zone[a]==z&&s->visible[a])continue;
        s->active[z]=-1;for(int j=0;j<d->n;j++){int i=s->order[j];if(s->zone[i]==z&&s->visible[i]){s->active[z]=i;break;}}
    }
}
static Value fn_dock_create(int argc,Value*argv){
    if(argc!=1||argv[0].type!=VALUE_ARRAY||argv[0].array.length<1||argv[0].array.length>DK_PANES||dk_serial==INT_MAX)return hajimu_number(-1);
    Dk*d=NULL;for(int i=0;i<DK_SLOTS&&!d;i++)if(!dk_pool[i].handle)d=&dk_pool[i];if(!d)return hajimu_number(-1);
    memset(d,0,sizeof(*d));d->drag=d->drop=d->compact_active=-1;
    for(int z=0;z<DK_ZONES;z++)d->state.active[z]=-1;
    for(int i=0;i<argv[0].array.length;i++){
        Value row=argv[0].array.elements[i],id=gui_dict_lookup(row,"ID"),name=gui_dict_lookup(row,"名前"),vis=gui_dict_lookup(row,"表示"),pin=gui_dict_lookup(row,"固定");int zone=dk_zone(gui_dict_lookup(row,"位置"));
        if(!vt_text(id,63)||!*id.string.data||!vt_text(name,95)||!*name.string.data||dk_id(d,id)>=0||
            zone<0||(vis.type!=VALUE_NULL&&vis.type!=VALUE_BOOL)||(pin.type!=VALUE_NULL&&pin.type!=VALUE_BOOL))return hajimu_number(-1);
        snprintf(d->pane[i].id,64,"%s",id.string.data);snprintf(d->pane[i].name,96,"%s",name.string.data);
        d->state.zone[i]=zone;d->state.visible[i]=vis.type==VALUE_NULL||vis.boolean;d->state.pinned[i]=pin.type==VALUE_BOOL&&pin.boolean;d->state.order[i]=i;d->n++;
    }dk_normalize(d,&d->state);d->history[0]=d->state;d->handle=++dk_serial;return hajimu_number(d->handle);
}
static Value fn_dock_release(int argc,Value*argv){
    Dk*d=argc==1?dk_find(argv[0]):NULL;if(!d||(g_cur&&g_cur->dock_handle==d->handle))return hajimu_bool(false);
    memset(d,0,sizeof(*d));return hajimu_bool(true);
}
static Value fn_dock_set(int argc,Value*argv){
    Dk*d=argc==5?dk_find(argv[0]):NULL;int i=d?dk_id(d,argv[1]):-1,z=argc==5?dk_zone(argv[2]):-1;
    if(!d||i<0||z<0||argv[3].type!=VALUE_BOOL||argv[4].type!=VALUE_BOOL||(g_cur&&g_cur->dock_handle==d->handle))return hajimu_bool(false);
    DkState s=d->state;s.zone[i]=z;s.visible[i]=argv[3].boolean;s.pinned[i]=argv[4].boolean;dk_normalize(d,&s);dk_record(d,s);return hajimu_bool(true);
}
static Value fn_dock_state(int argc,Value*argv){
    Dk*d=argc==1?dk_find(argv[0]):NULL;if(!d)return hajimu_null();
    Value rows=hajimu_array();for(int j=0;j<d->n;j++){
        int i=d->state.order[j],z=d->state.zone[i];Value a=make_dict();
        dict_set(&a,"ID",hajimu_string(d->pane[i].id));dict_set(&a,"名前",hajimu_string(d->pane[i].name));dict_set(&a,"位置",hajimu_string(dk_zone_name[z]));
        dict_set(&a,"表示",hajimu_bool(d->state.visible[i]));dict_set(&a,"固定",hajimu_bool(d->state.pinned[i]));dict_set(&a,"選択",hajimu_bool(d->state.active[z]==i));hajimu_array_push(&rows,a);
    }return rows;
}
static Value fn_dock_apply(int argc,Value*argv){
    Dk*d=argc==2?dk_find(argv[0]):NULL;
    if(!d||argv[1].type!=VALUE_ARRAY||argv[1].array.length!=d->n||(g_cur&&g_cur->dock_handle==d->handle))return hajimu_bool(false);
    DkState s={0};bool seen[DK_PANES]={0};for(int z=0;z<DK_ZONES;z++)s.active[z]=-1;
    for(int j=0;j<d->n;j++){
        Value a=argv[1].array.elements[j],vis=gui_dict_lookup(a,"表示"),pin=gui_dict_lookup(a,"固定"),active=gui_dict_lookup(a,"選択");
        int i=dk_id(d,gui_dict_lookup(a,"ID")),z=dk_zone(gui_dict_lookup(a,"位置"));
        if(i<0||z<0||seen[i]||vis.type!=VALUE_BOOL||pin.type!=VALUE_BOOL||(active.type!=VALUE_NULL&&active.type!=VALUE_BOOL))return hajimu_bool(false);
        seen[i]=true;s.zone[i]=z;s.order[j]=i;s.visible[i]=vis.boolean;s.pinned[i]=pin.boolean;
        if(active.type==VALUE_BOOL&&active.boolean){if(s.active[z]>=0||!vis.boolean)return hajimu_bool(false);s.active[z]=i;}
    }dk_normalize(d,&s);dk_record(d,s);return hajimu_bool(true);
}
static Value fn_dock_undo(int argc,Value*argv){
    Dk*d=argc==2?dk_find(argv[0]):NULL;
    if(!d||argv[1].type!=VALUE_BOOL||(g_cur&&g_cur->dock_handle==d->handle))return hajimu_bool(false);
    bool redo=argv[1].boolean;if((redo&&d->pos==d->hist)||(!redo&&!d->pos))return hajimu_bool(false);
    d->pos+=redo?1:-1;d->state=d->history[d->pos];return hajimu_bool(true);
}
static bool dk_hit(DkRect r,float x,float y){return r.w>0&&r.h>0&&gui_hit(x,y,r.x,r.y,r.w,r.h);}
static bool dk_exists(Dk*d,int z){for(int i=0;i<d->n;i++)if(d->state.visible[i]&&d->state.zone[i]==z)return true;return false;}
static void dk_layout(Dk*d,DkRect outer){
    memset(d->rect,0,sizeof(d->rect));d->compact=outer.w<440||outer.h<300;
    if(d->compact){d->rect[DK_CENTER]=outer;return;}
    float top=dk_exists(d,DK_TOP)?fminf(140,outer.h*.28f):0,bottom=dk_exists(d,DK_BOTTOM)?fminf(140,outer.h*.28f):0;
    float left=dk_exists(d,DK_LEFT)?fminf(220,outer.w*.25f):0,right=dk_exists(d,DK_RIGHT)?fminf(220,outer.w*.25f):0;
    d->rect[DK_TOP]=(DkRect){outer.x,outer.y,outer.w,top};d->rect[DK_BOTTOM]=(DkRect){outer.x,outer.y+outer.h-bottom,outer.w,bottom};
    d->rect[DK_LEFT]=(DkRect){outer.x,outer.y+top,left,outer.h-top-bottom};
    d->rect[DK_RIGHT]=(DkRect){outer.x+outer.w-right,outer.y+top,right,outer.h-top-bottom};
    d->rect[DK_CENTER]=(DkRect){outer.x+left,outer.y+top,outer.w-left-right,outer.h-top-bottom};
}
static int dk_group(Dk*d,int pane){return d->compact?DK_CENTER:d->state.zone[pane];}
static int dk_tabs(Dk*d,int z,int*list){
    int n=0;for(int j=0;j<d->n;j++){int i=d->state.order[j];if(d->state.visible[i]&&dk_group(d,i)==z)list[n++]=i;}
    return n;
}
static float dk_header_h(void){return GUI_WIDGET_H;}
static int dk_target(Dk*d,DkRect outer,float x,float y){
    if(!dk_hit(outer,x,y))return -1;
    if(d->compact)return DK_CENTER;
    float u=(x-outer.x)/outer.w,v=(y-outer.y)/outer.h;
    if(v<.15)return DK_TOP;if(v>.85)return DK_BOTTOM;
    if(u<.18)return DK_LEFT;if(u>.82)return DK_RIGHT;return DK_CENTER;
}
static Value fn_dock_start(int argc,Value*argv){
    Dk*d=argc==3?dk_find(argv[0]):NULL;
    if(!g_cur||!d||g_cur->dock_handle||!gui_scroll_name_valid(argv[1])||!vt_integer(argv[2],100,8192))return hajimu_bool(false);
    float x,y,w;gui_pos(&x,&y,&w);float h=(float)argv[2].number;
    if(w<=0)return hajimu_bool(false);
    DkRect outer={x,y,w,h};dk_layout(d,outer);
    float cx=x,cy=y,cw=w,ch=h;bool visible=gui_visible_rect(&cx,&cy,&cw,&ch);
    GuiInput*in=&g_cur->in;bool enabled=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);
    bool pointer=visible&&enabled&&gui_hit(in->mx,in->my,cx,cy,cw,ch);
    if(!enabled||in->last_key==HJPK_ESCAPE||(d->drag>=0&&(d->state.pinned[d->drag]||!d->state.visible[d->drag]))){d->drag=d->drop=-1;d->moving=false;}
    if(d->drag>=0){
        if(hypotf(in->mx-d->sx,in->my-d->sy)>8)d->moving=true;
        d->drop=pointer?dk_target(d,outer,in->mx,in->my):-1;
        if(in->released){
            if(d->moving&&d->drop>=0){
                DkState s=d->state;int i=d->drag;
                if(!d->compact)s.zone[i]=d->drop;
                int to=-1;
                // タブの上に落とした場合はそのタブの位置へ移動。
                for(int z=0;z<DK_ZONES;z++)if(dk_hit(d->rect[z],in->mx,in->my)&&in->my<d->rect[z].y+dk_header_h()){
                    int list[DK_PANES],n=dk_tabs(d,z,list);if(n){int k=(int)((in->mx-d->rect[z].x)/d->rect[z].w*n);if(k>=0&&k<n){to=list[k];if(!d->compact)s.zone[i]=d->state.zone[to];}}break;
                }
                if(to>=0&&to!=i){int a=0,b=0;for(int j=0;j<d->n;j++){if(s.order[j]==i)a=j;if(s.order[j]==to)b=j;}
                    if(a<b)memmove(s.order+a,s.order+a+1,(b-a)*sizeof(int));if(a>b)memmove(s.order+b+1,s.order+b,(a-b)*sizeof(int));s.order[b]=i;}
                s.active[s.zone[i]]=i;dk_normalize(d,&s);dk_record(d,s);dk_layout(d,outer);
            }
            d->drag=d->drop=-1;d->moving=false;in->released=false;
        }else if(!in->down&&!in->clicked){d->drag=d->drop=-1;d->moving=false;}
    }
    Hjpcontext*vg=g_cur->vg;float hh=dk_header_h();
    for(int z=0;z<DK_ZONES;z++){
        int tabs[DK_PANES],n=dk_tabs(d,z,tabs);DkRect r=d->rect[z];d->selected[z]=-1;
        if(!n||r.w<=0||r.h<=hh)continue;
        if(d->compact){int a=d->compact_active>=0?d->compact_active:d->state.active[DK_CENTER];for(int j=0;j<n;j++)if(tabs[j]==a)d->selected[z]=a;}
        else d->selected[z]=d->state.active[z];
        if(d->selected[z]<0)d->selected[z]=tabs[0];
        float tw=r.w/n;
        hjpSave(vg);hjpIntersectScissor(vg,r.x,r.y,r.w,r.h);
        hjpBeginPath(vg);hjpRect(vg,r.x,r.y,r.w,r.h);hjpFillColor(vg,TH_WIDGET_BG);hjpFill(vg);
        hjpStrokeColor(vg,TH_BORDER);hjpStrokeWidth(vg,1);hjpStroke(vg);
        for(int j=0;j<n;j++){
            int i=tabs[j];float tx=r.x+j*tw;
            uint32_t id=collection_ax_id(gui_hash(argv[1].string.data),d->handle,i,0,8);
            bool hover=pointer&&gui_hit(in->mx,in->my,tx,r.y,tw,hh);
            bool nav=gui_nav_register(id,tx,r.y,tw,hh);
            bool ax=collection_ax(id,d->pane[i].name,d->state.pinned[i]?"固定タブ":"移動可能タブ",tx,r.y,tw,hh,enabled);
            bool key=enabled&&nav&&in->key_return&&!g_cur->composition[0];
            if(ax||key||(hover&&in->clicked)){
                d->selected[z]=i;d->state.active[d->state.zone[i]]=i;
                /* コンパクト時は選択だけを中央で保持。保存時のドック方向は変更しない。 */
                if(d->compact)d->compact_active=i;
                if(hover&&in->clicked&&!d->state.pinned[i]){d->drag=i;d->sx=in->mx;d->sy=in->my;d->moving=false;}
                in->clicked=false;if(key)in->key_return=false;
            }
            hjpBeginPath(vg);hjpRect(vg,tx,r.y,tw,hh);hjpFillColor(vg,d->selected[z]==i?TH_ACCENT:hover?TH_WIDGET_HOVER:TH_WIDGET_ACTIVE);hjpFill(vg);
            hjpSave(vg);hjpIntersectScissor(vg,tx,r.y,tw,hh);hjpFontFaceId(vg,g_cur->font_id);hjpFontSize(vg,13);
            hjpTextAlign(vg,HJP_ALIGN_LEFT|HJP_ALIGN_MIDDLE);hjpFillColor(vg,d->selected[z]==i?TH_CHECK:TH_TEXT);
            hjpText(vg,tx+5,r.y+hh*.5f,d->pane[i].name,NULL);hjpRestore(vg);
        }hjpRestore(vg);
    }
    g_cur->dock_handle=d->handle;g_cur->dock_slot=-1;g_cur->dock_outer_layout=g_cur->lay;g_cur->dock_outer_scope=g_cur->layout_scope_depth;
    g_cur->dock_x=x;g_cur->dock_y=y;g_cur->dock_w=w;g_cur->dock_h=h;g_cur->layout_scope_depth++;
    return hajimu_bool(true);
}
static Value fn_dock_child_start(int argc,Value*argv){
    Dk*d=argc==2?dk_find(argv[0]):NULL;int i=d?dk_id(d,argv[1]):-1;
    if(!g_cur||!d||i<0||g_cur->dock_handle!=d->handle||g_cur->dock_slot>=0||!d->state.visible[i])return hajimu_bool(false);
    int z=dk_group(d,i);if(d->selected[z]!=i)return hajimu_bool(false);
    DkRect r=d->rect[z];float hh=dk_header_h();
    if(r.w<=0||r.h<=hh+1)return hajimu_bool(false);
    int slot=0;while(slot<GUI_MAX_SCROLL&&g_scrolls[slot].active)slot++;
    if(slot==GUI_MAX_SCROLL)return hajimu_bool(false);
    GuiLayout outer=g_cur->lay;g_cur->lay=(GuiLayout){.x=r.x-GUI_PADDING,.y=r.y+hh,.w=r.w+2*GUI_PADDING};
    char id[120];snprintf(id,sizeof(id),"dock %d %s",d->handle,d->pane[i].id);
    Value a[]={hajimu_string(id),hajimu_number(r.w),hajimu_number(r.h-hh),hajimu_bool(false)};
    bool started=fn_child_begin(4,a).boolean;free(a[0].string.data);
    if(!started)g_cur->lay=outer;else g_cur->dock_slot=slot;
    return hajimu_bool(started);
}
static Value fn_dock_child_end(int argc,Value*argv){
    Dk*d=argc==1?dk_find(argv[0]):NULL;
    if(!g_cur||!d||g_cur->dock_handle!=d->handle||g_cur->dock_slot<0||!g_scrolls[g_cur->dock_slot].active)return hajimu_bool(false);
    for(int i=g_cur->dock_slot+1;i<GUI_MAX_SCROLL;i++)if(g_scrolls[i].active)return hajimu_bool(false);
    fn_child_end(0,NULL);g_cur->dock_slot=-1;return hajimu_bool(true);
}
static Value fn_dock_end(int argc,Value*argv){
    Dk*d=argc==1?dk_find(argv[0]):NULL;
    if(!g_cur||!d||g_cur->dock_handle!=d->handle||g_cur->dock_slot>=0)return hajimu_bool(false);
    if(d->moving&&d->drop>=0){
        DkRect r=d->rect[d->drop];float x=g_cur->dock_x,y=g_cur->dock_y,w=g_cur->dock_w,h=g_cur->dock_h;
        if(r.w<=0||r.h<=0) {
            if(d->drop==DK_LEFT)r=(DkRect){x,y,w*.25f,h};
            else if(d->drop==DK_RIGHT)r=(DkRect){x+w*.75f,y,w*.25f,h};
            else if(d->drop==DK_TOP)r=(DkRect){x,y,w,h*.25f};
            else if(d->drop==DK_BOTTOM)r=(DkRect){x,y+h*.75f,w,h*.25f};
        }
        Hjpcontext*vg=g_cur->vg;hjpSave(vg);hjpIntersectScissor(vg,x,y,w,h);
        hjpBeginPath(vg);hjpRect(vg,r.x,r.y,r.w,r.h);hjpFillColor(vg,hjpRGBA(40,130,240,70));hjpFill(vg);hjpStrokeColor(vg,TH_ACCENT);hjpStrokeWidth(vg,2);hjpStroke(vg);hjpRestore(vg);
    }
    g_cur->lay=g_cur->dock_outer_layout;g_cur->layout_scope_depth=g_cur->dock_outer_scope;
    g_cur->last=(GuiLastWidget){g_cur->dock_x,g_cur->dock_y,g_cur->dock_w,g_cur->dock_h,false};
    gui_advance(g_cur->dock_h);g_cur->dock_handle=0;return hajimu_bool(true);
}
#endif
