#pragma once
// Which imported capture buffers Engine::forget() lets go of. Kept apart from engine.hpp so that live/evict_test.cpp
// can run it without a device.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// `age`: for every imported buffer, when it was last imported or seen again, and the buffer. `held`: the buffers that the
// two slots still show (nullptr where a slot shows none). Gives back the buffers to let go of, the least recently seen
// first, so that `keep` stay. A held buffer always stays, however old: on a still screen every capture is a duplicate,
// goes into the older slot and leaves the newer one where it is, so the newest real frame can stay unseen for longer
// than `keep` captures while the system hands out new buffers.
template <class K>
std::vector<K> evict(std::vector<std::pair<uint64_t, K>> age, const K (&held)[2], size_t keep) {
    std::vector<K> out;
    if (age.size() <= keep) return out;
    std::sort(age.begin(), age.end());
    const size_t n = age.size() - keep;
    for (const auto& a : age) {
        if (out.size() == n) break;
        if ((held[0] && a.second == held[0]) || (held[1] && a.second == held[1])) continue;
        out.push_back(a.second);
    }
    return out;
}
