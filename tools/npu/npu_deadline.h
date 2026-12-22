#pragma once
#include "npu_worker.h"

// Called on the GPU submission thread. There is at most one unfinished
// inference: skipped frames must not build up a queue behind a slow graph.
class NpuDeadline {
public:
    using Ticket = FrameRing::Ticket;
    using Optional = std::optional<Ticket>;

    explicit NpuDeadline(NpuWorker& worker) : worker_(worker) {}

    // Call once before recording the input pass. The previous frame has
    // already had its chance to use the output.
    Optional begin(uint64_t frame) {
        if (pending_) collect(false, frame);
        if (pending_ || fault_ || reserved_) return std::nullopt;
        reserved_ = ring_.acquire(frame);
        return reserved_;
    }

    // The input GPU commands have already been submitted. If the worker is
    // busy, hold the slot until the caller retires the GPU-only frame.
    bool submit(Ticket t) {
        if (!same(reserved_, t) || submitted_) return false;
        submitted_ = true;
        if (!worker_.trySubmit(t)) return false;
        pending_ = t;
        reserved_.reset();
        submitted_ = false;
        return true;
    }

    // One decision per frame. A miss leaves the producer in control of its
    // buffers until a later begin() observes the completion.
    Optional select(uint64_t frame) {
        if (!pending_ || decided_) return std::nullopt;
        decided_ = true;
        return collect(true, frame);
    }

    // Call after the GPU fence for either a selected result or an input
    // whose submission to the worker was rejected.
    bool retire(Ticket t) {
        if (same(reserved_, t)) {
            reserved_.reset();
            submitted_ = false;
            return ring_.produced(t) && ring_.discard(t);
        }
        return ring_.retired(t);
    }

    void reset() { ring_.reset(); }
    bool faulted() const { return fault_; }

private:
    static bool same(Optional a, Ticket b) {
        return a && a->slot == b.slot && a->serial == b.serial;
    }

    Optional collect(bool use, uint64_t frame) {
        auto result = worker_.tryPoll();
        if (!result) return std::nullopt;
        const auto t = result->ticket;
        if (!same(pending_, t) || result->status == NpuWorker::Status::FenceFailed) {
            // Completion of GPU writes is unknown. Quarantine until teardown.
            fault_ = true;
            return std::nullopt;
        }
        pending_.reset();
        decided_ = false;
        if (!ring_.produced(t)) {
            fault_ = true;
            return std::nullopt;
        }
        if (use && result->status == NpuWorker::Status::Ok && ring_.consume(t, frame))
            return t;
        ring_.discard(t);
        return std::nullopt;
    }

    NpuWorker& worker_;
    FrameRing ring_;
    Optional reserved_, pending_;
    bool submitted_ = false, decided_ = false, fault_ = false;
};
