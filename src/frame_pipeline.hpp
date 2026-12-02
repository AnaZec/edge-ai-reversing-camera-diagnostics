#pragma once

#include "bounded_frame_queue.hpp"
#include "image_source.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <functional>
#include <optional>
#include <thread>
#include <utility>
#include <variant>

struct FramePipelineResult {
    BoundedFrameQueue::Metrics queue;
    std::size_t processed_frames = 0;
    std::chrono::steady_clock::duration total_processing_time{};
    std::chrono::steady_clock::duration max_processing_time{};
    std::optional<ImageSourceError> source_error;
};

inline FramePipelineResult run_frame_pipeline(
    ImageSource& source, std::size_t capacity,
    const std::function<void(const Frame&)>& process) {
    using Clock = std::chrono::steady_clock;

    BoundedFrameQueue queue(capacity);
    FramePipelineResult result;
    std::exception_ptr acquisition_failure;

    std::thread acquisition([&] {
        try {
            for (;;) {
                auto input = source.next();
                if (auto* frame = std::get_if<Frame>(&input)) {
                    if (!queue.push(std::move(*frame))) {
                        break;
                    }
                } else {
                    if (auto* error = std::get_if<ImageSourceError>(&input)) {
                        result.source_error = std::move(*error);
                    }
                    break;
                }
            }
        } catch (...) {
            acquisition_failure = std::current_exception();
        }
        queue.close();
    });

    try {
        while (auto frame = queue.pop()) {
            const auto start = Clock::now();
            process(*frame);
            const auto elapsed = Clock::now() - start;

            ++result.processed_frames;
            result.total_processing_time += elapsed;
            result.max_processing_time =
                std::max(result.max_processing_time, elapsed);
        }
    } catch (...) {
        queue.close();
        acquisition.join();
        throw;
    }

    acquisition.join();
    if (acquisition_failure) {
        std::rethrow_exception(acquisition_failure);
    }

    result.queue = queue.metrics();
    return result;
}