// Where libgui keeps the fields of android::BufferData that the tap reads, and the checks that keep a wrong guess from
// hurting SurfaceFlinger. Seen on devices: Duo (Android 16), Odin3 (15), Nova (13). BUFFER, FENCE and CACHE_ID sit in the
// same place on all three; the frame number and the producer id do not.
// Nothing is believed because of the version alone: the cache id must carry a pid of the sender, and a buffer pointer is
// first read through the kernel (safe_read), which answers "no" for a bad address where a plain load would crash.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <linux/sync_file.h>
#include <sys/ioctl.h>
#include <sys/uio.h>
#include <unistd.h>

namespace layout {

constexpr int BUFFER = 0x08, FENCE = 0x10, CACHE_ID = 0x60, SIZE = 0x68;
constexpr int32_t BUFFER_MAGIC = ('_' << 24) | ('b' << 16) | ('f' << 8) | 'r';  // ANDROID_NATIVE_BUFFER_MAGIC

struct Fields {
    const void* buffer = nullptr;  // GraphicBuffer*, only the first time an app sends it
    const void* fence = nullptr;   // Fence*
    uint64_t cache = 0, frame = 0;
    uint32_t producer = 0;         // 0: this version has none
};

// Android 13 has 32 bits of flags before the frame number and no producer id. 14 has not been seen on a device.
inline Fields read(const void* bufferData, int api) {
    const auto* b = static_cast<const uint8_t*>(bufferData);
    Fields f;
    std::memcpy(&f.buffer, b + BUFFER, 8);
    std::memcpy(&f.fence, b + FENCE, 8);
    std::memcpy(&f.cache, b + CACHE_ID, 8);
    std::memcpy(&f.frame, b + (api <= 33 ? 0x20 : 0x18), 8);
    if (api >= 35) std::memcpy(&f.producer, b + 0x30, 4);
    return f;
}

// libgui makes a cache id from the pid of the app and a counter, so that pid must belong to the app that called. The
// caller's own pid is no help: binder reports 0 for one-way calls, which these are. A pid once checked is remembered.
inline bool cache_ok(uint64_t cache, uint32_t uid) {
    static std::atomic<uint64_t> seen[64];
    const uint32_t pid = uint32_t(cache >> 32);
    if (!pid || pid > 4194304) return false;
    const uint64_t key = uint64_t(uid) << 32 | pid;
    std::atomic<uint64_t>& s = seen[pid % 64];
    if (s.load(std::memory_order_relaxed) == key) return true;
    char path[24];
    std::snprintf(path, sizeof path, "/proc/%u", pid);
    struct stat st{};
    if (stat(path, &st) || st.st_uid != uid) return false;
    s.store(key, std::memory_order_relaxed);
    return true;
}

inline bool safe_read(const void* at, void* to, size_t n) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(at) & 0x00ffffffffffffffull;  // heap pointers carry a tag on top
    if (a < 0x10000 || a & 7) return false;
    iovec l{to, n}, r{reinterpret_cast<void*>(a), n};
    return process_vm_readv(getpid(), &l, 1, &r, 1, 0) == ssize_t(n);
}

// Is this a GraphicBuffer? Its ANativeWindowBuffer part starts with the magic; the size follows the common header.
inline bool buffer_ok(const void* g, uint32_t* w, uint32_t* h) {
    uint8_t b[96];
    if (!safe_read(g, b, sizeof b)) return false;
    for (int off = 0; off <= 32; off += 8) {
        int32_t m;
        std::memcpy(&m, b + off, 4);
        if (m != BUFFER_MAGIC) continue;
        std::memcpy(w, b + off + 56, 4), std::memcpy(h, b + off + 60, 4);
        return *w >= 1 && *w <= 16384 && *h >= 1 && *h <= 16384;
    }
    return false;
}

// Only a sync file may go out as a fence: any other number would be some other file of SurfaceFlinger.
inline bool is_sync(int fd) {
    sync_file_info i{};  // no room for the single fences: only asks whether it is one
    return ioctl(fd, SYNC_IOC_FILE_INFO, &i) == 0;
}

// The descriptor of a Fence: a table of functions, a 32-bit count, then the fd (Fence::dup in libui of Android 13, 15 and 16).
// -1: nothing to wait for. False: not readable, or no Fence.
inline bool fence_fd(const void* fence, int* fd) {
    *fd = -1;
    if (!fence) return true;
    int32_t b[4];
    if (!safe_read(fence, b, sizeof b) || b[2] < 1 || b[2] > 1 << 20 || b[3] < -1) return false;
    *fd = b[3];
    return true;
}

}  // namespace layout
