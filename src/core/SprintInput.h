#pragma once
#include "core/RequestBroker.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace fusionmcp {
// When to send a Sprint press edge for a hold. The engine toggles sprint on each edge, ignores an edge
// until the frame after movement input starts, and drops the toggle whenever it refuses to sprint. The animation
// graph can also lose the start: the toggle then stays on without a sprint, and only off and on again helps.
struct SprintPress {
    static constexpr auto kRetry=std::chrono::milliseconds(100),kLostStart=std::chrono::milliseconds(250);
    std::optional<RequestTime> last;
    bool started=false;
    bool Due(bool moving,bool toggled,bool sprinting,RequestTime now) {
        started|=toggled&&sprinting;
        if (started||!moving) return false;
        if (toggled&&!last) last=now;
        if (last&&now-*last<(toggled?kLostStart:kRetry)) return false;
        last=now;
        return true;
    }
};

// Highest horizontal speed over any kWindow of travel, in game units per second; the average when the track is shorter.
struct SpeedTrack {
    static constexpr auto kWindow=std::chrono::milliseconds(500);
    struct Sample {RequestTime at;float x,y;};
    std::vector<Sample> samples;
    float best=0;
    void Add(RequestTime at,float x,float y) {
        samples.push_back({at,x,y});
        while (samples.size()>1&&at-samples[1].at>=kWindow) samples.erase(samples.begin());
        if (at-samples.front().at>=kWindow) best=std::max(best,Speed());
    }
    float Speed() const {
        if (samples.size()<2) return 0;
        const auto &a=samples.front(),&b=samples.back();
        const auto seconds=std::chrono::duration<float>(b.at-a.at).count();
        return seconds>0?std::hypot(b.x-a.x,b.y-a.y)/seconds:0;
    }
    float Top() const {return best>0?best:Speed();}
};
}
