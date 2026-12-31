#ifndef HJP_NODE_GRAPH_H
#define HJP_NODE_GRAPH_H
/* 表示用の編集グラフ。計算式やCAD本体は実行しない。接続型・循環・入力重複を
 * 変更前に検査し、公開データの所有権は呼び出し元と分離する。 */
enum { NG_SLOTS=4,NG_NODES=256,NG_LINKS=1024,NG_PORTS=8,NG_HISTORY=128 };
typedef struct { char label[64],type[32]; } NgPort;
typedef struct {char label[96];float x,y;int ni,no;NgPort input[NG_PORTS],output[NG_PORTS];} NgNode;
typedef struct {int from,out,to,in;} NgEdge;
typedef struct {int kind,node;float before_x,before_y,after_x,after_y;NgEdge e;} NgOp;
typedef struct {
    int handle,n,edges,history,pos,drag,src,port;NgNode node[NG_NODES];NgEdge edge[NG_LINKS];NgOp op[NG_HISTORY];
    float grab_x,grab_y,preview_x,preview_y;
    const char*error;
} NgGraph;
static NgGraph ng_pool[NG_SLOTS];static int ng_serial;
static NgGraph*ng_find(Value v){
    if(!vt_integer(v,1,INT_MAX))return NULL;
    for(int i=0;i<NG_SLOTS;i++)if(ng_pool[i].handle==(int)v.number)return &ng_pool[i];
    return NULL;
}
static bool ng_coordinate(Value v){return v.type==VALUE_NUMBER&&isfinite(v.number)&&fabs(v.number)<=100000;}
static bool ng_ports(Value list,NgPort*ports,int*count){
    if(list.type!=VALUE_ARRAY||list.array.length<0||list.array.length>NG_PORTS)return false;
    *count=list.array.length;
    for(int i=0;i<*count;i++){
        Value a=gui_dict_lookup(list.array.elements[i],"名前"),b=gui_dict_lookup(list.array.elements[i],"型");
        if(!vt_text(a,63)||!*a.string.data||!vt_text(b,31)||!*b.string.data)return false;
        snprintf(ports[i].label,64,"%s",a.string.data);snprintf(ports[i].type,32,"%s",b.string.data);
    }return true;
}
static bool ng_valid_edge(NgGraph*g,NgEdge e){
    if(e.from<0||e.from>=g->n||e.to<0||e.to>=g->n||
       e.out<0||e.out>=g->node[e.from].no||e.in<0||e.in>=g->node[e.to].ni){g->error="存在しないポート";return false;}
    if(strcmp(g->node[e.from].output[e.out].type,g->node[e.to].input[e.in].type)){g->error="接続型が異なります";return false;}
    if(g->edges==NG_LINKS){g->error="リンク上限";return false;}
    for(int i=0;i<g->edges;i++)if(g->edge[i].to==e.to&&g->edge[i].in==e.in){g->error="入力ポートは接続済み";return false;}
    /* e.toからe.fromへ到達すると閉路になる。最大256ノードの非再帰探索。 */
    bool seen[NG_NODES]={0};int queue[NG_NODES],r=0,w=0;queue[w++]=e.to;seen[e.to]=true;
    while(r<w){int a=queue[r++];if(a==e.from){g->error="循環する接続";return false;}
        for(int k=0;k<g->edges;k++)if(g->edge[k].from==a&&!seen[g->edge[k].to]){int b=g->edge[k].to;seen[b]=true;queue[w++]=b;}}
    return true;
}
static bool ng_equal(NgEdge a,NgEdge b){return a.from==b.from&&a.out==b.out&&a.to==b.to&&a.in==b.in;}
static bool ng_remove(NgGraph*g,NgEdge e){
    for(int i=0;i<g->edges;i++)if(ng_equal(g->edge[i],e)){
        memmove(g->edge+i,g->edge+i+1,(g->edges-i-1)*sizeof(g->edge[0]));g->edges--;return true;
    }return false;
}
static void ng_record(NgGraph*g,NgOp op){
    g->history=g->pos;
    if(g->history==NG_HISTORY){memmove(g->op,g->op+1,(NG_HISTORY-1)*sizeof(NgOp));g->history--;}
    g->op[g->history++]=op;g->pos=g->history;
}
static bool ng_link(NgGraph*g,NgEdge e,bool add){
    if(add){if(!ng_valid_edge(g,e))return false;g->edge[g->edges++]=e;}
    else if(!ng_remove(g,e)){g->error="接続がありません";return false;}
    ng_record(g,(NgOp){.kind=add?1:2,.e=e});g->error=NULL;return true;
}
static bool ng_move(NgGraph*g,int i,float x,float y){
    NgNode*n=&g->node[i];if(n->x==x&&n->y==y)return true;
    ng_record(g,(NgOp){.kind=3,.node=i,.before_x=n->x,.before_y=n->y,.after_x=x,.after_y=y});n->x=x;n->y=y;g->error=NULL;return true;
}
static bool ng_parse_edge(Value v,NgEdge*e){
    if(v.type!=VALUE_ARRAY||v.array.length!=4)return false;
    for(int k=0;k<4;k++)if(!vt_integer(v.array.elements[k],0,NG_NODES))return false;
    *e=(NgEdge){(int)v.array.elements[0].number,(int)v.array.elements[1].number,(int)v.array.elements[2].number,(int)v.array.elements[3].number};return true;
}
static Value fn_ng_create(int argc,Value*argv){
    if(argc!=2||argv[0].type!=VALUE_ARRAY||argv[1].type!=VALUE_ARRAY||
       argv[0].array.length<0||argv[0].array.length>NG_NODES||argv[1].array.length<0||argv[1].array.length>NG_LINKS||ng_serial==INT_MAX)return hajimu_number(-1);
    NgGraph*g=NULL;for(int i=0;i<NG_SLOTS&&!g;i++)if(!ng_pool[i].handle)g=&ng_pool[i];
    if(!g)return hajimu_number(-1);memset(g,0,sizeof(*g));g->n=argv[0].array.length;g->drag=g->src=-1;
    for(int i=0;i<g->n;i++){
        Value d=argv[0].array.elements[i],label=gui_dict_lookup(d,"名前"),x=gui_dict_lookup(d,"X"),y=gui_dict_lookup(d,"Y");
        NgNode*n=&g->node[i];if(!vt_text(label,95)||!*label.string.data||!ng_coordinate(x)||!ng_coordinate(y)||
          !ng_ports(gui_dict_lookup(d,"入力"),n->input,&n->ni)||!ng_ports(gui_dict_lookup(d,"出力"),n->output,&n->no))return hajimu_number(-1);
        snprintf(n->label,96,"%s",label.string.data);n->x=(float)x.number;n->y=(float)y.number;
    }
    for(int i=0;i<argv[1].array.length;i++){
        NgEdge e;if(!ng_parse_edge(argv[1].array.elements[i],&e)||!ng_valid_edge(g,e))return hajimu_number(-1);g->edge[g->edges++]=e;
    }
    g->handle=++ng_serial;return hajimu_number(g->handle);
}
static Value fn_ng_release(int argc,Value*argv){NgGraph*g=argc==1?ng_find(argv[0]):NULL;if(!g)return hajimu_bool(false);memset(g,0,sizeof(*g));return hajimu_bool(true);}
static Value fn_ng_link(int argc,Value*argv){
    NgGraph*g=argc==3?ng_find(argv[0]):NULL;NgEdge e;
    return hajimu_bool(g&&ng_parse_edge(argv[1],&e)&&argv[2].type==VALUE_BOOL&&ng_link(g,e,argv[2].boolean));
}
static Value fn_ng_move(int argc,Value*argv){
    NgGraph*g=argc==4?ng_find(argv[0]):NULL;
    return hajimu_bool(g&&vt_integer(argv[1],0,g->n-1)&&ng_coordinate(argv[2])&&ng_coordinate(argv[3])&&ng_move(g,(int)argv[1].number,(float)argv[2].number,(float)argv[3].number));
}
static Value fn_ng_undo(int argc,Value*argv){
    NgGraph*g=argc==2?ng_find(argv[0]):NULL;
    if(!g||argv[1].type!=VALUE_BOOL)return hajimu_bool(false);
    bool redo=argv[1].boolean;
    if((redo&&g->pos==g->history)||(!redo&&!g->pos))return hajimu_bool(false);
    NgOp op=g->op[redo?g->pos:g->pos-1];
    if(op.kind==3){g->node[op.node].x=redo?op.after_x:op.before_x;g->node[op.node].y=redo?op.after_y:op.before_y;}
    else if((op.kind==1)==redo){if(!ng_valid_edge(g,op.e))return hajimu_bool(false);g->edge[g->edges++]=op.e;}
    else if(!ng_remove(g,op.e))return hajimu_bool(false);
    g->pos+=redo?1:-1;g->error=NULL;g->src=g->drag=-1;return hajimu_bool(true);
}
static Value fn_ng_state(int argc,Value*argv){
    NgGraph*g=argc==1?ng_find(argv[0]):NULL;if(!g)return hajimu_null();
    Value d=make_dict(),nodes=hajimu_array(),edges=hajimu_array();
    for(int i=0;i<g->n;i++){Value a=hajimu_array();hajimu_array_push(&a,hajimu_number(g->node[i].x));hajimu_array_push(&a,hajimu_number(g->node[i].y));hajimu_array_push(&nodes,a);}
    for(int i=0;i<g->edges;i++){NgEdge e=g->edge[i];Value a=hajimu_array();hajimu_array_push(&a,hajimu_number(e.from));hajimu_array_push(&a,hajimu_number(e.out));hajimu_array_push(&a,hajimu_number(e.to));hajimu_array_push(&a,hajimu_number(e.in));hajimu_array_push(&edges,a);}
    dict_set(&d,"位置",nodes);dict_set(&d,"接続",edges);dict_set(&d,"理由",hajimu_string(g->error?g->error:""));dict_set(&d,"取消",hajimu_bool(g->pos>0));dict_set(&d,"再実行",hajimu_bool(g->pos<g->history));return d;
}
#define NG_W 158
static float ng_height(NgNode*n){return 38+fmax(n->ni,n->no)*22;}
static void ng_position(NgGraph*g,int i,float*x,float*y){*x=i==g->drag?g->preview_x:g->node[i].x;*y=i==g->drag?g->preview_y:g->node[i].y;}
static void ng_port_point(NgGraph*g,int i,int p,bool out,float*x,float*y){
    ng_position(g,i,x,y);if(out)*x+=NG_W;*y+=39+p*22;
}
static void ng_line(float x,float y,float a,float b,float c,float d){
    Hjpcontext*vg=g_cur->vg;float extent=fmaxf(25,fabsf(c-a)*.5f);
    hjpBeginPath(vg);hjpMoveTo(vg,x+a,y+b);hjpBezierTo(vg,x+a+extent,y+b,x+c-extent,y+d,x+c,y+d);
    hjpStrokeColor(vg,TH_ACCENT);hjpStrokeWidth(vg,2);hjpStroke(vg);
}
static Value fn_ng_draw(int argc,Value*argv){
    NgGraph*g=argc==3?ng_find(argv[0]):NULL;if(!g||!g_cur||!gui_scroll_name_valid(argv[1])||!vt_integer(argv[2],80,8192))return hajimu_bool(false);
    float x,y,w;gui_pos(&x,&y,&w);float h=(float)argv[2].number;
    float cx=x,cy=y,cw=w,ch=h;bool visible=gui_visible_rect(&cx,&cy,&cw,&ch),active=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);
    bool focused=gui_nav_register(gui_hash(argv[1].string.data),x,y,w,h);
    GuiInput*in=&g_cur->in;float mx=in->mx-x,my=in->my-y;
    if(!active||(focused&&in->last_key==HJPK_ESCAPE)){g->drag=g->src=-1;}
    if(g->drag>=0&&active){
        g->preview_x=fmaxf(-100000,fminf(100000,mx-g->grab_x));g->preview_y=fmaxf(-100000,fminf(100000,my-g->grab_y));
        if(in->released){ng_move(g,g->drag,g->preview_x,g->preview_y);g->drag=-1;}
        else if(!in->down)g->drag=-1;
    }
    bool pointer=active&&visible&&gui_hit(in->mx,in->my,cx,cy,cw,ch)&&in->clicked;
    if(pointer)for(int i=g->n-1;i>=0;i--){
        float nx,ny;ng_position(g,i,&nx,&ny);NgNode*n=&g->node[i];bool used=false;
        for(int pass=0;pass<2&&!used;pass++){
            int ports=pass?n->no:n->ni;
            for(int k=0;k<ports;k++){float px,py;ng_port_point(g,i,k,pass,&px,&py);
                if(fabsf(mx-px)<=9&&fabsf(my-py)<=9){
                    if(pass){g->src=i;g->port=k;}
                    else if(g->src>=0){ng_link(g,(NgEdge){g->src,g->port,i,k},true);g->src=-1;}
                    used=true;break;
                }}
        }
        if(used)break;
        if(gui_hit(mx,my,nx,ny,NG_W,28)){g->drag=i;g->grab_x=mx-nx;g->grab_y=my-ny;g->preview_x=nx;g->preview_y=ny;break;}
        if(gui_hit(mx,my,nx,ny,NG_W,ng_height(n)))break;
    }
    if(visible){
        Hjpcontext*vg=g_cur->vg;hjpSave(vg);hjpIntersectScissor(vg,x,y,w,h);
        hjpBeginPath(vg);hjpRect(vg,x,y,w,h);hjpFillColor(vg,TH_WIDGET_BG);hjpFill(vg);
        for(int i=0;i<g->edges;i++){
            NgEdge e=g->edge[i];float a,b,c,d;ng_port_point(g,e.from,e.out,true,&a,&b);ng_port_point(g,e.to,e.in,false,&c,&d);ng_line(x,y,a,b,c,d);
        }
        if(g->src>=0){float a,b;ng_port_point(g,g->src,g->port,true,&a,&b);ng_line(x,y,a,b,mx,my);}
        for(int i=0;i<g->n;i++){
            NgNode*n=&g->node[i];float a,b;ng_position(g,i,&a,&b);a+=x;b+=y;
            if(a+NG_W<cx||a>cx+cw||b+ng_height(n)<cy||b>cy+ch)continue;
            hjpBeginPath(vg);hjpRoundedRect(vg,a,b,NG_W,ng_height(n),5);hjpFillColor(vg,TH_WIDGET_ACTIVE);hjpFill(vg);
            hjpStrokeColor(vg,TH_BORDER);hjpStrokeWidth(vg,1);hjpStroke(vg);
            hjpSave(vg);hjpIntersectScissor(vg,a,b,NG_W,28);hjpFontFaceId(vg,g_cur->font_id);hjpTextAlign(vg,HJP_ALIGN_LEFT|HJP_ALIGN_MIDDLE);hjpFontSize(vg,15);hjpFillColor(vg,TH_TEXT);hjpText(vg,a+6,b+14,n->label,NULL);hjpRestore(vg);
            for(int pass=0;pass<2;pass++){
                int ports=pass?n->no:n->ni;NgPort*p=pass?n->output:n->input;
                for(int k=0;k<ports;k++){
                    float px=a+(pass?NG_W:0),py=b+39+k*22;
                    hjpBeginPath(vg);hjpCircle(vg,px,py,5);hjpFillColor(vg,TH_ACCENT);hjpFill(vg);
                    hjpSave(vg);hjpIntersectScissor(vg,a+(pass?NG_W/2:0),py-10,NG_W/2,20);
                    hjpTextAlign(vg,(pass?HJP_ALIGN_RIGHT:HJP_ALIGN_LEFT)|HJP_ALIGN_MIDDLE);hjpFontSize(vg,12);hjpFillColor(vg,TH_TEXT);
                    hjpText(vg,px+(pass?-9:9),py,p[k].label,NULL);hjpRestore(vg);
                }
            }
        }
        if(g->error){hjpTextAlign(vg,HJP_ALIGN_LEFT|HJP_ALIGN_MIDDLE);hjpFillColor(vg,TH_TEXT);hjpFontSize(vg,14);hjpText(vg,x+8,y+h-14,g->error,NULL);}
        hjpRestore(vg);
    }
    g_cur->last=(GuiLastWidget){x,y,w,h,false};gui_advance(h);return hajimu_bool(true);
}
#endif
