#include "core/FrameBurst.h"
#include <algorithm>
#include <fstream>

namespace fusionmcp {
namespace {
double Ms(RequestTime from,RequestTime to) {return std::chrono::duration<double,std::milli>(to-from).count();}
}

bool FrameBurst::Start(std::filesystem::path file,double durationMs,int halvings) {
    std::scoped_lock lock(mutex_);
    if (status_.state==State::Recording||status_.state==State::Writing) return false;
    status_={State::Recording};
    status_.path=PathText(file);
    file_=std::move(file);
    started_={};
    durationMs_=durationMs;
    halvings_=std::clamp(halvings,0,kMaxHalvings);
    times_.clear();
    pixels_.clear();
    return true;
}

FrameBurst::Status FrameBurst::Poll() const {
    std::scoped_lock lock(mutex_);
    return status_;
}

void FrameBurst::Cancel() {
    std::scoped_lock lock(mutex_);
    if (status_.state==State::Recording) status_.state=State::Idle;
}

std::optional<int> FrameBurst::Wants(RequestTime now) {
    std::scoped_lock lock(mutex_);
    if (status_.state!=State::Recording) return std::nullopt;
    if (started_==RequestTime{}) started_=now;
    if (status_.full||Ms(started_,now)>durationMs_) return std::nullopt;
    return halvings_;
}

void FrameBurst::Add(RequestTime at,std::uint32_t width,std::uint32_t height,PixelLayout layout,const std::uint8_t* rows,std::size_t pitch) {
    std::scoped_lock lock(mutex_);
    if (status_.state!=State::Recording||status_.full) return;
    const std::size_t row=std::size_t(width)*4;
    if (times_.empty()) {
        status_.width=width;status_.height=height;layout_=layout;
        // One allocation up front: growing would copy everything on the render thread.
        pixels_.reserve(std::min(kMaxBytes,row*height*(std::size_t(durationMs_*0.12)+2)));
    }
    // A changed picture size or a full buffer ends the recording early; what is there stays usable.
    if (width!=status_.width||height!=status_.height||layout!=layout_||pixels_.size()+row*height>kMaxBytes) {status_.full=true;return;}
    times_.push_back(Ms(started_,at));
    for (std::uint32_t y=0;y<height;++y) pixels_.insert(pixels_.end(),rows+pitch*y,rows+pitch*y+row);
    status_.frames=times_.size();
}

void FrameBurst::Fail(std::string message) {
    std::scoped_lock lock(mutex_);
    if (status_.state==State::Recording) {status_.state=State::Failed;status_.message=std::move(message);}
}

void FrameBurst::Close() {
    std::scoped_lock lock(mutex_);
    if (status_.state!=State::Recording) return;
    if (times_.empty()) {status_.state=State::Failed;status_.message="No frame was presented";return;}
    status_.state=State::Writing;
    writer_=std::jthread([this,file=file_,width=status_.width,height=status_.height,layout=layout_,times=std::move(times_),pixels=std::move(pixels_)] {
        const bool ok=WriteFile(file,width,height,layout,times,pixels);
        std::scoped_lock done(mutex_);
        status_.state=ok?State::Done:State::Failed;
        if (!ok) status_.message="Could not write "+status_.path;
    });
    times_={};
    pixels_={};
}

bool FrameBurst::WriteFile(const std::filesystem::path& file,std::uint32_t width,std::uint32_t height,PixelLayout layout,
        const std::vector<double>& times,const std::vector<std::uint8_t>& pixels) {
    std::error_code ignored;
    std::filesystem::create_directories(file.parent_path(),ignored);
    std::ofstream out(file,std::ios::binary);
    const std::uint32_t head[]{width,height,static_cast<std::uint32_t>(layout),static_cast<std::uint32_t>(times.size())};
    out.write("FBURST1",8);
    out.write(reinterpret_cast<const char*>(head),sizeof(head));
    const std::size_t size=std::size_t(width)*height*4;
    for (std::size_t n=0;n<times.size();++n) {
        out.write(reinterpret_cast<const char*>(&times[n]),sizeof(double));
        out.write(reinterpret_cast<const char*>(pixels.data()+size*n),static_cast<std::streamsize>(size));
    }
    return out.good();
}
}
