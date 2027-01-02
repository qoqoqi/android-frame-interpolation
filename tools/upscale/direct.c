// Single-use app_process JNI entry point. No pixel arrays or CPU mappings of images.
#include <jni.h>
#define main replay_main
#include "sr4.c"
#undef main
static JNIEnv *env;
static jclass owner;

static void direct_loop(const Table *q,H graph,Tensor *in,Tensor *out) {
    jmethodID next=(*env)->GetStaticMethodID(env,owner,"next","()Z");
    jmethodID post=(*env)->GetStaticMethodID(env,owner,"post","()V");
    jmethodID buffer=(*env)->GetStaticMethodID(env,owner,"buffer","(I)Landroid/hardware/HardwareBuffer;");
    CHECK(next && post && buffer && timing);
    VkSamplerCreateInfo si={.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .addressModeU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    VK(vkCreateSampler(device,&si,NULL,&sampler));
    int index=0;
    while ((*env)->CallStaticBooleanMethod(env,owner,next)) {
        VK(vkResetCommandPool(device,pool,0));
        for(int i=0;i<2;i++) {
            jobject obj=(*env)->CallStaticObjectMethod(env,owner,buffer,i);
            CHECK(obj);
            bind_image(i,AHardwareBuffer_fromHardwareBuffer(env,obj));
            (*env)->DeleteLocalRef(env,obj);
        }
        record(0);
        record(1);
        double a=ms();
        submit_wait(0);
        double b=ms();
        CHECK(q->graphExecute(graph,in,1,out,1,NULL,NULL)==0);
        double c=ms();
        submit_wait(1);
        double d=ms();
        (*env)->CallStaticVoidMethod(env,owner,post);
        if ((*env)->ExceptionCheck(env)) break;
        printf("gpu,%d,%.3f,%.6f,%.6f\n",index,d,gpuMs[0],gpuMs[1]);
        printf("%d,%.6f,%.6f,%.6f,%.6f\n",index,b-a,c-b,d-c,d-a);
        index++;
    }
    close_images();
    fflush(stdout);
}

JNIEXPORT jint JNICALL Java_Direct_run(JNIEnv *e,jclass cls) {
    env=e;
    owner=cls;
    char *args[]={"direct","game.bin","-","-"};
    return replay_main(4,args);
}
