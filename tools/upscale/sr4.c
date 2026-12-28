// Offline, one-process HTP replay. Fixed tensor sizes and model layout from train4.py.
#include "htp253.h"
#include <arm_neon.h>

#ifdef SCENE_AA
#ifndef SR_VK
#error AA requires Vulkan
#endif
enum { W=426, HEIGHT=240, N=W*HEIGHT, OW=2*W, OH=2*HEIGHT };
static uint8_t luma[4*N], residual[4*N], result[12*N];
typedef uint8_t AAFrame[12*N];
#else
enum { W = 426, HEIGHT = 240, N = W*HEIGHT, OW = 4*W, OH=4*HEIGHT };
static uint8_t luma[N], residual[16*N], rgb[3*N], result[48*N];
static float horizontal[HEIGHT][OW*3], taps[4][4];

#endif

static double ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec*1000. + t.tv_nsec/1e6;
}

#ifndef SCENE_AA
static int clamp(int x, int top) { return x < 0 ? 0 : x > top ? top : x; }

static void init_taps(void) {
    for (int i = 0; i < 4; ++i) {
        float f = (i+.5f)/4-.5f;
        for (int k = 0; k < 4; ++k) {
            float x = fabsf(f-floorf(f)+1-k);
            taps[i][k] = x <= 1 ? (1.25f*x-2.25f)*x*x+1 : ((-.75f*x+3.75f)*x-6)*x+3;
        }
    }
}

static void restore(const uint8_t *inputRgb) {
    float32x4_t weights[4];
    for (int k=0; k<4; ++k) {
        weights[k]=(float32x4_t){taps[2][k], taps[3][k], taps[0][k], taps[1][k]};
    }
    for (int y=0; y<HEIGHT; ++y) {
        // Four subpixel phases of one interval have the same source taps.
        for (int i=-1; i<W; ++i) {
            float32x4x3_t pixel;
            for (int c=0; c<3; ++c) pixel.val[c]=vdupq_n_f32(0);
            for (int k=0; k<4; ++k) {
                const uint8_t *src=inputRgb+3*(y*W+clamp(i-1+k,W-1));
                for (int c=0; c<3; ++c)
                    pixel.val[c]=vfmaq_n_f32(pixel.val[c],weights[k],src[c]);
            }
            int offset=3*(4*i+2);
            if (i<0 || i==W-1) {
                float border[12];
                vst3q_f32(border,pixel);
                memcpy(horizontal[y]+(i<0 ? 0 : offset),border+(i<0 ? 6 : 0),6*sizeof(float));
            } else vst3q_f32(horizontal[y]+offset,pixel);
        }
    }
    // 8 output pixels = two adjacent 4x4 residual blocks. Replicate each
    // residual for RGB, with the fourth row ending exactly on the boundary.
    const uint8x8_t index[3] = {
        {0,0,0,1,1,1,2,2}, {2,3,3,3,4,4,4,5}, {5,5,6,6,6,7,7,7}
    };
    for (int y = 0; y < HEIGHT*4; y++) {
        const float *rows[4], *t = taps[y%4];
        for (int k = 0; k < 4; k++) rows[k] = horizontal[clamp((y+2)/4-2+k, HEIGHT-1)];
        for (int x = 0; x < OW; x += 8) {
            const uint8_t *r = residual + ((y/4)*W+x/4)*16+(y%4)*4;
            uint8x8_t delta;
            memcpy(&delta, r, 4);
            memcpy((uint8_t*)&delta+4, r+16, 4);
            for (int c = 0; c < 3; c++) {
                int j = 3*x+8*c;
                int16x4_t base[2];
                for (int m=0; m<2; ++m) {
                    int p=j+4*m;
                    float32x4_t v=vmulq_n_f32(vld1q_f32(rows[0]+p),t[0]);
                    for (int k=1; k<4; ++k) v=vfmaq_n_f32(v,vld1q_f32(rows[k]+p),t[k]);
                    base[m]=vmovn_s32(vcvtnq_s32_f32(v));
                }
                int16x8_t correction = vreinterpretq_s16_u16(vsubl_u8(vtbl1_u8(delta,index[c]),vdup_n_u8(128)));
                vst1_u8(result+y*OW*3+j,vqmovun_s16(vaddq_s16(vcombine_s16(base[0],base[1]),correction)));
            }
        }
    }
}
// A second, unmeasured pass checks a proxy task on real game pixels.
// Crop 424x240, average 4x4 to 106x60 and replicate-pad to fit the fixed graph.
static void proxy_input(void) {
    for (int y=0; y<HEIGHT; y++) {
        for (int x=0; x<W; x++) {
            int sum=0;
            for (int j=0; j<4; ++j)
                for (int k=0; k<4; ++k)
                    {
                        const uint8_t *p=rgb+3*((4*clamp(y,59)+j)*W+4*clamp(x,105)+k);
                        sum+=(77*p[0]+150*p[1]+29*p[2]+128)>>8;
                    }
            luma[y*W+x]=(sum+8)/16;
        }
    }
}

static void proxy_score(int frame) {
    long base=0, corrected=0;
    // Ignore 16 pixels on each border.
    for (int y=16; y<224; ++y)
        for (int x=16; x<408; ++x) {
            const float *tx=taps[x%4], *ty=taps[y%4];
            float v=0;
            for (int j=0; j<4; j++)
                for (int k=0; k<4; k++)
                    v+=tx[k]*ty[j]*luma[((y+2)/4-2+j)*W+(x+2)/4-2+k];
            int delta=residual[(y/4*W+x/4)*16+(y%4)*4+x%4]-128;
            const uint8_t *p=rgb+3*(y*W+x);
            int ref=(77*p[0]+150*p[1]+29*p[2]+128)>>8;
            base+=abs(ref-clamp(lrintf(v),255));
            corrected+=abs(ref-clamp(lrintf(v)+delta,255));
        }
    printf("proxy,%d,%.6f,%.6f\n",frame,base/(392.*208),corrected/(392.*208));
}

static uint8_t reference[48*N];

static void reduce_reference(void) {
    for (int y=0; y<HEIGHT; ++y)
        for (int x=0; x<W; ++x)
            for (int c=0; c<3; ++c) {
                int sum=0;
                for (int dy=0; dy<4; ++dy)
                    for (int dx=0; dx<4; ++dx)
                        sum+=reference[3*((4*y+dy)*OW+4*x+dx)+c];
                rgb[3*(y*W+x)+c]=(sum+8)/16;
            }
}

static void score_reference(int frame) {
    long htp=0, cubic=0;
    for (int i=0; i<48*N; ++i) htp+=abs(result[i]-reference[i]);
    memset(residual,128,sizeof residual);
    restore(rgb);
    for (int i=0; i<48*N; ++i) cubic+=abs(result[i]-reference[i]);
    printf("paired,%d,%.6f,%.6f\n",frame,cubic/(48.*N),htp/(48.*N));
}

#endif

#define CALL(expr) do { Err err = (expr); if (err) { fprintf(stderr, "%s: %llu\n", #expr, (unsigned long long)err); return 1; } } while (0)

#ifdef SR_VK
#include "sr4_vk.h"
#ifdef DIRECT_AHB
static void direct_loop(const Table *, H, Tensor *, Tensor *);
#endif
#endif

#ifndef SR_SINK
#define SR_SINK(data) ((void)0)
#endif

int main(int argc, char **argv) {
    if (argc != 4) return fprintf(stderr,"sr4 model.bin input.rgb output.rgb\n"), 2;
    int paired = !strcmp(argv[2],"-") && !strcmp(argv[3],"paired");
#ifdef SCENE_AA
    if (paired || getenv("SR_COMPARE")) return 2;
#endif
    int live = paired || (!strcmp(argv[2],"-") && !strcmp(argv[3],"-"));
    FILE *model = fopen(argv[1],"rb"), *input = live ? stdin : fopen(argv[2],"rb");
    if (!model || !input) return 2;
    void *lib = dlopen("libQnnHtp.so", RTLD_NOW);
    if (!lib) return fprintf(stderr,"%s\n",dlerror()), 1;
    Err (*get)(const Iface***, uint32_t*) = dlsym(lib, "QnnInterface_getProviders");
    const Iface **list;
    uint32_t count;
    if (!get || get(&list, &count) || !count || list[0]->backendId != 6 ||
        memcmp(list[0]->v, (uint32_t[]){2,42,0,5,53,0}, 24)) return 3;
    const Table *q = &list[0]->t;
    const char *build = NULL;
    CALL(q->backendGetBuildId(&build));
    if (!build || strcmp(build, "v2.53.0.261127142438")) return 3;
    fprintf(stderr,"%s %s\n", list[0]->providerName, build);
    H backend = NULL, context = NULL, graph = NULL;
    CALL(q->backendCreate(NULL, NULL, &backend));
    CALL(q->contextCreate(backend, NULL, NULL, &context));
    CALL(q->graphCreate(context, "sr4", NULL, &graph));
    const float scale = 1.f/255;
    static uint32_t dims[4][4], weights[3][4], biases[3][1];
    static uint32_t sd[]={2}, pd[]={2,2}, stride[]={1,1}, pad[]={1,1,1,1};
    static uint8_t data[3][9*32*32];
    static int32_t bias[3][32];
    static char names[3][6][12];
#ifdef SCENE_AA
    int channels[]={4,16,16,4};
#else
    int channels[]={1,32,32,16};
#endif
    for (int i=0; i<4; ++i)
        memcpy(dims[i], (uint32_t[]){1,HEIGHT,W,channels[i]}, sizeof dims[i]);
    Tensor in = mk("input",0,UFIXED_8,4,dims[0],scale,0,NULL,0);
    CALL(q->tensorCreateGraphTensor(graph,&in));
    Tensor prev = in;
    for (int i=0; i<3; ++i) {
        int c=channels[i], o=channels[i+1];
        size_t n=9*c*o;
        float sw;
        if (fread(&sw,4,1,model)!=1 || !(sw>0 && sw<1) ||
            fread(data[i],1,n,model)!=n || fread(bias[i],4,o,model)!=(size_t)o) return 2;
        memcpy(weights[i], (uint32_t[]){3,3,c,o}, sizeof weights[i]);
        biases[i][0]=o;
        for (int j=0; j<6; j++) snprintf(names[i][j],12,"l%d_%d",i,j);
        Tensor inputs[]={prev, mk(names[i][0],4,UFIXED_8,4,weights[i],sw,-128,data[i],n),
                        mk(names[i][1],4,SFIXED_32,1,biases[i],scale*sw,0,bias[i],4*o)};
        Tensor out=mk(names[i][2],i==2?1:3,UFIXED_8,4,dims[i+1],scale,i==2?-128:0,NULL,0);
        Param params[]={{.paramType=1,.name="stride",.t=mk(names[i][3],4,UINT_32,1,sd,0,0,stride,8)},
                        {.paramType=1,.name="pad_amount",.t=mk(names[i][4],4,UINT_32,2,pd,0,0,pad,16)}};
        for (int j=1; j<3; j++) CALL(q->tensorCreateGraphTensor(graph,&inputs[j]));
        for (int j=0; j<2; j++) CALL(q->tensorCreateGraphTensor(graph,&params[j].t));
        CALL(q->tensorCreateGraphTensor(graph,&out));
        OpConfig op={1,{names[i][5],"qti.aisw","Conv2d",2,params,3,inputs,1,&out}};
        CALL(q->graphAddNode(graph,op));
        prev=out;
    }
    fclose(model);
    CALL(q->graphFinalize(graph,NULL,NULL));
    in.v.buf.data=luma;
    in.v.buf.size=sizeof luma;
    prev.v.buf.data=residual;
    prev.v.buf.size=sizeof residual;
#ifndef SCENE_AA
    init_taps();
#endif
#ifdef SR_VK
    Tensor sharedIn=in, sharedOut=prev;
    vk_setup(q,context,&sharedIn,&sharedOut);
#ifdef DIRECT_AHB
    CHECK(live);
    direct_loop(q,graph,&sharedIn,&sharedOut);
#else
    const int compare = getenv("SR_COMPARE") != NULL;
    uint8_t *source=storage[0].addr, *rendered=storage[3].addr;
#endif
#else
    uint8_t *source=rgb, *rendered=result;
#endif
#ifndef DIRECT_AHB
    FILE *output = live ? stdout : fopen(argv[3],"wb");
    if (!output) return 2;
    puts("frame,prepare_ms,execute_ms,restore_ms,total_ms");
    int index=0;
    for (;;) {
#ifdef SCENE_AA
        size_t n=fread(source,1,sizeof(AAFrame),input);
        if (!n && feof(input)) break;
        if (n!=sizeof(AAFrame)) return 2;
#else
        size_t bytes=paired ? sizeof reference : sizeof rgb;
        size_t n=fread(paired ? reference : source,1,bytes,input);
        if (!n && feof(input)) break;
        if (n!=bytes) return 2;
        if (paired) {
            reduce_reference();
            if (source!=rgb) memcpy(source,rgb,sizeof rgb);
        }
#endif
#ifdef SR_VK
        double times[2][4]={{0}};
        for (int pass=0; pass<=compare; ++pass) {
            int gpu = !compare || ((index+pass)%2==0);
            for (int warm=index?0:10; warm>=0; --warm) {
                double a=ms();
                if (gpu) submit_wait(0);
                else for (int j=0;j<N;++j)
                    luma[j]=(77*source[3*j]+150*source[3*j+1]+29*source[3*j+2]+128)>>8;
                double b=ms();
                CALL(q->graphExecute(graph,gpu?&sharedIn:&in,1,gpu?&sharedOut:&prev,1,NULL,NULL));
                double c=ms();
                if (gpu) submit_wait(1);
#ifndef SCENE_AA
                else restore(source);
#endif
                double d=ms();
                double *t=times[gpu];
                t[0]=b-a; t[1]=c-b; t[2]=d-c; t[3]=d-a;
            }
        }
        if(timing) printf("gpu,%d,%.3f,%.6f,%.6f\n",index,ms(),gpuMs[0],gpuMs[1]);
        double *v=times[1];
        printf("%d,%.6f,%.6f,%.6f,%.6f\n",index,v[0],v[1],v[2],v[3]);
        if (compare) {
            double *t=times[0];
            unsigned sum=0,peak=0;
            for (int i=0;i<(int)sizeof result;i++) {
                unsigned err=abs(rendered[i]-result[i]);
                sum+=err;
                if(err>peak) peak=err;
            }
            printf("compare,%d,%.6f,%.6f,%.6f,%.6f,%u,%u\n",index,t[0],t[1],t[2],t[3],sum,peak);
        }
#else
        for (int warm=index?0:10; warm>=0; --warm) {
            double a=ms();
            for (int j=0; j<N; j++)
                luma[j]=(77*rgb[3*j]+150*rgb[3*j+1]+29*rgb[3*j+2]+128)>>8;
            double b=ms();
            CALL(q->graphExecute(graph,&in,1,&prev,1,NULL,NULL));
            double c=ms();
            restore(rgb);
            double d=ms();
            if (!warm) printf("%d,%.6f,%.6f,%.6f,%.6f\n",index,b-a,c-b,d-c,d-a);
        }
#endif
        if (!live) {
            if (fwrite(rendered,1,sizeof result,output)!=sizeof result) return 2;
        } else {
            SR_SINK(rendered);
            unsigned sum=0;
            for (int i=0; i<(int)sizeof result; i+=47) sum+=rendered[i];
            printf("sample,%d,%u\n",index,sum);
#ifndef SCENE_AA
            if (paired) {
                if (rendered!=result) memcpy(result,rendered,sizeof result);
                score_reference(index);
            }
            else if (rendered==result && index%4==3) {
                proxy_input();
                CALL(q->graphExecute(graph,&in,1,&prev,1,NULL,NULL));
                proxy_score(index);
            }
#endif
        }
        index++;
    }
    if ((!live && fclose(output)) || !index) return 2;
#endif
#ifdef SR_VK
    vk_close(q);
#endif
    CALL(q->contextFree(context,NULL));
    CALL(q->backendFree(backend));
    return 0;
}
