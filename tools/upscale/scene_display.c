// Isolated app_process benchmark. Keep native display staging visible in the power budget.
#include <jni.h>
#include <android/native_window_jni.h>
#include <arm_neon.h>
#include <stdio.h>
static ANativeWindow *window;
static void post_rgb(const uint8_t *src);
#define SR_SINK(data) post_rgb(data)
#define main run_scene
#include "sr4.c"
#undef main

static void post_rgb(const uint8_t *src) {
    ANativeWindow_Buffer b;
    CHECK(ANativeWindow_lock(window,&b,NULL)==0);
    CHECK(b.width==OW && b.height==OH && b.format==WINDOW_FORMAT_RGBA_8888);
    for(int y=0;y<b.height;y++) {
        uint8_t *dst=(uint8_t *)b.bits+4*b.stride*y;
        for(int x=0;x+8<=OW;x+=8) {
            uint8x8x3_t triplet=vld3_u8(src);
            uint8x8x4_t pixel={{triplet.val[0],triplet.val[1],triplet.val[2],vdup_n_u8(255)}};
            vst4_u8(dst,pixel);
            src+=24;
            dst+=32;
        }
        // 852-wide AA frames have four pixels left after the NEON loop.
        for(int x=0;x<OW%8;x++) {
            memcpy(dst,src,3);
            dst[3]=255;
            dst+=4;
            src+=3;
        }
    }
    CHECK(ANativeWindow_unlockAndPost(window)==0);
}

JNIEXPORT jint JNICALL Java_Scene_display(JNIEnv *env,jclass cls,jobject surface,jint fd) {
    (void)cls;
    window=ANativeWindow_fromSurface(env,surface);
    CHECK(window);
    CHECK(ANativeWindow_setBuffersGeometry(window,OW,OH,WINDOW_FORMAT_RGBA_8888)==0);
    CHECK(dup2(fd,STDIN_FILENO)>=0);
    close(fd);
#ifdef SCENE_AA
    char *args[]={"aa","aa.bin","-","-"};
#else
    char *args[]={"sr4","sr4.bin","-","-"};
#endif
    int rc=run_scene(4,args);
    fflush(stdout);
    ANativeWindow_release(window);
    return rc;
}
