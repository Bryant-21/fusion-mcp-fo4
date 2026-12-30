#pragma once
// Project-owned GPL-3.0 code. Bounded history of quest starts, stops and stage changes. The engine's events add to it
// on whatever thread sends them; the Game owner reads it.
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fusionmcp {
struct QuestEvent {
    std::uint64_t seq=0;         // 1 for the first event of the process; never reused.
    std::int64_t unixMs=0;
    float gameDays=0;            // GameDaysPassed
    std::string kind;            // started, start_failed, stopped, stage, game_loaded
    std::uint32_t questId=0;
    std::string editorId;
    std::int32_t stage=-1,item=-1; // item: index of the stage's log entry
};
class QuestLog {
public:
    static constexpr std::size_t kCapacity=4000;
    struct Page {
        std::vector<QuestEvent> events;
        std::uint64_t last=0,next=0; // last: newest event of all; next: pass as `since` to go on.
        bool lost=false;             // Events after `since` were dropped, or `since` is from an earlier run of the game.
    };
    void Add(QuestEvent event) {
        std::scoped_lock lock(mutex_);
        event.seq=++last_;
        events_.push_back(std::move(event));
        if (events_.size()>kCapacity) events_.pop_front();
    }
    std::uint64_t Last() const {std::scoped_lock lock(mutex_);return last_;}
    // Oldest first.
    Page Read(std::uint64_t since,std::optional<std::uint32_t> quest,std::size_t limit) const {
        std::scoped_lock lock(mutex_);
        const bool stale=since>last_;
        if (stale) since=0;
        Page page;page.last=page.next=last_;
        page.lost=stale||(!events_.empty()&&events_.front().seq>since+1);
        for (const auto& e:events_) {
            if (e.seq<=since||(quest&&e.questId&&e.questId!=*quest)) continue;
            if (page.events.size()>=limit) {page.next=page.events.back().seq;break;}
            page.events.push_back(e);
        }
        return page;
    }
private:
    mutable std::mutex mutex_;
    std::deque<QuestEvent> events_;
    std::uint64_t last_=0;
};
}
