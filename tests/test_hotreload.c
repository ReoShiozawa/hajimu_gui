#include "../src/hjp_hotreload.h"
#include <assert.h>
#include <stdio.h>

int main(int argc, char **argv) {
    assert(argc == 2);
    HjpHotReloader hr;
    hjp_hotreload_init(&hr, 1);
    int old_id = hjp_hotreload_watch(&hr, argv[1]);
    assert(old_id >= 0);
    hjp_hotreload_unwatch(&hr, old_id);
    int id = -1;
    for (int i=0;i<HJP_HOTRELOAD_MAX_WATCHES+2;++i) {
        id = hjp_hotreload_watch(&hr, argv[1]);
        assert(id != old_id && id >= 0);
        if (i != HJP_HOTRELOAD_MAX_WATCHES+1) hjp_hotreload_unwatch(&hr,id);
    }
    hjp_hotreload_unwatch(&hr,old_id);
    FILE *f = fopen(argv[1],"wb"); assert(f);
    assert(fputs("change",f)>=0 && fclose(f)==0);
    assert(hjp_hotreload_poll(&hr,1)==1 && hjp_hotreload_changed(&hr,id));
    hjp_hotreload_reset(&hr,id); assert(!hjp_hotreload_changed(&hr,id));
    assert(!remove(argv[1]));
    assert(hjp_hotreload_poll(&hr,2)==1 && hjp_hotreload_changed(&hr,id));
    assert(!hjp_hotreload_changed(&hr,old_id));
    puts("hot reload lifetime and change tests passed");
}
