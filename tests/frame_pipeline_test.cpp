#include "frame_pipeline.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Frame make_frame(std::uint8_t sequence) {
    Frame frame{1, 1, {sequence}};
    frame.sequence = sequence;
    return frame;
}

class ScriptedSource final : public ImageSource {
public:
    explicit ScriptedSource(bool fail) : fail_(fail) {}

    ImageSourceResult next() override {
        if (next_ < 3) {
            return make_frame(next_++);
        }
        if (fail_) {
            return ImageSourceError{"scripted acquisition error"};
        }
        return EndOfInput{};
    }

private:
    bool fail_;
    std::uint8_t next_ = 0;
};

void test_queue_overload() {
    BoundedFrameQueue queue(2);
    require(queue.push(make_frame(1)), "queue rejected frame 1");
    require(queue.push(make_frame(2)), "queue rejected frame 2");
    require(queue.push(make_frame(3)), "queue rejected frame 3");

    const auto metrics = queue.metrics();
    require(metrics.depth == 2 && metrics.peak_depth == 2 && metrics.dropped == 1,
            "overflow metrics disagree with capacity");

    queue.close();
    require(!queue.push(make_frame(4)), "closed queue accepted a frame");

    const auto first = queue.pop();
    const auto second = queue.pop();
    require(first && first->sequence == 2 &&
                first->pixels == std::vector<std::uint8_t>{2},
            "first remaining frame should be 2 with its own pixels");
    require(second && second->sequence == 3,
            "second remaining frame should be 3");
    require(!queue.pop(), "closed and empty queue should end the stream");
}

void test_pipeline(bool source_fails) {
    ScriptedSource source(source_fails);
    std::vector<std::uint64_t> seen;

    const auto result = run_frame_pipeline(source, 3, [&](const Frame& frame) {
        require(frame.pixels.size() == 1 && frame.pixels[0] == frame.sequence,
                "frame pixels changed during transfer");
        seen.push_back(frame.sequence);
    });

    require(seen == std::vector<std::uint64_t>{0, 1, 2},
            "processor did not receive frames in order");
    require(result.processed_frames == 3 && result.queue.dropped == 0 &&
                result.queue.depth == 0 && result.queue.peak_depth <= 3,
            "pipeline did not drain the queue");
    require(result.total_processing_time >= result.max_processing_time,
            "processing metrics disagree");
    require(result.source_error.has_value() == source_fails,
            "incorrect source status");

    if (source_fails) {
        require(result.source_error->message == "scripted acquisition error",
                "pipeline lost the original source error");
    }
}

void test_processor_exception() {
    ScriptedSource source(false);
    try {
        run_frame_pipeline(source, 3, [](const Frame&) {
            throw std::runtime_error("processing failed");
        });
    } catch (const std::runtime_error& error) {
        require(std::string{error.what()} == "processing failed",
                "pipeline changed the processing error");
        return;
    }
    throw std::runtime_error("pipeline swallowed the processing error");
}

} // namespace

int main() {
    try {
        test_queue_overload();
        test_pipeline(false);
        test_pipeline(true);
        test_processor_exception();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}