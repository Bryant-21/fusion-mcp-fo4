#include "LoadWatch.h"
#include <cstdio>

namespace fusionmcp {
namespace {
std::string Hex(std::uint64_t value,int digits) {
    char buffer[24];std::snprintf(buffer,sizeof(buffer),"%0*llX",digits,static_cast<unsigned long long>(value));return buffer;
}
std::string FormKey(const FormInfo& f) {
    if (!f.found) return "none";
    auto key=f.plugin.empty()?Hex(f.formId,8):Hex(f.localId,6)+":"+f.plugin;
    if (!f.editorId.empty()) key+=" "+f.editorId;
    if (!f.name.empty()) key+=" '"+f.name+"'";
    return key;
}
std::string Ms(std::int64_t ms) {return std::to_string(ms)+" ms";}
std::string HexFlags(std::uint32_t value) {return "0x"+Hex(value,8);}
std::string Join(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& item:items) out+=(out.empty()?"":", ")+item;
    return out;
}
bool Contains(const std::vector<std::string>& items,const std::string& wanted) {
    for (const auto& item:items) if (item==wanted) return true;
    return false;
}
const SubgraphLoad* Find(const std::vector<SubgraphLoad>& all,std::uint64_t handle) {
    for (const auto& s:all) if (s.handle==handle) return &s;
    return nullptr;
}
}

LoadWatch::LoadWatch(WorldServices& world,LogFn log):world_(world),log_(std::move(log)) {}

std::string LoadWatch::Describe(const SubgraphLoad& s) {
    std::string files;
    for (const auto& f:s.behaviorFiles) files+=(files.empty()?"":", ")+f;
    return "handle="+Hex(s.handle,16)+" id="+Hex(s.identifier,16)+" graph='"+s.graph+"' finished="+std::to_string(s.finished)+
        " foundFilenames="+std::to_string(s.foundFilenames)+" useCount="+std::to_string(s.useCount)+" slot="+std::to_string(s.slotId)+
        " taskState="+std::to_string(s.taskState)+" queuedState="+std::to_string(s.queuedState)+
        " behaviorFiles="+std::to_string(s.behaviorFileCount)+" ["+files+"] animationPaths="+std::to_string(s.animationPathCount);
}
std::string LoadWatch::Describe(const PipboyStatus& p) {
    return "active="+std::to_string(p.active)+" opening="+std::to_string(p.opening)+" closing="+std::to_string(p.closing)+" raising="+std::to_string(p.raising)+
        " menuCloseQueued="+std::to_string(p.menuCloseQueued)+" examine="+std::to_string(p.examineMode)+" menu='"+p.menuToOpen+
        "' openAnim='"+p.openAnimEvent+"' closeAnim='"+p.closeAnimEvent+"' lowering="+std::to_string(p.loweringReason)+
        " itemAnimOnClose="+FormKey(p.itemAnimOnClose);
}
std::string LoadWatch::Describe(const WeaponCullState& s) {
    return "weaponState="+std::to_string(s.weaponState)+" gunState="+std::to_string(s.gunState)+
        " weaponSubgraphFinishedLoading="+std::to_string(s.subgraphLoaded)+" currentlyLoadingWeaponSet="+std::to_string(s.loadingWeaponSet)+
        " itemEquipQueued="+std::to_string(s.itemEquipQueued)+" weaponCullCounter="+std::to_string(s.cullCounter);
}

std::string LoadWatch::Describe(const InputEnableState& s) {
    constexpr std::uint32_t kMainFour=0x100;
    auto line="userEvents="+HexFlags(s.userEvents)+" otherEvents="+HexFlags(s.otherEvents)+" pipboyEnabled="+
        std::to_string((s.userEvents&kMainFour)!=0)+" disabling layers:";
    if (s.disabling.empty()) line+=" none";
    for (const auto& l:s.disabling)
        line+=" ["+std::to_string(l.index)+" '"+l.name+"' user="+HexFlags(l.userEvents)+" other="+HexFlags(l.otherEvents)+"]";
    return line;
}
std::string LoadWatch::Describe(const HudModes& s) {
    return "["+Join(s.modes)+"] pipboyMenu="+(s.pipboyMenu?"0x"+Hex(s.pipboyMenu,16)+" refs="+std::to_string(s.pipboyMenuRefs):"none");
}
std::string LoadWatch::Describe(const std::vector<GraphVariable>& variables) {
    std::string line;
    for (const auto& v:variables) {
        line+=(line.empty()?"":" ")+v.name+"=";
        // The engine's typed getters accept any variable, so the Bethesda name prefix picks the type.
        const char prefix=v.name.empty()?'b':v.name[0];
        if (prefix=='i'&&v.hasInt) line+=std::to_string(v.asInt);
        else if (prefix=='f'&&v.hasFloat) line+=std::to_string(v.asFloat);
        else if (v.hasBool) line+=std::to_string(v.asBool);
        else line+="none";
    }
    return line;
}
const std::vector<std::string>& LoadWatch::WatchedVariables() {
    static const std::vector<std::string> names{"bBlockPipboy","bBlockPOVSwitch","bEquipOk","iSyncWeaponDrawState"};
    return names;
}

void LoadWatch::OnEquip(EquipRecord record) {
    std::scoped_lock lock(mutex_);
    equips_.push_back(std::move(record));
    capturing_.store(true,std::memory_order_release);
}
void LoadWatch::OnAnimEvent(const char* source,const char* tag,const char* payload) {
    if (!capturing_.load(std::memory_order_acquire)) return;
    std::scoped_lock lock(mutex_);
    if (events_.size()>=kMaxLoggedEvents) return;
    events_.push_back({source?source:"",tag?tag:"",payload?payload:""});
}
void LoadWatch::OnGameLoaded(std::int64_t nowMs) {
    std::scoped_lock lock(mutex_);
    loadCheckAt_=nowMs+kAfterLoadMs;
}

void LoadWatch::Tick(std::int64_t nowMs) {
    std::vector<EquipRecord> equips;
    std::vector<Event> events;
    std::int64_t loadCheckAt=-1;
    {
        std::scoped_lock lock(mutex_);
        equips.swap(equips_);events.swap(events_);
        if (loadCheckAt_>=0&&nowMs>=loadCheckAt_) {loadCheckAt=loadCheckAt_;loadCheckAt_=-1;}
    }
    for (const auto& e:equips) {
        std::string keywords;
        for (const auto& k:e.keywords) keywords+=(keywords.empty()?"":", ")+k;
        const auto line=std::string(e.equipped?"equip ":"unequip ")+e.item.formType+" "+FormKey(e.item)+
            (e.model.empty()?"":" model='"+e.model+"'")+(keywords.empty()?"":" keywords=["+keywords+"]");
        log_(line);
        recentEquips_.push_back("t="+std::to_string(nowMs)+" "+line);
        if (recentEquips_.size()>kRecentEquips) recentEquips_.pop_front();
        if (e.equipped&&e.item.formType=="WEAP") equipUntil_=nowMs+kEquipWindowMs;
    }

    std::string error;
    const auto pipboy=world_.Pipboy(error);
    if (pipboy&&(!pipboy_||Describe(*pipboy)!=Describe(*pipboy_))) log_("pipboy "+Describe(*pipboy));
    const bool wasClosing=pipboy_&&pipboy_->closing,closing=pipboy&&pipboy->closing;
    if (closing&&!wasClosing) {closingSince_=nowMs;dumpedThisClose_=false;}
    if (!closing&&wasClosing&&pipboy) {log_("pipboy close finished after "+Ms(nowMs-closingSince_));closingSince_=-1;}
    pipboy_=pipboy;

    const auto menus=world_.OpenMenus();
    if (menus!=menus_) log_("menus ["+Join(menus)+"]");
    if (Contains(menus_,"PipboyMenu")&&!Contains(menus,"PipboyMenu")) afterCloseAt_=nowMs+kAfterCloseMs;
    menus_=menus;
    if (const bool hud=world_.HudVisible();hud!=hudVisible_) {log_("hud menuSystemVisible="+std::to_string(hud));hudVisible_=hud;}
    if (const auto in=world_.InputEnable(error)) {
        auto line=Describe(*in);
        if (line!=input_) log_("input "+line);
        input_=std::move(line);
    }
    if (const auto modes=world_.HudModeStack(error)) {
        // Refs move with every frame's menu-stack copy: log on a mode or menu change, not on refs alone.
        auto key=Join(modes->modes)+"|"+std::to_string(modes->pipboyMenu);
        if (key!=hudModes_) log_("hud modes "+Describe(*modes));
        hudModes_=std::move(key);
    }
    std::string variableError;
    if (auto line=Describe(world_.GraphVariables(kPlayer,WatchedVariables(),variableError));line!=variables_) {
        log_("player graph "+(line.empty()?variableError:line));
        variables_=std::move(line);
    }

    const auto process=world_.WeaponCull(kPlayer,error);
    if (process&&(!process_||Describe(*process)!=Describe(*process_))) log_("player weapon "+Describe(*process));
    process_=process;

    TrackSubgraphs(nowMs);

    for (auto& e:events) {
        auto line=e.source+" event '"+e.tag+"'"+(e.payload.empty()?"":" payload='"+e.payload+"'");
        if (loggedEvents_<kMaxLoggedEvents) {log_(line);++loggedEvents_;}
        else ++suppressedEvents_;
        recentEvents_.push_back(std::move(line));
        if (recentEvents_.size()>kRecentEvents) recentEvents_.pop_front();
    }
    const bool capture=(pipboy&&(pipboy->opening||pipboy->closing||pipboy->raising))||nowMs<equipUntil_||
        (process&&(process->loadingWeaponSet||process->itemEquipQueued));
    if (!capture&&capturing_.load(std::memory_order_acquire)) {
        if (suppressedEvents_) log_(std::to_string(suppressedEvents_)+" more graph events in that window were not logged");
        loggedEvents_=suppressedEvents_=0;
    }
    capturing_.store(capture,std::memory_order_release);

    if (closing&&!dumpedThisClose_&&nowMs-closingSince_>=kStuckMs) {
        dumpedThisClose_=true;
        Dump("Pip-Boy close pending for "+Ms(nowMs-closingSince_));
    }
    if (afterCloseAt_>=0&&nowMs>=afterCloseAt_) {
        afterCloseAt_=-1;
        Dump("3 s after the Pip-Boy menu closed");
    }
    if (loadCheckAt>=0) {
        if (closing) Dump("Pip-Boy close still pending after a save load");
        else log_("after save load: Pip-Boy not closing; "+std::to_string(subgraphs_.size())+" shared subgraphs");
    }
}

void LoadWatch::TrackSubgraphs(std::int64_t nowMs) {
    std::string error;
    auto all=world_.Subgraphs(error);
    if (!error.empty()) return;
    std::map<std::uint64_t,SubgraphLoad> current;
    for (auto& s:all) {
        const auto handle=s.handle;
        const auto old=subgraphs_.find(handle);
        if (old==subgraphs_.end()) {
            firstSeen_[handle]=nowMs;
            if (subgraphsPrimed_) log_("subgraph requested "+Describe(s));
        } else if (s.finished&&!old->second.finished) log_("subgraph loaded after "+Ms(nowMs-firstSeen_[handle])+" "+Describe(s));
        if (!s.finished&&nowMs-firstSeen_[handle]>=kStuckMs&&slowWarned_.insert(handle).second)
            log_("subgraph still loading after "+Ms(nowMs-firstSeen_[handle])+" "+Describe(s));
        current.emplace(handle,std::move(s));
    }
    for (const auto& [handle,old]:subgraphs_) {
        if (current.contains(handle)) continue;
        log_("subgraph released handle="+Hex(handle,16)+" graph='"+old.graph+"'");
        firstSeen_.erase(handle);slowWarned_.erase(handle);
    }
    if (!subgraphsPrimed_) log_("load watch started: "+std::to_string(current.size())+" shared subgraphs already in the map");
    subgraphsPrimed_=true;
    subgraphs_=std::move(current);
}

void LoadWatch::Dump(const std::string& reason) {
    log_("==== load watch dump: "+reason+" ====");
    std::string error;
    if (const auto p=world_.Pipboy(error)) log_("pipboy "+Describe(*p));
    else log_("pipboy unavailable: "+error);
    if (const auto s=world_.WeaponCull(kPlayer,error)) log_("player weapon "+Describe(*s));
    log_("menus ["+Join(world_.OpenMenus())+"] hud menuSystemVisible="+std::to_string(world_.HudVisible()));
    if (const auto in=world_.InputEnable(error)) log_("input "+Describe(*in));
    else log_("input unavailable: "+error);
    if (const auto modes=world_.HudModeStack(error)) log_("hud modes "+Describe(*modes));
    else log_("hud modes unavailable: "+error);
    std::string variableError;
    const auto variables=world_.GraphVariables(kPlayer,WatchedVariables(),variableError);
    log_("player graph "+(variables.empty()?variableError:Describe(variables)));
    for (const auto& e:recentEquips_) log_("recent "+e);

    std::string mapError,graphError;
    const auto subgraphs=world_.Subgraphs(mapError);
    if (!mapError.empty()) log_("subgraph map: "+mapError);
    const auto graphs=world_.GraphSwapData(kPlayer,graphError);
    if (!graphError.empty()) log_("player graphs: "+graphError);
    for (const auto& g:graphs) {
        log_("player graph["+std::to_string(g.graphIndex)+"]"+(g.activeGraph?" active":"")+" '"+g.graph+"' swap slots="+
            std::to_string(g.slots.size()));
        for (const auto& slot:g.slots) {
            const auto* entry=Find(subgraphs,slot.handle);
            log_("  slot handle="+Hex(slot.handle,16)+" linked="+std::to_string(slot.loaded)+" useCount="+std::to_string(slot.useCount)+
                " waitingForRemove="+std::to_string(slot.waitingForRemove)+(slot.loaded?"":"  <- NOT LINKED")+" -> "+
                (entry?Describe(*entry):std::string("NOT IN THE SUBGRAPH MAP")));
        }
    }
    std::size_t loading=0;
    for (const auto& s:subgraphs) loading+=!s.finished;
    log_("subgraph map: "+std::to_string(subgraphs.size())+" entries (engine id pool holds 127), "+std::to_string(loading)+" not finished");
    for (const auto& s:subgraphs) log_(std::string(s.finished?"  ":"  LOADING ")+Describe(s));

    bool truncated=false;
    error.clear();
    const auto clips=world_.ActiveClips(kPlayer,kDumpClips,truncated,error);
    if (clips.empty()&&!error.empty()) log_("active clips: "+error);
    for (const auto& c:clips)
        log_("clip "+c.source+"["+std::to_string(c.graphIndex)+"]"+(c.activeGraph?" active":"")+" graph='"+c.graph+"' node='"+c.node+
            "' animation='"+c.animation+"' behavior='"+c.behavior+"'"+(c.hasControl?" localTime="+std::to_string(c.localTime):""));
    for (const auto& e:recentEvents_) log_("recent "+e);
    log_("==== end of load watch dump ====");
}
}
