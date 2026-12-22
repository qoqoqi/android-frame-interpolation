#include "npu_deadline.h"
#ifdef NDEBUG
#error "Build this test with assertions enabled"
#endif
#include <cassert>
#include <future>

using Status = NpuWorker::Status;

// Retry on a fresh simulated frame if trySubmit loses the startup lock race.
static FrameRing::Ticket launch(NpuDeadline& policy) {
    for (int i = 0; i < 1000; ++i) {
        auto ticket = policy.begin(42).value();
        if (policy.submit(ticket)) return ticket;
        assert(policy.retire(ticket));
        std::this_thread::yield();
    }
    std::abort();
}

static void finished(Status status, bool reset, uint64_t frame) {
    NpuWorker worker([=](FrameRing::Ticket) { return status; });
    NpuDeadline policy(worker);
    auto ticket = launch(policy);
    worker.stop(); // Deterministically arrange completion before the decision.
    if (reset) policy.reset();
    auto selected = policy.select(frame);
    assert(bool(selected) == (status == Status::Ok && !reset && frame == 42));
    assert(!policy.select(frame));
    if (selected) {
        assert(selected->serial == ticket.serial && selected->slot == ticket.slot);
        assert(policy.retire(*selected));
        assert(!policy.retire(*selected));
    }
    assert(policy.faulted() == (status == Status::FenceFailed));
    auto next = policy.begin(43);
    if (policy.faulted()) {
        assert(!next);
    } else {
        // Stopped producer rejects work. Slot remains owned until GPU retirement.
        assert(next && !policy.submit(*next));
        assert(!policy.begin(44));
        assert(!policy.select(43));
        assert(policy.retire(*next));
    }
}

int main() {
    finished(Status::Ok, false, 42);
    finished(Status::Ok, false, 43);
    finished(Status::Ok, true, 42);
    finished(Status::InferenceFailed, false, 42);
    finished(Status::FenceFailed, false, 42);

    std::promise<void> entered, release;
    auto gate = release.get_future();
    NpuWorker worker([&](FrameRing::Ticket) {
        entered.set_value();
        gate.wait();
        return Status::Ok;
    });
    NpuDeadline policy(worker);
    auto old = launch(policy);
    entered.get_future().wait();
    // Neither selection nor the next frame can depend on releasing the worker.
    assert(!policy.select(42));
    assert(!policy.begin(43));
    assert(!policy.select(43));
    assert(!policy.retire(old));
    release.set_value();
    worker.stop();
    assert(!policy.select(42)); // The missed decision cannot be reopened.
    auto next = policy.begin(44).value();
    assert(next.serial != old.serial);
    assert(!policy.retire(old));
    assert(policy.retire(next));
}
