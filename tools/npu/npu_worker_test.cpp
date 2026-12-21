#include "npu_worker.h"
#ifdef NDEBUG
#error "Build this test with assertions enabled"
#endif
#include <cassert>
#include <future>

int main() {
    using Status = NpuWorker::Status;
    FrameRing ring;
    const auto caller = std::this_thread::get_id();
    std::thread::id workerId;
    std::promise<void> entered, resume;
    auto gate = resume.get_future();
    NpuWorker worker([&](FrameRing::Ticket t) {
        assert(std::this_thread::get_id() != caller);
        if (t.serial == 1) {
            workerId = std::this_thread::get_id();
            entered.set_value();
            gate.wait();
        }
        assert(workerId == std::this_thread::get_id());
        if (t.serial == 2) return Status::FenceFailed;
        if (t.serial == 3) return Status::InferenceFailed;
        return Status::Ok;
    });

    auto first = ring.acquire(1).value();
    assert(worker.submit(first));
    entered.get_future().wait();
    assert(!worker.poll());
    assert(!worker.submit(first));
    assert(!worker.submit({3, 4}));
    assert(worker.submit(ring.acquire(2).value()));
    assert(worker.submit(ring.acquire(3).value()));
    assert(!ring.acquire(4));
    ring.reset();
    resume.set_value();
    const Status expected[] = {Status::Ok, Status::FenceFailed, Status::InferenceFailed};
    for (unsigned i = 0; i < 3; ++i) {
        auto r = worker.wait().value();
        assert(r.ticket.serial == i + 1 && r.status == expected[i]);
        // Synthetic failures have no hardware outstanding. A real fence error
        // requires device recovery before releasing the affected slot.
        assert(ring.produced(r.ticket));
        assert(!ring.consume(r.ticket, i + 1));
        assert(ring.discard(r.ticket));
    }
    for (unsigned i = 0; i < 3; ++i) assert(worker.submit(ring.acquire(i).value()));
    worker.stop();
    assert(!worker.submit(first));
    for (unsigned i = 0; i < 3; ++i) {
        auto r = worker.poll().value();
        assert(r.status == Status::Ok && r.ticket.serial == i + 4);
        assert(ring.produced(r.ticket));
        assert(ring.consume(r.ticket, i));
        assert(ring.retired(r.ticket));
    }
    assert(!worker.wait());
    worker.stop();
}
