#pragma once
// Project-owned GPL-3.0 code. fusionmcp.* world inspection and control commands over
// WorldServices. Hosted by BuiltinCommands inside the single "fusionmcp" provider, so
// they share its broker, owner, epoch and lease rules.
#include "core/GameServices.h"
#include "core/Json.h"
#include "core/RequestBroker.h"
#include "core/SprintInput.h"
#include "core/WorldServices.h"
#include <fusionmcp/ProviderAPI.h>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace fusionmcp {
class WorldCommands {
public:
    static constexpr std::size_t kMaxAnimEvents=500;
    static constexpr auto kDefaultWait=std::chrono::milliseconds(30000);
    static constexpr auto kKeyTap=std::chrono::milliseconds(100);
    static constexpr unsigned kStableSamples=2;
    static constexpr std::uint32_t kPlayerRef=0x14;
    static constexpr auto kSpawnWindow=std::chrono::milliseconds(5000);
    static constexpr float kSpawnSearchRadius=1500;
    static constexpr std::size_t kSpawnScanLimit=2000;
    static constexpr float kArriveRadius=200,kDoorReach=250,kReach=125,kProgress=50,kGoalMoved=150;
    // The engine answers a path request over a few frames; until then it still reports the old path.
    static constexpr auto kPathSettles=std::chrono::milliseconds(1000);
    static constexpr auto kStuckAfter=std::chrono::seconds(10),kDoorOpens=std::chrono::seconds(20),kOccupied=std::chrono::seconds(1),kClientGone=std::chrono::seconds(60);

    struct Spec {std::string name,description;const char* schema;uint32_t flags;};
    static std::vector<Spec> Specs();

    WorldCommands(WorldServices& world,GameServices& game,RequestBroker::NowFn now);
    ~WorldCommands();
    // Game owner. nullopt: not a world command / operation.
    std::optional<FUSIONMCP_Status> Invoke(const std::string& command,const FUSIONMCP_InvocationV1& i,const Json& args,FUSIONMCP_WriteFn writer,void* sink);
    std::optional<FUSIONMCP_Status> Poll(const std::string& operation,FUSIONMCP_WriteFn writer,void* sink);
    bool Cancel(const std::string& operation);
    void SetLastRequest(RequestBroker::NowFn lastRequest) {lastRequest_=std::move(lastRequest);}
private:
    enum class Kind {Hold,Key,Wait,Watch,Spawn,Travel};
    struct DoorUsed {RefInfo door;std::string from,to;};
    struct TravelRun {
        bool toPosition=false,run=true,stop=false,moved=false;
        Vec3 position;
        std::uint32_t space=0;       // Where the player is; for a position also where it lies
        std::optional<std::uint32_t> objective;
        std::optional<TravelGoal> goal;  // Asked of the engine
        Vec3 goalAt,progressAt;
        RequestTime droveAt,progressTime;
        std::optional<RequestTime> doorUsedAt,occupiedSince;
        RefInfo door;                // Being walked to or used
        bool ownRoute=false;         // The marker's door cannot be reached: the engine finds the way to the target itself
        std::string from;
        std::vector<DoorUsed> doors;
    };
    struct Operation {
        Kind kind=Kind::Hold;
        RequestTime started,deadline;
        std::vector<Control> controls;
        KeyDevice device=KeyDevice::Keyboard;
        std::uint32_t idCode=0;
        bool sprint=false,sprinted=false;
        SpeedTrack speed;
        std::string condition,menu;
        std::uint32_t target=0,number=0;   // number: stage or objective
        float radius=0;
        unsigned stable=0,polls=0;
        std::uint64_t watchId=0;
        std::string contains;
        std::vector<AnimEvent> events;
        std::size_t dropped=0;
        std::uint32_t base=0,count=0;
        std::set<std::uint32_t> before;
        TravelRun travel;
    };
    std::optional<std::uint32_t> Target(const Json& args,const char* key,const char* fallback,Json& error);
    std::optional<QuestInfo> Quest(const Json& args,bool aliases,Json& error);
    bool ConditionMet(Operation& o,std::string& observed);
    void Finish(Operation& o);
    // The final report, or nothing while the player is on the way.
    std::optional<Json> TravelStep(Operation& o,RequestTime now);
    const Operation* Travelling() const;
    WorldServices& world_;
    GameServices& game_;
    RequestBroker::NowFn now_,lastRequest_;
    std::map<std::string,Operation> operations_;
    std::uint64_t nextWatch_=1;
};
}
