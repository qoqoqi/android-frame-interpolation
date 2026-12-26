// Runs in a plain shell process on a device; SurfaceFlinger is not touched. The dumps are what fgdump recorded inside
// SurfaceFlinger on 2026-12-26; the buffer is a real one from this device's allocator.
#include <unistd.h>
#include "layout.hpp"
#include <android/api-level.h>
#include <android/hardware_buffer.h>
#include <cstdio>
#include <cstdlib>
#include <string>
static int bad = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(++bad, std::printf("FAILED line %d: %s\n", __LINE__, #x)))
static void bytes(const char* s, uint8_t* out) {
    for (int i = 0; i < layout::SIZE; ++i) { char* e; out[i] = uint8_t(std::strtoul(s, &e, 16)); s = e; }
}
int main() {
    alignas(8) uint8_t b[layout::SIZE];
    // Nova, Android 13: a new buffer, then a frame that names only the cache id
    bytes("18 a9 dc 7f 7b 00 00 00 d0 ec aa 30 79 00 00 b4 d0 57 ab 90 78 00 00 b4 00 00 00 00 00 00 00 00 01 00 00 00 00 00 00 00 "
          "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 c0 35 b1 c0 78 00 00 b4 20 95 aa 00 79 00 00 b4 07 00 00 00 00 00 00 00 "
          "20 95 aa 00 79 00 00 b4 70 1f ac a0 78 00 00 b4 00 00 00 00 cc 5f 00 00", b);
    auto f = layout::read(b, 33);
    CHECK(f.buffer && f.fence && f.frame == 1 && f.producer == 0 && f.cache >> 32 == 0x5fcc);
    const uint64_t mine = uint64_t(getpid()) << 32 | 7;
    CHECK(layout::cache_ok(mine, getuid()) && layout::cache_ok(mine, getuid()) && !layout::cache_ok(mine, getuid() + 1));
    CHECK(!layout::cache_ok(7, getuid()) && !layout::cache_ok(~0ull, getuid()));
    // Odin3, Android 15
    bytes("f0 6c be 81 76 00 00 00 00 00 00 00 00 00 00 00 50 36 81 21 75 00 00 b4 6c 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 "
          "00 00 00 00 00 00 00 00 03 00 00 00 00 00 00 00 a0 72 86 61 74 00 00 b4 60 ec 81 11 74 00 00 b4 07 00 00 00 00 00 00 00 "
          "60 ec 81 11 74 00 00 b4 90 57 84 31 75 00 00 b4 06 00 00 00 ff 3c 00 00", b);
    f = layout::read(b, 35);
    CHECK(!f.buffer && f.fence && f.frame == 0x6c && f.producer == 3 && f.cache >> 32 == 0x3cff);
    // Wrong addresses must be answered, not crash
    uint32_t w = 0, h = 0;
    int fd;
    CHECK(!layout::buffer_ok(nullptr, &w, &h) && !layout::buffer_ok((void*)95, &w, &h));
    CHECK(!layout::buffer_ok((void*)0xb400007930aaec00, &w, &h) && !layout::buffer_ok(b, &w, &h));
    struct alignas(8) { uint64_t table; int32_t count, fd; } fence{0x7c12345678, 3, 77}, dead{0x7c12345678, 0, 77};
    CHECK(layout::fence_fd(&fence, &fd) && fd == 77 && !layout::fence_fd(&dead, &fd));
    int line[2];
    CHECK(!pipe(line) && !layout::is_sync(line[0]) && !layout::is_sync(-1));
    CHECK(layout::fence_fd(nullptr, &fd) && fd == -1 && !layout::fence_fd((void*)0xb400007930aaec00, &fd));
    // A real buffer
    AHardwareBuffer_Desc d{1280, 720, 1, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT, 0, 0, 0};
    AHardwareBuffer* a = nullptr;
    CHECK(AHardwareBuffer_allocate(&d, &a) == 0 && a);
    if (a) CHECK(layout::buffer_ok(a, &w, &h) && w == 1280 && h == 720);
    std::printf("API %d: buffer read as %ux%u, %s\n", android_get_device_api_level(), w, h, bad ? "FAILED" : "all passed");
    return bad != 0;
}
