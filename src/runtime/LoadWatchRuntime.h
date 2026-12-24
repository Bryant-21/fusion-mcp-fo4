#pragma once
// Project-owned GPL-3.0 code. Wires core/LoadWatch to the engine: TESEquipEvent, the player and Pip-Boy graph
// event hooks and a game-thread ticker. Logs into FusionMCP.log whether or not the MCP transport is enabled.

namespace fusionmcp::runtime {
class NativeWorldServices;
// Game owner, kGameDataReady; starts once.
void StartLoadWatch(NativeWorldServices& world);
// Game owner, kPostLoadGame.
void LoadWatchGameLoaded();
}
