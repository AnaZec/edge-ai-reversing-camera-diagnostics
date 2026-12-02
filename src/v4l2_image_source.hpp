
    
  
#pragma once

#include "image_source.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class V4l2ImageSource final : public ImageSource {
public:
    V4l2ImageSource(const std::string& path,
                    std::uint32_t requested_width,
                    std::uint32_t requested_height);
    ~V4l2ImageSource() override;

    V4l2ImageSource(const V4l2ImageSource&) = delete;
    V4l2ImageSource& operator=(const V4l2ImageSource&) = delete;

    ImageSourceResult next() override;

private:
    struct MappedBuffer {
        void* address;
        std::size_t length;
    };

    void release() noexcept;

    int fd_ = -1;
    bool stream_started_ = false;
    std::vector<MappedBuffer> buffers_;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t stride_ = 0;
    std::chrono::steady_clock::time_point stream_started_at_{};
    std::string initialization_error_;
};

