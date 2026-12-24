#pragma once
// Project-owned GPL-3.0 code. Passive load watch, engine-free: logs the player's equips, the engine's shared
// subgraph loads, Pip-Boy open/close flags, the player's weapon-loading flags and the graph events the player
// and the Pip-Boy hear around them, plus everything that can keep the HUD hidden or refuse the Pip-Boy: the menu
// stack, HUD visibility, input-enable layers and the player's bBlockPipboy. A full dump is written 3 s after
// every Pip-Boy menu close (the stuck state and a working close look alike in the moment), when a close stays
// pending, and when a close is still pending after a save load.
#include "core/WorldServices.h"
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fusionmcp {
struct EquipRecord {
    FormInfo item;
    std::string model;
    std::vector<std::string> keywords;
    bool equipped=true;
};

class LoadWatch {
public:
    using LogFn=std::function<void(const std::string&)>;
    static constexpr std::int64_t kStuckMs=3000,kEquipWindowMs=5000,kAfterLoadMs=3000,kAfterCloseMs=3000;
    static constexpr std::size_t kMaxLoggedEvents=400,kRecentEvents=40,kRecentEquips=6,kDumpClips=48;
    static constexpr std::uint32_t kPlayer=0x14;

    LoadWatch(WorldServices& world,LogFn log);
    // Any thread.
    void OnEquip(EquipRecord record);
    void OnAnimEvent(const char* source,const char* tag,const char* payload);
    void OnGameLoaded(std::int64_t nowMs);
    // Game owner, a few times a second.
    void Tick(std::int64_t nowMs);

    static std::string Describe(const SubgraphLoad& s);
    static std::string Describe(const PipboyStatus& p);
    static std::string Describe(const WeaponCullState& s);
    static std::string Describe(const InputEnableState& s);
    static std::string Describe(const HudModes& s);
    static std::string Describe(const std::vector<GraphVariable>& variables);
    // Player graph variables that gate the Pip-Boy and weapon equips.
    static const std::vector<std::string>& WatchedVariables();
private:
    struct Event {std::string source,tag,payload;};
    void TrackSubgraphs(std::int64_t nowMs);
    void Dump(const std::string& reason);
    WorldServices& world_;
    LogFn log_;
    std::mutex mutex_;
    std::vector<EquipRecord> equips_;
    std::vector<Event> events_;
    std::int64_t loadCheckAt_=-1;
    std::atomic_bool capturing_{false};
    // Game owner only.
    std::optional<PipboyStatus> pipboy_;
    std::optional<WeaponCullState> process_;
    std::map<std::uint64_t,SubgraphLoad> subgraphs_;
    std::map<std::uint64_t,std::int64_t> firstSeen_;
    std::set<std::uint64_t> slowWarned_;
    bool subgraphsPrimed_=false,dumpedThisClose_=false;
    std::int64_t closingSince_=-1,equipUntil_=-1,afterCloseAt_=-1;
    std::vector<std::string> menus_;
    std::optional<bool> hudVisible_;
    std::string input_,variables_,hudModes_;
    std::size_t loggedEvents_=0,suppressedEvents_=0;
    std::deque<std::string> recentEvents_,recentEquips_;
};
}
