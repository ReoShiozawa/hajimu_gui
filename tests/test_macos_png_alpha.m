// 透明画素に以前のメモリの内容が残らないことを、実際のデコーダーで検査する。
// clang -fobjc-arc tests/test_macos_png_alpha.m ./hajimu_gui.hjp -framework Cocoa -o /tmp/test_png
// MallocScribble=1 /tmp/test_png
#import <Cocoa/Cocoa.h>
#include <assert.h>
#include "../src/hjp_platform.h"

int main(void) {
    @autoreleasepool {
        NSBitmapImageRep *src = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:NULL pixelsWide:3 pixelsHigh:1
            bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
            colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:12 bitsPerPixel:32];
        const unsigned char rgba[] = {0,0,0,0, 128,128,128,128, 255,255,255,255};
        memcpy(src.bitmapData, rgba, sizeof rgba);
        NSData *png = [src representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
        assert(png.length > 0);
        for (int i = 0; i < 32; i++) {
            int w = 0, h = 0;
            unsigned char *out = hjp_image_load_mem(png.bytes, (int)png.length, &w, &h);
            assert(out && w == 3 && h == 1);
            assert(!memcmp(out, rgba, sizeof rgba));
            hjp_image_free(out);
        }
    }
    return 0;
}
