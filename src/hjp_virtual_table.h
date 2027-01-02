/* BOM等の表を永続ID(元配列の番号)と表示順に分ける。既存テーブルとは独立。 */
#ifndef HJP_VIRTUAL_TABLE_H
#define HJP_VIRTUAL_TABLE_H
enum { VTB_SLOTS=8, VTB_ROWS=50000, VTB_COLS=32, VTB_CELLS=500000, VTB_BYTES=16*1024*1024 };
#define VTB_ROW_H ((int)ceilf(fmaxf(28,GUI_INPUT_H)))
#define VTB_HEAD_H 30
typedef struct {
    char *text;
    double number;
    bool numeric;
    uint64_t version;
} VtbCell;
typedef struct {
    int handle, n, cols, count, column, direction, first_row, first_col, row, col, drawn, frozen;
    double horizontal, max_horizontal;
    char *header[VTB_COLS], *query;
    int width[VTB_COLS], *order, *rank, *scratch;
    VtbCell *cells;
    size_t bytes;
    bool dirty, reveal, paste_failed;
} Vtb;
static Vtb vtb_pool[VTB_SLOTS];
static int vtb_serial;
static Vtb *vtb_get(Value id) {
    if (!vt_integer(id,1,INT_MAX)) return NULL;
    for (int i=0;i<VTB_SLOTS;i++) if (vtb_pool[i].handle==(int)id.number) return &vtb_pool[i];
    return NULL;
}
static void vtb_free(Vtb *t) {
    for (int i=0;i<t->cols;i++) free(t->header[i]);
    if (t->cells) for (int i=0;i<t->n*t->cols;i++) free(t->cells[i].text);
    free(t->cells); free(t->order); free(t->rank); free(t->scratch); free(t->query);
    memset(t,0,sizeof(*t));
}
static bool vtb_make_cell(Value val,VtbCell *cell) {
    if (val.type==VALUE_STRING && vt_text(val,4096)) {
        cell->text=strdup(val.string.data);
        cell->numeric=false;
    } else if (val.type==VALUE_NUMBER && isfinite(val.number)) {
        char buf[64]; snprintf(buf,sizeof(buf),"%.17g",val.number);
        cell->text=strdup(buf); cell->number=val.number; cell->numeric=true;
    } else return false;
    return cell->text!=NULL;
}
static VtbCell *vtb_cell(Vtb *t,int row,int col) { return &t->cells[row*t->cols+col]; }
static int vtb_cmp(Vtb *t,int a,int b) {
    VtbCell *x=vtb_cell(t,a,t->column),*y=vtb_cell(t,b,t->column);
    int r;
    if (x->numeric && y->numeric) r=(x->number>y->number)-(x->number<y->number);
    else if (x->numeric!=y->numeric) r=x->numeric?-1:1;
    else { int c=strcmp(x->text,y->text); r=(c>0)-(c<0); }
    return r*t->direction;
}
/* 安定なbottom-up merge sort。数値を文字列順にしない。同値は元の行順。 */
static void vtb_project(Vtb *t) {
    if (!t->dirty) return;
    t->count=0;
    for (int r=0;r<t->n;r++) {
        t->rank[r]=-1;
        bool match=!t->query || !*t->query;
        for (int c=0;c<t->cols && !match;c++) match=strstr(vtb_cell(t,r,c)->text,t->query)!=NULL;
        if (match) t->order[t->count++]=r;
    }
    if (t->column>=0) {
        for (int step=1;step<t->count;step*=2) {
            for (int a=0;a<t->count;a+=step*2) {
                int b=a+step< t->count ? a+step : t->count, e=b+step<t->count?b+step:t->count;
                int p=a,q=b,k=a;
                while (p<b || q<e) {
                    if (q==e || (p<b && vtb_cmp(t,t->order[p],t->order[q])<=0)) t->scratch[k++]=t->order[p++];
                    else t->scratch[k++]=t->order[q++];
                }
            }
            int *swap=t->order; t->order=t->scratch; t->scratch=swap;
        }
    }
    for (int i=0;i<t->count;i++) t->rank[t->order[i]]=i;
    t->dirty=false;
}
static Value fn_vtable_create(int argc,Value *argv) {
    if (argc!=2 || argv[0].type!=VALUE_ARRAY || argv[1].type!=VALUE_ARRAY ||
        argv[0].array.length<1 || argv[0].array.length>VTB_COLS || argv[1].array.length<0 ||
        argv[1].array.length>VTB_ROWS || argv[1].array.length*argv[0].array.length>VTB_CELLS || vtb_serial==INT_MAX)
        return hajimu_number(-1);
    Vtb *t=NULL;
    for (int i=0;i<VTB_SLOTS && !t;i++) if (!vtb_pool[i].handle) t=&vtb_pool[i];
    if (!t) return hajimu_number(-1);
    *t=(Vtb){.cols=argv[0].array.length,.n=argv[1].array.length,.column=-1,.direction=1,.row=-1,.col=-1,.first_row=-1,.first_col=-1,.dirty=true};
    int n=t->n?t->n:1;
    t->cells=calloc((size_t)n*t->cols,sizeof(*t->cells));
    t->order=malloc(n*sizeof(int)); t->rank=malloc(n*sizeof(int)); t->scratch=malloc(n*sizeof(int));
    if (!t->cells || !t->order || !t->rank || !t->scratch) goto bad;
    for (int c=0;c<t->cols;c++) {
        Value h=argv[0].array.elements[c];
        if (!vt_text(h,4096) || !*h.string.data || !(t->header[c]=strdup(h.string.data))) goto bad;
        t->width[c]=120;
    }
    for (int r=0;r<t->n;r++) {
        Value a=argv[1].array.elements[r];
        if (a.type!=VALUE_ARRAY || a.array.length!=t->cols) goto bad;
        for (int c=0;c<t->cols;c++) {
            VtbCell *cell=vtb_cell(t,r,c);
            if (!vtb_make_cell(a.array.elements[c],cell)) goto bad;
            t->bytes+=strlen(cell->text)+1;
            if (t->bytes>VTB_BYTES) goto bad;
        }
    }
    t->handle=++vtb_serial; vtb_project(t); return hajimu_number(t->handle);
bad:
    vtb_free(t); return hajimu_number(-1);
}
static Value fn_vtable_release(int argc,Value *argv) {
    Vtb *t=argc==1?vtb_get(argv[0]):NULL;
    if (!t) return hajimu_bool(false);
    if(g_cur&&g_cur->table_edit_handle==t->handle)vtb_edit_end(0);
    vtb_free(t); return hajimu_bool(true);
}
static Value fn_vtable_sort(int argc,Value *argv) {
    Vtb *t=argc==3?vtb_get(argv[0]):NULL;
    if (!t || !vt_integer(argv[1],-1,t->cols-1) || argv[2].type!=VALUE_BOOL) return hajimu_bool(false);
    t->column=(int)argv[1].number; t->direction=argv[2].boolean?1:-1;
    t->dirty=t->reveal=true; return hajimu_bool(true);
}
static Value fn_vtable_filter(int argc,Value *argv) {
    Vtb *t=argc==2?vtb_get(argv[0]):NULL;
    if (!t || !vt_text(argv[1],4096)) return hajimu_bool(false);
    if (strcmp(t->query?t->query:"",argv[1].string.data)) {
        char *q=strdup(argv[1].string.data); if (!q) return hajimu_bool(false);
        free(t->query); t->query=q; t->dirty=t->reveal=true;
    }
    return hajimu_bool(true);
}
static Value fn_vtable_set(int argc,Value *argv) {
    Vtb *t=argc==4?vtb_get(argv[0]):NULL;
    if (!t || !vt_integer(argv[1],0,t->n-1) || !vt_integer(argv[2],0,t->cols-1)) return hajimu_bool(false);
    VtbCell fresh={0},*old=vtb_cell(t,(int)argv[1].number,(int)argv[2].number);
    if (!vtb_make_cell(argv[3],&fresh)) return hajimu_bool(false);
    size_t bytes=t->bytes-strlen(old->text)+strlen(fresh.text);
    if (bytes>VTB_BYTES) { free(fresh.text); return hajimu_bool(false); }
    if(old->version==UINT64_MAX){free(fresh.text);return hajimu_bool(false);}
    fresh.version=old->version+1;free(old->text); *old=fresh; t->bytes=bytes; t->dirty=true; return hajimu_bool(true);
}
static Value fn_vtable_value(int argc,Value *argv) {
    Vtb *t=argc==3?vtb_get(argv[0]):NULL;
    if (!t || !vt_integer(argv[1],0,t->n-1) || !vt_integer(argv[2],0,t->cols-1)) return hajimu_null();
    VtbCell *cell=vtb_cell(t,(int)argv[1].number,(int)argv[2].number);
    return cell->numeric?hajimu_number(cell->number):hajimu_string(cell->text);
}
static bool vtb_select(Vtb*t,int row,int col,bool extend) {
    vtb_project(t);
    if (row<0 || row>=t->n || col<0 || col>=t->cols || t->rank[row]<0) return false;
    if (!extend || t->first_row<0 || t->rank[t->first_row]<0) { t->first_row=row; t->first_col=col; }
    t->row=row; t->col=col; t->reveal=true; t->paste_failed=false; return true;
}
static Value fn_vtable_select(int argc,Value *argv) {
    Vtb *t=argc==4?vtb_get(argv[0]):NULL;
    return hajimu_bool(t && vt_integer(argv[1],0,t->n-1) && vt_integer(argv[2],0,t->cols-1) &&
        argv[3].type==VALUE_BOOL && vtb_select(t,(int)argv[1].number,(int)argv[2].number,argv[3].boolean));
}
static Value fn_vtable_columns(int argc,Value *argv) {
    Vtb*t=argc==3?vtb_get(argv[0]):NULL;
    if (!t || argv[1].type!=VALUE_ARRAY || argv[1].array.length!=t->cols ||
        !vt_integer(argv[2],0,t->cols-1)) return hajimu_bool(false);
    for (int c=0;c<t->cols;c++) if (!vt_integer(argv[1].array.elements[c],48,1600)) return hajimu_bool(false);
    for (int c=0;c<t->cols;c++) t->width[c]=(int)argv[1].array.elements[c].number;
    t->frozen=(int)argv[2].number; return hajimu_bool(true);
}
static Value fn_vtable_horizontal(int argc,Value *argv) {
    Vtb*t=argc==2?vtb_get(argv[0]):NULL;
    if (!t || !vt_integer(argv[1],0,VTB_COLS*1600)) return hajimu_bool(false);
    t->horizontal=argv[1].number; return hajimu_bool(true);
}
static Value fn_vtable_state(int argc,Value *argv) {
    Vtb*t=argc==1?vtb_get(argv[0]):NULL;
    if (!t) return hajimu_null();
    vtb_project(t); Value d=make_dict();
    dict_set(&d,"表示件数",hajimu_number(t->count)); dict_set(&d,"行",hajimu_number(t->row));
    dict_set(&d,"列",hajimu_number(t->col)); dict_set(&d,"描画行数",hajimu_number(t->drawn));
    dict_set(&d,"横位置",hajimu_number(t->horizontal)); dict_set(&d,"横上限",hajimu_number(t->max_horizontal));
    dict_set(&d,"範囲行",hajimu_number(t->first_row)); dict_set(&d,"範囲列",hajimu_number(t->first_col));
    bool editing=g_cur&&g_cur->table_edit_handle==t->handle;
    dict_set(&d,"編集中",hajimu_bool(editing));dict_set(&d,"編集エラー",hajimu_bool(editing&&g_cur->table_edit_invalid));
    dict_set(&d,"貼付エラー",hajimu_bool(t->paste_failed));
    return d;
}
static Value fn_vtable_row_at(int argc,Value *argv) {
    Vtb*t=argc==2?vtb_get(argv[0]):NULL;
    if (!t) return hajimu_number(-1);
    vtb_project(t);
    return hajimu_number(vt_integer(argv[1],0,t->count-1)?t->order[(int)argv[1].number]:-1);
}
/* CSVを返すだけで書込先ファイルは開かない。文字列の数式開始は'
 * を挿入し、区切り文字/引用符を扱う。実数は変換しない。 */
typedef struct { char *p; size_t cap,len; } VtbCsv;
static bool vtb_csv_put(VtbCsv*b,char c) {
    if(b->len==32u*1024*1024) return false;
    if(b->len+1>=b->cap) {
        size_t cap=b->cap?b->cap*2:256;
        if(cap>32u*1024*1024+1)cap=32u*1024*1024+1;
        char*p=realloc(b->p,cap); if(!p)return false; b->p=p;b->cap=cap;
    }
    b->p[b->len++]=c; b->p[b->len]=0;return true;
}
static bool vtb_csv_field(VtbCsv*b,const char*s,bool numeric) {
    if(!vtb_csv_put(b,'"'))return false;
    const char*p=s; while(*p==' ')p++;
    if(!numeric && *p && strchr("=+-@",*p) && !vtb_csv_put(b,'\'')) return false;
    for(;*s;s++) if((*s=='"'&&!vtb_csv_put(b,'"'))||!vtb_csv_put(b,*s)) return false;
    return vtb_csv_put(b,'"');
}
static bool vtb_range(Vtb*t,int*r1,int*r2,int*c1,int*c2) {
    if(t->row<0 || t->first_row<0 || t->rank[t->row]<0 || t->rank[t->first_row]<0) return false;
    *r1=fmin(t->rank[t->row],t->rank[t->first_row]);*r2=fmax(t->rank[t->row],t->rank[t->first_row]);
    *c1=fmin(t->col,t->first_col);*c2=fmax(t->col,t->first_col);return true;
}
/* 一括更新では元行番号を使い、途中の整列・検索で別の行へ送らない。 */
enum { VTB_PATCH_MAX=4096, VTB_PASTE_MAX=1048576 };
typedef struct { int index; VtbCell fresh; } VtbPatch;
static int vtb_patch_cmp(const void *l,const void *r){
    const VtbPatch*a=l,*b=r;return (a->index>b->index)-(a->index<b->index);
}
static void vtb_patch_free(VtbPatch*p,int n){
    if(!p)return;for(int i=0;i<n;i++)free(p[i].fresh.text);free(p);
}
/* 貼り付け時には既存表の精密数値・単行文字列の型を維持する。 */
static bool vtb_text_safe(const char*s,size_t len){
    return len<=4096&&vt_printable_utf8(s,len);
}
static bool vtb_stage(Vtb*t,VtbPatch*p,int row,int col,Value value,bool preserve){
    if(preserve&&vtb_cell(t,row,col)->numeric!=(value.type==VALUE_NUMBER))return false;
    if(value.type==VALUE_STRING&&(!vt_text(value,4096)||!vtb_text_safe(value.string.data,value.string.byte_length)))return false;
    p->index=row*t->cols+col;return vtb_make_cell(value,&p->fresh);
}
static bool vtb_same(VtbCell*a,VtbCell*b){
    return a->numeric==b->numeric&&(!a->numeric||a->number==b->number)&&!strcmp(a->text,b->text);
}
static bool vtb_apply(Vtb*t,VtbPatch*p,int n){
    qsort(p,(size_t)n,sizeof(*p),vtb_patch_cmp);
    size_t bytes=t->bytes;bool changed=false;
    for(int i=0;i<n;i++){
        if(i&&p[i-1].index==p[i].index)return false;
        VtbCell*old=t->cells+p[i].index;
        if(vtb_same(old,&p[i].fresh))continue;
        if(old->version==UINT64_MAX)return false;
        bytes-=strlen(old->text);bytes+=strlen(p[i].fresh.text);changed=true;
    }
    if(bytes>VTB_BYTES)return false;
    for(int i=0;i<n;i++){
        VtbCell*old=t->cells+p[i].index;
        if(vtb_same(old,&p[i].fresh))continue;
        p[i].fresh.version=old->version+1;free(old->text);*old=p[i].fresh;p[i].fresh.text=NULL;
    }
    t->bytes=bytes;if(changed)t->dirty=true;return true;
}
static Value fn_vtable_batch_set(int argc,Value*argv){
    Vtb*t=argc==2?vtb_get(argv[0]):NULL;
    if(!t||argv[1].type!=VALUE_ARRAY||argv[1].array.length<0||argv[1].array.length>VTB_PATCH_MAX)return hajimu_bool(false);
    int n=argv[1].array.length;VtbPatch*p=calloc(n?n:1,sizeof(*p));if(!p)return hajimu_bool(false);
    bool ok=true;
    for(int i=0;i<n&&ok;i++){
        Value a=argv[1].array.elements[i];
        ok=a.type==VALUE_ARRAY&&a.array.length==3&&vt_integer(a.array.elements[0],0,t->n-1)&&vt_integer(a.array.elements[1],0,t->cols-1);
        if(ok)ok=vtb_stage(t,p+i,(int)a.array.elements[0].number,(int)a.array.elements[1].number,a.array.elements[2],false);
    }
    if(ok)ok=vtb_apply(t,p,n);
    vtb_patch_free(p,n);return hajimu_bool(ok);
}
static Value fn_vtable_range_values(int argc,Value*argv){
    Vtb*t=argc==1?vtb_get(argv[0]):NULL;if(!t)return hajimu_null();
    vtb_project(t);int a,b,x,y;
    if(!vtb_range(t,&a,&b,&x,&y)||(size_t)(b-a+1)*(y-x+1)>VTB_PATCH_MAX)return hajimu_null();
    Value out=hajimu_array();
    for(int r=a;r<=b;r++){
        Value row=hajimu_array();
        for(int c=x;c<=y;c++){
            VtbCell*cell=vtb_cell(t,t->order[r],c);
            hajimu_array_push(&row,cell->numeric?hajimu_number(cell->number):hajimu_string(cell->text));
        }
        hajimu_array_push(&out,row);
    }
    return out;
}
static bool vtb_origin(Vtb*t,int*a,int*x){
    vtb_project(t);int b,y;return vtb_range(t,a,&b,x,&y);
}
static bool vtb_paste_values(Vtb*t,Value input){
    int a,x;if(input.type!=VALUE_ARRAY||!vtb_origin(t,&a,&x))return false;
    int h=input.array.length;
    if(h<1||h>VTB_PATCH_MAX||h>t->count-a)return false;
    Value first=input.array.elements[0];int w=first.type==VALUE_ARRAY?first.array.length:0;
    if(w<1||w>t->cols-x||(size_t)h*w>VTB_PATCH_MAX)return false;
    int n=h*w;VtbPatch*p=calloc(n,sizeof(*p));if(!p)return false;bool ok=true;
    for(int r=0;r<h&&ok;r++){
        Value row=input.array.elements[r];
        if(row.type!=VALUE_ARRAY||row.array.length!=w){ok=false;break;}
        for(int c=0;c<w&&ok;c++)ok=vtb_stage(t,p+r*w+c,t->order[a+r],x+c,row.array.elements[c],true);
    }
    if(ok)ok=vtb_apply(t,p,n);
    vtb_patch_free(p,n);return ok;
}
static Value fn_vtable_range_paste(int argc,Value*argv){
    Vtb*t=argc==2?vtb_get(argv[0]):NULL;if(!t)return hajimu_bool(false);
    bool ok=vtb_paste_values(t,argv[1]);t->paste_failed=!ok;return hajimu_bool(ok);
}
/* TSVの貼り付けでは数式を評価しない。数値欄は十進数の有限リテラルだけ。 */
static bool vtb_literal_number(const char*s,double*out){
    const char*p=s;if(*p=='+'||*p=='-')p++;bool digits=false;
    while(*p>='0'&&*p<='9'){digits=true;p++;}
    if(*p=='.'){p++;while(*p>='0'&&*p<='9'){digits=true;p++;}}
    if(!digits)return false;
    if(*p=='e'||*p=='E'){
        p++;if(*p=='+'||*p=='-')p++;if(*p<'0'||*p>'9')return false;
        while(*p>='0'&&*p<='9')p++;
    }
    if(*p)return false;
    char*end=NULL;double result=strtod(s,&end);
    if(end!=p||!isfinite(result))return false;
    if(result==0)for(const char*q=s;q<p&&*q!='e'&&*q!='E';q++)if(*q>='1'&&*q<='9')return false;
    *out=result;return true;
}
static bool vtb_tsv_field(const char**cursor,char field[4097],size_t*len){
    const char*p=*cursor;*len=0;bool quoted=*p=='"';if(quoted)p++;
    while(*p){
        char ch=*p;
        if(quoted&&ch=='"'){
            if(p[1]=='"'){p+=2;ch='"';}else{p++;quoted=false;break;}
        }else{
            if(ch=='\t'||ch=='\n'||ch=='\r'){if(quoted)return false;break;}p++;
        }
        if(*len>=4096)return false;
        field[(*len)++]=ch;
    }
    if(quoted||(*p&&*p!='\t'&&*p!='\n'&&*p!='\r'))return false;
    field[*len]=0;*cursor=p;return vtb_text_safe(field,*len);
}
/* LF/CRLF・タブ・引用符の二重化。既存表はセル内改行を扱わないため拒否する。 */
static bool vtb_paste_tsv(Vtb*t,const char*input,size_t length){
    if(!input||length>VTB_PASTE_MAX||strlen(input)!=length)return false;
    int a,x;if(!vtb_origin(t,&a,&x))return false;
    VtbPatch*p=calloc(VTB_PATCH_MAX,sizeof(*p));if(!p)return false;
    int r=0,c=0,w=-1,n=0;bool ok=true;const char*cursor=input;
    for(;;){
        if(a+r>=t->count||x+c>=t->cols||n==VTB_PATCH_MAX){ok=false;break;}
        char field[4097];size_t len;
        if(!vtb_tsv_field(&cursor,field,&len)){ok=false;break;}
        int row=t->order[a+r],col=x+c;
        Value val={0};
        if(vtb_cell(t,row,col)->numeric){
            double number;if(!vtb_literal_number(field,&number)){ok=false;break;}val=hajimu_number(number);
        }else{
            val.type=VALUE_STRING;val.string.data=field;val.string.byte_length=(int)len;
        }
        if(!vtb_stage(t,p+n,row,col,val,true)){ok=false;break;}
        n++;c++;
        if(*cursor=='\t'){cursor++;continue;}
        if(w<0)w=c;else if(w!=c){ok=false;break;}
        if(!*cursor)break;
        if(*cursor=='\r'&&cursor[1]!='\n'){ok=false;break;}
        cursor+=*cursor=='\r'?2:1;
        if(!*cursor)break;
        r++;c=0;
    }
    if(ok)ok=vtb_apply(t,p,n);
    vtb_patch_free(p,n);return ok;
}
static Value fn_vtable_paste_tsv(int argc,Value*argv){
    Vtb*t=argc==2?vtb_get(argv[0]):NULL;
    if(!t||argv[1].type!=VALUE_STRING||argv[1].string.byte_length<0)return hajimu_bool(false);
    bool ok=vtb_paste_tsv(t,argv[1].string.data,argv[1].string.byte_length);
    t->paste_failed=!ok;return hajimu_bool(ok);
}
static bool vtb_tsv_copy_field(VtbCsv*out,VtbCell*cell){
    const char*s=cell->text,*first=s;
    if(!vtb_text_safe(s,strlen(s)))return false;
    while(*first==' ')first++;
    bool escaped=!cell->numeric&&*first&&strchr("=+-@",*first)!=NULL;
    bool quote=strchr(s,'"')!=NULL;
    if(quote&&!vtb_csv_put(out,'"'))return false;
    if(escaped&&!vtb_csv_put(out,'\''))return false;
    for(;*s;s++)if((*s=='"'&&!vtb_csv_put(out,'"'))||!vtb_csv_put(out,*s))return false;
    return !quote||vtb_csv_put(out,'"');
}
static Value fn_vtable_copy_tsv(int argc,Value*argv){
    Vtb*t=argc==1?vtb_get(argv[0]):NULL;if(!t)return hajimu_null();
    vtb_project(t);int a,b,x,y;
    if(!vtb_range(t,&a,&b,&x,&y)||(size_t)(b-a+1)*(y-x+1)>VTB_PATCH_MAX)return hajimu_null();
    VtbCsv out={0};
    for(int r=a;r<=b;r++)for(int c=x;c<=y;c++){
        if(!vtb_tsv_copy_field(&out,vtb_cell(t,t->order[r],c))||
           (c<y&&!vtb_csv_put(&out,'\t'))||(c==y&&r<b&&!vtb_csv_put(&out,'\n'))||out.len>VTB_PASTE_MAX){
           free(out.p);return hajimu_null();
        }
    }
    Value result=hajimu_string(out.p?out.p:"");free(out.p);return result;
}
#ifndef HJP_VTABLE_CLIP_GET
#define HJP_VTABLE_CLIP_GET hjp_get_clipboard_text
#endif
#ifndef HJP_VTABLE_CLIP_SET
#define HJP_VTABLE_CLIP_SET hjp_set_clipboard_text
#endif
static Value fn_vtable_csv(int argc,Value *argv) {
    Vtb*t=argc==2?vtb_get(argv[0]):NULL;
    if(!t || argv[1].type!=VALUE_BOOL)return hajimu_null();
    vtb_project(t);
    int a=0,b=t->count-1,x=0,y=t->cols-1;
    if (argv[1].boolean && !vtb_range(t,&a,&b,&x,&y))return hajimu_null();
    VtbCsv out={0};
    for(int r=-1;r<=b;r++) {
        if(r>=0 && r<a)continue;
        for(int c=x;c<=y;c++) {
            VtbCell*cell=r<0?NULL:vtb_cell(t,t->order[r],c);
            if(!vtb_csv_field(&out,cell?cell->text:t->header[c],cell&&cell->numeric)||
                !vtb_csv_put(&out,c==y?'\n':',')){free(out.p);return hajimu_null();}
        }
    }
    Value result=hajimu_string(out.p);free(out.p);return result;
}
static void vtb_cell_draw(float x,float y,float w,float h,const char*text,bool marked) {
    Hjpcontext*vg=g_cur->vg;
    hjpSave(vg);hjpIntersectScissor(vg,x,y,w,h);
    if(marked){hjpBeginPath(vg);hjpRect(vg,x,y,w,h);hjpFillColor(vg,TH_ACCENT);hjpFill(vg);}
    hjpFontFaceId(vg,g_cur->font_id);hjpFontSize(vg,13);hjpTextAlign(vg,HJP_ALIGN_LEFT|HJP_ALIGN_MIDDLE);
    hjpFillColor(vg,marked?TH_CHECK:TH_TEXT);hjpText(vg,x+5,y+h*.5f,text,NULL);
    hjpBeginPath(vg);hjpRect(vg,x,y,w,h);hjpStrokeColor(vg,TH_BORDER);hjpStrokeWidth(vg,1);hjpStroke(vg);
    hjpRestore(vg);
}
/* 編集はAppに紐付く1つのセッション。編集ごとのIDは再利用しないため、
 * 前セルの遅延IME/AXイベントを異なるセルへ配送しない。 */
static uint64_t vtb_edit_serial;
static bool vtb_editing(Vtb*t){return g_cur->table_edit_handle==t->handle&&g_cur->table_edit_id;}
static void vtb_edit_end(uint32_t next_focus){
    uint32_t id=g_cur->table_edit_id;
    if(!id)return;
    for(int i=0;i<g_cur->text_buf_count;i++)if(g_cur->text_bufs[i].id==id){
        free(g_cur->text_bufs[i].buf);
        memmove(g_cur->text_bufs+i,g_cur->text_bufs+i+1,(g_cur->text_buf_count-i-1)*sizeof(GuiTextBuf));
        memset(&g_cur->text_bufs[--g_cur->text_buf_count],0,sizeof(GuiTextBuf));break;
    }
    if(g_cur->focused==id){
        g_cur->focused=0;gui_stop_text_input(g_cur);gui_ime_update(g_cur,"");
        g_cur->text_context_id=0;g_cur->text_context_published=false;
    }
    if(g_cur->nav_focus==id)g_cur->nav_focus=next_focus;
    if(g_cur->text_drag==id)g_cur->text_drag=0;
    g_cur->table_edit_id=0;g_cur->table_edit_handle=0;g_cur->table_edit_invalid=false;
}
static bool vtb_edit_begin(Vtb*t){
    if(!g_cur||g_cur->closing||g_disabled||(g_cur->modal_title[0]&&!g_cur->modal_entered)||
       t->row<0||t->col<0||g_cur->composition[0]||vtb_edit_serial==UINT64_MAX)return false;
    vtb_project(t);
    if(t->rank[t->row]<0)return false;
    vtb_edit_end(0);
    snprintf(g_cur->table_edit_name,sizeof(g_cur->table_edit_name),"table edit:%d:%llu",t->handle,(unsigned long long)++vtb_edit_serial);
    uint32_t id=gui_hash(g_cur->table_edit_name);if(!id)return false;
    VtbCell*cell=vtb_cell(t,t->row,t->col);
    GuiTextBuf*tb=gui_get_text_buf(id,cell->text);if(!tb)return false;
    g_cur->table_edit_id=id;g_cur->table_edit_handle=t->handle;g_cur->table_edit_row=t->row;g_cur->table_edit_col=t->col;
    g_cur->table_edit_version=cell->version;g_cur->table_edit_invalid=false;
    g_cur->focused=g_cur->nav_focus=id;gui_start_text_input(g_cur);
    tb->sel_start=0;tb->sel_end=tb->cursor=tb->len;t->reveal=true;
    g_cur->table_edit_seen=true;g_cur->in.clicked=false;
    return true;
}
static Value fn_vtable_begin_edit(int argc,Value*argv){
    Vtb*t=argc==1?vtb_get(argv[0]):NULL;return hajimu_bool(t&&vtb_edit_begin(t));
}
static Value fn_vtable_cancel_edit(int argc,Value*argv){
    Vtb*t=argc==1?vtb_get(argv[0]):NULL;
    if(!g_cur||!t||!vtb_editing(t))return hajimu_bool(false);
    vtb_edit_end(0);return hajimu_bool(true);
}
static bool vtb_edit_rect(Vtb*t,int freeze_cols,int frozen,float x,float w,float origin,
                           float cx,float cy,float cw,float ch,float*ex,float*ey,float*ew){
    int row=g_cur->table_edit_row,col=g_cur->table_edit_col;
    if(row<0||row>=t->n||col<0||col>=t->cols||t->rank[row]<0||
       vtb_cell(t,row,col)->version!=g_cur->table_edit_version)return false;
    int off=0;for(int i=0;i<col;i++)off+=t->width[i];
    float pos=x+off-(col<freeze_cols?0:(float)t->horizontal);
    *ey=origin+t->rank[row]*VTB_ROW_H;
    *ex=fmaxf(cx,fmaxf(pos,x+(col<freeze_cols?0:frozen)));
    *ew=fminf(cx+cw,fminf(pos+t->width[col],x+w))-*ex;
    return *ew>GUI_INPUT_PAD*2+2&&*ey>=cy&&*ey+GUI_INPUT_H<=cy+ch;
}
static void vtb_edit_draw(Vtb*t,uint32_t region,float x,float y,float w){
    g_cur->table_edit_seen=true;
    GuiLayout layout=g_cur->lay;GuiLastWidget last=g_cur->last;float width=g_next_widget_w;
    g_cur->lay=(GuiLayout){.x=x-GUI_PADDING,.y=y,.w=w+2*GUI_PADDING};g_next_widget_w=0;
    const bool was_composing=g_cur->composition[0]||g_cur->in.ime_committed;
    char*keys[]={"ラベルなし"};Value vals[]={hajimu_bool(true)},dict={0};
    dict.type=VALUE_DICT;dict.dict.keys=keys;dict.dict.values=vals;dict.dict.length=dict.dict.capacity=1;
    VtbCell*cell=vtb_cell(t,g_cur->table_edit_row,g_cur->table_edit_col);
    gui_a11y_copy(g_a11y_current.name,sizeof(g_a11y_current.name),t->header[g_cur->table_edit_col]);
    Value args[]={hajimu_string(g_cur->table_edit_name),hajimu_string(cell->text),dict};
    Value result=fn_text_input(3,args);free(args[0].string.data);free(args[1].string.data);
    g_cur->lay=layout;g_cur->last=last;g_next_widget_w=width;
    if(!was_composing&&!g_cur->composition[0]&&g_cur->in.last_key==HJPK_ESCAPE){
        g_cur->in.last_key=0;vtb_edit_end(region);
    }else if(!was_composing&&!g_cur->composition[0]&&g_cur->in.key_return){
        Value val=result;bool valid=vt_text(result,4096);
        if(valid&&cell->numeric){
            double num=0;const char*reason=NULL;valid=vt_text(result,511)&&inspect_eval(result.string.data,"",&num,&reason);val=hajimu_number(num);
        }
        Value set[]={hajimu_number(t->handle),hajimu_number(g_cur->table_edit_row),hajimu_number(g_cur->table_edit_col),val};
        if(valid&&fn_vtable_set(4,set).boolean){vtb_edit_end(region);}else g_cur->table_edit_invalid=true;
        g_cur->in.key_return=false;g_cur->in.last_key=0;
    }
    if(result.type==VALUE_STRING)free(result.string.data);
}
static void vtb_keyboard(Vtb*t,bool focus,int page) {
    if (!focus||!t->count||g_cur->focused||g_cur->nav_direction||g_cur->nav_transition||g_cur->composition[0]||g_cur->in.ime_committed)return;
    GuiInput*in=&g_cur->in;
    int rank=t->row<0?-1:t->rank[t->row],col=t->col<0?0:t->col;
    int next=rank;
    if(in->key_up||in->key_down||in->key_home||in->key_end)next=gui_nav_index(rank,t->count);
    else if(in->key_left||in->key_right){col=fmax(0,fmin(t->cols-1,col+(in->key_right?1:-1)));in->key_left=in->key_right=false;in->last_key=0;}
    else if(in->last_key==HJPK_PAGEUP||in->last_key==HJPK_PAGEDOWN) {
        next=rank<0?0:fmax(0,fmin(t->count-1,rank+(in->last_key==HJPK_PAGEUP?-page:page)));in->last_key=0;
    } else if(in->key_c){
        Value arg=hajimu_number(t->handle);
        Value tsv=fn_vtable_copy_tsv(1,&arg);
        if(tsv.type==VALUE_STRING){HJP_VTABLE_CLIP_SET(tsv.string.data);free(tsv.string.data);}
        in->key_c=false;return;
    } else if(in->key_v){
        char*clip=HJP_VTABLE_CLIP_GET();
        t->paste_failed=!clip||!vtb_paste_tsv(t,clip,strnlen(clip,VTB_PASTE_MAX+1));
        if(clip)hjp_free(clip);
        in->key_v=false;return;
    } else if(in->key_return&&rank>=0){
        vtb_edit_begin(t);in->key_return=false;in->last_key=0;return;
    } else return;
    vtb_select(t,t->order[next<0?0:next],col,in->mod_shift);
}
static Value fn_vtable_draw(int argc,Value *argv) {
    Vtb*t=argc==3?vtb_get(argv[0]):NULL;
    if(!t||!g_cur||!gui_scroll_name_valid(argv[1])||!vt_integer(argv[2],60,8192))return hajimu_bool(false);
    vtb_project(t);
    float x,y,w;gui_pos(&x,&y,&w);
    if(w<=GUI_SCROLLBAR_W+4)return hajimu_bool(false);
    w-=GUI_SCROLLBAR_W;
    float full=(float)argv[2].number;
    /* 十分な幅を確保できない場合は固定列を縮退する。 */
    int totalw=0, frozen=0;
    for(int c=0;c<t->cols;c++){totalw+=t->width[c];if(c<t->frozen)frozen+=t->width[c];}
    int freeze_cols=t->frozen;
    if(frozen>w-48){freeze_cols=0;frozen=0;}
    t->max_horizontal=fmax(0,totalw-w);t->horizontal=fmax(0,fmin(t->max_horizontal,t->horizontal));
    bool active=!g_disabled&&!g_cur->closing&&(!g_cur->modal_title[0]||g_cur->modal_entered);
    uint32_t region=gui_hash(argv[1].string.data);
    bool editing=vtb_editing(t),clicked=g_cur->in.clicked;
    if(editing&&!active)vtb_edit_end(region);
    else if(editing)g_cur->in.clicked=false;
    bool focus=gui_nav_register(region,x,y,w,full);
    g_cur->in.clicked=clicked;
    if(active&&!vtb_editing(t)){
        vtb_keyboard(t,focus,(int)fmax(1,(full-VTB_HEAD_H)/VTB_ROW_H));
        vtb_project(t);
    }
    if(t->reveal&&t->row>=0&&t->rank[t->row]>=0&&t->col>=freeze_cols) {
        int off=0;for(int c=0;c<t->col;c++)off+=t->width[c];
        if(off-t->horizontal<frozen)t->horizontal=off-frozen;
        else if(off+t->width[t->col]-t->horizontal>w)t->horizontal=off+t->width[t->col]-w;
        t->horizontal=fmax(0,fmin(t->max_horizontal,t->horizontal));
    }
    /* Shift+wheelは見出しと本文の両方の描画より前に処理する。 */
    float sx=x,sy=y,sw=w,sh=full;
    if(active&&gui_visible_rect(&sx,&sy,&sw,&sh)&&g_cur->in.mod_shift&&g_cur->in.scroll_y&&
       gui_hit(g_cur->in.mx,g_cur->in.my,sx,sy,sw,sh)){
        t->horizontal=fmax(0,fmin(t->max_horizontal,t->horizontal-g_cur->in.scroll_y*40));
        g_cur->in.scroll_y=0;
    }
    /* 親clipとの交差を保つ。固定列に非固定列を重ねず、見出しも本文と同じ座標にする。 */
    Hjpcontext*vg=g_cur->vg;
    float hx=x,hy=y,hw=w,hh=VTB_HEAD_H;
    bool hh_visible=gui_visible_rect(&hx,&hy,&hw,&hh);
    uint32_t root_id=collection_ax_id(region,t->handle,-1,-1,12);
    uint32_t header_id=collection_ax_id(region,t->handle,-1,-1,13);
    bool ax_table=collection_node(root_id,0,HJP_AX_TABLE,-1,-1,0,t->count,t->cols,argv[1].string.data,
        x,y,w,full,active,false,false);
    bool ax_header=ax_table&&hh_visible&&collection_node(header_id,root_id,HJP_AX_HEADER,-1,-1,0,0,0,"列見出し",
        hx,hy,hw,hh,active,false,false);
    for(int pass=0;pass<2;pass++) {
        hjpSave(vg);hjpIntersectScissor(vg,pass?x:x+frozen,y,pass?frozen:w-frozen,VTB_HEAD_H);
        int off=0;for(int c=0;c<t->cols;c++){
            int cw=t->width[c];bool fixed=c<freeze_cols;float dx=x+off-(fixed?0:(float)t->horizontal);off+=cw;
            if(fixed!=(pass==1)||dx+cw<=x+(fixed?0:frozen)||dx>=x+w)continue;
            vtb_cell_draw(dx,y,cw,VTB_HEAD_H,t->header[c],t->column==c);
            float vl=fmaxf(dx,x+(fixed?0:frozen)),vr=fminf(dx+cw,x+w);
            uint32_t header_cell=collection_ax_id(region,t->handle,-1,c,3);
            bool ax_sort=collection_ax(header_cell,t->header[c],
                t->column==c?(t->direction>0?"昇順、押して降順":"降順、押して昇順"):"列で整列",vl,y,vr-vl,VTB_HEAD_H,active);
            if(ax_header)collection_link(header_cell,header_id,HJP_AX_PLAIN,-1,c,false);
            if(ax_sort&&g_cur->nav_enabled)g_cur->nav_focus=region;
            if(ax_sort||(active&&hh_visible&&g_cur->in.clicked&&gui_hit(g_cur->in.mx,g_cur->in.my,hx,hy,hw,hh)&&
                g_cur->in.mx>=fmaxf(dx,x+(fixed?0:frozen))&&g_cur->in.mx<dx+cw)){
                if(vtb_editing(t))vtb_edit_end(region);
                t->direction=t->column==c?-t->direction:1;t->column=c;t->dirty=t->reveal=true;
                vtb_project(t);
            }
        }hjpRestore(vg);
    }
    gui_advance(VTB_HEAD_H);
    float height=full-VTB_HEAD_H;
    Value area[]={hajimu_number(0),hajimu_number(height),argv[1]};
    Value slot=fn_scroll_begin(3,area);
    if(slot.type!=VALUE_NUMBER||slot.number<0)return hajimu_bool(false);
    GuiScrollRegion*sr=&g_scrolls[(int)slot.number];
    float cx=x,cy=sr->y,cw=w,ch=sr->h;
    bool visible=gui_visible_rect(&cx,&cy,&cw,&ch);
    if(t->reveal&&visible){
        int k=t->row<0?-1:t->rank[t->row];
        if(k>=0){float v=sr->scroll_y+cy-sr->y;
            if(k*VTB_ROW_H<v)sr->scroll_y=k*VTB_ROW_H-(cy-sr->y);
            else if((k+1)*VTB_ROW_H>v+ch)sr->scroll_y=(k+1)*VTB_ROW_H-ch-(cy-sr->y);
        }t->reveal=false;
    }
    sr->scroll_y=fmaxf(0,fminf(sr->scroll_y,t->count*VTB_ROW_H-sr->h));
    float origin=sr->y-sr->scroll_y;
    int first=visible?(int)fmax(0,floor((cy-origin)/VTB_ROW_H)):t->count;
    int end=visible?(int)fmin(t->count,ceil((cy+ch-origin)/VTB_ROW_H)):t->count;
    float ex=0,ey=0,ew=0;
    bool edit_visible=vtb_editing(t)&&vtb_edit_rect(t,freeze_cols,frozen,x,w,origin,cx,cy,cw,ch,&ex,&ey,&ew);
    if(vtb_editing(t)&&(!edit_visible||g_cur->focused!=g_cur->table_edit_id||
       (g_cur->in.clicked&&!gui_hit(g_cur->in.mx,g_cur->in.my,ex,ey,ew,GUI_INPUT_H)))){
        vtb_edit_end(region);edit_visible=false;
    }
    if(!edit_visible&&active&&visible&&g_cur->in.clicked&&gui_hit(g_cur->in.mx,g_cur->in.my,cx,cy,cw,ch)){
        int k=(int)((g_cur->in.my-origin)/VTB_ROW_H);
        if(k>=0&&k<t->count){
            float off=(float)(g_cur->in.mx-x),px=off<frozen?off:off+(float)t->horizontal;
            int left=0;for(int c=0;c<t->cols;c++){left+=t->width[c];if(px<left){vtb_select(t,t->order[k],c,g_cur->in.mod_shift);break;}}
        }
    }
    int a=-1,b=-1,c0=-1,c1=-1;vtb_range(t,&a,&b,&c0,&c1);
    for(int pass=0;pass<2;pass++){
        hjpSave(vg);hjpIntersectScissor(vg,pass?x:x+frozen,sr->y,pass?frozen:w-frozen,sr->h);
        for(int k=first;k<end;k++){
            uint32_t row_id=collection_ax_id(region,t->handle,t->order[k],-1,14);
            char row_label[48];snprintf(row_label,sizeof(row_label),"行%d",k+1);
            bool ax_row=ax_table&&collection_node(row_id,root_id,HJP_AX_ROW,k,-1,0,0,0,row_label,
                x,origin+k*VTB_ROW_H,w,VTB_ROW_H,active,k>=a&&k<=b&&c0==0&&c1==t->cols-1,false);
            int off=0;for(int c=0;c<t->cols;c++){
                bool fixed=c<freeze_cols;int colw=t->width[c];float dx=x+off-(fixed?0:(float)t->horizontal);off+=colw;
                if(fixed!=(pass==1)||dx+colw<=x+(fixed?0:frozen)||dx>=x+w)continue;
                VtbCell*cell=vtb_cell(t,t->order[k],c);
                bool selected=k>=a&&k<=b&&c>=c0&&c<=c1;
                vtb_cell_draw(dx,origin+k*VTB_ROW_H,colw,VTB_ROW_H,cell->text,selected);
                char label[512],help[320];
                gui_a11y_copy(label,sizeof(label),*cell->text?cell->text:"空欄");gui_a11y_copy(help,sizeof(help),t->header[c]);
                size_t used=strlen(help);snprintf(help+used,sizeof(help)-used,"、行%d/%d、列%d/%d、%s",k+1,t->count,c+1,t->cols,selected?"選択中":"未選択");
                float vl=fmaxf(dx,x+(fixed?0:frozen)),vr=fminf(dx+colw,x+w);
                uint32_t cell_id=collection_ax_id(region,t->handle,t->order[k],c,4);
                if(!(edit_visible&&g_cur->table_edit_row==t->order[k]&&g_cur->table_edit_col==c)&&collection_ax(cell_id,label,help,vl,origin+k*VTB_ROW_H,vr-vl,VTB_ROW_H,active)){
                    vtb_select(t,t->order[k],c,false);
                    if(g_cur->nav_enabled)g_cur->nav_focus=region;
                }
                if(ax_row)collection_link(cell_id,row_id,HJP_AX_CELL,k,c,selected);
            }
        }hjpRestore(vg);
    }
    if(edit_visible){
        vtb_edit_draw(t,region,ex,ey,ew);
        if(ax_table&&g_cur->table_edit_id)
            collection_link(g_cur->table_edit_id,collection_ax_id(region,t->handle,g_cur->table_edit_row,-1,14),
                HJP_AX_PLAIN,t->rank[g_cur->table_edit_row],g_cur->table_edit_col,true);
    }
    if(focus&&visible){hjpBeginPath(vg);hjpRect(vg,cx+1,cy+1,fmaxf(0,cw-2),fmaxf(0,ch-2));hjpStrokeColor(vg,TH_ACCENT);hjpStrokeWidth(vg,2);hjpStroke(vg);}
    t->drawn=end>first?end-first:0;
    g_cur->lay.y=origin+t->count*VTB_ROW_H;
    fn_scroll_end(1,&slot);
    if(t->paste_failed){
        Value warning[]={hajimu_string("貼り付けできません。列の型、範囲、入力を確認してください。")};fn_text(1,warning);free(warning[0].string.data);
    }
    if(vtb_editing(t)&&g_cur->table_edit_invalid){
        Value warning[]={hajimu_string("セルの値が不正です。修正してEnter、またはEscで取消。")};fn_text(1,warning);free(warning[0].string.data);
    }return hajimu_bool(true);
}
#endif
