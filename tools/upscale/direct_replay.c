// Offline parity check only. The live direct.so never locks pixel memory.
#include <jni.h>
#define main replay_main
#include "sr4.c"
#undef main

static AHardwareBuffer *make_image(uint64_t usage) {
    AHardwareBuffer_Desc d={.width=OW,.height=OH,.layers=1,
        .format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage=usage | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT};
    AHardwareBuffer *image=NULL;
    CHECK(AHardwareBuffer_allocate(&d,&image)==0);
    return image;
}

static void exchange(AHardwareBuffer *image,uint8_t *pixels,int write) {
    AHardwareBuffer_Desc d;
    AHardwareBuffer_describe(image,&d);
    void *mem=NULL;
    CHECK(AHardwareBuffer_lock(image,write ? AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN :
        AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,-1,NULL,&mem)==0);
    for(int y=0;y<OH;y++) for(int x=0;x<OW;x++) {
        uint8_t *p=(uint8_t *)mem+4*(y*d.stride+x);
        if(write) { memcpy(p,pixels,3); p[3]=255; }
        else { CHECK(p[3]==255); memcpy(pixels,p,3); }
        pixels+=3;
    }
    CHECK(AHardwareBuffer_unlock(image,NULL)==0);
}

static void direct_loop(const Table *q,H graph,Tensor *in,Tensor *out) {
    AHardwareBuffer *src=make_image(AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN);
    AHardwareBuffer *dst=make_image(AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN);
    VkSamplerCreateInfo si={.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .addressModeU=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    VK(vkCreateSampler(device,&si,NULL,&sampler));
    bind_image(0,src);
    bind_image(1,dst);
    record(0);
    record(1);
    FILE *input=fopen("in.rgb","rb"), *output=fopen("direct.rgb","wb");
    CHECK(input && output);
    size_t n;
    double start=ms();
    int frames=0;
    while((n=fread(result,1,sizeof result,input))) {
        CHECK(n==sizeof result);
        exchange(src,result,1);
        submit_wait(0);
        CHECK(q->graphExecute(graph,in,1,out,1,NULL,NULL)==0);
        submit_wait(1);
        exchange(dst,result,0);
        CHECK(fwrite(result,1,sizeof result,output)==sizeof result);
        frames++;
    }
    CHECK(frames && feof(input) && !fclose(input) && !fclose(output));
    printf("%d frames in %.2f ms\n",frames,ms()-start);
    close_images();
    AHardwareBuffer_release(src);
    AHardwareBuffer_release(dst);
}

int main(void) {
    char *args[]={"direct_replay","game.bin","-","-"};
    return replay_main(4,args);
}
