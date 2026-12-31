static void check_keyframes(void){
    Value list=hajimu_array(),d=make_dict(),keys=hajimu_array();
    dict_set(&d,"名前",hajimu_string("移動"));dict_set(&d,"補間",hajimu_string("線形"));
    for(int i=0;i<2;i++){Value a=hajimu_array();hajimu_array_push(&a,hajimu_number(i*10));hajimu_array_push(&a,hajimu_number(i*90));hajimu_array_push(&keys,a);}
    dict_set(&d,"キー",keys);hajimu_array_push(&list,d);
    Value args[]={hajimu_number(10),list},id=fn_kf_create(2,args);Kf*k=kf_find(id);assert(k);
    Value draw[]={id,hajimu_string("timeline-native")};
    float w=300-2*GUI_PADDING,label=w*.35f;
    frame(true,false,(int)(GUI_PADDING+label+(w-label)*.5f));g_cur->in.down=true;g_cur->in.my=14;gui_nav_begin();fn_kf_draw(2,draw);gui_nav_end();
    assert(fabs(k->time-5)<.1&&k->drag);
    frame(false,true,500);gui_nav_begin();fn_kf_draw(2,draw);gui_nav_end();
    assert(k->time==10&&!k->drag&&kf_eval(&k->track[0],k->time)==90);
    assert(fn_kf_release(1,&id).boolean);
}
