#pragma once

#include "frame.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

class BoundedFrameQueue {
public:
    struct Metrics {
        std::size_t depth = 0;
        std::size_t peak_depth = 0;
        std::size_t dropped = 0;
    };

    explicit BoundedFrameQueue(std::size_t capacity) : capacity_(capacity) {
        if (capacity_ == 0) {
            throw std::invalid_argument("frame queue capacity must be positive");
        }
    }

    bool push(Frame frame) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_) {
                return false;
            }
            if (frames_.size() == capacity_) {
                frames_.pop_front();
                ++dropped_;
            }
            frames_.push_back(std::move(frame));
            peak_depth_ = std::max(peak_depth_, frames_.size());
        }

        ready_.notify_one();
        return true;
    }

    std::optional<Frame> pop() {
        std::unique_lock<std::mutex> lock(mutex_);
        ready_.wait(lock, [this] { return closed_ || !frames_.empty(); });
        if (frames_.empty()) {
            return std::nullopt;
        }

        std::optional<Frame> frame{std::move(frames_.front())};
        frames_.pop_front();
        return frame;
    }

    void close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        ready_.notify_all();
    }

    Metrics metrics() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return {frames_.size(), peak_depth_, dropped_};
    }

private:
    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Frame> frames_;
    bool closed_ = false;
    std::size_t peak_depth_ = 0;
    std::size_t dropped_ = 0;
};