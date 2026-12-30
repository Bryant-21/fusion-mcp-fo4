// Original project-owned world adapter over CommonLibF4. Engine state is copied
// into DTOs before return; no engine pointer leaves this file.
#include <F4SE/F4SE.h>
#include <RE/Fallout.h>
#include "runtime/NativeWorldServices.h"
#include <RE/A/ActorMover.h>
#include <RE/B/BSPathingLocation.h>
#include <RE/B/BSPathingSolution.h>
#include "GameIDs.h"
#include "core/HookChain.h"
#include "core/SprintInput.h"
#include "fusionframework/Config.h"
#include "fusionui/fo4/MenuRefs.h"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <numbers>

namespace fusionmcp::runtime {
namespace {
constexpr float kDegrees=180.0f/std::numbers::pi_v<float>;

std::string Printable(std::string_view text) {
    std::string copy(text);
    for (char& c:copy) if (static_cast<unsigned char>(c)<32||static_cast<unsigned char>(c)>126) c='?';
    return copy;
}
std::string Lower(std::string text) {
    for (char& c:text) if (c>='A'&&c<='Z') c=static_cast<char>(c+('a'-'A'));
    return text;
}
std::string Upper(std::string text) {
    for (char& c:text) if (c>='a'&&c<='z') c=static_cast<char>(c-('a'-'A'));
    return text;
}
std::optional<std::uint32_t> ParseHex(std::string_view text) {
    if (text.empty()||text.size()>8) return std::nullopt;
    std::uint32_t value=0;
    for (const char c:text) {
        const int digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
        if (digit<0) return std::nullopt;
        value=value*16+static_cast<std::uint32_t>(digit);
    }
    return value;
}
const char* UserEvent(Control c) {
    switch (c) {
    case Control::Forward:return "Forward";
    case Control::Back:return "Back";
    case Control::StrafeLeft:return "StrafeLeft";
    case Control::StrafeRight:return "StrafeRight";
    case Control::Jump:return "Jump";
    case Control::Sprint:return "Sprint";
    case Control::Sneak:return "Sneak";
    case Control::Activate:return "Activate";
    // FO4 has no reload user event: ReadyWeaponHandler reloads on a short tap of ReadyWeapon (R) with the weapon drawn.
    case Control::Reload:return "ReadyWeapon";
    case Control::Fire:return "PrimaryAttack";
    case Control::Aim:return "SecondaryAttack";
    case Control::ReadyWeapon:return "ReadyWeapon";
    }
    return "";
}
FormInfo Describe(RE::TESForm* form) {
    FormInfo info;
    if (!form) return info;
    info.found=true;
    info.formId=form->GetFormID();
    info.formType=Printable(form->GetFormTypeString()?form->GetFormTypeString():"");
    info.editorId=Printable(form->GetFormEditorID()?form->GetFormEditorID():"");
    if (const auto* file=form->GetFile(0)) {
        info.plugin=Printable(file->GetFilename());
        info.localId=form->GetLocalFormID();
    } else info.localId=info.formId;
    info.name=Printable(RE::TESFullName::GetFullName(*form));
    return info;
}
RE::TESObjectREFR* Reference(std::uint32_t id) {
    auto* form=RE::TESForm::GetFormByID(id);
    return form?form->As<RE::TESObjectREFR>():nullptr;
}
RE::NiPoint3 Position(const RE::TESObjectREFR& ref) {return ref.GetPosition();}
float Distance(const RE::NiPoint3& a,const RE::NiPoint3& b) {
    const auto dx=a.x-b.x,dy=a.y-b.y,dz=a.z-b.z;
    return std::sqrt(dx*dx+dy*dy+dz*dz);
}
RefInfo DescribeRef(RE::TESObjectREFR* ref) {
    RefInfo r;
    if (!ref) return r;
    r.found=true;
    r.formId=ref->GetFormID();
    r.base=Describe(ref->GetObjectReference());
    if (const auto* name=ref->GetDisplayFullName()) r.name=Printable(name);
    // As the engine's GetWorldSpace: a persistent reference far away has only the cell it is saved in.
    auto* cell=ref->GetParentCell();
    if (!cell) cell=ref->GetSaveParentCell();
    if (cell) {
        r.cell=Printable(cell->GetFormEditorID()?cell->GetFormEditorID():"");
        if (cell->IsExterior()&&cell->worldSpace) r.worldspace=Printable(cell->worldSpace->GetFormEditorID()?cell->worldSpace->GetFormEditorID():"");
        if (!cell->IsExterior()) r.space=cell->GetFormID();
        else if (cell->worldSpace) r.space=cell->worldSpace->GetFormID();
    }
    const auto& data=ref->data;
    r.position={data.location.x,data.location.y,data.location.z};
    r.angle={data.angle.x*kDegrees,data.angle.y*kDegrees,data.angle.z*kDegrees};
    r.enabled=!ref->IsDisabled();
    r.deleted=ref->IsDeleted();
    r.has3D=ref->Get3D()!=nullptr;
    r.isActor=ref->Is(RE::ENUM_FORM_ID::kACHR);
    if (auto* player=RE::PlayerCharacter::GetSingleton()) r.distanceToPlayer=Distance(Position(*player),Position(*ref));
    return r;
}

// Synthetic player input, prepended to the engine's own event list inside its
// per-frame PlayerControls pass so the engine's handlers, blocking rules and
// movement update see it exactly as keyboard input.
struct HeldInput {
    std::string userEvent;
    std::uint32_t idCode=0;
    RE::INPUT_DEVICE device=RE::INPUT_DEVICE::kKeyboard;
    std::chrono::steady_clock::time_point since;
    bool pressSent=false,releasing=false;
    SprintPress sprint;
};
struct InputState {
    std::mutex mutex;
    std::map<std::string,HeldInput> held;
    std::uintptr_t buttonVtable=0;
    void (*original)(RE::BSInputEventReceiver*,const RE::InputEvent*)=nullptr;
};
InputState& Input() {static auto* const state=new InputState;return *state;}

bool PlayerSprintingNow(const RE::PlayerCharacter& player) {
    return player.sprintToggled&&static_cast<const RE::IMovementState&>(player).DoGetSprinting();
}
bool MovementHeld(const InputState& input) {
    return std::any_of(input.held.begin(),input.held.end(),[](const auto& entry) {
        return entry.first=="Forward"||entry.first=="Back"||entry.first=="StrafeLeft"||entry.first=="StrafeRight";
    });
}

bool Chainable(std::uintptr_t current,std::uintptr_t engine) {
    HMODULE owner=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(current),&owner);
    return ChainableSlot(current,engine,owner,GetModuleHandleW(nullptr));
}

void HookedPerformInputProcessing(RE::BSInputEventReceiver* self,const RE::InputEvent* head) {
    auto& input=Input();
    constexpr std::size_t kMaxEvents=16;
    std::array<RE::ButtonEvent,kMaxEvents> events;
    std::size_t used=0;
    {
        std::scoped_lock lock(input.mutex);
        const auto now=std::chrono::steady_clock::now();
        const auto* player=RE::PlayerCharacter::GetSingleton();
        const auto& previousMove=static_cast<RE::PlayerControls*>(self)->data.prevMoveVec;
        const bool sprintWaits=player&&MovementHeld(input);
        // SprintHandler refuses the press unless the previous frame's movement input is above 0.5, and the
        // animation graph loses a sprint start that arrives before the player has any speed.
        const bool moving=sprintWaits&&std::hypot(previousMove.x,previousMove.y)>0.5f&&
            static_cast<const RE::IMovementState&>(*player).DoGetCurrentSpeed()>0;
        for (auto it=input.held.begin();it!=input.held.end()&&used<kMaxEvents;) {
            auto& h=it->second;
            if (sprintWaits&&it->first=="Sprint") {
                if (!h.releasing&&h.sprint.Due(moving,player->sprintToggled,PlayerSprintingNow(*player),now)) h.pressSent=false;
                else if (!h.pressSent) {it=h.releasing?input.held.erase(it):std::next(it);continue;}
            }
            auto& e=events[used++];
            *reinterpret_cast<std::uintptr_t*>(&e)=input.buttonVtable;
            e.device=h.device;e.eventType=RE::INPUT_EVENT_TYPE::kButton;
            e.strUserEvent=RE::BSFixedString(h.userEvent);e.idCode=static_cast<std::int32_t>(h.idCode);
            const float secs=h.pressSent?std::chrono::duration<float>(now-h.since).count():0.0f;
            e.heldDownSecs=secs;
            if (h.releasing&&h.pressSent) {
                e.value=0.0f;
                it=input.held.erase(it);
                continue;
            }
            e.value=1.0f;
            if (!h.pressSent) {h.pressSent=true;h.since=now;}
            ++it;
        }
    }
    for (std::size_t n=0;n+1<used;++n) events[n].next=&events[n+1];
    if (used) events[used-1].next=const_cast<RE::InputEvent*>(head);
    input.original(self,used?&events[0]:head);
}
}

bool NativeWorldServices::InstallInputHook(std::string& error) {
    auto& input=Input();
    if (input.original) return true;
    if (slot_<0) {error="Input is not verified on this runtime";return false;}
    auto* controls=RE::PlayerControls::GetSingleton();
    if (!controls) {error="PlayerControls is not initialised yet";return false;}
    auto** table=*reinterpret_cast<std::uintptr_t***>(static_cast<RE::BSInputEventReceiver*>(controls));
    const auto current=reinterpret_cast<std::uintptr_t>(table[0]);
    if (!Chainable(current,ids::Input::PerformInputProcessing.address())) {
        error="PlayerControls input slot is not the expected engine function or another plugin's hook (the runtime differs)";
        return false;
    }
    input.buttonVtable=ids::Input::ButtonEventVtable.address();
    input.original=reinterpret_cast<decltype(input.original)>(current);
    DWORD previous=0;
    if (!VirtualProtect(&table[0],sizeof(void*),PAGE_EXECUTE_READWRITE,&previous)) {input.original=nullptr;error="vtable is not writable";return false;}
    table[0]=reinterpret_cast<std::uintptr_t*>(&HookedPerformInputProcessing);
    VirtualProtect(&table[0],sizeof(void*),previous,&previous);
    REX::INFO("FusionMCP input hook installed on PlayerControls::PerformInputProcessing{}",current==ids::Input::PerformInputProcessing.address()?"":" (chained through another plugin's hook)");
    return true;
}

bool NativeWorldServices::SetControl(Control control,bool held,std::string& error) {
    const std::string userEvent=UserEvent(control);
    auto& input=Input();
    if (!held) {
        std::scoped_lock lock(input.mutex);
        if (const auto it=input.held.find(userEvent);it!=input.held.end()) it->second.releasing=true;
        return true;
    }
    if (!InstallInputHook(error)) return false;
    const auto* map=RE::ControlMap::GetSingleton();
    if (!map) {error="ControlMap unavailable";return false;}
    HeldInput h;h.userEvent=userEvent;
    h.idCode=map->GetMappedKey(userEvent,RE::INPUT_DEVICE::kKeyboard);
    if (h.idCode==RE::ControlMap::kInvalid) {
        h.idCode=map->GetMappedKey(userEvent,RE::INPUT_DEVICE::kMouse);
        h.device=RE::INPUT_DEVICE::kMouse;
    }
    if (h.idCode==RE::ControlMap::kInvalid) {error="No key or mouse button is mapped to user event "+userEvent;return false;}
    std::scoped_lock lock(input.mutex);
    input.held[userEvent]=std::move(h);
    return true;
}
void NativeWorldServices::ReleaseAllControls() {
    auto& input=Input();
    std::scoped_lock lock(input.mutex);
    for (auto& [name,h]:input.held) h.releasing=true;
}

// The same call the engine's own devices make while polling, so ControlMap maps the event in the current input
// context and every receiver (MenuControls, PlayerControls, the open menus) reads it on its next pass.
bool NativeWorldServices::SendButton(KeyDevice device,std::uint32_t idCode,bool down,float heldSecs,std::string& error) {
    if (slot_<0) {error="Input is not verified on this runtime";return false;}
    auto* queue=*reinterpret_cast<void**>(ids::Input::EventQueue.address());
    if (!queue) {error="The engine input queue is not initialised yet";return false;}
    using AddButtonEvent=void(*)(void*,RE::INPUT_DEVICE,std::int32_t,std::int32_t,float,float);
    const auto engineDevice=device==KeyDevice::Gamepad?RE::INPUT_DEVICE::kGamepad:RE::INPUT_DEVICE::kKeyboard;
    reinterpret_cast<AddButtonEvent>(ids::Input::AddButtonEvent.address())(queue,engineDevice,0,static_cast<std::int32_t>(idCode),down?1.0f:0.0f,heldSecs);
    return true;
}

bool NativeWorldServices::PlayerSprinting() {
    const auto* player=RE::PlayerCharacter::GetSingleton();
    return player&&PlayerSprintingNow(*player);
}

FormInfo NativeWorldServices::ResolveForm(const std::string& spec) {
    RE::TESForm* form=nullptr;
    if (Lower(spec)=="player") form=RE::PlayerCharacter::GetSingleton();
    else if (const auto colon=spec.find(':');colon!=std::string::npos) {
        const auto raw=ParseHex(std::string_view(spec).substr(0,colon));
        auto* handler=RE::TESDataHandler::GetSingleton();
        if (raw&&handler) form=handler->LookupForm(*raw&0xFFFFFF,spec.substr(colon+1));
    } else if (spec.size()==8&&ParseHex(spec)) form=RE::TESForm::GetFormByID(*ParseHex(spec));
    else form=RE::TESForm::GetFormByEditorID(RE::BSFixedString(spec));
    return Describe(form);
}
RefInfo NativeWorldServices::InspectRef(std::uint32_t formId) {return DescribeRef(Reference(formId));}

ActorInfo NativeWorldServices::InspectActor(std::uint32_t formId,std::size_t inventoryLimit) {
    ActorInfo info;
    auto* ref=Reference(formId);
    auto* actor=ref?ref->As<RE::Actor>():nullptr;
    if (!actor) return info;
    info.ref=DescribeRef(actor);
    info.dead=actor->IsDead(false);
    info.inCombat=actor->IsInCombat();
    if (auto* values=RE::ActorValue::GetSingleton();values&&values->health) {
        info.health=actor->GetActorValue(*values->health);
        info.healthBase=actor->GetPermanentActorValue(*values->health);
    }
    if (auto target=actor->currentCombatTarget.get()) info.combatTarget=target->GetFormID();
    if (actor->currentProcess&&actor->currentProcess->currentPackage.package)
        info.package=Printable(actor->currentProcess->currentPackage.package->GetFormEditorID()?actor->currentProcess->currentPackage.package->GetFormEditorID():"");
    info.race=Describe(actor->race);
    info.level=static_cast<std::uint16_t>(std::max<std::int16_t>(0,actor->GetLevel()));
    if (auto* inventory=actor->inventoryList) {
        RE::BSAutoReadLock lock{inventory->rwLock};
        for (auto& item:inventory->data) {
            if (!item.object) continue;
            if (info.inventory.size()>=inventoryLimit) {info.inventoryTruncated=true;break;}
            ItemStack stack;stack.item=Describe(item.object);
            for (auto* s=item.stackData.get();s;s=s->nextStack.get()) {stack.count+=static_cast<std::int32_t>(s->count);stack.equipped|=s->IsEquipped();}
            info.inventory.push_back(std::move(stack));
        }
    }
    return info;
}

std::vector<RefInfo> NativeWorldServices::Nearby(std::uint32_t anchorId,float radius,const std::string& kind,std::size_t limit) {
    std::vector<std::pair<float,RE::TESObjectREFR*>> found;
    auto* anchor=Reference(anchorId);
    auto* tes=RE::TES::GetSingleton();
    if (!anchor||!tes) return {};
    const auto origin=Position(*anchor);
    const auto wanted=Upper(kind);
    tes->ForEachReferenceInRange(anchor,radius,[&](RE::TESObjectREFR* ref) {
        if (ref&&ref!=anchor&&!ref->IsDeleted()) {
            const auto* base=ref->GetObjectReference();
            const bool match=wanted=="ANY"||(wanted=="ACTOR"&&ref->Is(RE::ENUM_FORM_ID::kACHR))||
                (base&&base->GetFormTypeString()&&wanted==base->GetFormTypeString());
            if (match) found.emplace_back(Distance(origin,Position(*ref)),ref);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::sort(found.begin(),found.end(),[](const auto& a,const auto& b){return a.first<b.first;});
    std::vector<RefInfo> refs;
    for (const auto& [distance,ref]:found) {
        if (refs.size()>=limit) break;
        refs.push_back(DescribeRef(ref));
    }
    return refs;
}

std::vector<std::string> NativeWorldServices::OpenMenus() {
    std::vector<std::string> menus;
    auto* ui=RE::UI::GetSingleton();
    if (!ui) return menus;
    for (const auto& menu:ui->menuStack) if (menu) menus.push_back(Printable(menu->menuName.c_str()));
    return menus;
}

CameraState NativeWorldServices::Camera() {
    CameraState state;
    auto* camera=RE::PlayerCamera::GetSingleton();
    auto* player=RE::PlayerCharacter::GetSingleton();
    if (!camera||!player) return state;
    state.sampled=true;
    state.mode=camera->QCameraEquals(RE::CameraState::kFree)?"free":camera->QCameraEquals(RE::CameraState::kFirstPerson)?"first":
        camera->QCameraEquals(RE::CameraState::k3rdPerson)?"third":"other";
    state.yaw=player->data.angle.z*kDegrees;
    state.pitch=player->data.angle.x*kDegrees;
    return state;
}
bool NativeWorldServices::SetCameraMode(const std::string& mode,std::string& error) {
    auto* camera=RE::PlayerCamera::GetSingleton();
    if (!camera) {error="PlayerCamera unavailable";return false;}
    const bool free=camera->QCameraEquals(RE::CameraState::kFree);
    if (mode=="free") {
        if (!free) camera->ToggleFreeCameraMode(false);
        return true;
    }
    if (free) camera->ToggleFreeCameraMode(false);
    const bool first=camera->QCameraEquals(RE::CameraState::kFirstPerson);
    if ((mode=="first")==first&&!free) return true;
    // TogglePOV is consumed by the camera's own input receiver, not PlayerControls,
    // so call the functions its first/third person states use.
    if (slot_<0) {error="Camera mode is not verified on this runtime";return false;}
    const auto force=mode=="first"?ids::Camera::Force1stPerson.address():ids::Camera::Force3rdPerson.address();
    reinterpret_cast<void(*)(RE::PlayerCamera*)>(force)(camera);
    return true;
}
bool NativeWorldServices::SetLook(float yawDeg,float pitchDeg,bool relative,std::string& error) {
    auto* player=RE::PlayerCharacter::GetSingleton();
    if (!player) {error="Player unavailable";return false;}
    const auto current=player->data.angle;
    float yaw=(relative?current.z*kDegrees+yawDeg:yawDeg);
    float pitch=std::clamp(relative?current.x*kDegrees+pitchDeg:pitchDeg,-89.0f,89.0f);
    yaw=std::fmod(yaw,360.0f);
    if (yaw<0) yaw+=360.0f;
    player->SetAngleOnReference(RE::NiPoint3{pitch/kDegrees,current.y,yaw/kDegrees});
    return true;
}
bool NativeWorldServices::FaceReference(std::uint32_t formId,std::string& error) {
    auto* player=RE::PlayerCharacter::GetSingleton();
    auto* target=Reference(formId);
    if (!player||!target) {error="Reference not loaded";return false;}
    const auto from=Position(*player),to=Position(*target);
    const float dx=to.x-from.x,dy=to.y-from.y;
    // Aim from eye height at the target's mid-height.
    const float dz=(to.z+64.0f)-(from.z+120.0f);
    const float yaw=std::atan2(dx,dy)*kDegrees;
    const float pitch=-std::atan2(dz,std::sqrt(dx*dx+dy*dy))*kDegrees;
    return SetLook(yaw,pitch,false,error);
}

namespace {
RE::TESGlobal* Global(std::uint32_t formId) {
    auto* form=RE::TESForm::GetFormByID(formId);
    return form&&form->GetFormType()==RE::ENUM_FORM_ID::kGLOB?static_cast<RE::TESGlobal*>(form):nullptr;
}
// TESGlobal record flag "Constant".
constexpr std::uint32_t kConstantGlobal=0x40;
}
GlobalInfo NativeWorldServices::ReadGlobal(std::uint32_t formId) {
    GlobalInfo info;
    auto* global=Global(formId);
    if (!global) return info;
    info.found=true;info.form=Describe(global);info.value=global->value;
    info.constant=(global->formFlags&kConstantGlobal)!=0;
    if (info.form.editorId.empty()&&global->formEditorID.c_str()) info.form.editorId=Printable(global->formEditorID.c_str());
    return info;
}
bool NativeWorldServices::WriteGlobal(std::uint32_t formId,float value,std::string& error) {
    auto* global=Global(formId);
    if (!global) {error="Not a global variable";return false;}
    global->value=value;
    return true;
}
namespace {
struct QuestWatch final : RE::BSTEventSink<RE::TESQuestStageEvent>,RE::BSTEventSink<RE::TESQuestStartStopEvent> {
    QuestLog log;
    void Add(const char* kind,std::uint32_t questId,std::int32_t stage=-1,std::int32_t item=-1) {
        QuestEvent e;
        e.unixMs=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        if (const auto* calendar=RE::Calendar::GetSingleton();calendar&&calendar->gameDaysPassed) e.gameDays=calendar->gameDaysPassed->value;
        e.kind=kind;e.questId=questId;e.stage=stage;e.item=item;
        if (const auto* quest=RE::TESForm::GetFormByID<RE::TESQuest>(questId)) e.editorId=Describe(const_cast<RE::TESQuest*>(quest)).editorId;
        log.Add(std::move(e));
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStageEvent& event,RE::BSTEventSource<RE::TESQuestStageEvent>*) override {
        try {Add("stage",event.questFormID,event.stageID,event.itemID);} catch (...) {}
        return RE::BSEventNotifyControl::kContinue;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStartStopEvent& event,RE::BSTEventSource<RE::TESQuestStartStopEvent>*) override {
        try {Add(event.failed?"start_failed":event.started?"started":"stopped",event.questFormID);} catch (...) {}
        return RE::BSEventNotifyControl::kContinue;
    }
};
// Process lifetime once started.
QuestWatch* questWatch=nullptr;
constexpr std::size_t kMaxAliasRefs=400;

std::vector<RE::ObjectRefHandle> AliasHandles(RE::TESQuest& quest,std::uint32_t aliasId) {
    std::vector<RE::ObjectRefHandle> handles;
    {
        RE::BSAutoReadLock lock(quest.aliasAccessLock);
        for (std::uint32_t n=0;n<quest.aliases.size()&&n<quest.aliasedHandles.size();++n)
            if (quest.aliases[n]&&quest.aliases[n]->aliasID==aliasId) for (const auto& handle:quest.aliasedHandles[n]) handles.push_back(handle);
    }
    if (handles.empty()) handles.push_back(quest.GetAliasedRef(aliasId));
    return handles;
}
// An item that was picked up or put away: the person or container that has it, where the game puts its marker. Else the reference.
RE::NiPointer<RE::TESObjectREFR> Holder(const RE::ObjectRefHandle& handle) {
    RE::TESQuestTarget::REF_DATA data{};
    data.reference=handle;
    RE::ObjectRefHandle holder;
    reinterpret_cast<RE::ObjectRefHandle*(*)(const RE::TESQuestTarget::REF_DATA*,RE::ObjectRefHandle*,bool)>(
        ids::Quest::TargetGetReference.address())(&data,&holder,true);
    return holder.get();
}
std::vector<QuestTargetInfo> Targets(RE::TESQuest& quest,const RE::BGSQuestObjective& objective) {
    std::vector<QuestTargetInfo> targets;
    for (std::uint32_t n=0;objective.targets&&n<objective.numTargets;++n) {
        const auto* target=objective.targets[n];
        if (!target) continue;
        std::string alias;
        for (const auto* a:quest.aliases) if (a&&a->aliasID==target->targetAlias) alias=a->aliasName.c_str();
        bool filled=false;
        for (const auto& handle:AliasHandles(quest,target->targetAlias)) {
            const auto ref=handle.get();
            if (!ref) continue;
            filled=true;
            if (targets.size()>=kMaxAliasRefs) return targets;
            QuestTargetInfo t;t.alias=alias;t.ref=DescribeRef(Holder(handle).get());
            RE::ConditionCheckParams check;
            check.actionRef=ref.get();check.scopeQuest=&quest;
            t.conditionsPass=!target->conditions.head||target->conditions.IsTrue(check);
            for (const auto* member:target->target) {
                if (!member||member->reference.get()!=ref) continue;
                // The compass draws nothing for a path without spaces and doors: the engine empties it when it finds no way.
                const auto& path=member->teleportPath;
                if (path.worldMapOnly||(path.doors.empty()&&path.spaces.empty())) continue;
                t.marker=path.doors.empty()?t.ref:DescribeRef(path.doors[0].door);
            }
            targets.push_back(std::move(t));
        }
        if (!filled) {QuestTargetInfo t;t.alias=alias;targets.push_back(std::move(t));}
    }
    return targets;
}
}
void NativeWorldServices::StartQuestLog() {
    if (questWatch) return;
    auto* stages=RE::TESQuestStageEvent::GetEventSource();
    auto* starts=RE::TESQuestStartStopEvent::GetEventSource();
    if (!stages||!starts) {REX::WARN("FusionMCP quest log unavailable: no quest event sources");return;}
    questWatch=new QuestWatch;
    stages->RegisterSink(questWatch);starts->RegisterSink(questWatch);
}
void NativeWorldServices::MarkGameLoaded() {if (questWatch) questWatch->Add("game_loaded",0);}
const QuestLog* NativeWorldServices::Quests() {return questWatch?&questWatch->log:nullptr;}

std::optional<QuestInfo> NativeWorldServices::Quest(std::uint32_t formId,bool aliases) {
    auto* quest=RE::TESForm::GetFormByID<RE::TESQuest>(formId);
    if (!quest) return std::nullopt;
    QuestInfo info;
    info.form=Describe(quest);
    info.tracked=quest->GetActive();
    info.running=reinterpret_cast<bool(*)(const RE::TESQuest*)>(ids::Quest::IsRunning.address())(quest);
    // The engine's IsStarting and IsStopping: enabled or not, with the first or last stage still running (163 0x144AB20, 0x144AB50).
    const bool enabled=(quest->data.flags&static_cast<std::uint16_t>(RE::QuestFlag::kEnabled))!=0;
    const bool stageWait=(quest->data.flags&static_cast<std::uint16_t>(RE::QuestFlag::kStageWait))!=0;
    info.starting=enabled&&(stageWait||quest->promoteTask);info.stopping=!enabled&&stageWait;
    info.currentStage=quest->currentStage;
    for (const auto* stage:quest->stages) {
        if (!stage) continue;
        const auto& data=*reinterpret_cast<const RE::QUEST_STAGE_DATA*>(reinterpret_cast<const std::byte*>(stage)+ids::Quest::StageData);
        (data.flags.any(RE::QUEST_STAGE_DATA::Flags::kDone)?info.stagesDone:info.stagesNotDone).push_back(data.index);
    }
    std::ranges::sort(info.stagesDone);std::ranges::sort(info.stagesNotDone);
    for (const auto* o:quest->objectives) if (o) info.objectives.push_back({o->index,o->state,Printable(o->displayText.c_str()?o->displayText.c_str():""),Targets(*quest,*o)});
    if (!aliases) return info;
    std::size_t total=0;
    for (std::uint32_t n=0;n<quest->aliases.size();++n) {
        const auto* alias=quest->aliases[n];
        if (!alias) continue;
        QuestAliasInfo a;
        a.id=alias->aliasID;a.name=alias->aliasName.c_str();a.type=alias->QType().c_str();
        a.optional=alias->flags.any(RE::BGSBaseAlias::FLAGS::kOptional);
        std::vector<RE::ObjectRefHandle> handles;
        if (a.type=="Loc") {
            RE::BSAutoReadLock lock(quest->aliasAccessLock);
            if (const auto it=quest->aliasedLocMap.find(alias->aliasID);it!=quest->aliasedLocMap.end()) a.location=Describe(it->second);
        } else if (!alias->flags.any(RE::BGSBaseAlias::FLAGS::kDataAlias)) {
            handles=AliasHandles(*quest,alias->aliasID);
        }
        for (const auto& handle:handles) {
            const auto ref=handle.get();
            if (!ref) continue;
            a.filled=true;
            if (++total>kMaxAliasRefs) {info.aliasesTruncated=true;break;}
            a.refs.push_back(DescribeRef(ref.get()));
            auto* actor=ref->As<RE::Actor>();
            a.dead.push_back(actor&&actor->IsDead(false));
        }
        if (a.location.found) a.filled=true;
        info.aliases.push_back(std::move(a));
    }
    return info;
}
DialogueInfo NativeWorldServices::Dialogue() {
    DialogueInfo info;
    const auto* topics=RE::MenuTopicManager::GetSingleton();
    if (!topics) return info;
    info.open=topics->menuOpen;
    info.awaitingChoice=topics->menuOpen&&topics->allowInput;
    if (const auto speaker=topics->speaker.get()) if (const auto* name=speaker->GetDisplayFullName()) info.speaker=Printable(name);
    return info;
}
namespace {
constexpr float kDoorAhead=150;
bool Locked(RE::TESObjectREFR& door) {
    const auto* lock=door.GetLock();
    return lock&&(lock->flags&static_cast<std::uint8_t>(RE::REFR_LOCK::Flags::kLocked))!=0;
}
struct CurrentPath {std::vector<Vec3> points;bool incomplete=false;};
CurrentPath PlayerPath(RE::ActorMover& mover) {
    // Kept between calls: the engine lets go of the old path itself when it fills in the next one, so ours is never the last
    // reference and the path is freed by its own allocator.
    static RE::BSPathingSolution* path=nullptr;
    CurrentPath result;
    if (!reinterpret_cast<bool(*)(RE::ActorMover*,RE::BSPathingSolution**)>(ids::Travel::CurrentPath.address())(&mover,&path)||!path) return result;
    result.incomplete=path->incompletePath;
    for (const auto& node:path->currentPathingNodes) result.points.push_back({node.location.location.x,node.location.location.y,node.location.location.z});
    return result;
}
// The engine's own path stops at a locked door unless the player carries its key: then it would unlock it on the way.
RE::TESObjectREFR* KeyedDoorOnPath(RE::PlayerCharacter& player,const std::vector<Vec3>& path) {
    auto* tes=RE::TES::GetSingleton();
    RE::TESObjectREFR* found=nullptr;
    if (!tes) return found;
    tes->ForEachReferenceInRange(&player,kDoorAhead,[&](RE::TESObjectREFR* ref) {
        const auto* base=ref?ref->GetObjectReference():nullptr;
        if (!base||base->GetFormType()!=RE::ENUM_FORM_ID::kDOOR||!Locked(*ref)) return RE::BSContainer::ForEachResult::kContinue;
        const auto* key=ref->GetLock()->key;
        const auto& bound=base->boundData;
        const auto at=Position(*ref);
        if (!key||!player.GetInventoryObjectCount(reinterpret_cast<const RE::TESBoundObject*>(key))||
            !PathCrossesDoor(path,{at.x,at.y,at.z},ref->data.angle.z,bound.boundMin.x,bound.boundMax.x))
            return RE::BSContainer::ForEachResult::kContinue;
        found=ref;
        return RE::BSContainer::ForEachResult::kStop;
    });
    return found;
}
std::string InputMenu() {
    auto* ui=RE::UI::GetSingleton();
    if (!ui) return {};
    for (const auto& menu:ui->menuStack) {
        if (!menu||menu->menuFlags.any(RE::UI_MENU_FLAGS::kAlwaysOpen)) continue;
        const std::string name=Printable(menu->menuName.c_str());
        if (name=="LoadingMenu"||name=="CursorMenu"||name=="FaderMenu"||name=="HUDMenu") continue;
        if (menu->menuFlags.any(RE::UI_MENU_FLAGS::kPausesGame,RE::UI_MENU_FLAGS::kModal,RE::UI_MENU_FLAGS::kUsesCursor,
            RE::UI_MENU_FLAGS::kUsesMenuContext)) return name;
    }
    return {};
}
// Actors that fail a path several times in a row are warped along it, the player too.
void AllowPathWarp(bool allowed) {
    static std::optional<bool> before;
    auto* setting=RE::GetINISetting("bWarpOnConsecutiveFailures:Pathfinding");
    if (!setting) return;
    if (!allowed) {if (!before) before=setting->GetBinary();setting->SetBinary(false);}
    else if (before) {setting->SetBinary(*before);before.reset();}
}
bool driving=false;          // DrivePlayer holds the player
bool scriptDrives=false;     // A script asked for the player since then
void(*setAIDriven)(RE::PlayerCharacter*,bool)=nullptr;
// The engine keeps one flag for all who drive the player, so only the call itself shows that a script wants it too. Main thread:
// Papyrus runs a native there unless it is marked for tasklets.
void ScriptSetsAIDriven(RE::PlayerCharacter* player,bool on) {
    if (driving) {
        // Before the script gives its own path.
        if (on&&player&&!scriptDrives&&player->GetCurrentActorMover()) player->ClearPath();
        scriptDrives=on;
    }
    setAIDriven(player,on);
}
constexpr std::uint32_t kWalkBit=0x40,kRunBit=0x80,kFastWalkBits=0x3000;
}
void NativeWorldServices::WatchScriptedDriving() {
    if (slot_<0||setAIDriven) return;
    const auto jump=ids::Travel::ScriptAIDriven.address()+ids::Travel::ScriptAIDrivenJump;
    const auto target=RE::ID::PlayerCharacter::SetAIControlledPackage.address();
    std::int32_t offset=0;
    std::memcpy(&offset,reinterpret_cast<const void*>(jump+1),sizeof(offset));
    if (*reinterpret_cast<const std::uint8_t*>(jump)!=0xE9||jump+5+static_cast<std::intptr_t>(offset)!=target) {
        REX::WARN("FusionMCP travel cannot see scripts that drive the player: Game.SetPlayerAIDriven differs");
        return;
    }
    setAIDriven=reinterpret_cast<decltype(setAIDriven)>(target);
    REL::GetTrampoline().write_jmp<5>(jump,&ScriptSetsAIDriven);
}
TravelStatus NativeWorldServices::Travel() {
    TravelStatus s;
    auto* player=RE::PlayerCharacter::GetSingleton();
    if (!player||!player->currentProcess) return s;
    s.sampled=true;
    s.dead=player->IsDead(false);s.inCombat=player->IsInCombat();
    s.menu=InputMenu();
    s.driven=driving&&!scriptDrives&&player->aiControlledPackage;
    if (player->DoGetSitSleepState()!=RE::SIT_SLEEP_STATE::kNormal) s.occupied="The player uses furniture";
    else if (scriptDrives||(!driving&&player->aiControlledPackage)||player->aiControlledToPos||player->aiControlledFromPos) s.occupied="The game itself moves the player";
    else if (std::string error;const auto input=InputEnable(error)) {
        if (!(input->userEvents&static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMovement))) s.occupied="The game has switched the movement controls off";
    }
    auto* mover=player->GetCurrentActorMover();
    if (!mover||!s.driven) return s;
    s.pathing=mover->IsPathing();
    s.complete=player->IsPathingComplete();
    s.failed=reinterpret_cast<bool(*)(RE::ActorMover*)>(ids::Travel::DidPathingFail.address())(mover);
    RE::ObjectRefHandle door;
    RE::BSPathingLocation beyond{};
    if (reinterpret_cast<bool(*)(RE::ActorMover*,RE::ObjectRefHandle&,RE::BSPathingLocation&)>(ids::Travel::NextTeleportDoor.address())(mover,door,beyond))
        s.nextDoor=DescribeRef(door.get().get());
    const auto path=PlayerPath(*mover);
    s.incomplete=path.incomplete;
    s.lockedDoor=DescribeRef(KeyedDoorOnPath(*player,path.points));
    return s;
}
bool NativeWorldServices::DrivePlayer(const TravelGoal& goal,std::string& error) {
    auto* player=RE::PlayerCharacter::GetSingleton();
    auto* mover=player?player->GetCurrentActorMover():nullptr;
    auto* target=goal.ref?Reference(goal.ref):nullptr;
    if (!mover) {error="The player cannot path here";return false;}
    if (goal.ref&&!target) {error="The destination is not loaded";return false;}
    if (!driving||!player->aiControlledPackage) player->SetAIControlledPackage(true);
    driving=true;
    AllowPathWarp(false);
    // A path request takes its speed from the actor's move mode at this moment.
    const auto mode=player->moveMode;
    player->moveMode=(mode&~(kWalkBit|kRunBit|kFastWalkBits))|(goal.run?kRunBit:kWalkBit);
    if (target) mover->SetGoal(target,-1.0f);
    else {
        auto* cell=player->GetParentCell();
        RE::NiPoint3 position{goal.position.x,goal.position.y,goal.position.z};
        mover->SetGoal(position,cell&&!cell->IsExterior()?cell:nullptr,player->GetWorldSpace(),-1.0f);
    }
    player->moveMode=mode;
    return true;
}
void NativeWorldServices::ReleasePlayer() {
    if (!std::exchange(driving,false)) return;
    AllowPathWarp(true);
    auto* player=RE::PlayerCharacter::GetSingleton();
    // Our release would take the player from the script.
    if (std::exchange(scriptDrives,false)||!player) return;
    if (player->GetCurrentActorMover()) player->ClearPath();
    player->SetAIControlledPackage(false);
}
bool NativeWorldServices::InSight(std::uint32_t formId) {
    auto* player=RE::PlayerCharacter::GetSingleton();
    auto* ref=Reference(formId);
    constexpr float kAllRound=2*std::numbers::pi_v<float>;
    return player&&ref&&reinterpret_cast<bool(*)(RE::Actor*,RE::TESObjectREFR*,float)>(ids::Travel::LineOfSight.address())(player,ref,kAllRound);
}
bool NativeWorldServices::UseDoor(std::uint32_t door,std::string& error) {
    auto* player=RE::PlayerCharacter::GetSingleton();
    auto* ref=Reference(door);
    if (!player||!ref) {error="The door is not loaded";return false;}
    if (Locked(*ref)) {error="locked";return false;}
    // While the AI drives the player the engine ignores an activation by the player.
    ReleasePlayer();
    if (!ref->ActivateRef(player,nullptr,1,false,false,false)) {error="The door refused the activation";return false;}
    return true;
}
bool NativeWorldServices::ReloadSettings() {
    fusionframework::config::Reload();
    return true;
}
std::uint32_t NativeWorldServices::GameHourGlobal() {
    const auto* calendar=RE::Calendar::GetSingleton();
    return calendar&&calendar->gameHour?calendar->gameHour->GetFormID():0;
}
std::vector<GraphVariable> NativeWorldServices::GraphVariables(std::uint32_t formId,const std::vector<std::string>& names,std::string& error) {
    std::vector<GraphVariable> values;
    auto* ref=Reference(formId);
    if (!ref) {error="Reference not loaded";return values;}
    const auto* holder=static_cast<const RE::IAnimationGraphManagerHolder*>(ref);
    for (const auto& name:names) {
        GraphVariable v;v.name=name;
        const RE::BSFixedString variable(name);
        float f=0;std::int32_t i=0;bool b=false;
        if (holder->GetGraphVariableImplFloat(variable,f)) {v.hasFloat=true;v.asFloat=f;}
        if (holder->GetGraphVariableImplInt(variable,i)) {v.hasInt=true;v.asInt=i;}
        if (holder->GetGraphVariableImplBool(variable,b)) {v.hasBool=true;v.asBool=b;}
        values.push_back(std::move(v));
    }
    return values;
}

namespace {
std::string NiName(const RE::NiAVObject& node) {return Printable(node.name.c_str()?node.name.c_str():"");}
std::string NiType(const RE::NiAVObject& node) {
    const auto* rtti=node.GetRTTI();
    return rtti&&rtti->GetName()?Printable(rtti->GetName()):"";
}
NodeTransform Copy(const RE::NiTransform& t) {
    NodeTransform out;
    out.translate={t.translate.x,t.translate.y,t.translate.z};
    for (int r=0;r<3;++r) for (int c=0;c<3;++c) out.rotate[r][c]=t.rotate.entry[r][c];
    out.scale=t.scale;
    return out;
}
bool AncestorCulled(const RE::NiAVObject& node) {
    for (const auto* p=node.parent;p;p=p->parent) if (p->GetAppCulled()) return true;
    return false;
}
RE::NiAVObject* Root3D(std::uint32_t formId,bool firstPerson,std::string& error) {
    auto* ref=Reference(formId);
    if (!ref) {error="Reference not loaded";return nullptr;}
    auto* root=ref->Get3D(firstPerson);
    if (!root) error=firstPerson?"No first-person 3D (only the player has one)":"No 3D loaded";
    return root;
}
RE::NiAVObject* FindNode(RE::NiAVObject* root,const std::string& name,std::string& error) {
    if (!root||name.empty()) return root;
    auto* node=root->GetObjectByName(RE::BSFixedString(name));
    if (!node) error="No node named "+Printable(name)+" under the 3D root";
    return node;
}
}
std::optional<NodeInfo> NativeWorldServices::Node(std::uint32_t formId,bool firstPerson,const std::string& name,std::string& error) {
    auto* node=FindNode(Root3D(formId,firstPerson,error),name,error);
    if (!node) return std::nullopt;
    NodeInfo info;
    info.name=NiName(*node);info.type=NiType(*node);
    if (node->parent) info.parent=NiName(*node->parent);
    info.local=Copy(node->local);info.world=Copy(node->world);
    info.boundCenter={node->worldBound.center.x,node->worldBound.center.y,node->worldBound.center.z};
    info.boundRadius=node->worldBound.fRadius;
    info.flags=node->GetFlags();info.appCulled=node->GetAppCulled();info.ancestorCulled=AncestorCulled(*node);
    return info;
}
std::vector<NodeEntry> NativeWorldServices::NodeChildren(std::uint32_t formId,bool firstPerson,const std::string& name,std::uint32_t maxDepth,
    std::size_t limit,bool& truncated,std::string& error) {
    std::vector<NodeEntry> out;
    truncated=false;
    auto* start=FindNode(Root3D(formId,firstPerson,error),name,error);
    if (!start) return out;
    // Explicit stack, depth-first in child-array order. Bounded three ways: output entries, pending
    // stack entries and a wall-clock budget, so a large 1P tree cannot stall the owner frame.
    constexpr std::size_t kMaxPending=4096;
    constexpr auto kBudget=std::chrono::milliseconds(20);
    const auto started=std::chrono::steady_clock::now();
    out.reserve(limit);
    std::vector<std::pair<RE::NiAVObject*,std::uint32_t>> stack;
    stack.reserve(256);
    stack.emplace_back(start,0);
    std::size_t visited=0;
    while (!stack.empty()) {
        if (out.size()>=limit||(++visited%32==0&&std::chrono::steady_clock::now()-started>kBudget)) {truncated=true;break;}
        const auto [node,depth]=stack.back();
        stack.pop_back();
        NodeEntry e;e.depth=depth;e.name=NiName(*node);e.type=NiType(*node);
        e.flags=node->GetFlags();e.appCulled=node->GetAppCulled();
        e.localTranslate={node->local.translate.x,node->local.translate.y,node->local.translate.z};
        auto* asNode=node->IsNode();
        const std::uint16_t capacity=asNode?asNode->children.capacity():0;
        for (std::uint16_t n=0;n<capacity;++n) if (asNode->children[n]) ++e.childCount;
        out.push_back(std::move(e));
        if (depth>=maxDepth||!out.back().childCount) continue;
        if (stack.size()+capacity>kMaxPending) {truncated=true;continue;}
        for (std::uint16_t n=capacity;n-->0;) if (auto* child=asNode->children[n].get()) stack.emplace_back(child,depth+1);
    }
    if (const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();ms>5)
        REX::INFO("FusionMCP node.children walked {} entries in {:.1f} ms{}",out.size(),ms,truncated?" (truncated)":"");
    return out;
}

namespace {
// Active clip generators through the engine's own BSAnimGraphVisit::BShkbVisitor traversal
// (vtable slots: 0 dtor, 1 traverse, 2 visit), as FO4's ClipTimeVisitor does. The traversal
// reads only +0x08 (hkbCharacter) and +0x10 (child flags) off the visitor.
constexpr std::size_t kMaxVisitedClips=128;
constexpr std::int32_t kMaxGraphDepth=64;
const char* HkString(const void* object,std::size_t offset) {
    const auto raw=*reinterpret_cast<const std::uintptr_t*>(static_cast<const std::byte*>(object)+offset);
    return reinterpret_cast<const char*>(raw&~std::uintptr_t{1});
}
template <class T> T Field(const void* object,std::size_t offset) {return *reinterpret_cast<const T*>(static_cast<const std::byte*>(object)+offset);}
struct ClipVisitor {
    const void* vtable;
    void* character;
    std::int32_t childFlags;
    std::int32_t depth;
    const char* behaviorAtDepth[kMaxGraphDepth];
    struct Entry {const void* node;const char* behavior;};
    Entry clips[kMaxVisitedClips];
    std::size_t count,overflow;
};
static_assert(offsetof(ClipVisitor,character)==0x08);
static_assert(offsetof(ClipVisitor,childFlags)==0x10);
using TraverseFn=std::uint32_t (*)(void*,void*);
TraverseFn EngineTraverse() {
    static const TraverseFn traverse=[] {
        REL::Relocation<std::uintptr_t> vtable{RE::VTABLE::BSAnimGraphVisit__BShkbVisitor[0]};
        return *reinterpret_cast<TraverseFn*>(vtable.address()+sizeof(void*));
    }();
    return traverse;
}
// Runs inside the engine's traversal: no allocation, no throw.
std::uint32_t DescendClips(void* self,void* node) {
    auto& v=*static_cast<ClipVisitor*>(self);
    if (v.depth+1>=kMaxGraphDepth) return 0;
    ++v.depth;
    v.behaviorAtDepth[v.depth]=nullptr;
    const auto control=EngineTraverse()(self,node);
    --v.depth;
    return control;
}
std::uint32_t VisitClip(void* self,void* node) {
    auto& v=*static_cast<ClipVisitor*>(self);
    const auto type=Field<std::uint8_t>(node,ids::Behavior::NodeType);
    if (type==ids::Behavior::NodeTypeBehaviorReference) v.behaviorAtDepth[v.depth]=HkString(node,ids::Behavior::BehaviorReferenceName);
    else if (type==ids::Behavior::NodeTypeClipGenerator) {
        if (v.count>=kMaxVisitedClips) {++v.overflow;return 0;}
        const char* behavior=nullptr;
        for (auto d=v.depth;d>=0&&!behavior;--d) behavior=v.behaviorAtDepth[d];
        v.clips[v.count++]={node,behavior};
    }
    return 0;
}
void* KeepVisitor(void* self,std::uint32_t) {return self;}
using AnyFn=void (*)();
const AnyFn kClipVisitorVtable[3]={reinterpret_cast<AnyFn>(&KeepVisitor),reinterpret_cast<AnyFn>(&DescendClips),reinterpret_cast<AnyFn>(&VisitClip)};

void CollectClips(RE::BSAnimationGraphManager& manager,const std::string& source,std::size_t limit,std::vector<ActiveClip>& out,bool& truncated) {
    // The lock BSAnimationGraphManager::VisitActiveGraph takes: the animation job may retire nodes under a reader.
    const RE::BSAutoLock lock{manager.updateLock};
    for (std::uint32_t index=0;index<manager.graph.size();++index) {
        auto* graph=manager.graph[index].get();
        if (!graph) continue;
        const auto base=reinterpret_cast<std::uintptr_t>(graph);
        auto* root=*reinterpret_cast<void**>(base+ids::Behavior::GraphRootBehavior);
        if (!root) continue;
        auto visitor=std::make_unique<ClipVisitor>();
        visitor->vtable=kClipVisitorVtable;
        visitor->character=reinterpret_cast<void*>(base+ids::Behavior::GraphCharacter);
        visitor->childFlags=ids::Behavior::ActiveChildrenOnly;
        visitor->depth=-1;
        DescendClips(visitor.get(),root);
        if (visitor->overflow) truncated=true;
        const auto* graphName=HkString(root,ids::Behavior::NodeName);
        for (std::size_t n=0;n<visitor->count;++n) {
            if (out.size()>=limit) {truncated=true;return;}
            const auto* node=visitor->clips[n].node;
            ActiveClip c;c.source=source;c.graphIndex=index;c.activeGraph=index==manager.activeGraph;
            c.graph=Printable(graphName?graphName:"");
            const auto* clipName=HkString(node,ids::Behavior::NodeName);
            const auto* animation=HkString(node,ids::Behavior::ClipAnimationName);
            c.node=Printable(clipName?clipName:"");c.animation=Printable(animation?animation:"");
            if (visitor->clips[n].behavior) c.behavior=Printable(visitor->clips[n].behavior);
            c.playbackSpeed=Field<float>(node,ids::Behavior::ClipPlaybackSpeed);
            if (const auto* control=Field<const void*>(node,ids::Behavior::ClipAnimationControl)) {
                c.hasControl=true;
                c.localTime=Field<float>(control,ids::Behavior::ControlLocalTime);
                c.controlWeight=Field<float>(control,ids::Behavior::ControlWeight);
            }
            out.push_back(std::move(c));
        }
    }
}
// BipedAnim::AttachBipedWeapon stores the weapon in the slot BipedAnim::GetBipedObject picks per
// weapon type (gun, melee, grenade...), not kWeaponHand: take the slot whose parent form is a
// WEAP, preferring one with a loaded part clone.
struct WeaponSlot {RE::BIPOBJECT* object=nullptr;int slot=-1;};
WeaponSlot WeaponBiped(RE::TESObjectREFR& ref,bool firstPerson,bool& hasBiped) {
    auto* biped=ref.GetBiped(firstPerson).get();
    hasBiped=biped!=nullptr;
    WeaponSlot found;
    if (!biped) return found;
    for (int n=0;n<static_cast<int>(std::to_underlying(RE::BIPED_OBJECT::kTotal));++n) {
        auto& object=biped->object[n];
        if (!object.parent.object||!object.parent.object->Is(RE::ENUM_FORM_ID::kWEAP)) continue;
        if (!found.object||(!found.object->partClone&&object.partClone)) found={&object,n};
        if (object.partClone) break;
    }
    return found;
}
}
std::vector<ActiveClip> NativeWorldServices::ActiveClips(std::uint32_t formId,std::size_t limit,bool& truncated,std::string& error) {
    std::vector<ActiveClip> clips;
    truncated=false;
    auto* ref=Reference(formId);
    if (!ref) {error="Reference not loaded";return clips;}
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    const auto* holder=static_cast<const RE::IAnimationGraphManagerHolder*>(ref);
    const bool hasGraph=holder->GetAnimationGraphManagerImpl(manager)&&manager;
    if (hasGraph) CollectClips(*manager.get(),"actor",limit,clips,truncated);
    bool weaponGraph=false;
    if (ref->Is(RE::ENUM_FORM_ID::kACHR)) {
        const bool player=ref==RE::PlayerCharacter::GetSingleton();
        for (const bool firstPerson:{false,true}) {
            if (firstPerson&&!player) continue;
            bool hasBiped=false;
            auto* weapon=WeaponBiped(*ref,firstPerson,hasBiped).object;
            auto* weaponHolder=weapon?weapon->objectGraphManager.get():nullptr;
            if (!weaponHolder||!weaponHolder->animationGraphManager) continue;
            weaponGraph=true;
            CollectClips(*weaponHolder->animationGraphManager.get(),firstPerson?"weapon_1p":"weapon_3p",limit,clips,truncated);
        }
    }
    if (!hasGraph&&!weaponGraph) error="The reference has no animation graph";
    return clips;
}
WeaponAttachment NativeWorldServices::EquippedWeapon3D(std::uint32_t formId,bool firstPerson) {
    WeaponAttachment w;
    auto* ref=Reference(formId);
    if (!ref||(firstPerson&&ref!=RE::PlayerCharacter::GetSingleton())) return w;
    const auto found=WeaponBiped(*ref,firstPerson,w.biped);
    auto* weapon=found.object;
    if (!weapon) return w;
    w.slot=found.slot;
    w.weaponFormId=weapon->parent.object->GetFormID();
    w.hasGraphManager=static_cast<bool>(weapon->objectGraphManager);
    auto* part=weapon->partClone.get();
    if (!part) return w;
    w.loaded=true;
    w.name=NiName(*part);w.type=NiType(*part);
    if (part->parent) w.parent=NiName(*part->parent);
    const auto* root=ref->Get3D(firstPerson);
    for (const auto* p=part->parent;p&&root;p=p->parent) if (p==root) {w.attached=true;break;}
    w.world=Copy(part->world);
    w.boundCenter={part->worldBound.center.x,part->worldBound.center.y,part->worldBound.center.z};
    w.boundRadius=part->worldBound.fRadius;
    w.appCulled=part->GetAppCulled();w.ancestorCulled=AncestorCulled(*part);
    return w;
}
std::optional<WeaponCullState> NativeWorldServices::WeaponCull(std::uint32_t formId,std::string& error) {
    auto* ref=Reference(formId);
    auto* actor=ref?ref->As<RE::Actor>():nullptr;
    if (!actor) {error="The reference is not a loaded actor";return std::nullopt;}
    WeaponCullState s;
    s.weaponState=static_cast<std::uint32_t>(actor->weaponState);
    s.gunState=static_cast<std::uint32_t>(actor->gunState);
    auto* process=actor->currentProcess;
    if (!process) return s;
    s.process=true;
    if (process->middleHigh) {
        s.middleHigh=true;
        // MiddleHighProcessData+0x498, the byte AIProcess::QCodeWeaponCulled returns on 1.10.163 and 1.11.240.
        s.cullCounter=static_cast<std::uint8_t>(process->middleHigh->weaponCullCounter);
    }
    s.subgraphLoaded=process->IsWeaponSubgraphFinishedLoading(*actor);
    s.loadingWeaponSet=REL::Relocation<bool(*)(RE::AIProcess*)>{ids::AIProcess::CurrentlyLoadingWeaponSet}(process);
    s.itemEquipQueued=REL::Relocation<bool(*)(RE::AIProcess*)>{ids::AIProcess::IsItemEquipQueued}(process);
    return s;
}

namespace {
constexpr std::uint32_t kMaxListedBehaviorFiles=4;
std::string Text(const RE::BSFixedString& s) {return Printable(s.c_str()?s.c_str():"");}
const RE::BSFixedString& FixedAt(const std::byte* object,std::size_t offset) {return *reinterpret_cast<const RE::BSFixedString*>(object+offset);}
const RE::BSTArray<RE::BSFixedString>& FixedArrayAt(const std::byte* object,std::size_t offset) {
    return *reinterpret_cast<const RE::BSTArray<RE::BSFixedString>*>(object+offset);
}
struct RawSwapSlot {std::byte bytes[ids::SubBehaviors::SlotSize];};
static_assert(sizeof(RawSwapSlot)==0x48);
}
std::optional<PipboyStatus> NativeWorldServices::Pipboy(std::string& error) {
    if (slot_<0) {error="Pip-Boy state is not verified on this runtime";return std::nullopt;}
    auto* p=RE::PipboyManager::GetSingleton();
    if (!p) {error="PipboyManager does not exist yet";return std::nullopt;}
    PipboyStatus s;
    s.active=p->QPipboyActive();
    s.opening=p->pipboyOpening;s.closing=p->pipboyClosing;s.raising=p->pipboyRaising;
    s.menuCloseQueued=p->pipboyMenuCloseQueued;s.examineMode=p->pipboyExamineMode;
    s.menuToOpen=Text(p->menuToOpen);s.openAnimEvent=Text(p->openAnimEvent);s.closeAnimEvent=Text(p->closeAnimEvent);
    s.loweringReason=static_cast<std::int32_t>(std::to_underlying(*p->loweringReason));
    if (p->itemAnimOnClose) s.itemAnimOnClose=Describe(p->itemAnimOnClose);
    return s;
}
// Layer flags are read under the manager's own layer lock, as EnableUserEvent writes them. Never waits for it: the load watch
// calls this from a frame job, and the main thread waits for that job.
std::optional<InputEnableState> NativeWorldServices::InputEnable(std::string& error) {
    if (slot_<0) {error="Input layers are not verified on this runtime";return std::nullopt;}
    auto* m=RE::BSInputEnableManager::GetSingleton();
    if (!m) {error="BSInputEnableManager does not exist yet";return std::nullopt;}
    constexpr std::uint32_t kAllEnabled=0xFFFFFFFF;
    auto* raw=reinterpret_cast<std::byte*>(m);
    const std::unique_lock lock{*reinterpret_cast<RE::BSSpinLock*>(raw+ids::InputLayers::LayerLock),std::try_to_lock};
    if (!lock) {error="The input layers are being changed; try again";return std::nullopt;}
    InputEnableState s;
    s.userEvents=Field<std::uint32_t>(raw,ids::InputLayers::CachedUserEvents);s.otherEvents=Field<std::uint32_t>(raw,ids::InputLayers::CachedOtherEvents);
    for (std::uint32_t n=0;n<m->layers.size();++n) {
        const auto user=m->layers[n].inputUserEvents.underlying(),other=m->layers[n].otherInputEvents.underlying();
        if (user==kAllEnabled&&other==kAllEnabled) continue;
        s.disabling.push_back({n,n<m->debugNames.size()?Text(m->debugNames[n]):std::string(),user,other});
    }
    return s;
}
// Menu constructors and destructors push and pop HUD modes on the UI thread, so a UI task copies the stack; each call
// returns the copy the previous call's task took. Reads raw pointers only: a Scaleform::Ptr copy is a non-atomic AddRef.
std::optional<HudModes> NativeWorldServices::HudModeStack(std::string& error) {
    static std::mutex mutex;
    static std::optional<HudModes> last;
    const auto* tasks=F4SE::GetTaskInterface();
    if (!tasks) {error="F4SE task interface unavailable";return std::nullopt;}
    tasks->AddUITask([] {
        auto* ui=RE::UI::GetSingleton();
        if (!ui) return;
        HudModes s;
        {
            const RE::BSAutoReadLock lock{RE::UI::GetMenuMapRWLock()};
            const auto hud=ui->menuMap.find(RE::BSFixedString("HUDMenu"));
            if (hud!=ui->menuMap.end()&&hud->second.menu)
                for (const auto& mode:static_cast<const RE::HUDMenu*>(hud->second.menu.get())->hudModes) s.modes.push_back(Text(mode.modeString));
            const auto pipboy=ui->menuMap.find(RE::BSFixedString("PipboyMenu"));
            if (pipboy!=ui->menuMap.end()&&pipboy->second.menu) {
                const auto* menu=pipboy->second.menu.get();
                s.pipboyMenu=reinterpret_cast<std::uintptr_t>(menu);
                s.pipboyMenuRefs=*reinterpret_cast<const volatile std::int32_t*>(reinterpret_cast<const std::byte*>(menu)+0x8);  // Scaleform::RefCountImplCore::refCount
            }
        }
        std::scoped_lock lock(mutex);
        last=std::move(s);
    });
    std::scoped_lock lock(mutex);
    if (!last) error="HUD modes not sampled yet";
    return last;
}
// The map holds every shared subgraph anyone requested. Under the engine's own lock: IO threads insert and
// finish entries. An entry's file arrays are filled before it is inserted and never change after.
std::vector<SubgraphLoad> NativeWorldServices::Subgraphs(std::string& error) {
    std::vector<SubgraphLoad> out;
    if (slot_<0) {error="Subgraph state is not verified on this runtime";return out;}
    auto* singleton=*REL::Relocation<std::byte**>{ids::SubBehaviors::Singleton};
    if (!singleton) {error="The subgraph singleton does not exist yet";return out;}
    namespace sb=ids::SubBehaviors;
    const RE::BSAutoLock lock{*reinterpret_cast<RE::BSSpinLock*>(singleton+sb::Lock)};
    const auto& map=*reinterpret_cast<const RE::BSTHashMap<std::uint64_t,const std::byte*>*>(singleton+sb::Map);
    for (const auto& [handle,data]:map) {
        if (!data) continue;
        SubgraphLoad s;s.handle=handle;
        s.identifier=Field<std::uint64_t>(data,sb::Identifier);
        s.graph=Text(FixedAt(data,sb::GraphName));
        const auto& files=FixedArrayAt(data,sb::BehaviorFiles);
        s.behaviorFileCount=files.size();
        for (std::uint32_t n=0;n<files.size()&&n<kMaxListedBehaviorFiles;++n) s.behaviorFiles.push_back(Text(files[n]));
        s.animationPathCount=FixedArrayAt(data,sb::AnimationPaths).size();
        s.finished=Field<bool>(data,sb::FinishedLoading);s.foundFilenames=Field<bool>(data,sb::FoundFilenames);
        s.useCount=Field<std::uint16_t>(data,sb::UseCount);s.slotId=Field<std::uint8_t>(data,sb::SlotId);
        s.taskState=Field<std::int32_t>(data,sb::TaskState);
        if (const auto* queued=Field<const std::byte*>(data,sb::QueuedHandles)) s.queuedState=Field<std::int32_t>(queued,sb::TaskState);
        out.push_back(std::move(s));
    }
    return out;
}
// Lock order as the engine's swap update: the manager's update lock, then each graph's swap-data lock.
std::vector<GraphSwaps> NativeWorldServices::GraphSwapData(std::uint32_t formId,std::string& error) {
    std::vector<GraphSwaps> out;
    if (slot_<0) {error="Graph swap data is not verified on this runtime";return out;}
    auto* ref=Reference(formId);
    if (!ref) {error="Reference not loaded";return out;}
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    if (!static_cast<const RE::IAnimationGraphManagerHolder*>(ref)->GetAnimationGraphManagerImpl(manager)||!manager) {
        error="The reference has no animation graph";return out;}
    namespace sb=ids::SubBehaviors;
    const RE::BSAutoLock lock{manager->updateLock};
    for (std::uint32_t index=0;index<manager->graph.size();++index) {
        const auto* graph=reinterpret_cast<const std::byte*>(manager->graph[index].get());
        if (!graph) continue;
        GraphSwaps g;g.source="actor";g.graphIndex=index;g.activeGraph=index==manager->activeGraph;
        if (const auto* root=Field<const void*>(graph,ids::Behavior::GraphRootBehavior))
            if (const auto* name=HkString(root,ids::Behavior::NodeName)) g.graph=Printable(name);
        if (const auto* swap=Field<const std::byte*>(graph,sb::GraphSwapData)) {
            auto* swapLock=Field<RE::BSSpinLock*>(swap,sb::SwapLock);
            if (swapLock) swapLock->lock();
            const REX::TScopeExit unlock{[&]() noexcept {if (swapLock) swapLock->unlock();}};
            for (const auto& raw:*reinterpret_cast<const RE::BSTArray<RawSwapSlot>*>(swap)) {
                const auto* slot=raw.bytes;
                g.slots.push_back({Field<std::uint64_t>(slot,sb::SlotHandle),Field<const void*>(slot,sb::SlotSharedData)!=nullptr,
                    Field<std::uint8_t>(slot,sb::SlotUseCount),Field<bool>(slot,sb::SlotWaitingForRemove)});
            }
        }
        out.push_back(std::move(g));
    }
    return out;
}

namespace {
// MessageBoxData offsets live in GameIDs.h. BSString is {char* data; u16 length; u16 capacity}.
struct RawString {const char* data;std::uint16_t length;std::uint16_t capacity;std::uint32_t pad;};
static_assert(sizeof(RawString)==0x10);
std::string Read(const RawString& s) {
    std::string text;
    if (!s.data) return text;
    for (const char c:std::string_view(s.data,s.length)) {
        if (c=='\r') continue;
        const auto u=static_cast<unsigned char>(c);
        text.push_back(c=='\n'||(u>=32&&u<=126)?c:'?');
    }
    return text;
}
std::byte* CurrentMessage() {
    const auto menu=fusionui::fo4::menurefs::Get("MessageBoxMenu");
    if (!menu||!menu->OnStack()) return nullptr;
    return *reinterpret_cast<std::byte**>(reinterpret_cast<std::byte*>(menu.get())+ids::MessageBoxMenu::CurrentMessage.value());
}

struct AnimWatch {std::uint32_t formId=0;std::chrono::steady_clock::time_point started;std::vector<AnimEvent> events;};
struct AnimState {
    std::mutex mutex;
    std::map<std::uint64_t,AnimWatch> watches;
    using ProcessEvent=std::uint32_t (*)(void*,const RE::BSAnimationGraphEvent*,void*);
    // Per table: another plugin may hook only one of them.
    ProcessEvent actorOriginal=nullptr,playerOriginal=nullptr,pipboyOriginal=nullptr;
    std::uintptr_t playerTable=0;
    bool installed=false,pipboyInstalled=false;
    // The hook stays installed once the load watch starts: skip the mutex while nothing records.
    std::atomic_bool watching{false};
    std::atomic<NativeWorldServices::AnimListener> listener{nullptr};
};
AnimState& Anim() {static auto* const state=new AnimState;return *state;}
constexpr std::size_t kMaxBufferedAnimEvents=4096;
constexpr std::uint32_t kPlayerRefId=0x14;
const char* Tag(const RE::BSAnimationGraphEvent& event) {return event.tag.c_str()?event.tag.c_str():"";}
const char* Payload(const RE::BSAnimationGraphEvent& event) {return event.payload.c_str()?event.payload.c_str():"";}
// Graph events can arrive on animation job threads: copy and return quickly.
std::uint32_t HookedAnimEvent(void* sink,const RE::BSAnimationGraphEvent* event,void* source) {
    auto& anim=Anim();
    const auto original=*static_cast<std::uintptr_t*>(sink)==anim.playerTable?anim.playerOriginal:anim.actorOriginal;
    const auto result=original(sink,event,source);
    if (!event) return result;
    const auto* ref=reinterpret_cast<const RE::TESObjectREFR*>(static_cast<std::byte*>(sink)-ids::AnimEvents::SinkInReference);
    const auto id=ref->GetFormID();
    if (const auto listener=anim.listener.load(std::memory_order_acquire);listener&&id==kPlayerRefId) listener("player",Tag(*event),Payload(*event));
    if (!anim.watching.load(std::memory_order_acquire)) return result;
    std::scoped_lock lock(anim.mutex);
    if (anim.watches.empty()) return result;
    for (auto& [watchId,watch]:anim.watches) {
        if (watch.formId!=id||watch.events.size()>=kMaxBufferedAnimEvents) continue;
        watch.events.push_back({std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-watch.started).count(),
            event->tag.c_str()?event->tag.c_str():"",event->payload.c_str()?event->payload.c_str():""});
    }
    return result;
}
bool PatchSlot(std::uintptr_t* table,std::size_t index,std::uintptr_t replacement) {
    DWORD previous=0;
    if (!VirtualProtect(&table[index],sizeof(void*),PAGE_EXECUTE_READWRITE,&previous)) return false;
    table[index]=replacement;
    VirtualProtect(&table[index],sizeof(void*),previous,&previous);
    return true;
}
// What the Pip-Boy itself hears: it waits for pipboyClosed on the player's graphs.
std::uint32_t HookedPipboyEvent(void* sink,const RE::BSAnimationGraphEvent* event,void* source) {
    auto& anim=Anim();
    const auto result=anim.pipboyOriginal(sink,event,source);
    if (const auto listener=anim.listener.load(std::memory_order_acquire);listener&&event) listener("pipboy",Tag(*event),Payload(*event));
    return result;
}
// Caller holds anim.mutex.
bool InstallActorHook(AnimState& anim,std::string& error) {
    if (anim.installed) return true;
    // Actor and PlayerCharacter sink vtables share Actor::ProcessEvent in slot 1.
    const auto expected=ids::AnimEvents::ActorProcessEvent.address();
    auto* actorTable=reinterpret_cast<std::uintptr_t*>(ids::AnimEvents::ActorSinkVtable.address());
    auto* playerTable=reinterpret_cast<std::uintptr_t*>(ids::AnimEvents::PlayerSinkVtable.address());
    if (!Chainable(actorTable[1],expected)||!Chainable(playerTable[1],expected)) {
        error="Animation event sink slot is not the expected engine function or another plugin's hook (the runtime differs)";
        return false;
    }
    anim.actorOriginal=reinterpret_cast<AnimState::ProcessEvent>(actorTable[1]);
    anim.playerOriginal=reinterpret_cast<AnimState::ProcessEvent>(playerTable[1]);
    anim.playerTable=reinterpret_cast<std::uintptr_t>(playerTable);
    if (!PatchSlot(actorTable,1,reinterpret_cast<std::uintptr_t>(&HookedAnimEvent))||
        !PatchSlot(playerTable,1,reinterpret_cast<std::uintptr_t>(&HookedAnimEvent))) {error="vtable is not writable";return false;}
    anim.installed=true;
    REX::INFO("FusionMCP animation graph event hook installed");
    return true;
}
bool InstallPipboyHook(AnimState& anim,std::string& error) {
    if (anim.pipboyInstalled) return true;
    auto* table=reinterpret_cast<std::uintptr_t*>(ids::Pipboy::SinkVtable.address());
    if (!Chainable(table[1],ids::Pipboy::ProcessEvent.address())) {
        error="PipboyManager event sink slot is not the expected engine function or another plugin's hook (the runtime differs)";
        return false;
    }
    anim.pipboyOriginal=reinterpret_cast<AnimState::ProcessEvent>(table[1]);
    if (!PatchSlot(table,1,reinterpret_cast<std::uintptr_t>(&HookedPipboyEvent))) {error="PipboyManager vtable is not writable";return false;}
    anim.pipboyInstalled=true;
    return true;
}
}

MessageBoxState NativeWorldServices::ReadMessageBox() {
    MessageBoxState state;
    auto* message=slot_>=0?CurrentMessage():nullptr;
    if (!message) return state;
    state.open=true;
    const auto header=Read(*reinterpret_cast<const RawString*>(message+ids::MessageBoxMenu::DataHeader));
    const auto body=Read(*reinterpret_cast<const RawString*>(message+ids::MessageBoxMenu::DataBody));
    state.text=header.empty()?body:header+"\n"+body;
    const auto* buttons=*reinterpret_cast<const RawString* const*>(message+ids::MessageBoxMenu::DataButtons);
    const auto count=*reinterpret_cast<const std::uint32_t*>(message+ids::MessageBoxMenu::DataButtonCount);
    for (std::uint32_t n=0;buttons&&n<count&&n<32;++n) state.buttons.push_back(Read(buttons[n]));
    return state;
}
// Exactly what a click does: MessageBoxMenu::OnButtonPress(menu, index), queued as a
// UI task where Scaleform callbacks run. It shows the next queued message, then
// invokes the message's callback.
bool NativeWorldServices::AnswerMessageBox(std::uint32_t button,std::string& error) {
    auto* message=slot_>=0?CurrentMessage():nullptr;
    if (!message) {error="No engine message box is visible";return false;}
    if (button>=*reinterpret_cast<const std::uint32_t*>(message+ids::MessageBoxMenu::DataButtonCount)) {error="Button index out of range";return false;}
    const auto* tasks=F4SE::GetTaskInterface();
    if (!tasks) {error="F4SE task interface unavailable";return false;}
    const auto press=ids::MessageBoxMenu::OnButtonPress.address();
    tasks->AddUITask([press,message,button] {
        if (CurrentMessage()!=message) return;  // Answered or replaced meanwhile.
        const auto menu=fusionui::fo4::menurefs::Get("MessageBoxMenu");
        if (menu) reinterpret_cast<void(*)(RE::IMenu*,std::uint8_t)>(press)(menu.get(),static_cast<std::uint8_t>(button));
    });
    return true;
}

bool NativeWorldServices::HudVisible() {
    auto* ui=RE::UI::GetSingleton();
    return !ui||slot_<0||*reinterpret_cast<const bool*>(reinterpret_cast<const std::byte*>(ui)+ids::UI::MenuSystemVisible.value());
}
// The engine's own ToggleMenus ("tm") flips the flag and the 3D interface renderers.
bool NativeWorldServices::SetHudVisible(bool visible) {
    if (HudVisible()==visible) return true;
    RE::Console::ExecuteCommand("ToggleMenus");
    return true;
}

bool NativeWorldServices::StartAnimWatch(std::uint64_t watchId,std::uint32_t formId,std::string& error) {
    auto* ref=Reference(formId);
    if (!ref) {error="Reference not loaded";return false;}
    if (!ref->Is(RE::ENUM_FORM_ID::kACHR)) {error="Animation event capture supports actors only";return false;}
    auto& anim=Anim();
    std::scoped_lock lock(anim.mutex);
    if (!InstallActorHook(anim,error)) return false;
    anim.watches[watchId]={formId,std::chrono::steady_clock::now(),{}};
    anim.watching.store(true,std::memory_order_release);
    return true;
}
bool NativeWorldServices::InstallAnimListener(AnimListener listener,std::string& error) {
    if (slot_<0) {error="Animation graph events are not verified on this runtime";return false;}
    auto& anim=Anim();
    std::scoped_lock lock(anim.mutex);
    // The Pip-Boy hook is optional: player events alone still show the swap.
    std::string pipboyError;
    if (!InstallPipboyHook(anim,pipboyError)) REX::WARN("FusionMCP load watch: {}",pipboyError);
    if (!InstallActorHook(anim,error)) return false;
    anim.listener.store(listener,std::memory_order_release);
    return true;
}
std::vector<AnimEvent> NativeWorldServices::DrainAnimWatch(std::uint64_t watchId) {
    auto& anim=Anim();
    std::scoped_lock lock(anim.mutex);
    const auto it=anim.watches.find(watchId);
    return it==anim.watches.end()?std::vector<AnimEvent>{}:std::exchange(it->second.events,{});
}
void NativeWorldServices::StopAnimWatch(std::uint64_t watchId) {
    auto& anim=Anim();
    std::scoped_lock lock(anim.mutex);
    anim.watches.erase(watchId);
    anim.watching.store(!anim.watches.empty(),std::memory_order_release);
}

namespace {
constexpr double kTwoPi=2.0*std::numbers::pi;
constexpr double kDegreesD=180.0/std::numbers::pi;
// Radians kept in [0,2pi), the range FreeCameraState::UpdateMovement wraps them to.
float WrapRadians(double degrees) {
    double r=std::fmod(degrees/kDegreesD,kTwoPi);
    if (r<0) r+=kTwoPi;
    return static_cast<float>(r);
}
double YawDegrees(float radians) {return static_cast<double>(radians)*kDegreesD;}
// Stored wrapped to [0,2pi); reported in (-180,180] like the player's pitch.
double PitchDegrees(float radians) {
    const double r=static_cast<double>(radians);
    return (r>std::numbers::pi?r-kTwoPi:r)*kDegreesD;
}
Vec3 ToVec(const RE::NiPoint3& p) {return {p.x,p.y,p.z};}
RE::FreeCameraState* FreeState(RE::PlayerCamera& camera) {
    return static_cast<RE::FreeCameraState*>(camera.cameraStates[RE::CameraState::kFree].get());
}
struct DriverState {
    std::mutex mutex;
    CameraDriver driver;
    void (*original)(RE::FreeCameraState*)=nullptr;
};
DriverState& Driver() {static auto* const state=new DriverState;return *state;}
// FreeCameraState::Update: the engine moves the free camera by its input, then
// builds the camera root from the state's rotation and translation. A path writes
// its pose first, so that frame renders exactly the driven pose.
void HookedFreeCameraUpdate(RE::FreeCameraState* state) {
    auto& d=Driver();
    CameraDriver driver;
    {std::scoped_lock lock(d.mutex);driver=d.driver;}
    if (driver&&state) {
        try {
            if (const auto pose=driver()) {
                state->translation={pose->position.x,pose->position.y,pose->position.z};
                state->rotation.x=WrapRadians(pose->pitch);
                state->rotation.y=WrapRadians(pose->yaw);
            }
        } catch (...) {}
    }
    d.original(state);
}
}

CameraSnapshot NativeWorldServices::SampleCamera() {
    CameraSnapshot s;
    auto* camera=RE::PlayerCamera::GetSingleton();
    auto* player=RE::PlayerCharacter::GetSingleton();
    if (!camera||!player) return s;
    s.sampled=true;
    s.mode=Camera().mode;
    if (camera->cameraRoot) s.cameraPosition=ToVec(camera->cameraRoot->GetWorldTranslate());
    if (auto* free=FreeState(*camera)) {
        s.free.position=ToVec(free->translation);
        s.free.yaw=YawDegrees(free->rotation.y);
        s.free.pitch=PitchDegrees(free->rotation.x);
    }
    s.player.position=ToVec(player->data.location);
    s.player.yaw=static_cast<double>(player->data.angle.z)*kDegreesD;
    s.player.pitch=static_cast<double>(player->data.angle.x)*kDegreesD;
    s.worldFov=camera->worldFOV;
    s.firstPersonFov=camera->firstPersonFOV;
    s.autoVanityAllowed=camera->allowAutoVanityMode;
    return s;
}
bool NativeWorldServices::SetFreeCameraPose(const CameraPose& pose,std::string& error) {
    auto* camera=RE::PlayerCamera::GetSingleton();
    if (!camera||!camera->QCameraEquals(RE::CameraState::kFree)) {error="The free camera is not active";return false;}
    auto* free=FreeState(*camera);
    if (!free) {error="Free camera state unavailable";return false;}
    free->translation={pose.position.x,pose.position.y,pose.position.z};
    free->rotation.x=WrapRadians(pose.pitch);
    free->rotation.y=WrapRadians(pose.yaw);
    return true;
}
bool NativeWorldServices::SetPlayerAngles(double yawDeg,double pitchDeg,std::string& error) {
    auto* player=RE::PlayerCharacter::GetSingleton();
    if (!player) {error="Player unavailable";return false;}
    if (pitchDeg<-89.9||pitchDeg>89.9) {error="pitch must be within -89.9..89.9 degrees";return false;}
    double yaw=std::fmod(yawDeg,360.0);
    if (yaw<0) yaw+=360.0;
    player->SetAngleOnReference(RE::NiPoint3{static_cast<float>(pitchDeg/kDegreesD),player->data.angle.y,static_cast<float>(yaw/kDegreesD)});
    return true;
}
bool NativeWorldServices::SetCameraDriver(CameraDriver driver,std::string& error) {
    auto& d=Driver();
    if (!driver) {std::scoped_lock lock(d.mutex);d.driver={};return true;}
    if (!d.original) {
        auto* camera=RE::PlayerCamera::GetSingleton();
        auto* free=camera?FreeState(*camera):nullptr;
        if (!free) {error="Free camera state unavailable";return false;}
        auto* table=*reinterpret_cast<std::uintptr_t**>(free);
        const auto slot=ids::Camera::FreeCameraUpdateSlot;
        if (!Chainable(table[slot],ids::Camera::FreeCameraUpdate.address())) {
            error="FreeCameraState::Update is not the expected engine function or another plugin's hook (the runtime differs)";
            return false;
        }
        d.original=reinterpret_cast<decltype(d.original)>(table[slot]);
        if (!PatchSlot(table,slot,reinterpret_cast<std::uintptr_t>(&HookedFreeCameraUpdate))) {d.original=nullptr;error="vtable is not writable";return false;}
        REX::INFO("FusionMCP free camera driver hook installed on FreeCameraState::Update");
    }
    std::scoped_lock lock(d.mutex);
    d.driver=std::move(driver);
    return true;
}
void NativeWorldServices::SetAutoVanityAllowed(bool allowed) {
    if (auto* camera=RE::PlayerCamera::GetSingleton()) camera->allowAutoVanityMode=allowed;
}
bool NativeWorldServices::RequestQuit(std::string& error) {
    ReleasePlayer();
    auto* main=RE::Main::GetSingleton();
    if (!main) {error="Main is unavailable";return false;}
    // What Main::RequestQuitGame and the QuitGame console command set: the main loop exits cleanly.
    main->quitGame=true;
    REX::INFO("FusionMCP game.quit: requested the engine's clean quit");
    return true;
}
}
