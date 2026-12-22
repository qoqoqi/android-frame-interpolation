#pragma once
#include "frame_ring.h"
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

// Single coordinator. Keep the buffers, fences and graph alive through stop().
// Only the coordinator touches FrameRing. Each accepted ticket yields one result.
class NpuWorker {
public:
    using Ticket = FrameRing::Ticket;
    enum class Status { Ok, FenceFailed, InferenceFailed };
    struct Result {
        Ticket ticket;
        Status status;
    };
    using Execute = std::function<Status(Ticket)>;

    explicit NpuWorker(Execute execute)
        : execute_(std::move(execute)), thread_([this] { run(); }) {}
    ~NpuWorker() { stop(); }

    // Never wait for queue space. A slot stays reserved until its result is taken.
    bool submit(Ticket ticket) {
        std::lock_guard<std::mutex> lock(mutex_);
        return enqueue(ticket);
    }

    bool trySubmit(Ticket ticket) {
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        return lock && enqueue(ticket);
    }

    // One snapshot. Contention is a miss, never a reason to stall synthesis.
    std::optional<Result> tryPoll() {
        std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
        if (!lock) return std::nullopt;
        return take();
    }

private:
    bool enqueue(Ticket ticket) {
        if (closing_ || ticket.slot >= capacity || busy_[ticket.slot]) return false;
        busy_[ticket.slot] = true;
        pending_.push(ticket);
        wake_.notify_one();
        return true;
    }

public:
    std::optional<Result> poll() {
        std::lock_guard<std::mutex> lock(mutex_);
        return take();
    }

    // For validation or draining. Not the display deadline policy.
    std::optional<Result> wait() {
        std::unique_lock<std::mutex> lock(mutex_);
        completed_.wait(lock, [this] { return results_.count || stopped_; });
        return take();
    }

    // Drain submitted work before releasing external resources.
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_ = true;
        }
        wake_.notify_one();
        if (thread_.joinable()) thread_.join();
    }

private:
    static constexpr unsigned capacity = 3;
    // At most one pending, executing or completed job per slot in total.
    template<class T> struct Queue {
        std::array<T, capacity> items{};
        unsigned head = 0, count = 0;
        void push(T item) {
            items[(head + count) % capacity] = item;
            ++count;
        }
        T pop() {
            auto item = items[head];
            head = (head + 1) % capacity;
            --count;
            return item;
        }
    };

    std::optional<Result> take() {
        if (!results_.count) return std::nullopt;
        Result result = results_.pop();
        busy_[result.ticket.slot] = false;
        return result;
    }

    void run() {
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;) {
            wake_.wait(lock, [this] { return pending_.count || closing_; });
            if (!pending_.count) break;
            Ticket ticket = pending_.pop();
            lock.unlock();
            const Status status = execute_(ticket);
            lock.lock();
            results_.push({ticket, status});
            completed_.notify_one();
        }
        stopped_ = true;
        completed_.notify_all();
    }

    Execute execute_; // Must not throw.
    std::mutex mutex_;
    std::condition_variable wake_, completed_;
    Queue<Ticket> pending_;
    Queue<Result> results_;
    std::array<bool, capacity> busy_{};
    bool closing_ = false, stopped_ = false;
    std::thread thread_;
};
