static void check_sheet_view(void){
    Value page=make_dict(),pages=hajimu_array(),lines=hajimu_array(),line=hajimu_array();
    dict_set(&page,"幅",hajimu_number(200));dict_set(&page,"高さ",hajimu_number(100));
    for(int i=0;i<5;i++)hajimu_array_push(&line,hajimu_number((double[]){20,40,180,40,7}[i]));
    hajimu_array_push(&lines,line);dict_set(&page,"線",lines);hajimu_array_push(&pages,page);
    Value id=fn_sv_create(1,&pages);Sv*s=sv_find(id);assert(s);
    Value draw[]={id,hajimu_string("sheet-native"),hajimu_number(220)};
    SvPage*p=s->pages;double a,b,c;sv_transform(p,300-2*GUI_PADDING,220,&a,&b,&c);
    frame(true,false,(int)(GUI_PADDING+b+100*a));g_cur->in.my=(int)(c+40*a);gui_nav_begin();fn_sv_draw(3,draw);gui_nav_end();
    assert(s->selected==7);
    int mx=GUI_PADDING+100,my=110;double old,ox,oy;sv_transform(p,300-2*GUI_PADDING,220,&old,&ox,&oy);
    double wx=(mx-GUI_PADDING-ox)/old,wy=(my-oy)/old;
    frame(false,false,mx);g_cur->in.my=my;g_cur->in.scroll_y=2;gui_nav_begin();fn_sv_draw(3,draw);gui_nav_end();
    double now,nx,ny;sv_transform(p,300-2*GUI_PADDING,220,&now,&nx,&ny);
    assert(now>old&&fabs((mx-GUI_PADDING-nx)/now-wx)<1e-9&&fabs((my-ny)/now-wy)<1e-9);
    SvLine huge={-1000000,-1000000,1000000,1000000,1},clipped;
    assert(sv_clip(&huge,0,0,10,10,&clipped)&&fabs(clipped.x1)<1e-8&&fabs(clipped.x2-10)<1e-8);
    frame(false,false,500);g_cur->in.accessibility_press=collection_ax_id(gui_hash("sheet-native"),s->handle,0,0,6);
    gui_nav_begin();fn_sv_draw(3,draw);gui_nav_end();
    assert(p->zoom==1&&p->panx==0&&p->pany==0&&!g_cur->in.accessibility_press);
    assert(fn_sv_release(1,&id).boolean);
}
