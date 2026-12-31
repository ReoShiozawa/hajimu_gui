#ifndef HJP_KEYFRAMES_H
#define HJP_KEYFRAMES_H
/* 数値トラックの時間軸。外部モデルは変更せず、評価結果を返す。
 * 同時刻のキーの更新は置換、線形補間とステップ補間を区別する。 */
enum { KF_SLOTS=4,KF_TRACKS=32,KF_KEYS=1024,KF_UNDO=128 };
typedef struct {double time,value;} KfKey;
typedef struct {char name[96];bool step;int count;KfKey keys[KF_KEYS];} KfTrack;
typedef struct {int track;bool before,after;KfKey old,new;} KfOp;
typedef struct {int handle,count,pos,history;double duration,time;bool drag;KfTrack track[KF_TRACKS];KfOp op[KF_UNDO];} Kf;
static Kf kf_pool[KF_SLOTS];static int kf_serial;
static Kf*kf_find(Value v){if(!vt_integer(v,1,INT_MAX))return NULL;for(int i=0;i<KF_SLOTS;i++)if(kf_pool[i].handle==(int)v.number)return &kf_pool[i];return NULL;}
static bool kf_num(Value v,double max){return v.type==VALUE_NUMBER&&isfinite(v.number)&&fabs(v.number)<=max;}
static int kf_lower(KfTrack*t,double time){int l=0,r=t->count;while(l<r){int m=l+(r-l)/2;if(t->keys[m].time<time)l=m+1;else r=m;}return l;}
static bool kf_put(KfTrack*t,KfKey k,bool set){
    int i=kf_lower(t,k.time);bool existing=i<t->count&&t->keys[i].time==k.time;
    if(set){
        if(!existing){
            if(t->count==KF_KEYS)return false;
            memmove(t->keys+i+1,t->keys+i,(t->count-i)*sizeof(KfKey));t->count++;
        }t->keys[i]=k;
    }else{if(!existing||t->count==1)return false;memmove(t->keys+i,t->keys+i+1,(--t->count-i)*sizeof(KfKey));}
    return true;
}
static double kf_eval(KfTrack*t,double time){
    int i=kf_lower(t,time);if(i==0)return t->keys[0].value;
    if(i==t->count)return t->keys[i-1].value;
    if(t->keys[i].time==time)return t->keys[i].value;
    KfKey a=t->keys[i-1],b=t->keys[i];if(t->step)return a.value;
    double f=(time-a.time)/(b.time-a.time);
    return (1-f)*a.value+f*b.value;
}
static Value fn_kf_create(int argc,Value*argv){
    if(argc!=2||!kf_num(argv[0],1e9)||argv[0].number<=0||argv[1].type!=VALUE_ARRAY||
       argv[1].array.length<1||argv[1].array.length>KF_TRACKS||kf_serial==INT_MAX)return hajimu_number(-1);
    Kf*k=NULL;for(int i=0;i<KF_SLOTS&&!k;i++)if(!kf_pool[i].handle)k=&kf_pool[i];if(!k)return hajimu_number(-1);
    memset(k,0,sizeof(*k));k->duration=argv[0].number;k->count=argv[1].array.length;
    for(int i=0;i<k->count;i++){
        KfTrack*t=&k->track[i];Value d=argv[1].array.elements[i],name=gui_dict_lookup(d,"名前"),mode=gui_dict_lookup(d,"補間"),keys=gui_dict_lookup(d,"キー");
        if(!vt_text(name,95)||!*name.string.data||!vt_text(mode,16)||keys.type!=VALUE_ARRAY||keys.array.length<1||keys.array.length>KF_KEYS)return hajimu_number(-1);
        if(strcmp(mode.string.data,"線形")&&strcmp(mode.string.data,"ステップ"))return hajimu_number(-1);
        snprintf(t->name,sizeof(t->name),"%s",name.string.data);t->step=!strcmp(mode.string.data,"ステップ");
        for(int j=0;j<i;j++)if(!strcmp(t->name,k->track[j].name))return hajimu_number(-1);
        for(int j=0;j<keys.array.length;j++){
            Value q=keys.array.elements[j];if(q.type!=VALUE_ARRAY||q.array.length!=2||
              !kf_num(q.array.elements[0],k->duration)||q.array.elements[0].number<0||!kf_num(q.array.elements[1],1e12))return hajimu_number(-1);
            KfKey a={q.array.elements[0].number,q.array.elements[1].number};if(j&&a.time<=t->keys[j-1].time)return hajimu_number(-1);
            t->keys[t->count++]=a;
        }
    }k->handle=++kf_serial;return hajimu_number(k->handle);
}
static Value fn_kf_release(int argc,Value*argv){Kf*k=argc==1?kf_find(argv[0]):NULL;if(!k)return hajimu_bool(false);memset(k,0,sizeof(*k));return hajimu_bool(true);}
static Value fn_kf_set(int argc,Value*argv){
    Kf*k=argc==4?kf_find(argv[0]):NULL;
    if(!k||!vt_integer(argv[1],0,k->count-1)||!kf_num(argv[2],k->duration)||argv[2].number<0||
       (argv[3].type!=VALUE_NULL&&!kf_num(argv[3],1e12)))return hajimu_bool(false);
    int idx=(int)argv[1].number;KfTrack*t=&k->track[idx];KfKey key={argv[2].number,argv[3].type==VALUE_NULL?0:argv[3].number};
    int i=kf_lower(t,key.time);bool have=i<t->count&&t->keys[i].time==key.time,set=argv[3].type!=VALUE_NULL;
    KfOp op={.track=idx,.before=have,.after=set,.old=have?t->keys[i]:key,.new=key};
    if(!kf_put(t,key,set))return hajimu_bool(false);
    k->history=k->pos;if(k->history==KF_UNDO){memmove(k->op,k->op+1,(KF_UNDO-1)*sizeof(KfOp));k->history--;}
    k->op[k->history++]=op;k->pos=k->history;return hajimu_bool(true);
}
static Value fn_kf_undo(int argc,Value*argv){
    Kf*k=argc==2?kf_find(argv[0]):NULL;
    if(!k||argv[1].type!=VALUE_BOOL)return hajimu_bool(false);
    bool redo=argv[1].boolean;
    if((redo&&k->pos==k->history)||(!redo&&!k->pos))return hajimu_bool(false);
    KfOp op=k->op[redo?k->pos:k->pos-1];
    if(!kf_put(&k->track[op.track],redo?op.new:op.old,redo?op.after:op.before))return hajimu_bool(false);
    k->pos+=redo?1:-1;return hajimu_bool(true);
}
static Value fn_kf_seek(int argc,Value*argv){
    Kf*k=argc==2?kf_find(argv[0]):NULL;
    if(!k||!kf_num(argv[1],k->duration)||argv[1].number<0)return hajimu_bool(false);
    k->time=argv[1].number;return hajimu_bool(true);
}
static Value fn_kf_step(int argc,Value*argv){
    Kf*k=argc==3?kf_find(argv[0]):NULL;
    if(!k||!kf_num(argv[1],1e9)||argv[2].type!=VALUE_BOOL)return hajimu_bool(false);
    double next=k->time+argv[1].number;
    if(argv[2].boolean){next=fmod(next,k->duration);if(next<0)next+=k->duration;}
    else next=fmax(0,fmin(k->duration,next));k->time=next;return hajimu_bool(true);
}
/* フレームごとの評価は全キーを返さず、各トラックを二分探索する。 */
static Value fn_kf_values(int argc,Value*argv){
    Kf*k=argc==1?kf_find(argv[0]):NULL;if(!k)return hajimu_null();
    Value d=make_dict(),values=make_dict();
    for(int i=0;i<k->count;i++)dict_set(&values,k->track[i].name,hajimu_number(kf_eval(&k->track[i],k->time)));
    dict_set(&d,"時刻",hajimu_number(k->time));dict_set(&d,"値",values);return d;
}
static Value fn_kf_state(int argc,Value*argv){
    Kf*k=argc==1?kf_find(argv[0]):NULL;if(!k)return hajimu_null();
    Value d=make_dict(),values=make_dict(),tracks=hajimu_array();
    for(int i=0;i<k->count;i++){
        KfTrack*t=&k->track[i];dict_set(&values,t->name,hajimu_number(kf_eval(t,k->time)));
        Value a=hajimu_array();
        for(int j=0;j<t->count;j++){Value q=hajimu_array();hajimu_array_push(&q,hajimu_number(t->keys[j].time));hajimu_array_push(&q,hajimu_number(t->keys[j].value));hajimu_array_push(&a,q);}
        hajimu_array_push(&tracks,a);
    }
    dict_set(&d,"時刻",hajimu_number(k->time));dict_set(&d,"期間",hajimu_number(k->duration));dict_set(&d,"値",values);
    dict_set(&d,"キー",tracks);dict_set(&d,"取消",hajimu_bool(k->pos>0));dict_set(&d,"再実行",hajimu_bool(k->pos<k->history));return d;
}
static Value fn_kf_draw(int argc,Value*argv){
    Kf*k=argc==2?kf_find(argv[0]):NULL;
    if(!g_cur||!k||!gui_scroll_name_valid(argv[1]))return hajimu_bool(false);
    float x,y,w;gui_pos(&x,&y,&w);float h=32+k->count*28,label=fminf(150,w*.35f),span=w-label;
    if(span<1)return hajimu_bool(false);
    float cx=x,cy=y,cw=w,ch=h;bool visible=gui_visible_rect(&cx,&cy,&cw,&ch);
    bool focus=gui_nav_register(gui_hash(argv[1].string.data),x,y,w,h);
    bool active=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);GuiInput*in=&g_cur->in;
    if(!active)k->drag=false;
    if(active&&visible&&in->clicked&&gui_hit(in->mx,in->my,cx,cy,cw,ch)&&in->mx>=x+label)k->drag=true;
    if(k->drag){if(in->down||in->released||in->clicked)k->time=fmax(0,fmin(k->duration,(in->mx-x-label)/span*k->duration));if(in->released||!in->down)k->drag=false;}
    if(focus&&active&&!g_cur->composition[0]&&!g_cur->focused){
        if(in->key_left||in->key_right){k->time=fmax(0,fmin(k->duration,k->time+(in->key_right?1:-1)*k->duration/100));in->key_left=in->key_right=false;}
        if(in->key_home){k->time=0;in->key_home=false;}if(in->key_end){k->time=k->duration;in->key_end=false;}
    }
    if(visible){
        Hjpcontext*vg=g_cur->vg;hjpSave(vg);hjpIntersectScissor(vg,x,y,w,h);
        hjpBeginPath(vg);hjpRect(vg,x,y,w,h);hjpFillColor(vg,TH_WIDGET_BG);hjpFill(vg);
        hjpFontFaceId(vg,g_cur->font_id);hjpFontSize(vg,12);hjpTextAlign(vg,HJP_ALIGN_LEFT|HJP_ALIGN_MIDDLE);
        for(int tick=0;tick<=10;tick++){float px=x+label+span*tick/10;
            hjpBeginPath(vg);hjpMoveTo(vg,px,y);hjpLineTo(vg,px,y+h);hjpStrokeColor(vg,TH_BORDER);hjpStrokeWidth(vg,1);hjpStroke(vg);
            if(tick%2==0){char txt[40];snprintf(txt,sizeof(txt),"%.3g",k->duration*tick/10);hjpFillColor(vg,TH_TEXT);hjpText(vg,px+2,y+13,txt,NULL);}
        }
        for(int i=0;i<k->count;i++){
            float yy=y+32+i*28;if(yy+28<cy||yy>cy+ch)continue;
            KfTrack*t=&k->track[i];hjpSave(vg);hjpIntersectScissor(vg,x,yy,label,28);hjpFillColor(vg,TH_TEXT);hjpText(vg,x+5,yy+14,t->name,NULL);hjpRestore(vg);
            for(int j=0;j<t->count;j++){float px=x+label+span*(float)(t->keys[j].time/k->duration);
                hjpBeginPath(vg);hjpMoveTo(vg,px,yy+8);hjpLineTo(vg,px+5,yy+14);hjpLineTo(vg,px,yy+20);hjpLineTo(vg,px-5,yy+14);hjpClosePath(vg);hjpFillColor(vg,TH_TEXT);hjpFill(vg);}
        }
        float px=x+label+span*(float)(k->time/k->duration);hjpBeginPath(vg);hjpMoveTo(vg,px,y);hjpLineTo(vg,px,y+h);hjpStrokeColor(vg,TH_ACCENT);hjpStrokeWidth(vg,2);hjpStroke(vg);hjpRestore(vg);
    }
    g_cur->last=(GuiLastWidget){x,y,w,h,false};gui_advance(h);return hajimu_bool(true);
}
#endif
