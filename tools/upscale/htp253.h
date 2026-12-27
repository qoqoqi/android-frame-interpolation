// Minimal arm64 interface for the tested HTP runtime only. See provider checks in sr4.c.
#include <dlfcn.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef uint64_t Err;
typedef void* H;

typedef struct { float scale; int32_t offset; } ScaleOffset;
typedef struct {
    int32_t def;       // QNN_DEFINITION_DEFINED = 1
    int32_t encoding;  // QNN_QUANTIZATION_ENCODING_SCALE_OFFSET = 0
    union {
        ScaleOffset so;
        uint8_t raw[32];  // largest member (bitwidth axis scale offset)
        void* align;
    };
} Quant;
typedef struct {
    uint32_t id;
    const char* name;
    int32_t type;        // 0 APP_WRITE, 1 APP_READ, 3 NATIVE, 4 STATIC
    int32_t dataFormat;  // 0 flat
    int32_t dataType;
    Quant quant;
    uint32_t rank;
    uint32_t* dims;
    int32_t memType;  // 0 raw
    struct { void* data; uint32_t size; } buf;
    uint8_t* isDynamicDimensions;               // v2
    struct { int32_t type; uint32_t a, b; } sparse;  // v2
    uint8_t isProduced;                         // v2
} TensorV2;
typedef struct { uint32_t version; union { TensorV2 v; }; } Tensor;
typedef struct { int32_t dataType; union { float f32; double f64; uint64_t u64; uint32_t u32; }; } Scalar;
typedef struct { int32_t paramType; const char* name; union { Scalar s; Tensor t; }; } Param;  // 0 scalar, 1 tensor
typedef struct {
    uint32_t version;  // 1
    struct {
        const char* name;
        const char* packageName;
        const char* typeName;
        uint32_t numParams;
        Param* params;
        uint32_t numInputs;
        Tensor* inputs;
        uint32_t numOutputs;
        Tensor* outputs;
    } v1;
} OpConfig;

enum { UINT_32 = 0x0132, UFIXED_8 = 0x0408, SFIXED_32 = 0x0332 };

typedef struct {
    void* hasCap;
    Err (*backendCreate)(H, const void**, H*);
    void *b1, *b2;
    Err (*backendGetBuildId)(const char**);
    void *b3, *b4, *b5;
    Err (*backendFree)(H);
    Err (*contextCreate)(H, H, const void**, H*);
    void *c1, *c2, *c3, *c4;
    Err (*contextFree)(H, H);
    Err (*graphCreate)(H ctx, const char* name, const void** cfg, H* graph);
    void *g1, *g2;
    Err (*graphAddNode)(H graph, OpConfig op);
    Err (*graphFinalize)(H graph, H profile, H signal);
    void* g3;
    Err (*graphExecute)(H graph, const Tensor* in, uint32_t nin, Tensor* out, uint32_t nout, H profile, H signal);
    void* g4;
    void* g5;
    Err (*tensorCreateGraphTensor)(H graph, Tensor* t);
    Err (*logCreate)(void (*)(const char*, int, uint64_t, va_list), int, H*);
    void *logAndProfile[9];
    Err (*memRegister)(H, const void*, uint32_t, H*);
    Err (*memDeRegister)(H*, uint32_t);
} Table;
typedef struct { uint32_t backendId; const char* providerName; uint32_t v[6]; Table t; } Iface;
static Tensor mk(const char* name, int type, int dt, uint32_t rank, uint32_t* dims, float scale, int32_t offset, void* data, uint32_t size) {
    Tensor t;
    memset(&t, 0, sizeof t);
    t.version = 2;
    t.v.name = name;
    t.v.type = type;
    t.v.dataType = dt;
    t.v.quant.def = dt == UINT_32 ? 0x7fffffff : 1;
    t.v.quant.encoding = dt == UINT_32 ? 0x7fffffff : 0;
    t.v.quant.so.scale = scale;
    t.v.quant.so.offset = offset;
    t.v.rank = rank;
    t.v.dims = dims;
    t.v.buf.data = data;
    t.v.buf.size = size;
    return t;
}
