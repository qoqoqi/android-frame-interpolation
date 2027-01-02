// Feature replay only. The timed region is synchronous HTP graphExecute.
#include "htp253.h"
#include "tiny_graph.h"

enum { WIDTH=160, HEIGHT=90 };
static uint8_t src[WIDTH*HEIGHT*16], result[WIDTH*HEIGHT*6];

static double ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000.+t.tv_nsec/1e6;
}

int main(void) {
    FILE *model=fopen("ghost.bin","rb"), *input=fopen("ghost.in","rb");
    FILE *output=fopen("ghost.out","wb");
    if (!model || !input || !output) return 2;
    TinyGraph g;
    int rc=tiny_graph(&g,model,"ghost",WIDTH,HEIGHT,(int[]){16,16,16,6});
    if (rc) return rc;
    g.input.v.buf.data=src;
    g.input.v.buf.size=sizeof src;
    g.output.v.buf.data=result;
    g.output.v.buf.size=sizeof result;
    for (int pass=0; pass<3; pass++) {
        rewind(input);
        int frame=0;
        size_t bytes;
        while ((bytes=fread(src,1,sizeof src,input))) {
            if (bytes!=sizeof src) return 2;
            for (int j=frame ? 0 : 10; j>=0; --j) {
                double start=ms();
                CALL(g.q->graphExecute(g.graph,&g.input,1,&g.output,1,NULL,NULL));
                double dt=ms()-start;
                if (!j) printf("htp,%d,%d,%.6f\n",pass,frame,dt);
            }
            if (fwrite(result,1,sizeof result,output)!=sizeof result) return 2;
            frame++;
        }
        if (!feof(input) || !frame) return 2;
    }
    if (fclose(output)) return 2;
    CALL(g.q->contextFree(g.context,NULL));
    CALL(g.q->backendFree(g.backend));
    return 0;
}
