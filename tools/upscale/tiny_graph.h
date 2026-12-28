// One fixed three-layer W8A8 graph per standalone benchmark process.
#pragma once
#define CALL(expr) do { Err err = (expr); if (err) { fprintf(stderr, "%s: %llu\n", #expr, (unsigned long long)err); return 1; } } while (0)

typedef struct {
    const Table *q;
    H backend, context, graph;
    Tensor input, output;
} TinyGraph;

static int tiny_graph(TinyGraph *net, FILE *model, const char *name, int w, int h,
                      const int channels[4]) {
    for (int i=0;i<4;i++) if (channels[i]<1 || channels[i]>32) return 2;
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
    CALL(q->graphCreate(context, name, NULL, &graph));
    const float scale = 1.f/255;
    static uint32_t dims[4][4], weights[3][4], biases[3][1];
    static uint32_t sd[]={2}, pd[]={2,2}, stride[]={1,1}, pad[]={1,1,1,1};
    static uint8_t data[3][9*32*32];
    static int32_t bias[3][32];
    static char names[3][6][12];
    for (int i=0; i<4; ++i)
        memcpy(dims[i], (uint32_t[]){1,h,w,channels[i]}, sizeof dims[i]);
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
    *net=(TinyGraph){q,backend,context,graph,in,prev};
    return 0;
}
