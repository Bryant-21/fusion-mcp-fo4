// Project-owned GPL-3.0 code.
#include <F4SE/F4SE.h>
#include <RE/Fallout.h>
#include "runtime/LoadWatchRuntime.h"
#include "core/LoadWatch.h"
#include "runtime/NativeWorldServices.h"
#include "fusionframework/Task.h"
#include <chrono>
#include <cstdio>

namespace fusionmcp::runtime {
namespace {
constexpr auto kTickInterval=std::chrono::milliseconds(50);
constexpr std::uint32_t kMaxKeywords=16;
// Process lifetime once started; the ticker and hooks never stop.
LoadWatch* watch=nullptr;

std::int64_t NowMs() {
    static const auto start=std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();
}
std::string Hex8(std::uint32_t id) {char buffer[16];std::snprintf(buffer,sizeof(buffer),"%08X",id);return buffer;}
void OnAnimEvent(const char* source,const char* tag,const char* payload) {if (watch) watch->OnAnimEvent(source,tag,payload);}

class EquipSink final : public RE::BSTEventSink<RE::TESEquipEvent> {
public:
    explicit EquipSink(NativeWorldServices& world):world_(world) {}
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& event,RE::BSTEventSource<RE::TESEquipEvent>*) override {
        try {
            if (!watch||event.actor.get()!=RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
            EquipRecord record;
            record.equipped=event.equipped;
            record.item=world_.ResolveForm(Hex8(event.baseObject));
            if (auto* weapon=RE::TESForm::GetFormByID<RE::TESObjectWEAP>(event.baseObject)) {
                if (const auto* model=weapon->GetModel()) record.model=model;
                for (std::uint32_t n=0;weapon->keywords&&n<weapon->numKeywords&&n<kMaxKeywords;++n) {
                    if (!weapon->keywords[n]) continue;
                    const auto keyword=world_.ResolveForm(Hex8(weapon->keywords[n]->GetFormID()));
                    char key[16];std::snprintf(key,sizeof(key),"%06X",keyword.localId);
                    record.keywords.push_back(keyword.editorId+"("+key+":"+keyword.plugin+")");
                }
            }
            watch->OnEquip(std::move(record));
        } catch (...) {}
        return RE::BSEventNotifyControl::kContinue;
    }
private:
    NativeWorldServices& world_;
};
}

void StartLoadWatch(NativeWorldServices& world) {
    if (watch) return;
    watch=new LoadWatch(world,[](const std::string& line) {REX::INFO("[load watch] {}",line);});
    std::string error;
    if (!world.InstallAnimListener(&OnAnimEvent,error)) REX::WARN("FusionMCP load watch: graph events unavailable: {}",error);
    if (auto* source=RE::TESEquipEvent::GetEventSource()) source->RegisterSink(new EquipSink(world));
    else REX::WARN("FusionMCP load watch: TESEquipEvent source unavailable");
    fusionframework::task::Every(kTickInterval,{},[] {
        try {watch->Tick(NowMs());} catch (...) {}
    });
    REX::INFO("FusionMCP load watch started: equips, shared subgraph loads, Pip-Boy close; dump after {} ms of a pending close",
        LoadWatch::kStuckMs);
}
void LoadWatchGameLoaded() {
    if (watch) watch->OnGameLoaded(NowMs());
}
}
