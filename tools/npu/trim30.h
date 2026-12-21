#pragma once
#include <cstdint>

// Research path only. A four-tick input can retain an extra Even slot
// after jitter. Move the pair together only when the previous real frame
// would otherwise be followed by a three-tick gap. Never consume a normal
// two-tick gap, change Even history, or move a tight submission.
inline bool trim30(int64_t period, int gap, int lead, int mid, int real,
                   int64_t due, int64_t stamp, int64_t previous, int64_t now) {
    if (period < 8'100'000 || period > 8'500'000 || lead != 3 || gap != 4 ||
        mid != 1 || real != 3 || !previous) return false;
    return due - stamp > period * 7 / 2 &&
           due - previous >= period * 11 / 4 && due - now >= period * 5 / 2;
}
