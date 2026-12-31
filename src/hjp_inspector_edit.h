#ifndef HJP_INSPECTOR_EDIT_H
#define HJP_INSPECTOR_EDIT_H
/* CADの寸法用の小さな式評価器。はじむコードをevalせず、数字・四則・括弧・
 * 明示的な単位だけを解釈する。基準単位はmm/rad。次元の誤った式は拒否。 */
typedef struct { double value; int dim; } InspectNum;
typedef struct { const char*p; double scale; int dim,depth; const char*error; } InspectParser;
static bool inspect_unit(const char*s,double*scale,int*dim) {
    struct {const char*unit;double factor;int dim;} units[]={
        {"",1,0},{"mm",1,1},{"cm",10,1},{"m",1000,1},{"in",25.4,1},
        {"deg",0.017453292519943295769,2},{"rad",1,2}};
    for(size_t i=0;i<sizeof(units)/sizeof(*units);i++)
        if(!strcmp(s,units[i].unit)){*scale=units[i].factor;*dim=units[i].dim;return true;}
    return false;
}
static void ip_space(InspectParser*p){while(*p->p==' ')p->p++;}
static InspectNum ip_bad(InspectParser*p,const char*msg){if(!p->error)p->error=msg;return (InspectNum){0,0};}
static InspectNum ip_result(InspectParser*p,double v,int dim){return isfinite(v)?(InspectNum){v,dim}:ip_bad(p,"有限値の範囲を超えました");}
static InspectNum ip_expression(InspectParser*p);
static InspectNum ip_atom(InspectParser*p){
    if(++p->depth>32){--p->depth;return ip_bad(p,"括弧・符号が深すぎます");}
    ip_space(p);InspectNum ans={0,0};
    if(*p->p=='+'||*p->p=='-'){
        bool neg=*p->p++=='-';ans=ip_atom(p);if(neg)ans.value=-ans.value;
    }else if(*p->p=='('){
        p->p++;ans=ip_expression(p);ip_space(p);
        if(*p->p!=')')ans=ip_bad(p,"閉じ括弧が必要です");else p->p++;
    }else{
        /* 小数点は明示的に '.' とするため、OSのロケールに依存しない。 */
        double v=0,frac=0.1;int digits=0;
        while(*p->p>='0'&&*p->p<='9'){v=v*10+(*p->p++-'0');digits++;}
        if(*p->p=='.'){p->p++;while(*p->p>='0'&&*p->p<='9'){v+=(*p->p++-'0')*frac;frac*=0.1;digits++;}}
        if(!digits){ans=ip_bad(p,"数値が必要です");goto done;}
        if(*p->p=='e'){
            p->p++;int sign=1,exp=0,n=0;if(*p->p=='+'||*p->p=='-')sign=*p->p++=='-'?-1:1;
            while(*p->p>='0'&&*p->p<='9'){exp=exp*10+(*p->p++-'0');n++;if(exp>308){ans=ip_bad(p,"指数が大きすぎます");goto done;}}
            if(!n){ans=ip_bad(p,"指数が必要です");goto done;}v*=pow(10,sign*exp);
        }
        ans=ip_result(p,v,0);
    }
    if(!p->error){
        ip_space(p);
        if(*p->p>='a'&&*p->p<='z'){
            char unit[8]={0};int n=0;
            while(*p->p>='a'&&*p->p<='z'){if(n==7){ans=ip_bad(p,"未知の単位");goto done;}unit[n++]=*p->p++;}
            double scale;int dim;
            if(ans.dim||!inspect_unit(unit,&scale,&dim)||dim!=p->dim)ans=ip_bad(p,"単位が適合しません");
            else ans=ip_result(p,ans.value*scale,dim);
        }
    }
done:
    --p->depth;return ans;
}
static InspectNum ip_product(InspectParser*p){
    InspectNum a=ip_atom(p);ip_space(p);
    while(!p->error&&(*p->p=='*'||*p->p=='/')){
        char op=*p->p++;InspectNum b=ip_atom(p);
        if(p->error)break;
        if((op=='*'&&a.dim&&b.dim)||(op=='/'&&b.dim))return ip_bad(p,"寸法同士の積・寸法による除算は対象外です");
        if(op=='/'&&b.value==0)return ip_bad(p,"0による除算");
        a=ip_result(p,op=='*'?a.value*b.value:a.value/b.value,a.dim?a.dim:b.dim);ip_space(p);
    }return a;
}
static InspectNum ip_expression(InspectParser*p){
    InspectNum a=ip_product(p);ip_space(p);
    while(!p->error&&(*p->p=='+'||*p->p=='-')){
        char op=*p->p++;InspectNum b=ip_product(p);if(p->error)break;
        if(!a.dim&&b.dim){a.value*=p->scale;a.dim=b.dim;}
        else if(a.dim&&!b.dim){b.value*=p->scale;b.dim=a.dim;}
        a=ip_result(p,op=='+'?a.value+b.value:a.value-b.value,a.dim);ip_space(p);
    }return a;
}
static bool inspect_eval(const char*raw,const char*unit,double*result,const char**error){
    char text[512],norm_unit[16];action_fold(raw,text,sizeof(text));action_fold(unit,norm_unit,sizeof(norm_unit));
    InspectParser p={.p=text};
    if(!inspect_unit(norm_unit,&p.scale,&p.dim)){*error="未知の入力単位";return false;}
    InspectNum n=ip_expression(&p);ip_space(&p);
    if(*p.p&&!p.error)p.error="式の末尾に未知の文字があります";
    double val=n.dim?n.value/p.scale:n.value;
    if(!isfinite(val)&&!p.error)p.error="有限値の範囲を超えました";
    *error=p.error;if(p.error)return false;*result=val;return true;
}
static Value inspect_reply(bool ok,double value,const char*reason){
    Value out=make_dict();dict_set(&out,"成功",hajimu_bool(ok));dict_set(&out,"値",ok?hajimu_number(value):hajimu_null());
    dict_set(&out,"理由",hajimu_string(reason?reason:""));return out;
}
static Value fn_inspect_expression(int argc,Value*argv){
    if(argc!=2||!vt_text(argv[0],511)||!vt_text(argv[1],15))return inspect_reply(false,0,"不正な式/単位");
    double value=0;const char*error=NULL;
    bool ok=inspect_eval(argv[0].string.data,argv[1].string.data,&value,&error);
    return inspect_reply(ok,value,error);
}
typedef struct {
    int handle; char id[128],target[128],unit[16],input[512];double revision,min,max;
    bool consumed;
} InspectEdit;
static InspectEdit inspect_pool[32];static int inspect_serial;
static InspectEdit*inspect_find(Value v){
    if(!vt_integer(v,1,INT_MAX))return NULL;
    for(int i=0;i<32;i++)if(inspect_pool[i].handle==(int)v.number&&!inspect_pool[i].consumed)return &inspect_pool[i];
    return NULL;
}
/* IDは欄、対象+世代は外部文書が保有する。再選択・再編集で前ハンドルを無効化。 */
static Value fn_inspect_begin(int argc,Value*argv){
    if(argc!=7||!vt_text(argv[0],127)||!*argv[0].string.data||!vt_text(argv[1],127)||!*argv[1].string.data||
       argv[2].type!=VALUE_NUMBER||!isfinite(argv[2].number)||argv[2].number<0||argv[2].number>9007199254740991.||
       floor(argv[2].number)!=argv[2].number||!vt_text(argv[4],15)||
       argv[5].type!=VALUE_NUMBER||argv[6].type!=VALUE_NUMBER||!isfinite(argv[5].number)||!isfinite(argv[6].number)||
       argv[5].number>argv[6].number||inspect_serial==INT_MAX)return hajimu_number(-1);
    if(argv[3].type!=VALUE_NULL&&(argv[3].type!=VALUE_NUMBER||!isfinite(argv[3].number)))return hajimu_number(-1);
    char unit[16];action_fold(argv[4].string.data,unit,sizeof(unit));double factor;int dim;
    if(!inspect_unit(unit,&factor,&dim))return hajimu_number(-1);
    InspectEdit*t=NULL;
    for(int i=0;i<32;i++)if(inspect_pool[i].handle&&!strcmp(inspect_pool[i].id,argv[0].string.data)){t=&inspect_pool[i];break;}
    if(!t)for(int i=0;i<32;i++)if(!inspect_pool[i].handle||inspect_pool[i].consumed){t=&inspect_pool[i];break;}
    if(!t)return hajimu_number(-1);
    *t=(InspectEdit){.handle=++inspect_serial,.revision=argv[2].number,.min=argv[5].number,.max=argv[6].number};
    snprintf(t->id,sizeof(t->id),"%s",argv[0].string.data);snprintf(t->target,sizeof(t->target),"%s",argv[1].string.data);
    snprintf(t->unit,sizeof(t->unit),"%s",unit);
    if(argv[3].type==VALUE_NUMBER)snprintf(t->input,sizeof(t->input),"%.17g",argv[3].number);
    return hajimu_number(t->handle);
}
static Value inspect_validate(InspectEdit*t){
    double value=0;const char*error=NULL;
    bool ok=inspect_eval(t->input,t->unit,&value,&error);
    if(ok&&(value<t->min||value>t->max)){ok=false;error="指定した上下限の範囲外です";}
    return inspect_reply(ok,value,error);
}
static Value fn_inspect_input(int argc,Value*argv){
    InspectEdit*t=argc==2?inspect_find(argv[0]):NULL;
    if(!t||!vt_text(argv[1],511))return inspect_reply(false,0,"無効な編集中ハンドルまたは入力");
    snprintf(t->input,sizeof(t->input),"%s",argv[1].string.data);return inspect_validate(t);
}
static Value fn_inspect_commit(int argc,Value*argv){
    InspectEdit*t=argc==3?inspect_find(argv[0]):NULL;
    if(!t||!vt_text(argv[1],127)||strcmp(argv[1].string.data,t->target)||argv[2].type!=VALUE_NUMBER||
       argv[2].number!=t->revision)return inspect_reply(false,0,"対象または世代が変化しました");
    if(g_cur&&g_cur->composition[0])return inspect_reply(false,0,"IME変換中です");
    Value result=inspect_validate(t);
    if(gui_dict_lookup(result,"成功").boolean){
        t->consumed=true;dict_set(&result,"対象",hajimu_string(t->target));dict_set(&result,"世代",hajimu_number(t->revision));
    }return result;
}
static Value fn_inspect_cancel(int argc,Value*argv){
    InspectEdit*t=argc==1?inspect_find(argv[0]):NULL;
    if(!t)return hajimu_bool(false);
    t->consumed=true;return hajimu_bool(true);
}
#endif
