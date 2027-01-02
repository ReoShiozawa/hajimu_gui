/* 可変高の仮想ツリー。全行のラベルは作成時に所有し、通常フレームでは
 * 二分探索で先頭行を求め、クリップ領域と交差する行だけを描画する。 */
#ifndef HJP_VIRTUAL_TREE_H
#define HJP_VIRTUAL_TREE_H

/* 可視要素へのアクセシビリティの押下を1回だけ処理。
 * macOSの既存ネイティブAXボタンを公開する（構造化AXOutline/AXTableではない）。 */
static uint32_t collection_ax_id(uint32_t view,int handle,int row,int column,int kind){
    char key[96];snprintf(key,sizeof(key),"collection:%u:%d:%d:%d:%d",view,handle,row,column,kind);
    return gui_hash(key);
}
static bool collection_ax(uint32_t id,const char*name,const char*help,float x,float y,float w,float h,bool enabled){
#ifdef __APPLE__
    if(!g_cur||g_cur->closing||(g_cur->modal_title[0]&&!g_cur->modal_entered)||
       !gui_visible_rect(&x,&y,&w,&h))return false;
    if(!hjp_accessibility_add(g_cur->window,id,name,help,0,x,y,w,h,enabled,false))return false;
    if(enabled&&g_cur->in.accessibility_press==id){g_cur->in.accessibility_press=0;return true;}
#else
    (void)id;(void)name;(void)help;(void)x;(void)y;(void)w;(void)h;(void)enabled;
#endif
    return false;
}
/* 描画済みの行とセルをOSへ構造化して公開する。通常の描画/Press IDは変更しない。 */
static bool collection_node(uint32_t id,uint32_t parent,int kind,int row,int col,int level,int rows,int cols,
    const char*label,float x,float y,float w,float h,bool active,bool selected,bool disclosed) {
#ifdef __APPLE__
    if(!g_cur||g_cur->closing||(g_cur->modal_title[0]&&!g_cur->modal_entered)||!gui_visible_rect(&x,&y,&w,&h))return false;
    return hjp_accessibility_add(g_cur->window,id,label,"",0,x,y,w,h,active,false)&&
        hjp_accessibility_structure(g_cur->window,id,parent,kind,row,col,level,rows,cols,selected,disclosed);
#else
    (void)id;(void)parent;(void)kind;(void)row;(void)col;(void)level;(void)rows;(void)cols;
    (void)label;(void)x;(void)y;(void)w;(void)h;(void)active;(void)selected;(void)disclosed;return false;
#endif
}
static void collection_link(uint32_t id,uint32_t parent,int kind,int row,int col,bool selected) {
#ifdef __APPLE__
    if(parent)hjp_accessibility_structure(g_cur->window,id,parent,kind,row,col,0,0,0,selected,false);
#else
    (void)id;(void)parent;(void)kind;(void)row;(void)col;(void)selected;
#endif
}
enum { VT_SLOTS = 16, VT_ROWS = 50000, VT_LABEL_BYTES = 4096, VT_TEXT_BUDGET = 8 * 1024 * 1024 };
typedef struct {
    char *label, *detail;
    int parent, child, next, depth, rank, height;
    bool open, match, chosen;
} VTreeRow;
typedef struct {
    int handle, n, count, root, selected, drawn, scroll, anchor, intra, range_anchor, chosen_count;
    bool dirty, reveal, restore, multi;
    VTreeRow *rows;
    int *order, *top;  /* top[count] は全高。最大 50000 × 160 = 800万で float でも整数が正確。 */
    char *query;
    size_t text_bytes;
} HjpVirtualTree;
static HjpVirtualTree vt_pool[VT_SLOTS];
static int vt_serial;

static bool vt_integer(Value v, int lo, int hi) {
    return v.type == VALUE_NUMBER && isfinite(v.number) && v.number >= lo && v.number <= hi &&
           v.number == floor(v.number);
}
static bool vt_text(Value v, size_t limit) {
    return v.type == VALUE_STRING && v.string.data && v.string.byte_length >= 0 &&
           (size_t)v.string.byte_length <= limit && strlen(v.string.data) == (size_t)v.string.byte_length &&
           !strpbrk(v.string.data, "\r\n\t");
}
static HjpVirtualTree *vt_lookup(Value v) {
    if (!vt_integer(v, 1, INT_MAX)) return NULL;
    for (int i = 0; i < VT_SLOTS; ++i) if (vt_pool[i].handle == (int)v.number) return &vt_pool[i];
    return NULL;
}
static void vt_free(HjpVirtualTree *t) {
    if (t->rows) for (int i = 0; i < t->n; ++i) { free(t->rows[i].label); free(t->rows[i].detail); }
    free(t->rows); free(t->order); free(t->top); free(t->query);
    memset(t, 0, sizeof(*t));
}
/* 親は必ず先行する。逆順でヒットを祖先へ伝えるので検索中だけ枝を開いても
 * 実際の開閉状態は壊れない。走査は非再帰で、深いツリーもCスタックを消費しない。 */
static void vt_project(HjpVirtualTree *t) {
    if (!t->dirty) return;
    if (t->anchor >= 0) t->restore = true;
    bool filter = t->query && *t->query;
    for (int i = 0; i < t->n; ++i) {
        VTreeRow *r = &t->rows[i]; r->rank = -1;
        r->match = !filter || strstr(r->label, t->query) || (r->detail && strstr(r->detail, t->query));
    }
    if (filter) for (int i = t->n - 1; i >= 0; --i)
        if (t->rows[i].match && t->rows[i].parent >= 0) t->rows[t->rows[i].parent].match = true;
    t->count = 0; t->top[0] = 0;
    for (int i = t->root; i >= 0;) {
        VTreeRow *r = &t->rows[i];
        if (r->match) {
            int k = t->count++; r->rank = k; t->order[k] = i;
            t->top[k + 1] = t->top[k] + r->height;
            if (r->child >= 0 && (filter || r->open)) { i = r->child; continue; }
        }
        while (i >= 0 && t->rows[i].next < 0) i = t->rows[i].parent;
        if (i >= 0) i = t->rows[i].next;
    }
    t->dirty = false;
}
/* yを含む行。行末の境界は必ず次の行に属する。全高以降はcount。 */
static int vt_rank_at(const HjpVirtualTree *t, double y) {
    int lo = 0, hi = t->count;
    while (lo < hi) { int m = lo + (hi - lo) / 2;
        if (t->top[m + 1] <= y) lo = m + 1; else hi = m;
    }
    return lo;
}
static Value fn_vtree_create(int argc, Value *argv) {
    if (argc != 1 || argv[0].type != VALUE_ARRAY || argv[0].array.length < 0 ||
        argv[0].array.length > VT_ROWS || vt_serial == INT_MAX) return hajimu_number(-1);
    HjpVirtualTree *t = NULL;
    for (int i = 0; i < VT_SLOTS && !t; ++i) if (!vt_pool[i].handle) t = &vt_pool[i];
    if (!t) return hajimu_number(-1);
    int n = argv[0].array.length, capacity = n ? n : 1;
    *t = (HjpVirtualTree){.n=n, .root=-1, .selected=-1, .anchor=-1, .range_anchor=-1, .dirty=true};
    t->rows = calloc((size_t)capacity, sizeof(*t->rows));
    t->order = malloc((size_t)capacity * sizeof(*t->order));
    t->top = malloc((size_t)(capacity + 1) * sizeof(*t->top));
    if (!t->rows || !t->order || !t->top) goto bad;
    size_t budget = 0;
    for (int i = 0; i < n; ++i) {
        Value entry = argv[0].array.elements[i];
        Value name = gui_dict_lookup(entry, "名前"), p = gui_dict_lookup(entry, "親");
        Value h = gui_dict_lookup(entry, "高さ"), d = gui_dict_lookup(entry, "補足"), o = gui_dict_lookup(entry, "展開");
        if (!vt_text(name, VT_LABEL_BYTES) || !*name.string.data || !vt_integer(p, -1, i - 1) ||
            (d.type != VALUE_NULL && !vt_text(d, VT_LABEL_BYTES)) || (o.type != VALUE_NULL && o.type != VALUE_BOOL))
            goto bad;
        bool detail = d.type == VALUE_STRING && *d.string.data;
        if (h.type != VALUE_NULL && !vt_integer(h, detail ? 40 : 20, 160)) goto bad;
        budget += (size_t)name.string.byte_length + (detail ? (size_t)d.string.byte_length : 0) + 2;
        if (budget > VT_TEXT_BUDGET) goto bad;
        VTreeRow *r = &t->rows[i]; r->parent = (int)p.number; r->child = r->next = -1;
        r->depth = r->parent < 0 ? 0 : t->rows[r->parent].depth + 1;
        r->height = h.type == VALUE_NUMBER ? (int)h.number : (detail ? 44 : 28);
        r->open = o.type == VALUE_BOOL && o.boolean;
        r->label = strdup(name.string.data); if (!r->label) goto bad;
        if (detail && !(r->detail = strdup(d.string.data))) goto bad;
    }
    /* 末尾から先頭へつなぎ、入力順を保つ。兄弟が親の直後に並ばなくてもよい。 */
    for (int i = n - 1; i >= 0; --i) {
        int p = t->rows[i].parent; int *first = p < 0 ? &t->root : &t->rows[p].child;
        t->rows[i].next = *first; *first = i;
    }
    t->text_bytes=budget;
    t->handle = ++vt_serial; vt_project(t); return hajimu_number(t->handle);
bad:
    vt_free(t); return hajimu_number(-1);
}
/* 行ID、親、開閉、選択を保持したまま、変更された表示素材だけ所有する。
 * 元の配列IDで指定する。一括検査後に最大1回のprojectionへまとめる。 */
enum { VT_UPDATE_MAX=4096 };
typedef struct { int row,height; char *label,*detail; } VtPatch;
static int vt_patch_cmp(const void*a,const void*b){
    int x=((const VtPatch*)a)->row,y=((const VtPatch*)b)->row;
    return (x>y)-(x<y);
}
static size_t vt_text_cost(const char*label,const char*detail){
    return strlen(label)+(detail?strlen(detail):0)+2;
}
/* 新しい一括編集経路は壊れたUTF-8と制御文字を拒否する。
 * 他の既存ラベルAPIの受理範囲そのものは変更しない。 */
static bool vt_printable_utf8(const char*s,size_t len){
    for(size_t i=0;i<len;){
        utf8proc_int32_t cp;
        utf8proc_ssize_t k=utf8proc_iterate((const utf8proc_uint8_t*)s+i,len-i,&cp);
        if(k<=0||cp<32||(cp>=127&&cp<=159))return false;
        i+=(size_t)k;
    }
    return true;
}
static bool vt_same_detail(const char*a,const char*b){
    return (!a&&!b)||(a&&b&&!strcmp(a,b));
}
static Value fn_vtree_batch_update(int argc,Value*argv){
    HjpVirtualTree*t=argc==2?vt_lookup(argv[0]):NULL;
    if(!t||argv[1].type!=VALUE_ARRAY||argv[1].array.length<0||argv[1].array.length>VT_UPDATE_MAX)return hajimu_bool(false);
    int count=argv[1].array.length;
    VtPatch*p=calloc(count?count:1,sizeof(*p));if(!p)return hajimu_bool(false);
    bool ok=true;size_t used=t->text_bytes;
    for(int i=0;i<count&&ok;i++){
        Value a=argv[1].array.elements[i];
        if(a.type!=VALUE_ARRAY||a.array.length!=4||!vt_integer(a.array.elements[0],0,t->n-1)||
           !vt_text(a.array.elements[1],VT_LABEL_BYTES)||!*a.array.elements[1].string.data||
           !vt_printable_utf8(a.array.elements[1].string.data,a.array.elements[1].string.byte_length)){ok=false;break;}
        Value detail=a.array.elements[2],height=a.array.elements[3];
        if(detail.type!=VALUE_NULL&&(!vt_text(detail,VT_LABEL_BYTES)||
           !vt_printable_utf8(detail.string.data,detail.string.byte_length))){ok=false;break;}
        bool have_detail=detail.type==VALUE_STRING&&*detail.string.data;
        if(!vt_integer(height,have_detail?40:20,160)){ok=false;break;}
        p[i].row=(int)a.array.elements[0].number;p[i].height=(int)height.number;
        p[i].label=strdup(a.array.elements[1].string.data);
        p[i].detail=have_detail?strdup(detail.string.data):NULL;
        if(!p[i].label||(have_detail&&!p[i].detail))ok=false;
    }
    if(ok){
        qsort(p,(size_t)count,sizeof(*p),vt_patch_cmp);
        for(int i=0;i<count&&ok;i++){
            if(i&&p[i].row==p[i-1].row){ok=false;break;}
            VTreeRow*old=t->rows+p[i].row;
            used-=vt_text_cost(old->label,old->detail);
            used+=vt_text_cost(p[i].label,p[i].detail);
        }
        if(used>VT_TEXT_BUDGET)ok=false;
    }
    if(ok){
        for(int i=0;i<count;i++){
            VTreeRow*old=t->rows+p[i].row;
            if(old->height==p[i].height&&!strcmp(old->label,p[i].label)&&vt_same_detail(old->detail,p[i].detail))continue;
            free(old->label);free(old->detail);
            old->label=p[i].label;old->detail=p[i].detail;old->height=p[i].height;
            p[i].label=p[i].detail=NULL;t->dirty=true;
        }
        t->text_bytes=used;
    }
    for(int i=0;i<count;i++){free(p[i].label);free(p[i].detail);}free(p);
    return hajimu_bool(ok);
}
static Value fn_vtree_visible_row(int argc,Value*argv){
    HjpVirtualTree*t=argc==2?vt_lookup(argv[0]):NULL;
    if(!t)return hajimu_null();vt_project(t);
    if(!vt_integer(argv[1],0,t->count-1))return hajimu_null();
    int id=t->order[(int)argv[1].number];VTreeRow*r=t->rows+id;
    Value out=make_dict();
    dict_set(&out,"行番号",hajimu_number(id));dict_set(&out,"親",hajimu_number(r->parent));
    dict_set(&out,"名前",hajimu_string(r->label));dict_set(&out,"補足",r->detail?hajimu_string(r->detail):hajimu_null());
    dict_set(&out,"高さ",hajimu_number(r->height));dict_set(&out,"深さ",hajimu_number(r->depth));
    dict_set(&out,"選択",hajimu_bool(r->chosen));dict_set(&out,"展開",hajimu_bool(r->open));
    return out;
}
static Value fn_vtree_release(int argc, Value *argv) {
    HjpVirtualTree *t = argc == 1 ? vt_lookup(argv[0]) : NULL;
    if (!t) return hajimu_bool(false);
    vt_free(t); return hajimu_bool(true);
}
static Value fn_vtree_open(int argc, Value *argv) {
    HjpVirtualTree *t = argc == 3 ? vt_lookup(argv[0]) : NULL;
    if (!t || !vt_integer(argv[1], 0, t->n-1) || argv[2].type != VALUE_BOOL) return hajimu_bool(false);
    VTreeRow *r = &t->rows[(int)argv[1].number];
    if (r->child < 0) return hajimu_bool(false);
    if (r->open != argv[2].boolean) { r->open = argv[2].boolean; t->dirty = true; }
    return hajimu_bool(true);
}
static Value fn_vtree_filter(int argc, Value *argv) {
    HjpVirtualTree *t = argc == 2 ? vt_lookup(argv[0]) : NULL;
    if (!t || !vt_text(argv[1], VT_LABEL_BYTES)) return hajimu_bool(false);
    if (strcmp(t->query ? t->query : "", argv[1].string.data)) {
        char *next = strdup(argv[1].string.data); if (!next) return hajimu_bool(false);
        free(t->query); t->query = next; t->dirty = true;
    }
    return hajimu_bool(true);
}
static void vt_choose(HjpVirtualTree *t,int row,bool extend,bool toggle) {
    if(t->multi&&toggle&&row>=0){
        VTreeRow*r=&t->rows[row]; r->chosen=!r->chosen;t->chosen_count+=r->chosen?1:-1;
        t->range_anchor=row; t->selected=row;
    } else if(t->multi&&extend&&row>=0&&t->range_anchor>=0&&t->rows[t->range_anchor].rank>=0){
        int a=t->rows[t->range_anchor].rank,b=t->rows[row].rank;
        if(a>b){int swap=a;a=b;b=swap;}
        t->chosen_count=0;
        for(int i=0;i<t->n;i++){int k=t->rows[i].rank;t->rows[i].chosen=k>=a&&k<=b;t->chosen_count+=t->rows[i].chosen;}
        t->selected=row;
    } else {
        if(t->chosen_count==1 && t->selected>=0 && t->rows[t->selected].chosen)t->rows[t->selected].chosen=false;
        else if(t->chosen_count)for(int i=0;i<t->n;i++)t->rows[i].chosen=false;
        t->chosen_count=0;
        if(row>=0){t->rows[row].chosen=true;t->chosen_count=1;}
        t->range_anchor=t->selected=row;
    }
}
static Value fn_vtree_multi(int argc,Value*argv){
    HjpVirtualTree*t=argc==2?vt_lookup(argv[0]):NULL;
    if(!t||argv[1].type!=VALUE_BOOL)return hajimu_bool(false);
    if(t->multi!=argv[1].boolean){t->multi=argv[1].boolean;vt_choose(t,t->selected,false,false);}
    return hajimu_bool(true);
}
static Value fn_vtree_selection(int argc,Value*argv){
    HjpVirtualTree*t=argc==1?vt_lookup(argv[0]):NULL;Value out=hajimu_array();
    if(t)for(int i=0;i<t->n;i++)if(t->rows[i].chosen)hajimu_array_push(&out,hajimu_number(i));
    return out;
}
static Value fn_vtree_mark(int argc,Value*argv){
    HjpVirtualTree*t=argc==3?vt_lookup(argv[0]):NULL;
    if(!t||!t->multi||!vt_integer(argv[1],0,t->n-1)||!vt_text(argv[2],32))return hajimu_bool(false);
    vt_project(t);int row=(int)argv[1].number;
    if(t->rows[row].rank<0)return hajimu_bool(false);
    const char*mode=argv[2].string.data;
    if(strcmp(mode,"追加解除")&&strcmp(mode,"範囲")&&strcmp(mode,"単一"))return hajimu_bool(false);
    vt_choose(t,row,!strcmp(mode,"範囲"),!strcmp(mode,"追加解除"));t->reveal=true;return hajimu_bool(true);
}
static Value fn_vtree_select(int argc, Value *argv) {
    HjpVirtualTree *t = argc == 2 ? vt_lookup(argv[0]) : NULL;
    if (!t || !vt_integer(argv[1], -1, t->n-1)) return hajimu_bool(false);
    int row = (int)argv[1].number;
    if (row >= 0 && t->query && *t->query) {
        vt_project(t); if (t->rows[row].rank < 0) return hajimu_bool(false);
    } else if (row >= 0) {
        for (int p = t->rows[row].parent; p >= 0; p = t->rows[p].parent)
            if (!t->rows[p].open) { t->rows[p].open = true; t->dirty = true; }
    }
    vt_project(t); vt_choose(t,row,false,false); t->reveal = row >= 0; return hajimu_bool(true);
}
static Value fn_vtree_state(int argc, Value *argv) {
    HjpVirtualTree *t = argc == 1 ? vt_lookup(argv[0]) : NULL;
    if (!t) return hajimu_null();
    vt_project(t); Value d = make_dict();
    dict_set(&d, "選択", hajimu_number(t->selected)); dict_set(&d, "全件", hajimu_number(t->n));
    dict_set(&d, "表示件数", hajimu_number(t->count)); dict_set(&d, "全高", hajimu_number(t->top[t->count]));
    dict_set(&d, "前回描画行数", hajimu_number(t->drawn)); dict_set(&d, "縦位置", hajimu_number(t->scroll));
    dict_set(&d, "選択件数", hajimu_number(t->chosen_count));
    return d;
}
/* 選択を「表示中の順位」でなく元の行番号として保持する。
 * 例: 別の親を閉じても、選択とキー操作の対象は同じ部品に残る。 */
static void vt_keyboard(HjpVirtualTree *t, float page) {
    if (!t->count || g_cur->focused || g_cur->nav_direction || g_cur->nav_transition || g_cur->composition[0] || g_cur->in.ime_committed) return;
    GuiInput *in = &g_cur->in;
    int cur = t->selected < 0 ? -1 : t->rows[t->selected].rank, dest = cur;
    if (in->key_up || in->key_down || in->key_home || in->key_end) dest = gui_nav_index(cur, t->count);
    else if (in->last_key == HJPK_PAGEUP || in->last_key == HJPK_PAGEDOWN) {
        bool down = in->last_key == HJPK_PAGEDOWN; in->last_key = 0;
        if (cur < 0) dest = down ? 0 : t->count - 1;
        else {
            dest = vt_rank_at(t, t->top[cur] + (down ? page : -page));
            /* 行が画面より高い時でも1操作につき最低1行は進む。 */
            if (dest == cur) dest += down ? 1 : -1;
            if (dest < 0) dest = 0;
            if (dest >= t->count) dest = t->count - 1;
        }
    } else if ((in->key_left || in->key_right) && cur >= 0) {
        VTreeRow *r = &t->rows[t->selected]; bool right = in->key_right;
        in->key_left = in->key_right = false; in->last_key = 0;
        bool filtered = t->query && *t->query;
        if (!filtered && r->child >= 0 && r->open != right) {
            r->open = right; t->dirty = true;
        } else if (!right && r->parent >= 0) dest = t->rows[r->parent].rank;
        else if (right && cur + 1 < t->count && t->rows[t->order[cur+1]].parent == t->selected) dest = cur+1;
    } else if(t->multi&&in->last_key==' '&&cur>=0){
        vt_choose(t,t->selected,false,true);in->last_key=0;return;
    } else return;
    if (dest >= 0 && dest < t->count) {
        int row=t->order[dest];if(row!=t->selected)vt_choose(t,row,in->mod_shift,false);
        t->reveal = true;
    }
}
static void vt_draw_row(const VTreeRow *r, bool selected, bool hover, bool opened,
                        float x, float y, float w) {
    Hjpcontext *vg = g_cur->vg;
    if (selected || hover) {
        hjpBeginPath(vg); hjpRect(vg, x, y, w, r->height);
        hjpFillColor(vg, selected ? TH_ACCENT : TH_WIDGET_HOVER); hjpFill(vg);
    }
    /* 深い階層でラベル全体が画面の右に押し出されないよう、字下げだけ制限する。 */
    x += fminf((float)r->depth * 16, fmaxf(0, w * 0.45f)) + 4;
    float cy = y + r->height * 0.5f;
    hjpFontFaceId(vg, g_cur->font_id); hjpTextAlign(vg, HJP_ALIGN_LEFT | HJP_ALIGN_MIDDLE);
    hjpFillColor(vg, selected ? TH_CHECK : TH_TEXT); hjpFontSize(vg, 12);
    if (r->child >= 0) hjpText(vg, x, cy, opened ? "▼" : "▶", NULL);
    hjpFontSize(vg, GUI_FONT_SIZE);
    hjpText(vg, x + 18, r->detail ? cy - 8 : cy, r->label, NULL);
    if (r->detail) {
        hjpFillColor(vg, selected ? TH_CHECK : TH_TEXT_DIM); hjpFontSize(vg, 12);
        hjpText(vg, x + 18, cy + 10, r->detail, NULL);
    }
}
static Value fn_vtree_draw(int argc, Value *argv) {
    HjpVirtualTree *t = argc == 3 ? vt_lookup(argv[0]) : NULL;
    if (!g_cur || !t || !gui_scroll_name_valid(argv[1]) || !vt_integer(argv[2], 1, 8192)) return hajimu_number(-1);
    Value area[] = {hajimu_number(0), argv[2], argv[1]};
    Value slot = fn_scroll_begin(3, area);
    if (slot.type != VALUE_NUMBER || slot.number < 0) return hajimu_number(-1);
    GuiScrollRegion *sr = &g_scrolls[(int)slot.number];
    float x = sr->x, y = sr->y, w = fmaxf(0, sr->w - GUI_SCROLLBAR_W), h = sr->h;
    float cx = x, cy = y, cw = w, ch = h;
    bool visible = gui_visible_rect(&cx, &cy, &cw, &ch);
    bool active = !g_disabled && !g_cur->closing && (!g_cur->modal_title[0] || g_cur->modal_entered);
    bool focus = gui_nav_register(gui_hash(argv[1].string.data), x, y, w, h);
    vt_project(t);
    if (visible && focus && active) { vt_keyboard(t, ch); vt_project(t); }
    if (t->restore) {
        int a = t->anchor;
        while (a >= 0 && t->rows[a].rank < 0) a = t->rows[a].parent;
        sr->scroll_y = a < 0 ? 0 : t->top[t->rows[a].rank] + (a == t->anchor ? t->intra : 0);
        t->restore = false;
    }
    if (visible && t->reveal) {
        int k = t->selected < 0 ? -1 : t->rows[t->selected].rank;
        if (k >= 0) {
            float view = sr->scroll_y + cy - y;
            if (t->top[k] < view || t->top[k+1] - t->top[k] >= ch) sr->scroll_y = t->top[k] - (cy-y);
            else if (t->top[k+1] > view + ch) sr->scroll_y = t->top[k+1] - ch - (cy-y);
        }
        t->reveal = false;
    }
    int total = t->top[t->count]; float origin;
    sr->scroll_y = fmaxf(0, fminf(sr->scroll_y, total-h)); origin = y - sr->scroll_y;
    bool pointer = visible && active && gui_hit(g_cur->in.mx, g_cur->in.my, cx,cy,cw,ch);
    bool filtered = t->query && *t->query;
    uint32_t ax_root=collection_ax_id(gui_hash(argv[1].string.data),t->handle,-1,-1,10);
    bool ax_outline=visible&&collection_node(ax_root,0,HJP_AX_OUTLINE,-1,-1,0,t->count,1,
        argv[1].string.data,cx,cy,cw,ch,active,false,false);
    t->drawn = 0;
    if (visible) for (int k = vt_rank_at(t, cy-origin); k < t->count && origin+t->top[k] < cy+ch; ++k) {
        int i = t->order[k]; VTreeRow *r = &t->rows[i]; float ry = origin + t->top[k];
        bool hover = pointer && g_cur->in.my >= ry && g_cur->in.my < ry+r->height;
        char desc[160];snprintf(desc,sizeof(desc),"階層%d、表示%d/%d、%s",r->depth+1,k+1,t->count,r->chosen?"選択中":"未選択");
        float cut=r->child>=0?fminf(w,fminf(r->depth*16.f,w*.45f)+25):0;
        uint32_t row_id=collection_ax_id(gui_hash(argv[1].string.data),t->handle,i,-1,11);
        bool axis_row=ax_outline&&collection_node(row_id,ax_root,HJP_AX_ROW,k,-1,r->depth,0,0,
            r->label,x,ry,w,r->height,active,r->chosen,filtered||r->open);
        uint32_t select_id=collection_ax_id(gui_hash(argv[1].string.data),t->handle,i,0,1);
        uint32_t open_id=collection_ax_id(gui_hash(argv[1].string.data),t->handle,i,0,2);
        bool ax_move=collection_ax(select_id,r->label,desc,x+cut,ry,w-cut,r->height,active);
        bool ax_open=r->child>=0&&collection_ax(open_id,
          filtered?"検索による展開":r->open?"枝を閉じる":"枝を開く",r->label,x,ry,cut,r->height,active&&!filtered);
        if(axis_row){
            collection_link(select_id,row_id,HJP_AX_PLAIN,k,0,r->chosen);
            if(r->child>=0)collection_link(open_id,row_id,HJP_AX_PLAIN,k,1,false);
        }
        if(ax_move||ax_open){
            vt_choose(t,i,false,false);
            if(g_cur->nav_enabled)g_cur->nav_focus=gui_hash(argv[1].string.data);
        }
        if(ax_open){r->open=!r->open;t->dirty=true;}
        if (hover && g_cur->in.clicked) {
            vt_choose(t,i,g_cur->in.mod_shift,g_cur->in.mod_ctrl);
            if (r->child >= 0 && !filtered && g_cur->in.mx < x + 22 + fminf((float)r->depth*16, w*.45f)) {
                r->open = !r->open; t->dirty = true;
            }
        }
        vt_draw_row(r, r->chosen, hover, filtered || r->open, x, ry, w);
        if(t->multi && i==t->selected && focus){
            hjpBeginPath(g_cur->vg);hjpRect(g_cur->vg,x+1,ry+1,fmaxf(0,w-2),r->height-2);
            hjpStrokeColor(g_cur->vg,TH_TEXT);hjpStrokeWidth(g_cur->vg,1);hjpStroke(g_cur->vg);
        }
        ++t->drawn;
    }
    if (visible && focus) {
        hjpBeginPath(g_cur->vg); hjpRect(g_cur->vg, cx+1, cy+1, fmaxf(0,cw-2), fmaxf(0,ch-2));
        hjpStrokeWidth(g_cur->vg, 2); hjpStrokeColor(g_cur->vg, TH_ACCENT); hjpStroke(g_cur->vg);
    }
    g_cur->lay.y = origin + total;
    fn_scroll_end(1, &slot);
    t->scroll = (int)sr->scroll_y;
    int top = vt_rank_at(t, t->scroll);
    t->anchor = top == t->count ? -1 : t->order[top];
    t->intra = top == t->count ? 0 : t->scroll - t->top[top];
    return hajimu_number(t->selected);
}
#endif
