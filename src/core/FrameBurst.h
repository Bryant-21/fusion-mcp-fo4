#pragma once
// Project-owned GPL-3.0 code. Every presented frame of a short time, scaled down: shows what single shots miss, such as
// one empty frame. The render thread only appends to memory; the file is written by a worker once the time is over.
#include "core/FrameCapture.h"
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace fusionmcp {
class FrameBurst {
public:
    enum class State {Idle,Recording,Writing,Done,Failed};
    struct Status {
        State state=State::Idle;
        std::string message,path;
        std::uint32_t width=0,height=0;
        std::size_t frames=0;
        bool full=false;
    };
    static constexpr std::size_t kMaxBytes=std::size_t(768)<<20;
    static constexpr int kMaxHalvings=4;

    // Game owner. Refused while another burst records or writes.
    bool Start(std::filesystem::path file,double durationMs,int halvings);
    Status Poll() const;
    void Cancel();

    // Render thread. How often this frame is to be halved, or nullopt when nothing records.
    std::optional<int> Wants(RequestTime now);
    // Render thread, frames in order; pitch is the byte distance of two rows.
    void Add(RequestTime at,std::uint32_t width,std::uint32_t height,PixelLayout layout,const std::uint8_t* rows,std::size_t pitch);
    void Fail(std::string message);
    // Render thread, once every copy of the recorded time is in.
    void Close();

    // File: "FBURST1\0", width, height, layout (1 RGBA8, 2 BGRA8, 3 RGB10A2), count (all uint32), then per frame a
    // double of milliseconds since the start and width*height*4 bytes.
    static bool WriteFile(const std::filesystem::path& file,std::uint32_t width,std::uint32_t height,PixelLayout layout,
        const std::vector<double>& times,const std::vector<std::uint8_t>& pixels);
private:
    mutable std::mutex mutex_;
    Status status_;
    std::filesystem::path file_;
    RequestTime started_{};
    double durationMs_=0;
    int halvings_=0;
    PixelLayout layout_=PixelLayout::Unsupported;
    std::vector<double> times_;
    std::vector<std::uint8_t> pixels_;
    std::jthread writer_;
};
}
