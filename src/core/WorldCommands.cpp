#include "WorldCommands.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <tuple>

namespace fusionmcp {
namespace {
constexpr const char* kTargetDescription="\"player\", 8 hex digits (runtime FormID), \"ObjectID:Plugin.esm\" or an EditorID";
constexpr const char* kResolveSchema=R"({"type":"object","properties":{"form":{"type":"string","minLength":1,"maxLength":128}},"required":["form"],"additionalProperties":false})";
constexpr const char* kTargetSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128}},"required":["target"],"additionalProperties":false})";
constexpr const char* kActorSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128},
"inventoryLimit":{"type":"integer","minimum":0,"maximum":200}},"required":["target"],"additionalProperties":false})";
constexpr const char* kNearbySchema=R"({"type":"object","properties":{"anchor":{"type":"string","minLength":1,"maxLength":128},
"radius":{"type":"number","minimum":1,"maximum":50000},"kind":{"type":"string","minLength":1,"maxLength":16},
"limit":{"type":"integer","minimum":1,"maximum":100}},"additionalProperties":false})";
constexpr const char* kSpawnSchema=R"({"type":"object","properties":{"base":{"type":"string","minLength":1,"maxLength":128},
"anchor":{"type":"string","minLength":1,"maxLength":128},"count":{"type":"integer","minimum":1,"maximum":20}},"required":["base"],"additionalProperties":false})";
constexpr const char* kEmpty=R"({"type":"object","properties":{},"additionalProperties":false})";
constexpr const char* kGlobalSchema=R"({"type":"object","properties":{"global":{"type":"string","minLength":1,"maxLength":128,
"description":"Global variable (GLOB) by EditorID such as GameHour, 8 hex digits (runtime FormID) or ObjectID:Plugin.esm"}},
"required":["global"],"additionalProperties":false})";
constexpr const char* kGlobalSetSchema=R"({"type":"object","properties":{"global":{"type":"string","minLength":1,"maxLength":128},
"value":{"type":"number"}},"required":["global","value"],"additionalProperties":false})";
constexpr const char* kTimeSchema=R"({"type":"object","properties":{"hour":{"type":"number","minimum":0,"maximum":24,
"description":"Hour of day, 0 to below 24; 12.5 is 12:30"}},"required":["hour"],"additionalProperties":false})";
constexpr const char* kAnswerSchema=R"({"type":"object","properties":{"button":{"type":"integer","minimum":0,"maximum":31},
"label":{"type":"string","minLength":1,"maxLength":128}},"additionalProperties":false})";
constexpr const char* kModeSchema=R"({"type":"object","properties":{"mode":{"enum":["first","third","free"]}},"required":["mode"],"additionalProperties":false})";
constexpr const char* kLookSchema=R"({"type":"object","properties":{"yaw":{"type":"number","minimum":-360,"maximum":360},
"pitch":{"type":"number","minimum":-89,"maximum":89},"relative":{"type":"boolean"},
"target":{"type":"string","minLength":1,"maxLength":128}},"additionalProperties":false})";
constexpr const char* kHoldSchema=R"({"type":"object","properties":{"controls":{"type":"array","minItems":1,"maxItems":6,"items":{"enum":
["forward","back","strafe_left","strafe_right","jump","sprint","sneak","activate","reload","fire","aim","ready_weapon"]}},
"durationMs":{"type":"integer","minimum":1,"maximum":10000}},"required":["controls","durationMs"],"additionalProperties":false})";
constexpr const char* kKeySchema=R"({"type":"object","properties":{"key":{"oneOf":[{"type":"string","minLength":1,"maxLength":16},
{"type":"integer","minimum":1,"maximum":65535}],"description":"Keyboard: Enter, Tab, Escape, Space, Backspace, Up, Down, Left, Right, PageUp, PageDown, Home, End, Insert, Delete, F1-F12, LShift, RShift, LCtrl, RCtrl, LAlt, RAlt, A-Z, 0-9 or a Windows virtual-key code. Gamepad: A, B, X, Y, Start, Back, LB, RB, LT, RT, LS, RS, DPadUp, DPadDown, DPadLeft, DPadRight or the engine's pad code (XInput button mask, 9/10 = LT/RT). Case, '_' and '-' are ignored"},
"device":{"enum":["keyboard","gamepad"],"description":"Default keyboard"},
"durationMs":{"type":"integer","minimum":1,"maximum":10000,"description":"Time held before the release, default 100"}},"required":["key"],"additionalProperties":false})";
constexpr const char* kWaitSchema=R"({"type":"object","properties":{"condition":{"enum":["world_ready","menu_open","menu_closed",
"messagebox_open","messagebox_closed","ref_3d","in_combat","not_in_combat","dead","near_player","dialogue_choice",
"quest_running","quest_stopped","quest_stage","objective_displayed","objective_completed"]},
"quest":{"type":"string","minLength":1,"maxLength":128},"stage":{"type":"integer","minimum":0,"maximum":65535},
"objective":{"type":"integer","minimum":0,"maximum":65535},
"target":{"type":"string","minLength":1,"maxLength":128},"menu":{"type":"string","minLength":1,"maxLength":64},
"radius":{"type":"number","minimum":1,"maximum":50000},"timeoutMs":{"type":"integer","minimum":1,"maximum":180000}},
"required":["condition"],"additionalProperties":false})";
constexpr const char* kQuestSchema=R"({"type":"object","properties":{"quest":{"type":"string","minLength":1,"maxLength":128,
"description":"Quest by EditorID, 8 hex digits (runtime FormID) or ObjectID:Plugin.esm"},
"aliases":{"type":"boolean","description":"Include aliases and what fills them, default true"}},"required":["quest"],"additionalProperties":false})";
constexpr const char* kTravelSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128,
"description":"Reference to go to: 8 hex digits (runtime FormID), ObjectID:Plugin.esm or an EditorID"},
"quest":{"type":"string","minLength":1,"maxLength":128,"description":"Go to a target of this quest's objective"},
"objective":{"type":"integer","minimum":0,"maximum":65535,"description":"With quest; default the first displayed objective that has a target"},
"position":{"type":"object","properties":{"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"}},"required":["x","y","z"],
"additionalProperties":false,"description":"In the player's current worldspace or interior"},
"radius":{"type":"number","minimum":50,"maximum":5000,"description":"Close enough to count as arrived, default 200 units; 70 are a metre"},
"speed":{"enum":["run","walk"],"description":"Default run"},
"timeoutMs":{"type":"integer","minimum":1000,"maximum":600000,"description":"A run covers about 300 units a second"}},
"required":["timeoutMs"],"additionalProperties":false})";
constexpr const char* kQuestLogSchema=R"({"type":"object","properties":{"since":{"type":"integer","minimum":0,
"description":"Only events after this sequence number (a former next or logSeq), default 0"},
"quest":{"type":"string","minLength":1,"maxLength":128,"description":"Only this quest, default all"},
"limit":{"type":"integer","minimum":1,"maximum":500,"description":"Default 200"}},"additionalProperties":false})";
constexpr const char* kVariablesSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128},
"names":{"type":"array","minItems":1,"maxItems":32,"items":{"type":"string","minLength":1,"maxLength":64}}},
"required":["target","names"],"additionalProperties":false})";
constexpr const char* kWatchSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128},
"durationMs":{"type":"integer","minimum":1,"maximum":30000},"contains":{"type":"string","minLength":1,"maxLength":64}},
"required":["target","durationMs"],"additionalProperties":false})";
constexpr const char* kNodeTransformSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128,"description":"Default player"},
"perspective":{"enum":["1p","3p"],"description":"3D root: 1p = Get3D(true) (player first-person skeleton), 3p = Get3D(false). Default 3p"},
"node":{"type":"string","minLength":1,"maxLength":128,"description":"Node name, e.g. Weapon, RArm_Hand, LArm_Hand, Camera"}},
"required":["node"],"additionalProperties":false})";
constexpr const char* kNodeChildrenSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128,"description":"Default player"},
"perspective":{"enum":["1p","3p"]},"node":{"type":"string","minLength":1,"maxLength":128,"description":"Subtree root; default the 3D root"},
"depth":{"type":"integer","minimum":0,"maximum":16,"description":"Levels below the start node, default 2"},
"limit":{"type":"integer","minimum":1,"maximum":500,"description":"Max entries, default 200"}},"additionalProperties":false})";
constexpr const char* kActiveClipsSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128,"description":"Default player"},
"limit":{"type":"integer","minimum":1,"maximum":128,"description":"Max clips, default 48"}},"additionalProperties":false})";
constexpr const char* kWeapon3DSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128,"description":"Default player"}},
"additionalProperties":false})";
constexpr const char* kSubgraphsSchema=R"({"type":"object","properties":{"target":{"type":"string","minLength":1,"maxLength":128,"description":"Default player"},
"pendingOnly":{"type":"boolean","description":"List only map entries that have not finished loading"}},"additionalProperties":false})";
constexpr std::size_t kSubgraphIdPool=127;
constexpr const char* kMatrixConvention="rotate[row][col] is NiMatrix3::entry as stored. FO4 renders child = transpose(rotate) * point "
    "(the transpose of CommonLib's NiMatrix3 operator*): row r of rotate is the parent-space image of local axis r.";

std::string Printable(std::string text) {
    for (char& c:text) {const auto u=static_cast<unsigned char>(c);if (u<32||u>126) c='?';}
    return text;
}
std::string MultilineText(std::string text) {
    for (char& c:text) {const auto u=static_cast<unsigned char>(c);if ((u<32&&c!='\n')||u>126) c='?';}
    return text;
}
std::string Lower(std::string text) {
    for (char& c:text) if (c>='A'&&c<='Z') c=static_cast<char>(c+('a'-'A'));
    return text;
}
// Engine boxes can show untranslated "$Key" button labels; accept the label with or without the "$".
bool LabelMatches(const std::string& button,const std::string& wanted) {
    const auto label=Lower(button);
    return label==wanted||(label.size()>1&&label[0]=='$'&&label.substr(1)==wanted);
}
std::string Hex(std::uint32_t value,int digits) {
    char buffer[16];std::snprintf(buffer,sizeof(buffer),"%0*X",digits,value);return buffer;
}
const char* ObjectiveState(std::int32_t state) {
    static constexpr const char* names[]={"dormant","displayed","completed","completed_displayed","failed","failed_displayed"};
    return state>=0&&state<6?names[state]:"unknown";
}
bool ObjectiveDisplayed(std::int32_t state) {return state==1;}
bool ObjectiveCompleted(std::int32_t state) {return state==2||state==3;}
std::string Hex64(std::uint64_t value) {
    char buffer[24];std::snprintf(buffer,sizeof(buffer),"%016llX",static_cast<unsigned long long>(value));return buffer;
}
constexpr double kUnitsPerMetre=69.99125;
double Round(double value) {return std::round(value*100.0)/100.0;}
double Precise(double value) {return std::round(value*1.0e5)/1.0e5;}
Json PreciseVec(const Vec3& v) {return Json::array({Precise(v.x),Precise(v.y),Precise(v.z)});}
Json ToJson(const NodeTransform& t) {
    Json rows=Json::array();
    for (const auto& row:t.rotate) rows.push_back(Json::array({Precise(row[0]),Precise(row[1]),Precise(row[2])}));
    return {{"translate",PreciseVec(t.translate)},{"rotate",std::move(rows)},{"scale",Precise(t.scale)}};
}
Json Bound(const Vec3& center,float radius) {return {{"center",PreciseVec(center)},{"radius",Precise(radius)}};}
std::string Flags(std::uint64_t flags) {return Hex(static_cast<std::uint32_t>(flags>>32),8)+Hex(static_cast<std::uint32_t>(flags),8);}
Json ToJson(const Vec3& v) {return {{"x",Round(v.x)},{"y",Round(v.y)},{"z",Round(v.z)}};}
Json ToJson(const FormInfo& f) {
    Json j={{"formId",Hex(f.formId,8)},{"type",Printable(f.formType)},{"editorId",Printable(f.editorId)},{"name",Printable(f.name)}};
    if (!f.plugin.empty()) {j["plugin"]=Printable(f.plugin);j["formKey"]=Hex(f.localId,6)+":"+Printable(f.plugin);}
    return j;
}
Json ToJson(const RefInfo& r) {
    Json j={{"refId",Hex(r.formId,8)},{"base",ToJson(r.base)},{"name",Printable(r.name)},{"cell",Printable(r.cell)},
        {"worldspace",Printable(r.worldspace)},{"position",ToJson(r.position)},{"angle",ToJson(r.angle)},{"enabled",r.enabled},
        {"deleted",r.deleted},{"has3D",r.has3D},{"isActor",r.isActor}};
    if (r.distanceToPlayer>=0) j["distanceToPlayer"]=Round(r.distanceToPlayer);
    return j;
}
// The target the player should go to: enabled before disabled, the current space before others, then the nearest.
const QuestTargetInfo* BestTarget(const QuestObjectiveInfo& objective,std::uint32_t space) {
    const QuestTargetInfo* best=nullptr;
    const auto rank=[&](const QuestTargetInfo& t) {return std::tuple(!t.ref.enabled,t.ref.space!=space,t.ref.distanceToPlayer);};
    for (const auto& t:objective.targets) if (t.ref.found&&!t.ref.deleted&&t.conditionsPass&&(!best||rank(t)<rank(*best))) best=&t;
    return best;
}
// Why a displayed objective shows no marker; null when it has one to show.
const char* MarkerProblem(const QuestObjectiveInfo& o) {
    if (!ObjectiveDisplayed(o.state)) return nullptr;
    if (o.targets.empty()) return "no_targets";
    if (std::ranges::none_of(o.targets,[](const auto& t){return t.ref.found&&!t.ref.deleted;})) return "no_reference";
    if (!BestTarget(o,0)) return "conditions_fail";
    if (std::ranges::none_of(o.targets,[](const auto& t){return t.ref.found&&!t.ref.deleted&&t.conditionsPass&&t.marker.found;})) return "no_route";
    return nullptr;
}
Json BriefRef(const RefInfo& r,std::uint32_t space) {
    if (!r.found) return Json();
    Json j={{"refId",Hex(r.formId,8)},{"name",Printable(r.name)},
        {"base",Printable(r.base.editorId.empty()?Hex(r.base.localId,6)+":"+r.base.plugin:r.base.editorId)},
        {"cell",Printable(r.cell)},{"worldspace",Printable(r.worldspace)},{"position",ToJson(r.position)},{"enabled",r.enabled},{"loaded",r.has3D}};
    j["distanceToPlayer"]=r.space&&r.space==space&&r.distanceToPlayer>=0?Json(Round(r.distanceToPlayer)):Json();
    return j;
}
std::string Place(const RefInfo& r) {return Printable(r.worldspace.empty()?r.cell:r.worldspace);}
float Distance(const Vec3& a,const Vec3& b) {return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);}
const char* TravelReason(const std::string& reason) {
    static const std::map<std::string,const char*> texts{{"arrived","The player stands within radius of the destination."},
        {"no_path","The engine's path finding found no way, or its path ended before the destination. It takes a locked door for no way."},
        {"stuck","The player stopped getting forward."},{"locked_door","A locked door is in the way; travel opens none, not even with its key."},
        {"door_failed","The load door did not take the player through."},{"combat","The player is in combat."},{"dead","The player is dead."},
        {"menu","A menu took the input."},{"dialogue","A conversation started."},{"occupied","The game itself holds the player."},
        {"objective_changed","The objective is no longer displayed or lost its target."},{"destination_lost","The destination no longer exists."},
        {"timeout","timeoutMs ran out."},{"client_gone","No MCP request came for 60 s; poll fusionmcp.request.get while the player travels."},
        {"cancelled","fusionmcp.player.travel_stop ended it."}};
    return texts.at(reason);
}
const char* ControlName(Control c) {
    static constexpr const char* names[]={"forward","back","strafe_left","strafe_right","jump","sprint","sneak","activate","reload",
        "fire","aim","ready_weapon"};
    return names[static_cast<int>(c)];
}
std::optional<Control> ParseControl(const std::string& name) {
    for (int i=0;i<=static_cast<int>(Control::ReadyWeapon);++i) if (name==ControlName(static_cast<Control>(i))) return static_cast<Control>(i);
    return std::nullopt;
}
FUSIONMCP_Status Write(FUSIONMCP_WriteFn writer,void* sink,const Json& envelope) {
    const auto bytes=envelope.dump();
    if (bytes.size()>FUSIONMCP_MAX_RESULT_BYTES) return FUSIONMCP_INTERNAL_FAILURE;
    return writer(sink,bytes.data(),static_cast<uint32_t>(bytes.size()))?FUSIONMCP_OK:FUSIONMCP_WRITER_FAILED;
}
FUSIONMCP_Status Pending(FUSIONMCP_WriteFn writer,void* sink,const std::string& id) {
    return writer(sink,id.data(),static_cast<uint32_t>(id.size()))?FUSIONMCP_PENDING:FUSIONMCP_WRITER_FAILED;
}
std::int64_t Ms(RequestTime from,RequestTime to) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(to-from).count();
}
float Seconds(RequestTime from,RequestTime to) {return std::chrono::duration<float>(to-from).count();}
std::optional<std::uint32_t> KeyCode(const Json& key,bool gamepad) {
    if (key.is_number_integer()) return key.get<std::uint32_t>();
    std::string name;
    for (const char c:Lower(key.get<std::string>())) if (c!='_'&&c!='-') name+=c;
    static const std::map<std::string,std::uint32_t> keyboard{{"enter",0x0D},{"return",0x0D},{"tab",0x09},{"escape",0x1B},{"esc",0x1B},
        {"space",0x20},{"backspace",0x08},{"left",0x25},{"up",0x26},{"right",0x27},{"down",0x28},{"pageup",0x21},{"pagedown",0x22},
        {"end",0x23},{"home",0x24},{"insert",0x2D},{"delete",0x2E},{"lshift",0xA0},{"rshift",0xA1},{"lctrl",0xA2},{"rctrl",0xA3},
        {"lalt",0xA4},{"ralt",0xA5}};
    static const std::map<std::string,std::uint32_t> pad{{"dpadup",0x0001},{"dpaddown",0x0002},{"dpadleft",0x0004},{"dpadright",0x0008},
        {"lt",0x0009},{"rt",0x000A},{"start",0x0010},{"back",0x0020},{"ls",0x0040},{"rs",0x0080},{"lb",0x0100},{"rb",0x0200},
        {"a",0x1000},{"b",0x2000},{"x",0x4000},{"y",0x8000}};
    const auto& names=gamepad?pad:keyboard;
    if (const auto it=names.find(name);it!=names.end()) return it->second;
    if (gamepad) return std::nullopt;
    if (name.size()==1&&((name[0]>='a'&&name[0]<='z')||(name[0]>='0'&&name[0]<='9'))) return static_cast<std::uint32_t>(std::toupper(name[0]));
    if (name.size()>=2&&name.size()<=3&&name[0]=='f'&&std::all_of(name.begin()+1,name.end(),[](char c){return c>='0'&&c<='9';})) {
        const auto n=std::stoi(name.substr(1));
        if (n>=1&&n<=12) return static_cast<std::uint32_t>(0x6F+n);
    }
    return std::nullopt;
}
}

std::vector<WorldCommands::Spec> WorldCommands::Specs() {
    constexpr uint32_t mutating=FUSIONMCP_COMMAND_MUTATING,async=FUSIONMCP_COMMAND_ASYNC;
    return {
        {"forms.resolve",std::string("Resolve a form by ")+kTargetDescription+" to its runtime FormID, FormKey, type, EditorID and name.",kResolveSchema,0},
        {"global.get","Read a global variable (GLOB) directly: value, FormID, EditorID and whether it is constant.",kGlobalSchema,0},
        {"global.set","Write a global variable (GLOB) directly, without the script compiler; returns the previous and new value. "
            "Constant globals are refused, as the console refuses them.",kGlobalSetSchema,mutating},
        {"time.set","Set the hour of day (the Calendar's GameHour global) directly; returns the previous and new hour.",kTimeSchema,mutating},
        {"settings.reload","Make every Fusion mod read its settings files (Data/F4SE/Plugins/*.toml) again after you edited one. "
            "They are otherwise read only at start and after a save made in the game.",kEmpty,mutating},
        {"ref.inspect","Copy of one loaded reference: base form, position, angle (degrees), cell/worldspace, enabled, 3D loaded, distance to player.",kTargetSchema,0},
        {"actor.state","Actor reference state: dead, health, combat and target, AI package, race, level and inventory with equipped flags (bounded).",kActorSchema,0},
        {"scene.nearby","Loaded references near an anchor (default player), nearest first. kind: any (default), actor, or a form type such as WEAP or CONT.",kNearbySchema,0},
        {"world.spawn","Place 1..20 references of a base form at an anchor (default player). "
            "Async: runs the engine PlaceAtMe and returns the new reference ids found near the anchor.",kSpawnSchema,mutating|async},
        {"ui.menus","Open menu names and the visible message box (text and button labels), if any.",kEmpty,0},
        {"ui.messagebox.answer","Choose a button of the visible engine message box by index or exact label (case-insensitive).",kAnswerSchema,mutating},
        {"camera.state","Camera mode (first, third, free) and player yaw/pitch in degrees.",kEmpty,0},
        {"camera.mode","Switch the camera to first person, third person, or free camera (simulation keeps running).",kModeSchema,mutating},
        {"camera.look","Set player yaw/pitch in degrees (absolute, or relative=true), or turn to face target.",kLookSchema,mutating},
        {"input.hold","Hold player controls for durationMs (max 10 s) through the engine input path, then release. Hold sprint together with forward in one call: it is pressed once the player moves and again until the engine sprints, and the result gives sprinted and topSpeedMps. Async; cancel releases. reload is a ReadyWeapon tap (R): keep it short (<= 200 ms), a long hold holsters.",kHoldSchema,mutating|async},
        {"input.key","Press one key or pad button through the engine's input queue, the path real devices take, so open menus "
            "(workshop, Pip-Boy, containers, message boxes) get it as well as player controls, mapped in the current input context. "
            "Held for durationMs (default 100, max 10 s) with a repeat event on each owner pass (~100 ms), then released with that "
            "held time. Async; cancel releases.",kKeySchema,mutating|async},
        {"wait.until","Async barrier: completes when the condition holds on two consecutive Game owner samples, or fails at timeoutMs "
            "(default 30 s). Conditions: world_ready, menu_open/menu_closed (menu), messagebox_open/closed, ref_3d, in_combat, "
            "not_in_combat, dead (target), near_player (target, radius), dialogue_choice (the game takes an answer from the player), "
            "quest_running/quest_stopped (quest), quest_stage (quest, stage: that stage is done), objective_displayed/objective_completed "
            "(quest, objective).",kWaitSchema,async},
        {"player.travel","Walk or run the player to a reference (target), a quest objective (quest, objective) or a position by the engine's "
            "own path finding, through load doors on the way. Never teleports, opens no locked door, keeps collision. Async: give timeoutMs, poll "
            "fusionmcp.request.get. The result always says arrived and reason (arrived, no_path, stuck, locked_door, door_failed, combat, dead, menu, "
            "dialogue, occupied, objective_changed, destination_lost, timeout, client_gone, cancelled), where the player is, distanceLeft and the doors "
            "used. The player has the controls back whenever it ends. The game takes no save while the player travels: stop first.",kTravelSchema,mutating|async},
        {"player.travel_stop","Stop the travel under way; its own request then completes with reason cancelled, the place and the distance left. "
            "fusionmcp.request.cancel stops it too, without that report.",kEmpty,mutating},
        {"quest.state","Read-only: one quest: running, tracked (the game draws markers only then), current stage, done and not done stages, objectives with "
            "their state and targets, and every "
            "alias with what fills it (reference: enabled, dead, 3D, cell, distance; or location). "
            "A target gives its reference, position, whether its conditions pass and marker: the reference the game's own marker sits on, a load door "
            "when the target is behind one (null: no way known). markerProblem on a displayed objective means that no marker can show: no_targets, "
            "no_reference (nothing fills the alias), conditions_fail or no_route (the game has found no way there). "
            "An item in a container or on a person counts as its holder. distanceToPlayer is null in another space. logSeq marks this moment for quest.log.",
            kQuestSchema,0},
        {"quest.log","Read-only: quests started and stopped and stages reached since the game started, oldest first, with the time of each, whatever "
            "caused them. Read with since = a former next or quest.state's logSeq to see what one action changed. The engine reports a stage once "
            "per log entry (item) whose conditions pass, so a stage without one is missing here: quest.state's stagesDone is the proof. "
            "lost: events after since are gone, or since is from an earlier run of the game.",kQuestLogSchema,0},
        {"anim.variables","Read animation graph variables (float, int or bool) on a reference.",kVariablesSchema,0},
        {"node.transform","Read-only: one scene graph node of a reference's 1P or 3P 3D by name: local and world transform "
            "(translate, 3x3 rotate as stored, scale), parent, flags, appCulled / ancestorCulled and world bound.",kNodeTransformSchema,0},
        {"node.children","Read-only: depth-limited subtree under a named node or the 3D root: name, RTTI type, flags, appCulled, "
            "local translate and child count per node, depth-first.",kNodeChildrenSchema,0},
        {"anim.active_clips","Read-only: clip generators on the active branch of every behaviour graph of a reference, and for actors "
            "the equipped weapon's 1P/3P graphs: node, animation file, behaviour file, playback speed, local time.",kActiveClipsSchema,0},
        {"actor.equipped_weapon_3d","Read-only: the equipped weapon's biped 3D for 1P and 3P: loaded, attached, parent node, world "
            "transform, world bound and app-culled state of it or an ancestor.",kWeapon3DSchema,0},
        {"actor.weapon_cull_state","Read-only: why an actor's weapon may be culled: weaponCullCounter (raw and decoded), weaponState, "
            "gunState, the AI process weapon-loading queries, Weapon / RArm_Hand culling in 1P and 3P and the weapon part's graph manager.",
            kWeapon3DSchema,0},
        {"pipboy.state","Read-only: PipboyManager flags (active, opening, closing, raising, menu close queued, examine mode), the menu "
            "and open/close animation events, the lowering reason, the item whose animation plays on close, and the input-enable "
            "state: cached flags, whether the Pip-Boy event (kMainFour) is enabled and every layer that disables an event, by name. "
            "hudModes: HUDMenu's HUD-mode stack and the PipboyMenu object (address, refcount), sampled on the UI thread at the "
            "previous call.",kEmpty,0},
        {"anim.subgraphs","Read-only: the engine's shared subgraph map (weapon and Pip-Boy behaviour sets: graph, root behaviour file, "
            "finished, AnimTextData filenames found, use count, IO task states) and the swap slots of the target's behaviour graphs "
            "(default player), each matched to its map entry; a slot not linked waits for its entry to finish. pendingOnly lists "
            "only unfinished entries.",kSubgraphsSchema,0},
        {"anim.watch","Record animation graph events of a reference for durationMs (max 30 s), optionally only tags containing a substring.",kWatchSchema,async},
    };
}

WorldCommands::WorldCommands(WorldServices& world,GameServices& game,RequestBroker::NowFn now):world_(world),game_(game),now_(std::move(now)) {}
WorldCommands::~WorldCommands()=default;

std::optional<std::uint32_t> WorldCommands::Target(const Json& args,const char* key,const char* fallback,Json& error) {
    const auto spec=args.contains(key)?args[key].get<std::string>():std::string(fallback?fallback:"");
    if (spec.empty()) {error=Error("invalid_arguments",std::string(key)+" is required");return std::nullopt;}
    const auto form=world_.ResolveForm(spec);
    if (!form.found) {error=Error("form_not_found","No loaded form matches "+Printable(spec));return std::nullopt;}
    return form.formId;
}

std::optional<QuestInfo> WorldCommands::Quest(const Json& args,bool aliases,Json& error) {
    const auto id=Target(args,"quest",nullptr,error);
    if (!id) return std::nullopt;
    auto quest=world_.Quest(*id,aliases);
    if (!quest) error=Error("not_a_quest","The form is not a quest");
    return quest;
}

std::optional<FUSIONMCP_Status> WorldCommands::Invoke(const std::string& command,const FUSIONMCP_InvocationV1& i,const Json& args,FUSIONMCP_WriteFn writer,void* sink) {
    Json error;
    const auto reference=[&](const char* key,const char* fallback)->std::optional<RefInfo> {
        const auto id=Target(args,key,fallback,error);
        if (!id) return std::nullopt;
        auto ref=world_.InspectRef(*id);
        if (!ref.found) {error=Error("not_a_reference","The form is not a loaded reference");return std::nullopt;}
        return ref;
    };
    if (command=="forms.resolve") {
        const auto form=world_.ResolveForm(args["form"].get<std::string>());
        return Write(writer,sink,form.found?Success(ToJson(form)):Error("form_not_found","No loaded form matches"));
    }
    if (command=="global.get"||command=="global.set"||command=="time.set") {
        std::uint32_t id=0;
        if (command=="time.set") {
            id=world_.GameHourGlobal();
            if (!id) return Write(writer,sink,Error("unavailable","The calendar's GameHour global is unavailable"));
        } else {
            const auto form=world_.ResolveForm(args["global"].get<std::string>());
            if (!form.found) return Write(writer,sink,Error("form_not_found","No loaded form matches global"));
            id=form.formId;
        }
        const auto before=world_.ReadGlobal(id);
        if (!before.found) return Write(writer,sink,Error("not_a_global","The form is not a global variable (GLOB)"));
        Json result={{"global",ToJson(before.form)},{"constant",before.constant}};
        if (command=="global.get") {result["value"]=before.value;return Write(writer,sink,Success(std::move(result)));}
        if (before.constant) return Write(writer,sink,Error("global_constant","The global is flagged constant; the engine refuses writes to it"));
        const auto value=command=="time.set"?args["hour"].get<double>():args["value"].get<double>();
        if (!std::isfinite(value)||std::fabs(value)>3.0e38) return Write(writer,sink,Error("invalid_arguments","value must be a finite float"));
        if (command=="time.set"&&value>=24) return Write(writer,sink,Error("invalid_arguments","hour must be below 24"));
        std::string reason;
        if (!world_.WriteGlobal(id,static_cast<float>(value),reason)) return Write(writer,sink,Error("write_failed",reason));
        result["previous"]=before.value;result["value"]=world_.ReadGlobal(id).value;
        return Write(writer,sink,Success(std::move(result)));
    }
    if (command=="ref.inspect") {
        const auto ref=reference("target",nullptr);
        return Write(writer,sink,ref?Success(ToJson(*ref)):error);
    }
    if (command=="actor.state") {
        const auto ref=reference("target",nullptr);
        if (!ref) return Write(writer,sink,error);
        if (!ref->isActor) return Write(writer,sink,Error("not_an_actor","The reference is not an actor"));
        const auto actor=world_.InspectActor(ref->formId,args.value("inventoryLimit",50u));
        Json inventory=Json::array();
        for (const auto& stack:actor.inventory) inventory.push_back({{"item",ToJson(stack.item)},{"count",stack.count},{"equipped",stack.equipped}});
        return Write(writer,sink,Success({{"ref",ToJson(actor.ref)},{"dead",actor.dead},{"inCombat",actor.inCombat},
            {"health",Round(actor.health)},{"healthBase",Round(actor.healthBase)},
            {"combatTarget",actor.combatTarget?Json(Hex(actor.combatTarget,8)):Json()},{"package",Printable(actor.package)},
            {"race",ToJson(actor.race)},{"level",actor.level},{"inventory",std::move(inventory)},{"inventoryTruncated",actor.inventoryTruncated}}));
    }
    if (command=="scene.nearby") {
        const auto anchor=Target(args,"anchor","player",error);
        if (!anchor) return Write(writer,sink,error);
        Json refs=Json::array();
        for (const auto& r:world_.Nearby(*anchor,args.value("radius",2000.0f),Lower(args.value("kind",std::string("any"))),args.value("limit",25u)))
            refs.push_back(ToJson(r));
        return Write(writer,sink,Success({{"anchor",Hex(*anchor,8)},{"references",std::move(refs)}}));
    }
    if (command=="world.spawn") {
        const auto base=Target(args,"base",nullptr,error);
        const auto anchor=base?Target(args,"anchor","player",error):std::nullopt;
        if (!anchor) return Write(writer,sink,error);
        const auto anchorRef=world_.InspectRef(*anchor);
        if (!anchorRef.found) return Write(writer,sink,Error("not_a_reference","anchor is not a loaded reference"));
        if (world_.InspectRef(*base).found) return Write(writer,sink,Error("invalid_arguments","base must be a base form, not a placed reference"));
        Operation o;o.kind=Kind::Spawn;o.started=now_();o.deadline=o.started+kSpawnWindow;
        o.target=*anchor;o.base=*base;o.count=args.value("count",1u);
        o.radius=kSpawnSearchRadius;
        for (const auto& r:world_.Nearby(*anchor,o.radius,"any",kSpawnScanLimit)) o.before.insert(r.formId);
        // The engine's own PlaceAtMe. Its optional distance/direction arguments placed nothing on 1.11.240.
        const auto line=(*anchor==kPlayerRef?std::string("player"):Hex(*anchor,8))+".PlaceAtMe "+Hex(*base,8)+" "+std::to_string(o.count);
        if (!game_.ExecuteConsole(line)) return Write(writer,sink,Error("dispatch_failed","Native console refused the PlaceAtMe line"));
        const auto id="world-spawn-"+std::to_string(i.request_id);
        operations_[id]=std::move(o);
        return Pending(writer,sink,id);
    }
    if (command=="settings.reload") return Write(writer,sink,
        world_.ReloadSettings()?Success({{"reloaded",true}}):Error("unavailable","Settings cannot be reloaded here"));
    if (command=="ui.menus") {
        Json menus=Json::array();
        for (auto& name:world_.OpenMenus()) menus.push_back(Printable(name));
        const auto box=world_.ReadMessageBox();
        Json buttons=Json::array();
        for (const auto& b:box.buttons) buttons.push_back(Printable(b));
        return Write(writer,sink,Success({{"open",std::move(menus)},
            {"messageBox",box.open?Json{{"text",MultilineText(box.text)},{"buttons",std::move(buttons)}}:Json()}}));
    }
    if (command=="ui.messagebox.answer") {
        const auto box=world_.ReadMessageBox();
        if (!box.open) return Write(writer,sink,Error("no_messagebox","No engine message box is visible"));
        std::optional<std::uint32_t> button;
        if (args.contains("button")) button=args["button"].get<std::uint32_t>();
        else if (args.contains("label")) {
            const auto wanted=Lower(args["label"].get<std::string>());
            for (std::size_t b=0;b<box.buttons.size();++b) if (LabelMatches(box.buttons[b],wanted)) button=static_cast<std::uint32_t>(b);
        }
        if (!button||*button>=box.buttons.size()) return Write(writer,sink,Error("invalid_arguments","Give button (index) or label matching a visible button"));
        std::string reason;
        if (!world_.AnswerMessageBox(*button,reason)) return Write(writer,sink,Error("answer_failed",reason));
        return Write(writer,sink,Success({{"answered",*button},{"label",Printable(box.buttons[*button])},{"text",MultilineText(box.text)}}));
    }
    if (command=="camera.state") {
        const auto c=world_.Camera();
        if (!c.sampled) return Write(writer,sink,Error("unavailable","Camera state unavailable"));
        return Write(writer,sink,Success({{"mode",c.mode},{"yaw",Round(c.yaw)},{"pitch",Round(c.pitch)}}));
    }
    if (command=="camera.mode") {
        std::string reason;
        if (!world_.SetCameraMode(args["mode"].get<std::string>(),reason)) return Write(writer,sink,Error("camera_failed",reason));
        const auto c=world_.Camera();
        return Write(writer,sink,Success({{"requested",args["mode"]},{"mode",c.mode},
            {"note","Camera transitions finish over the next frames; check camera.state or a screenshot."}}));
    }
    if (command=="camera.look") {
        std::string reason;bool ok=false;
        if (args.contains("target")) {
            if (args.contains("yaw")||args.contains("pitch")) return Write(writer,sink,Error("invalid_arguments","Give target or yaw/pitch, not both"));
            const auto id=Target(args,"target",nullptr,error);
            if (!id) return Write(writer,sink,error);
            ok=world_.FaceReference(*id,reason);
        } else {
            if (!args.contains("yaw")&&!args.contains("pitch")) return Write(writer,sink,Error("invalid_arguments","Give yaw, pitch or target"));
            const bool relative=args.value("relative",false);
            const auto now=world_.Camera();
            ok=world_.SetLook(args.value("yaw",relative?0.0f:now.yaw),args.value("pitch",relative?0.0f:now.pitch),relative,reason);
        }
        if (!ok) return Write(writer,sink,Error("camera_failed",reason));
        const auto c=world_.Camera();
        return Write(writer,sink,Success({{"yaw",Round(c.yaw)},{"pitch",Round(c.pitch)},{"mode",c.mode}}));
    }
    if (command=="input.hold") {
        Operation o;o.kind=Kind::Hold;o.started=now_();
        o.deadline=o.started+std::chrono::milliseconds(args["durationMs"].get<std::int64_t>());
        for (const auto& name:args["controls"]) o.controls.push_back(*ParseControl(name.get<std::string>()));
        for (const auto c:o.controls) {
            std::string reason;
            if (!world_.SetControl(c,true,reason)) {
                for (const auto held:o.controls) world_.SetControl(held,false,reason);
                return Write(writer,sink,Error("input_failed",std::string(ControlName(c))+": "+reason));
            }
        }
        o.sprint=std::find(o.controls.begin(),o.controls.end(),Control::Sprint)!=o.controls.end();
        const auto id="world-hold-"+std::to_string(i.request_id);
        operations_[id]=std::move(o);
        return Pending(writer,sink,id);
    }
    if (command=="input.key") {
        const bool gamepad=args.value("device",std::string("keyboard"))=="gamepad";
        const auto code=KeyCode(args["key"],gamepad);
        if (!code) return Write(writer,sink,Error("invalid_arguments",std::string("Unknown ")+(gamepad?"pad button":"key")+" name; see the key description"));
        Operation o;o.kind=Kind::Key;o.started=now_();
        o.deadline=o.started+std::chrono::milliseconds(args.value("durationMs",static_cast<std::int64_t>(kKeyTap.count())));
        o.device=gamepad?KeyDevice::Gamepad:KeyDevice::Keyboard;o.idCode=*code;
        std::string reason;
        if (!world_.SendButton(o.device,o.idCode,true,0,reason)) return Write(writer,sink,Error("input_failed",reason));
        const auto id="world-key-"+std::to_string(i.request_id);
        operations_[id]=std::move(o);
        return Pending(writer,sink,id);
    }
    if (command=="player.travel") {
        if (args.contains("target")+args.contains("quest")+args.contains("position")!=1||(args.contains("objective")&&!args.contains("quest")))
            return Write(writer,sink,Error("invalid_arguments","Give one of target, quest (with an optional objective) or position"));
        if (Travelling()) return Write(writer,sink,Error("busy","The player already travels; fusionmcp.player.travel_stop ends it"));
        Operation o;o.kind=Kind::Travel;o.started=now_();o.deadline=o.started+std::chrono::milliseconds(args["timeoutMs"].get<std::int64_t>());
        o.radius=args.value("radius",kArriveRadius);o.travel.run=args.value("speed",std::string("run"))=="run";
        const auto player=world_.InspectRef(kPlayerRef);
        o.travel.space=player.space;o.travel.progressAt=player.position;o.travel.progressTime=o.started;
        if (args.contains("position")) {
            const auto& p=args["position"];
            o.travel.toPosition=true;o.travel.position={p["x"].get<float>(),p["y"].get<float>(),p["z"].get<float>()};
        } else if (args.contains("target")) {
            const auto ref=reference("target",nullptr);
            if (!ref) return Write(writer,sink,error);
            if (ref->formId==kPlayerRef) return Write(writer,sink,Error("invalid_arguments","The player is no destination"));
            o.target=ref->formId;
        } else {
            const auto quest=Quest(args,false,error);
            if (!quest) return Write(writer,sink,error);
            for (const auto& objective:quest->objectives) {
                if (args.contains("objective")?objective.index!=args["objective"].get<std::uint32_t>():!ObjectiveDisplayed(objective.state)) continue;
                if (const auto* target=ObjectiveDisplayed(objective.state)?BestTarget(objective,player.space):nullptr;target&&target->ref.formId!=kPlayerRef) {
                    o.target=target->ref.formId;o.base=quest->form.formId;o.travel.objective=objective.index;
                    break;
                }
            }
            if (!o.target) return Write(writer,sink,Error("no_objective_target","No displayed objective of the quest has a target to go to; see quest.state"));
        }
        const auto id="world-travel-"+std::to_string(i.request_id);
        operations_[id]=std::move(o);
        return Pending(writer,sink,id);
    }
    if (command=="player.travel_stop") {
        auto* travel=const_cast<Operation*>(Travelling());
        if (!travel) return Write(writer,sink,Error("not_travelling","The player does not travel"));
        travel->travel.stop=true;
        return Write(writer,sink,Success({{"stopping",true}}));
    }
    if (command=="wait.until") {
        Operation o;o.kind=Kind::Wait;o.started=now_();
        o.deadline=o.started+std::chrono::milliseconds(args.value("timeoutMs",static_cast<std::int64_t>(kDefaultWait.count())));
        o.condition=args["condition"].get<std::string>();
        const bool needsTarget=o.condition=="ref_3d"||o.condition=="in_combat"||o.condition=="not_in_combat"||o.condition=="dead"||o.condition=="near_player";
        const bool needsMenu=o.condition=="menu_open"||o.condition=="menu_closed";
        if (needsTarget) {
            const auto id=Target(args,"target",nullptr,error);
            if (!id) return Write(writer,sink,error);
            o.target=*id;
        }
        if (needsMenu) {
            if (!args.contains("menu")) return Write(writer,sink,Error("invalid_arguments","menu is required for "+o.condition));
            o.menu=args["menu"].get<std::string>();
        }
        if (o.condition.starts_with("quest_")||o.condition.starts_with("objective_")) {
            const auto quest=Quest(args,false,error);
            if (!quest) return Write(writer,sink,error);
            o.target=quest->form.formId;
            const char* key=o.condition=="quest_stage"?"stage":o.condition.starts_with("objective_")?"objective":nullptr;
            if (key) {
                if (!args.contains(key)) return Write(writer,sink,Error("invalid_arguments",std::string(key)+" is required for "+o.condition));
                o.number=args[key].get<std::uint32_t>();
                const bool known=o.condition=="quest_stage"
                    ?std::ranges::contains(quest->stagesDone,o.number)||std::ranges::contains(quest->stagesNotDone,o.number)
                    :std::ranges::contains(quest->objectives,o.number,&QuestObjectiveInfo::index);
                if (!known) return Write(writer,sink,Error("invalid_arguments",std::string("The quest has no such ")+key));
            }
        }
        if (o.condition=="near_player") o.radius=args.value("radius",500.0f);
        const auto id="world-wait-"+std::to_string(i.request_id);
        operations_[id]=std::move(o);
        return Pending(writer,sink,id);
    }
    if (command=="quest.state") {
        // Before the state is read, so a stage set meanwhile shows in both rather than in neither.
        const auto* log=world_.Quests();
        const auto seq=log?log->Last():0;
        const auto q=Quest(args,args.value("aliases",true),error);
        if (!q) return Write(writer,sink,error);
        auto result=ToJson(q->form);
        result["tracked"]=q->tracked;result["running"]=q->running;result["starting"]=q->starting;result["stopping"]=q->stopping;result["currentStage"]=q->currentStage;
        result["stagesDone"]=q->stagesDone;result["stagesNotDone"]=q->stagesNotDone;
        result["logSeq"]=log?Json(seq):Json();
        Json objectives=Json::array();
        const auto space=world_.InspectRef(kPlayerRef).space;
        for (const auto& o:q->objectives) {
            Json targets=Json::array();
            for (const auto& t:o.targets) targets.push_back({{"alias",Printable(t.alias)},{"ref",BriefRef(t.ref,space)},{"conditionsPass",t.conditionsPass},
                {"marker",BriefRef(t.marker,space)}});
            Json objective={{"index",o.index},{"state",ObjectiveState(o.state)},{"text",Printable(o.text)},{"targets",std::move(targets)}};
            if (const auto* problem=MarkerProblem(o)) objective["markerProblem"]=problem;
            objectives.push_back(std::move(objective));
        }
        result["objectives"]=std::move(objectives);
        if (!args.value("aliases",true)) return Write(writer,sink,Success(std::move(result)));
        Json aliases=Json::array();
        for (const auto& a:q->aliases) {
            Json alias={{"id",a.id},{"name",Printable(a.name)},{"type",Printable(a.type)},{"optional",a.optional},{"filled",a.filled}};
            if (a.location.found) alias["location"]=ToJson(a.location);
            for (std::size_t n=0;n<a.refs.size();++n) {
                const auto& r=a.refs[n];
                Json ref={{"refId",Hex(r.formId,8)},{"base",Printable(r.base.editorId.empty()?Hex(r.base.localId,6)+":"+r.base.plugin:r.base.editorId)},
                    {"name",Printable(r.name)},{"cell",Printable(r.cell)},{"enabled",r.enabled},{"has3D",r.has3D}};
                if (r.distanceToPlayer>=0) ref["distanceToPlayer"]=Round(r.distanceToPlayer);
                if (r.isActor) ref["dead"]=static_cast<bool>(a.dead[n]);
                alias["refs"].push_back(std::move(ref));
            }
            aliases.push_back(std::move(alias));
        }
        result["aliases"]=std::move(aliases);result["aliasesTruncated"]=q->aliasesTruncated;
        return Write(writer,sink,Success(std::move(result)));
    }
    if (command=="quest.log") {
        const auto* log=world_.Quests();
        if (!log) return Write(writer,sink,Error("unavailable","Quest events are not recorded"));
        std::optional<std::uint32_t> only;
        if (args.contains("quest")) {
            const auto quest=Quest(args,false,error);
            if (!quest) return Write(writer,sink,error);
            only=quest->form.formId;
        }
        const auto page=log->Read(args.value("since",std::uint64_t{0}),only,args.value("limit",std::size_t{200}));
        Json events=Json::array();
        for (const auto& e:page.events) {
            Json event={{"seq",e.seq},{"unixMs",e.unixMs},{"gameDays",Precise(e.gameDays)},{"kind",e.kind}};
            if (e.questId) {event["quest"]=Hex(e.questId,8);event["editorId"]=Printable(e.editorId);}
            if (e.stage>=0) {event["stage"]=e.stage;event["item"]=e.item;}
            events.push_back(std::move(event));
        }
        return Write(writer,sink,Success({{"events",std::move(events)},{"next",page.next},{"last",page.last},{"more",page.next<page.last},{"lost",page.lost}}));
    }
    if (command=="anim.variables") {
        const auto ref=reference("target",nullptr);
        if (!ref) return Write(writer,sink,error);
        std::vector<std::string> names;
        for (const auto& n:args["names"]) names.push_back(n.get<std::string>());
        std::string reason;
        const auto values=world_.GraphVariables(ref->formId,names,reason);
        if (!reason.empty()&&values.empty()) return Write(writer,sink,Error("graph_unavailable",reason));
        Json out=Json::object();
        for (const auto& v:values) {
            Json typed=Json::object();
            if (v.hasFloat) typed["float"]=v.asFloat;
            if (v.hasInt) typed["int"]=v.asInt;
            if (v.hasBool) typed["bool"]=v.asBool;
            out[Printable(v.name)]=typed.empty()?Json():std::move(typed);
        }
        return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},{"variables",std::move(out)}}));
    }
    if (command=="node.transform"||command=="node.children") {
        const auto ref=reference("target","player");
        if (!ref) return Write(writer,sink,error);
        if (!ref->has3D) return Write(writer,sink,Error("no_3d","The reference has no loaded 3D"));
        const auto perspective=args.value("perspective",std::string("3p"));
        const bool firstPerson=perspective=="1p";
        const auto name=args.value("node",std::string());
        std::string reason;
        if (command=="node.transform") {
            const auto n=world_.Node(ref->formId,firstPerson,name,reason);
            if (!n) return Write(writer,sink,Error("node_not_found",reason));
            return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},{"perspective",perspective},{"node",Printable(n->name)},
                {"type",Printable(n->type)},{"parent",n->parent.empty()?Json():Json(Printable(n->parent))},
                {"local",ToJson(n->local)},{"world",ToJson(n->world)},{"worldBound",Bound(n->boundCenter,n->boundRadius)},
                {"flags",Flags(n->flags)},{"appCulled",n->appCulled},{"ancestorCulled",n->ancestorCulled},{"matrixConvention",kMatrixConvention}}));
        }
        bool truncated=false;
        const auto nodes=world_.NodeChildren(ref->formId,firstPerson,name,args.value("depth",2u),args.value("limit",200u),truncated,reason);
        if (nodes.empty()) return Write(writer,sink,Error("node_not_found",reason));
        Json out=Json::array();
        for (const auto& n:nodes) out.push_back({{"depth",n.depth},{"name",Printable(n.name)},{"type",Printable(n.type)},
            {"flags",Flags(n.flags)},{"appCulled",n.appCulled},{"localTranslate",PreciseVec(n.localTranslate)},{"children",n.childCount}});
        return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},{"perspective",perspective},{"nodes",std::move(out)},{"truncated",truncated}}));
    }
    if (command=="anim.active_clips") {
        const auto ref=reference("target","player");
        if (!ref) return Write(writer,sink,error);
        bool truncated=false;std::string reason;
        const auto clips=world_.ActiveClips(ref->formId,args.value("limit",48u),truncated,reason);
        if (clips.empty()&&!reason.empty()) return Write(writer,sink,Error("graph_unavailable",reason));
        Json out=Json::array();
        for (const auto& c:clips) out.push_back({{"source",c.source},{"graphIndex",c.graphIndex},{"activeGraph",c.activeGraph},{"graph",Printable(c.graph)},
            {"node",Printable(c.node)},{"animation",Printable(c.animation)},{"behavior",c.behavior.empty()?Json():Json(Printable(c.behavior))},
            {"playbackSpeed",Precise(c.playbackSpeed)},{"localTime",c.hasControl?Json(Precise(c.localTime)):Json()},
            {"controlWeight",c.hasControl?Json(Precise(c.controlWeight)):Json()}});
        return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},{"clips",std::move(out)},{"truncated",truncated},
            {"note","localTime and controlWeight are the clip's hkaDefaultAnimationControl values; controlWeight is not the blend tree's resolved weight."}}));
    }
    if (command=="actor.equipped_weapon_3d") {
        const auto ref=reference("target","player");
        if (!ref) return Write(writer,sink,error);
        if (!ref->isActor) return Write(writer,sink,Error("not_an_actor","The reference is not an actor"));
        const auto view=[&](bool firstPerson) {
            const auto w=world_.EquippedWeapon3D(ref->formId,firstPerson);
            if (!w.biped) return Json();
            Json j={{"slot",w.slot>=0?Json(w.slot):Json()},{"weapon",w.slot>=0?Json(Hex(w.weaponFormId,8)):Json()},
                {"hasGraphManager",w.hasGraphManager},{"loaded",w.loaded},{"attached",w.attached}};
            if (!w.loaded) return j;
            j["node"]=Printable(w.name);j["type"]=Printable(w.type);
            j["parent"]=w.parent.empty()?Json():Json(Printable(w.parent));
            j["world"]=ToJson(w.world);j["worldBound"]=Bound(w.boundCenter,w.boundRadius);
            j["appCulled"]=w.appCulled;j["ancestorCulled"]=w.ancestorCulled;
            return j;
        };
        return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},{"firstPerson",view(true)},{"thirdPerson",view(false)},
            {"matrixConvention",kMatrixConvention}}));
    }
    if (command=="actor.weapon_cull_state") {
        const auto ref=reference("target","player");
        if (!ref) return Write(writer,sink,error);
        if (!ref->isActor) return Write(writer,sink,Error("not_an_actor","The reference is not an actor"));
        std::string reason;
        const auto s=world_.WeaponCull(ref->formId,reason);
        if (!s) return Write(writer,sink,Error("unavailable",reason));
        static constexpr const char* kWeaponStates[]={"sheathed","want_to_draw","drawing","drawn","want_to_sheathe","sheathing"};
        Json counter=Json();
        if (s->middleHigh) counter={{"raw",s->cullCounter},{"animation",(s->cullCounter&1)!=0},{"switch",(s->cullCounter&2)!=0},
            {"counter",s->cullCounter>>2},{"culled",s->cullCounter!=0}};
        const auto nodeCull=[&](bool firstPerson,const char* name) {
            std::string missing;
            const auto n=ref->has3D?world_.Node(ref->formId,firstPerson,name,missing):std::nullopt;
            return n?Json{{"appCulled",n->appCulled},{"ancestorCulled",n->ancestorCulled}}:Json();
        };
        const auto part=[&](bool firstPerson) {
            const auto w=world_.EquippedWeapon3D(ref->formId,firstPerson);
            if (!w.biped) return Json();
            return Json{{"slot",w.slot>=0?Json(w.slot):Json()},{"loaded",w.loaded},{"hasGraphManager",w.hasGraphManager}};
        };
        Json nodes=Json::object();
        for (const bool firstPerson:{true,false}) {
            const auto* key=firstPerson?"firstPerson":"thirdPerson";
            nodes[key]={{"Weapon",nodeCull(firstPerson,"Weapon")},{"RArm_Hand",nodeCull(firstPerson,"RArm_Hand")}};
        }
        return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},
            {"weaponState",s->weaponState<6?Json(kWeaponStates[s->weaponState]):Json(s->weaponState)},{"weaponStateRaw",s->weaponState},
            {"gunState",s->gunState},{"weaponCullCounter",std::move(counter)},
            {"process",s->process?Json{{"weaponSubgraphFinishedLoading",s->subgraphLoaded},{"currentlyLoadingWeaponSet",s->loadingWeaponSet},
                {"itemEquipQueued",s->itemEquipQueued}}:Json()},
            {"nodes",std::move(nodes)},{"weaponPart",{{"firstPerson",part(true)},{"thirdPerson",part(false)}}}}));
    }
    if (command=="pipboy.state") {
        std::string reason;
        const auto p=world_.Pipboy(reason);
        if (!p) return Write(writer,sink,Error("unavailable",reason));
        constexpr std::uint32_t kMainFour=0x100;
        std::string inputReason;
        Json input={{"error",nullptr}};
        if (const auto in=world_.InputEnable(inputReason)) {
            Json layers=Json::array();
            for (const auto& l:in->disabling) layers.push_back({{"index",l.index},{"name",Printable(l.name)},
                {"userEvents",Hex(l.userEvents,8)},{"otherEvents",Hex(l.otherEvents,8)}});
            input={{"userEvents",Hex(in->userEvents,8)},{"otherEvents",Hex(in->otherEvents,8)},
                {"pipboyEnabled",(in->userEvents&kMainFour)!=0},{"disablingLayers",std::move(layers)}};
        } else input["error"]=inputReason;
        std::string hudReason;
        Json hud={{"error",nullptr}};
        if (const auto h=world_.HudModeStack(hudReason)) {
            Json modes=Json::array();
            for (const auto& m:h->modes) modes.push_back(Printable(m));
            hud={{"modes",std::move(modes)},{"pipboyMenu",h->pipboyMenu?Json(Hex64(h->pipboyMenu)):Json()},{"pipboyMenuRefs",h->pipboyMenuRefs}};
        } else hud["error"]=hudReason;
        return Write(writer,sink,Success({{"active",p->active},{"input",std::move(input)},{"hudModes",std::move(hud)},{"opening",p->opening},{"closing",p->closing},{"raising",p->raising},
            {"menuCloseQueued",p->menuCloseQueued},{"examineMode",p->examineMode},{"menuToOpen",Printable(p->menuToOpen)},
            {"openAnimEvent",Printable(p->openAnimEvent)},{"closeAnimEvent",Printable(p->closeAnimEvent)},
            {"loweringReason",p->loweringReason},{"itemAnimOnClose",p->itemAnimOnClose.found?ToJson(p->itemAnimOnClose):Json()}}));
    }
    if (command=="anim.subgraphs") {
        const auto ref=reference("target","player");
        if (!ref) return Write(writer,sink,error);
        std::string reason;
        const auto all=world_.Subgraphs(reason);
        if (all.empty()&&!reason.empty()) return Write(writer,sink,Error("unavailable",reason));
        const bool pendingOnly=args.value("pendingOnly",false);
        Json entries=Json::array();
        std::size_t pending=0;
        for (const auto& s:all) {
            pending+=!s.finished;
            if (pendingOnly&&s.finished) continue;
            Json files=Json::array();
            for (const auto& f:s.behaviorFiles) files.push_back(Printable(f));
            entries.push_back({{"handle",Hex64(s.handle)},{"identifier",Hex64(s.identifier)},{"graph",Printable(s.graph)},
                {"finished",s.finished},{"foundFilenames",s.foundFilenames},{"useCount",s.useCount},{"slotId",s.slotId},
                {"taskState",s.taskState},{"queuedState",s.queuedState},{"behaviorFiles",std::move(files)},
                {"behaviorFileCount",s.behaviorFileCount},{"animationPathCount",s.animationPathCount}});
        }
        std::string graphReason;
        Json graphs=Json::array();
        for (const auto& g:world_.GraphSwapData(ref->formId,graphReason)) {
            Json slots=Json::array();
            for (const auto& slot:g.slots) {
                const auto it=std::find_if(all.begin(),all.end(),[&](const SubgraphLoad& s){return s.handle==slot.handle;});
                const bool inMap=it!=all.end();
                slots.push_back({{"handle",Hex64(slot.handle)},{"linked",slot.loaded},{"useCount",slot.useCount},
                    {"waitingForRemove",slot.waitingForRemove},{"inMap",inMap},{"finished",inMap?Json(it->finished):Json()},
                    {"graph",inMap?Json(Printable(it->graph)):Json()}});
            }
            graphs.push_back({{"source",g.source},{"graphIndex",g.graphIndex},{"activeGraph",g.activeGraph},{"graph",Printable(g.graph)},
                {"slots",std::move(slots)}});
        }
        return Write(writer,sink,Success({{"refId",Hex(ref->formId,8)},{"entries",all.size()},{"pending",pending},
            {"idPool",kSubgraphIdPool},{"subgraphs",std::move(entries)},{"graphs",std::move(graphs)},
            {"graphError",graphReason.empty()?Json():Json(graphReason)}}));
    }
    if (command=="anim.watch") {
        const auto ref=reference("target",nullptr);
        if (!ref) return Write(writer,sink,error);
        Operation o;o.kind=Kind::Watch;o.started=now_();o.target=ref->formId;
        o.deadline=o.started+std::chrono::milliseconds(args["durationMs"].get<std::int64_t>());
        o.contains=Lower(args.value("contains",std::string()));
        o.watchId=nextWatch_++;
        std::string reason;
        if (!world_.StartAnimWatch(o.watchId,o.target,reason)) return Write(writer,sink,Error("graph_unavailable",reason));
        const auto id="world-watch-"+std::to_string(i.request_id);
        operations_[id]=std::move(o);
        return Pending(writer,sink,id);
    }
    return std::nullopt;
}

bool WorldCommands::ConditionMet(Operation& o,std::string& observed) {
    if (o.condition=="world_ready") {
        const auto s=game_.SampleReadiness();
        observed=s.sampled?(s.loadingMenuOpen?"loading menu open":s.mainMenuOpen?"main menu open":!s.parentCellAttached?"cell not attached":!s.player3DLoaded?"player 3D not loaded":"ready"):"unsampled";
        return s.sampled&&!s.loadingMenuOpen&&!s.mainMenuOpen&&s.playerPresent&&s.parentCellAttached&&s.player3DLoaded;
    }
    if (o.condition=="menu_open"||o.condition=="menu_closed") {
        const auto menus=world_.OpenMenus();
        const bool open=std::any_of(menus.begin(),menus.end(),[&](const std::string& m){return Lower(m)==Lower(o.menu);});
        observed=open?"open":"closed";
        return open==(o.condition=="menu_open");
    }
    if (o.condition=="messagebox_open"||o.condition=="messagebox_closed") {
        const bool open=world_.ReadMessageBox().open;
        observed=open?"open":"closed";
        return open==(o.condition=="messagebox_open");
    }
    if (o.condition=="dialogue_choice") {
        const auto d=world_.Dialogue();
        observed=!d.open?"no dialogue":d.awaitingChoice?"choice expected by "+Printable(d.speaker):"dialogue open, no choice expected";
        return d.open&&d.awaitingChoice;
    }
    if (o.condition.starts_with("quest_")||o.condition.starts_with("objective_")) {
        const auto q=world_.Quest(o.target,false);
        if (!q) {observed="quest not loaded";return false;}
        if (o.condition=="quest_running"||o.condition=="quest_stopped") {
            observed=q->running?"running":q->starting?"starting":q->stopping?"stopping":"stopped";
            return o.condition=="quest_running"?q->running:!q->running&&!q->starting&&!q->stopping;
        }
        observed=std::string(q->running?"running":"stopped")+", current stage "+std::to_string(q->currentStage);
        if (o.condition=="quest_stage") return std::ranges::contains(q->stagesDone,o.number);
        const auto it=std::ranges::find(q->objectives,o.number,&QuestObjectiveInfo::index);
        if (it==q->objectives.end()) return false;
        observed+=std::string(", objective ")+ObjectiveState(it->state);
        return o.condition=="objective_completed"?ObjectiveCompleted(it->state):it->state==1||it->state==3||it->state==5;
    }
    const auto ref=world_.InspectRef(o.target);
    if (!ref.found) {observed="reference not loaded";return false;}
    if (o.condition=="ref_3d") {observed=ref.has3D?"3D loaded":"no 3D";return ref.has3D;}
    if (o.condition=="near_player") {
        observed="distance "+std::to_string(static_cast<int>(ref.distanceToPlayer));
        return ref.distanceToPlayer>=0&&ref.distanceToPlayer<=o.radius;
    }
    if (!ref.isActor) {observed="not an actor";return false;}
    const auto actor=world_.InspectActor(o.target,0);
    if (o.condition=="dead") {observed=actor.dead?"dead":"alive";return actor.dead;}
    observed=actor.inCombat?"in combat":"not in combat";
    return actor.inCombat==(o.condition=="in_combat");
}

const WorldCommands::Operation* WorldCommands::Travelling() const {
    for (const auto& [id,o]:operations_) if (o.kind==Kind::Travel) return &o;
    return nullptr;
}

std::optional<Json> WorldCommands::TravelStep(Operation& o,RequestTime now) {
    auto& t=o.travel;
    const auto player=world_.InspectRef(kPlayerRef);
    RefInfo destination,marker;
    bool objectiveLost=false;
    if (!t.toPosition) destination=world_.InspectRef(o.target);
    if (t.objective) {
        const auto quest=world_.Quest(o.base,false);
        objectiveLost=true;
        if (quest) for (const auto& objective:quest->objectives) if (objective.index==*t.objective&&ObjectiveDisplayed(objective.state))
            for (const auto& target:objective.targets) if (target.ref.found&&target.ref.formId==o.target&&target.conditionsPass) {
                objectiveLost=false;marker=target.marker;
            }
    }
    const auto goalAt=t.toPosition?t.position:destination.position;
    const bool here=t.toPosition||(destination.space&&destination.space==player.space);
    const auto left=Distance(player.position,goalAt);
    const auto report=[&](const std::string& reason,const std::string& detail=std::string())->std::optional<Json> {
        Json doors=Json::array();
        for (const auto& used:t.doors) doors.push_back({{"refId",used.door.found?Json(Hex(used.door.formId,8)):Json()},{"name",Printable(used.door.name)},
            {"from",used.from},{"to",used.to}});
        Json to=t.toPosition?Json{{"position",ToJson(t.position)}}:Json{{"refId",Hex(o.target,8)},{"name",Printable(destination.name)},{"in",Place(destination)}};
        if (t.objective) {to["quest"]=Hex(o.base,8);to["objective"]=*t.objective;}
        return Success({{"arrived",reason=="arrived"},{"reason",reason},{"message",TravelReason(reason)},{"detail",detail.empty()?Json():Json(Printable(detail))},
            {"destination",std::move(to)},{"position",ToJson(player.position)},{"cell",Printable(player.cell)},{"worldspace",Printable(player.worldspace)},
            {"distanceLeft",here?Json(Round(left)):Json()},{"doors",std::move(doors)},{"elapsedMs",Ms(o.started,now)}});
    };
    if (t.stop) return report("cancelled");
    const auto ready=game_.SampleReadiness();
    if (!ready.sampled||ready.loadingMenuOpen||!ready.playerPresent||!ready.parentCellAttached||!ready.player3DLoaded) {
        // A load is no standstill, and the engine forgets the path in it.
        t.goal.reset();t.progressTime=now;
        return now>=o.deadline?report("timeout"):std::nullopt;
    }
    const auto s=world_.Travel();
    if (s.dead) return report("dead");
    if (player.space!=t.space) {
        // A position lies in the space it was given in.
        t.doors.push_back({t.door,t.from,Place(player)});
        if (t.toPosition) return report("destination_lost","The player left the space of the position");
        t.space=player.space;t.door={};t.ownRoute=false;t.goal.reset();t.doorUsedAt.reset();t.progressTime=now;t.progressAt=player.position;
    }
    if (s.inCombat) return report("combat");
    if (world_.Dialogue().open) return report("dialogue");
    if (!s.menu.empty()) return report("menu",s.menu);
    if (!t.toPosition&&(!destination.found||destination.deleted)) return report("destination_lost");
    if (objectiveLost) return report("objective_changed");
    if (now>=o.deadline) return report("timeout");
    if (lastRequest_&&now-std::max(o.started,lastRequest_())>=kClientGone) return report("client_gone");
    if (t.doorUsedAt) return now-*t.doorUsedAt>=kDoorOpens?report("door_failed"):std::nullopt;
    if (s.occupied.empty()) t.occupiedSince.reset();
    else {
        // On the way a short loss of the controls is no scene.
        if (!t.occupiedSince) t.occupiedSince=now;
        if ((!t.goal&&t.doors.empty())||now-*t.occupiedSince>=kOccupied) return report("occupied",s.occupied);
        if (!t.goal||!s.driven) return std::nullopt;
    }

    const bool settled=t.goal&&s.driven&&now-t.droveAt>=kPathSettles;
    const bool ended=settled&&(s.complete||s.failed)&&!s.pathing;
    // The engine reports a path to a terminal on a desk as short or failed at its very end, with the player in front of it: within reach
    // that is an arrival, further off a wall can lie between.
    const bool whole=!s.failed&&!s.incomplete;
    if (here&&left<=o.radius&&ended&&(whole||left<=kReach||(!s.failed&&!t.toPosition&&world_.InSight(o.target))))
        return report("arrived",whole?"":"The path ended just short of the destination");
    if (s.lockedDoor.found) return report("locked_door",s.lockedDoor.name+" "+Hex(s.lockedDoor.formId,8));
    t.from=Place(player);
    if (!here) {
        // The marker's door for a quest target, else the one the engine's path to the destination goes through.
        if (marker.found&&marker.formId!=o.target&&!t.ownRoute) t.door=marker;
        else if (!t.door.found) t.door=s.nextDoor;
        if (t.door.found) t.door=world_.InspectRef(t.door.formId);
        const bool onPath=t.door.found&&s.nextDoor.formId==t.door.formId;
        if (t.door.found&&t.door.space==player.space&&(settled||onPath)&&!s.failed&&t.door.distanceToPlayer<=(ended?kDoorReach:kDoorReach/2)&&
            world_.InSight(t.door.formId)) {
            std::string refused;
            if (!world_.UseDoor(t.door.formId,refused))
                return report(refused=="locked"?"locked_door":"door_failed",t.door.name+" "+Hex(t.door.formId,8)+(refused=="locked"?"":": "+refused));
            t.goal.reset();t.doorUsedAt=now;
            return std::nullopt;
        }
    }
    // The marker's route can be older than the doors: one try without it.
    if (ended&&!here&&!t.ownRoute&&t.goal->ref!=o.target) {t.ownRoute=true;t.door={};t.goal.reset();}
    TravelGoal want{t.toPosition?0u:!here&&!t.ownRoute&&t.door.found?t.door.formId:o.target,t.position,t.run};
    const auto wantAt=want.ref?world_.InspectRef(want.ref).position:t.position;
    if (!t.goal||!s.driven||t.goal->ref!=want.ref||Distance(wantAt,t.goalAt)>=kGoalMoved) {
        std::string refused;
        if (!world_.DrivePlayer(want,refused)) return report("no_path",refused);
        t.goal=want;t.goalAt=wantAt;t.droveAt=now;
        return std::nullopt;
    }
    if (Distance(player.position,t.progressAt)>=kProgress) t.moved=true;
    if (ended) return report("no_path",t.moved?"":"The player never got moving: every way is locked or closed, or he stands off the game's path network: then step onto open ground and travel again");
    if (Distance(player.position,t.progressAt)>=kProgress) {t.progressAt=player.position;t.progressTime=now;}
    else if (now-t.progressTime>=kStuckAfter) return report("stuck");
    return std::nullopt;
}

void WorldCommands::Finish(Operation& o) {
    std::string ignored;
    if (o.kind==Kind::Travel) world_.ReleasePlayer();
    if (o.kind==Kind::Hold) for (const auto c:o.controls) world_.SetControl(c,false,ignored);
    if (o.kind==Kind::Key) world_.SendButton(o.device,o.idCode,false,Seconds(o.started,now_()),ignored);
    if (o.kind==Kind::Watch&&o.watchId) {world_.StopAnimWatch(o.watchId);o.watchId=0;}
}

std::optional<FUSIONMCP_Status> WorldCommands::Poll(const std::string& operation,FUSIONMCP_WriteFn writer,void* sink) {
    const auto it=operations_.find(operation);
    if (it==operations_.end()) return std::nullopt;
    auto& o=it->second;
    const auto now=now_();
    ++o.polls;
    const auto done=[&](const Json& envelope) {
        Finish(o);
        const auto status=Write(writer,sink,envelope);
        operations_.erase(it);
        return status;
    };
    switch (o.kind) {
    case Kind::Hold: {
        if (o.sprint) {
            const auto p=world_.InspectRef(kPlayerRef).position;
            o.speed.Add(now,p.x,p.y);
            o.sprinted|=world_.PlayerSprinting();
        }
        if (now<o.deadline) return FUSIONMCP_PENDING;
        Json controls=Json::array();
        for (const auto c:o.controls) controls.push_back(ControlName(c));
        Json result={{"controls",std::move(controls)},{"heldMs",Ms(o.started,now)},{"released",true},
            {"note","Input was delivered to the engine; whether the player moved or acted is not verified."}};
        if (o.sprint) {
            result["sprinted"]=o.sprinted;
            result["topSpeedMps"]=Round(o.speed.Top()/kUnitsPerMetre);
            result["note"]=o.sprinted?"The engine reported a sprint. topSpeedMps is from distance covered over 0.5 s (the whole hold when shorter)."
                :"The player did NOT sprint: the engine needs forward movement input, action points, and no attack or overencumbrance.";
        }
        return done(Success(std::move(result)));
    }
    case Kind::Key: {
        if (now<o.deadline) {
            std::string ignored;
            world_.SendButton(o.device,o.idCode,true,Seconds(o.started,now),ignored);
            return FUSIONMCP_PENDING;
        }
        return done(Success({{"device",o.device==KeyDevice::Gamepad?"gamepad":"keyboard"},{"idCode",Hex(o.idCode,4)},
            {"heldMs",Ms(o.started,now)},{"released",true},
            {"note","Pressed and released through the engine input queue; whether a menu or control acted is not verified."}}));
    }
    case Kind::Wait: {
        std::string observed;
        if (ConditionMet(o,observed)) {
            if (++o.stable>=kStableSamples) return done(Success({{"condition",o.condition},{"met",true},{"observed",observed},
                {"elapsedMs",Ms(o.started,now)},{"samples",o.polls}}));
        } else o.stable=0;
        if (now>=o.deadline) return done(Error("timeout","Condition "+o.condition+" not met before timeoutMs; last observed: "+observed));
        return FUSIONMCP_PENDING;
    }
    case Kind::Spawn: {
        std::vector<RefInfo> placed;
        for (const auto& r:world_.Nearby(o.target,o.radius,"any",kSpawnScanLimit))
            if (r.base.formId==o.base&&!o.before.contains(r.formId)) placed.push_back(r);
        const bool complete=placed.size()>=o.count;
        if (complete&&++o.stable<kStableSamples) return FUSIONMCP_PENDING;
        if (!complete&&now<o.deadline) {o.stable=0;return FUSIONMCP_PENDING;}
        if (placed.empty()) return done(Error("spawn_failed","No new reference of the base form appeared near the anchor"));
        Json refs=Json::array();
        for (const auto& r:placed) refs.push_back(ToJson(r));
        return done(Success({{"base",Hex(o.base,8)},{"anchor",Hex(o.target,8)},{"requested",o.count},{"references",std::move(refs)},
            {"complete",complete},{"note","Placed by the engine's PlaceAtMe and found as new references of the base near the anchor."}}));
    }
    case Kind::Travel: {
        const auto report=TravelStep(o,now);
        return report?done(*report):FUSIONMCP_PENDING;
    }
    case Kind::Watch: {
        for (auto& e:world_.DrainAnimWatch(o.watchId)) {
            if (!o.contains.empty()&&Lower(e.tag).find(o.contains)==std::string::npos) continue;
            if (o.events.size()>=kMaxAnimEvents) {++o.dropped;continue;}
            o.events.push_back(std::move(e));
        }
        if (now<o.deadline) return FUSIONMCP_PENDING;
        Json events=Json::array();
        for (const auto& e:o.events) events.push_back({{"ms",e.ms},{"tag",Printable(e.tag)},{"payload",Printable(e.payload)}});
        return done(Success({{"refId",Hex(o.target,8)},{"durationMs",Ms(o.started,now)},{"events",std::move(events)},{"dropped",o.dropped}}));
    }
    }
    return FUSIONMCP_INTERNAL_FAILURE;
}

bool WorldCommands::Cancel(const std::string& operation) {
    const auto it=operations_.find(operation);
    if (it==operations_.end()) return false;
    Finish(it->second);
    operations_.erase(it);
    return true;
}
}
