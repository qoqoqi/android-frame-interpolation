#pragma once
#include <array>
#include <cstdint>
#include <optional>

// One coordinator owns the ring. Workers return tickets through a synchronized
// completion queue. A reset invalidates results but never cancels hardware work.
class FrameRing {
public:
    struct Ticket {
        unsigned slot;
        uint64_t serial;
    };

    std::optional<Ticket> acquire(uint64_t frame) {
        for (unsigned i = 0; i < slots.size(); ++i) {
            const unsigned k = (next + i) % slots.size();
            if (slots[k].state != State::Free) continue;
            next = (k + 1) % slots.size();
            slots[k] = {State::Writing, ++serial, generation, frame};
            return Ticket{k, serial};
        }
        return std::nullopt;
    }

    // Producer has finished all access, including the input GPU fence.
    bool produced(Ticket t) { return change(t, State::Writing, State::Ready); }

    bool consume(Ticket t, uint64_t frame) {
        if (!matches(t, State::Ready)) return false;
        auto& s = slots[t.slot];
        if (s.generation != generation || s.frame != frame) return false;
        s.state = State::Reading;
        return true;
    }

    bool discard(Ticket t) { return change(t, State::Ready, State::Free); }
    // Only after the final GPU read fence signals.
    bool retired(Ticket t) { return change(t, State::Reading, State::Free); }
    void reset() { ++generation; }

private:
    enum class State { Free, Writing, Ready, Reading };
    struct Slot {
        State state;
        uint64_t serial, generation, frame;
    };
    std::array<Slot, 3> slots{};
    unsigned next = 0;
    uint64_t serial = 0, generation = 0;

    bool matches(Ticket t, State state) const {
        return t.slot < slots.size() && slots[t.slot].serial == t.serial &&
               slots[t.slot].state == state;
    }
    bool change(Ticket t, State from, State to) {
        if (!matches(t, from)) return false;
        slots[t.slot].state = to;
        return true;
    }
};
