// Local research runner for the exact QNN ABI checked in main. Trusted exporter
// files only.
#include "htp253.h"
#define REQUIRE(x)                                                             \
  do {                                                                         \
    if (!(x)) {                                                                \
      fprintf(stderr, "line %d: %s\n", __LINE__, #x);                          \
      _Exit(1);                                                                \
    }                                                                          \
  } while (0)
#define CALL(x)                                                                \
  do {                                                                         \
    Err status = (x);                                                          \
    if (status) {                                                              \
      fprintf(stderr, "%s: %llu at %d %s\n", #x, (unsigned long long)status,   \
              step, kind);                                                     \
      _Exit(1);                                                                \
    }                                                                          \
  } while (0)
enum { A16 = 0x0416, F32 = 0x0232 };
static int step;
static char kind[48];
static const Table *q;
static H graph;
static FILE *weights, *ranges;
static uint32_t height, width;
static Tensor nodes[512];
static int count, names;
static char labels[2048][20];

static double ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000. + t.tv_nsec / 1e6;
}

static char *label(void) {
  REQUIRE(names < 2048);
  snprintf(labels[names], 20, "p%d", names);
  return labels[names++];
}

static Tensor tensor(int type, int dt, int rank, uint32_t *dims, void *data,
                     uint32_t size, float scale, int offset) {
  uint32_t *shape = malloc(rank * sizeof *shape);
  REQUIRE(shape);
  memcpy(shape, dims, rank * sizeof *shape);
  Tensor t = mk(label(), type, dt, rank, shape, scale, offset, data, size);

  CALL(q->tensorCreateGraphTensor(graph, &t));
  return t;
}

static Tensor constant(int rank, uint32_t *dims, float bias_scale) {
  size_t n = 1;
  for (int i = 0; i < rank; i++)
    n *= dims[i];
  REQUIRE(n > 0 && n < 1000000);
  _Float16 *p = malloc(n * 2);
  REQUIRE(p && fread(p, 2, n, weights) == n);
  float peak = 1e-6f;
  for (size_t i = 0; i < n; i++)
    peak = fmaxf(peak, fabsf(p[i]));
  if (bias_scale > 0) {
    int32_t *a = malloc(n * 4);
    REQUIRE(a);
    for (size_t i = 0; i < n; i++)
      a[i] = (int32_t)llround(p[i] / bias_scale);
    return tensor(4, SFIXED_32, rank, dims, a, n * 4, bias_scale, 0);
  }
  if (rank == 1) {
    uint16_t *a = malloc(n * 2);
    REQUIRE(a);
    for (size_t i = 0; i < n; i++)
      a[i] = 32768 + lrintf(p[i] * 32767.f / peak);
    return tensor(4, A16, rank, dims, a, n * 2, peak / 32767.f, -32768);
  }
  uint8_t *a = malloc(n);
  REQUIRE(a);
  for (size_t i = 0; i < n; i++)
    a[i] = 128 + lrintf(p[i] * 127.f / peak);
  return tensor(4, UFIXED_8, rank, dims, a, n, peak / 127.f, -128);
}

static Tensor feature(int type, int c) {
  float r[2];
  REQUIRE(fread(r, 4, 2, ranges) == 2 && r[0] <= 0 && r[1] >= 0 && r[1] > r[0]);
  float scale = (r[1] - r[0]) / 65535;
  return tensor(type, A16, 4, (uint32_t[]){1, height, width, c}, NULL, 0, scale,
                lrintf(r[0] / scale));
}

static Param integers(const char *name, int n, uint32_t *values) {
  void *buf = malloc(4 * n);
  REQUIRE(buf);
  memcpy(buf, values, 4 * n);
  Tensor t =
      tensor(4, UINT_32, n == 4 ? 2 : 1,
             n == 4 ? (uint32_t[]){2, 2} : (uint32_t[]){n}, buf, n * 4, 0, 0);
  return (Param){.paramType = 1, .name = name, .t = t};
}

static void build(FILE *ops) {
  nodes[count++] = feature(0, 3);
  int c, k, ni;
  while (fscanf(ops, "%47s%d%d%d", kind, &c, &k, &ni) == 4) {
    step++;
    REQUIRE(count < 510 && ni >= 1 && ni <= 4 && c > 0 && c <= 192);
    Tensor a[5];
    for (int i = 0; i < ni; i++) {
      int idx;
      REQUIRE(fscanf(ops, "%d", &idx) == 1 && idx >= 0 && idx < count);
      a[i] = nodes[idx];
    }
    const char *op = kind;
    Param params[3];
    int np = 0, no = 1;
    if (!strcmp(kind, "Conv2d")) {
      REQUIRE(ni == 1 && (k == 1 || k == 3 || k == 13));
      int p = k / 2;
      a[ni++] = constant(4, (uint32_t[]){k, k, a[0].v.dims[3], c}, 0);
      a[ni++] = constant(1, (uint32_t[]){c},
                         a[0].v.quant.so.scale * a[1].v.quant.so.scale);
      params[np++] = integers("stride", 2, (uint32_t[]){1, 1});
      params[np++] = integers("pad_amount", 4, (uint32_t[]){p, p, p, p});
    } else if (!strcmp(kind, "LayerNorm")) {
      a[ni++] = constant(1, (uint32_t[]){c}, 0);
      a[ni++] = constant(1, (uint32_t[]){c}, 0);
      params[np++] = integers("axes", 1, (uint32_t[]){3});
      params[np++] =
          (Param){.name = "epsilon", .s = {.dataType = F32, .f32 = 1e-6f}};
    } else if (!strcmp(kind, "Split") || !strcmp(kind, "Concat")) {
      params[np++] =
          (Param){.name = "axis", .s = {.dataType = UINT_32, .u32 = 3}};
      if (!strcmp(kind, "Split")) {
        no = 2;
        params[np++] = integers("split_index", 1, (uint32_t[]){16});
      }
    } else if (!strcmp(kind, "HalfShift") || !strcmp(kind, "OnePlus") ||
               !strcmp(kind, "OneMinus")) {
      static uint16_t half = 0, one = 65535;
      Tensor t = tensor(4, A16, 4, (uint32_t[]){1, 1, 1, 1},
                        !strcmp(kind, "HalfShift") ? &half : &one, 2,
                        1.f / 65535, !strcmp(kind, "HalfShift") ? -32768 : 0);
      op = "ElementWiseAdd";
      if (!strcmp(kind, "OneMinus")) {
        op = "ElementWiseSubtract";
        a[1] = a[0];
        a[0] = t;
      } else
        a[1] = t;
      ni = 2;
    }
    int next;
    do {
      next = fgetc(ops);
    } while (next == ' ' || next == '\n' || next == '\r' || next == '\t');
    if (next != EOF)
      REQUIRE(ungetc(next, ops) != EOF);
    nodes[count] = feature(next == EOF ? 1 : 3, c);
    if (no == 2)
      nodes[count + 1] = feature(3, 48);
    OpConfig config = {1,
                       {label(), "qti.aisw", op, np, np ? params : NULL, ni, a,
                        no, &nodes[count]}};
    CALL(q->graphAddNode(graph, config));
    count += no;
  }
  REQUIRE(nodes[count - 1].v.dims[3] == 3 && nodes[count - 1].v.type == 1 &&
          fgetc(weights) == EOF);
  fprintf(stderr, "finalize %d ops %ux%u\n", step, width, height);
  CALL(q->graphFinalize(graph, NULL, NULL));
}

static void logcb(const char *fmt, int level, uint64_t ts, va_list ap) {
  (void)level;
  (void)ts;
  vfprintf(stderr, fmt, ap);
  fputc('\n', stderr);
}

int main(int argc, char **argv) {
  REQUIRE(argc == 5);
  width = atoi(argv[2]);
  height = atoi(argv[3]);
  int repeats = atoi(argv[4]);
  REQUIRE(width > 0 && width <= 852 && height > 0 && height <= 480 &&
          repeats > 0);
  void *lib = dlopen("libQnnHtp.so", RTLD_NOW);
  REQUIRE(lib);
  Err (*get)(const Iface ***, uint32_t *) =
      dlsym(lib, "QnnInterface_getProviders");
  const Iface **list;
  uint32_t n;
  REQUIRE(get && !get(&list, &n) && n && list[0]->backendId == 6 &&
          !memcmp(list[0]->v, (uint32_t[]){2, 42, 0, 5, 53, 0}, 24));
  q = &list[0]->t;
  const char *buildId;
  CALL(q->backendGetBuildId(&buildId));
  REQUIRE(!strcmp(buildId, "v2.53.0.261127142438"));
  H backend = NULL, ctx = NULL;
  H log = NULL;
  if (getenv("VERBOSE"))
    CALL(q->logCreate(logcb, 4, &log));
  CALL(q->backendCreate(log, NULL, &backend));
  CALL(q->contextCreate(backend, NULL, NULL, &ctx));
  CALL(q->graphCreate(ctx, "super", NULL, &graph));
  char path[128];
  snprintf(path, sizeof path, "%s.fp16", argv[1]);
  weights = fopen(path, "rb");
  snprintf(path, sizeof path, "%s.ranges", argv[1]);
  ranges = fopen(path, "rb");
  REQUIRE(ranges);
  snprintf(path, sizeof path, "%s.ops", argv[1]);
  FILE *ops = fopen(path, "r");
  REQUIRE(ops && weights);
  build(ops);
  Tensor input = nodes[0], output = nodes[count - 1];
  int size = width * height * 3;
  uint16_t *src = malloc(size * 2), *dst = malloc(size * 2);
  input.v.buf.data = src;
  input.v.buf.size = size * 2;
  output.v.buf.data = dst;
  output.v.buf.size = size * 2;
  unsigned char *raw = malloc(852 * 480 * 3 * 3);
  FILE *fp = fopen("probe.rgb", "rb");
  REQUIRE(fp && src && dst && raw && fread(raw, 852 * 480 * 3, 3, fp) == 3);
  snprintf(path, sizeof path, "%s.out", argv[1]);
  FILE *out = fopen(path, "wb");
  REQUIRE(out);
  int crop = getenv("CROP") != NULL;
  int halo = crop || (width == 852 && height == 480) ? 0 : 24;
  REQUIRE(!crop || (width <= 442 && height <= 196));
  REQUIRE(width > 2u * halo && height > 2u * halo);
  int sx = width - 2 * halo, sy = height - 2 * halo;
  int rows = crop ? height : 480, cols = crop ? width : 852;
  uint16_t *image = malloc(852 * 480 * 3 * 2);
  REQUIRE(image);
  for (int r = -2; r < repeats; r++) {
    int frame = r < 0 ? 0 : r % 3;
    double begin = ms(), elapsed = 0;
    int tiles = 0;
    for (int y = 0; y < rows; y += sy)
      for (int x = 0; x < cols; x += sx) {
        int left = x > halo ? x - halo : 0, top = y > halo ? y - halo : 0;
        if (left + width > 852)
          left = 852 - width;
        if (top + height > 480)
          top = 480 - height;
        for (unsigned j = 0; j < height; j++)
          for (unsigned i = 0; i < width * 3; i++)
            src[j * width * 3 + i] =
                raw[((frame * 480 + top + j + (crop ? 284 : 0)) * 852 + left +
                     (crop ? 410 : 0)) *
                        3 +
                    i] *
                257;
        double start = ms();
        Err err = q->graphExecute(graph, &input, 1, &output, 1, NULL, NULL);
        if (err) {
          fprintf(stderr, "execute failed: %llu\n", (unsigned long long)err);
          q->contextFree(ctx, NULL);
          q->backendFree(backend);
          return 1;
        }
        elapsed += ms() - start;
        tiles++;
        int pixels = x + sx > 852 ? 852 - x : sx;
        for (int j = y; j < y + sy && j < 480; j++)
          memcpy(image + (j * cols + x) * 3,
                 dst + ((j - top) * width + x - left) * 3, pixels * 3 * 2);
      }
    printf("%s,%d,%d,%d,%d,%.5f,%.5f\n", argv[1], width, height, r, tiles,
           elapsed, ms() - begin);
    fflush(stdout);
    if (r >= 0 && r < 3)
      REQUIRE(fwrite(image, 6, cols * rows, out) == (size_t)(cols * rows));
  }
  REQUIRE(!fclose(out));
  CALL(q->contextFree(ctx, NULL));
  CALL(q->backendFree(backend));
  return 0;
}
