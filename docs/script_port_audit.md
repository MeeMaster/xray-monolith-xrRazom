# Script Port Audit — STogether → xrRazom

Gap analysis of Lua scripts present in
`C:\Users\riabk\Desktop\prison\Enemy mod\gamedata\scripts\` vs the equivalents that
exist in `xrRazom/gamedata/scripts/`. Goal: identify what still needs porting before
Phase 2 engine work begins, so we don't write C++ bindings for a Lua layer that
silently crashes on first boot.

Produced 2026-04-17 from AT2.0 Build 16.

**Status (2026-04-17):** all four gaps identified below are now resolved. See the
[Resolution](#resolution) section at the bottom for the final mapping.

See also [unported_scripts.md](unported_scripts.md) for the catalog of files that
are intentionally **not** ported (task content, ecosystem helpers, Russian-locale
utilities, etc.).

---

## Port status of STogether core MP scripts (all touch the closed-source DLL API)

| STogether file | xrRazom equivalent | Status |
| --- | --- | --- |
| `MPMain_STOGETHER.script` | `xrr_core.script` | ✅ ported |
| `MPCallbacks_STOGETHER.script` | `xrr_callbacks.script` | ✅ ported |
| `MPMain_Client_STOGETHER.script` | `xrr_patch_client.script` | ✅ ported |
| `MPMain_Server_STOGETHER.script` | `xrr_patch_server.script` | ✅ ported |
| `MPMain_GamePatches_STOGETHER.script` | `xrr_patch_game.script` | ✅ ported |
| `MPMain_QuestPatches_STOGETHER.script` | `xrr_patch_quests.script` | ✅ ported |
| `MClientCall_STOGETHER.script` | `xrr_net_client.script` | ✅ ported |
| `MServerCall_STOGETHER.script` | `xrr_net_server.script` | ✅ ported |
| `MChatbox_STOGETHER.script` | `xrr_chat.script` | ✅ ported |
| `MBindStalker_STOGETHER.script` | `xrr_binder_player.script` | ✅ ported |
| `SpotsSync.script` | `xrr_pda_sync.script` | ✅ ported |
| `radmp_multiplayer_mcm.script` | `xrr_mcm.script` | ✅ ported |

Core MP layer is fully mapped. No missing 1:1 ports in this category.

---

## Gaps — scripts that touch the STogether API but are NOT ported

### 🔴 Hard blocker — runtime error on first boot

**`tasks_delivery.script`** (283 lines, 3 MP-API hits)

Referenced from [xrr_patch_quests.script:171](../gamedata/scripts/xrr_patch_quests.script#L171):

```lua
if realtbl and tasks_delivery.is_delivery_task(task_id) then
```

Module doesn't exist in xrRazom — any code path that hits this branch throws
`attempt to index global 'tasks_delivery' (a nil value)`.

STogether's file uses:

- `GameManager:GetMySNETID()` — owner-routing
- `GameManager:OnICustomScriptAction(cmd, true, owner_id)` — targeted RPC to task
  owner

**Action:** port to `xrr_tasks_delivery.script` (or merge into
`xrr_patch_quests.script`) using typed RPC instead of the string-eval path.

### 🟡 Soft blocker — features silently missing

**`tasks_defense.script`** (571 lines, 2 MP-API hits)

Two `OnICustomScriptAction` broadcasts on task completion:

```lua
SteamGameManager():OnICustomScriptAction("tasks_defense.barrier_defense_monolith_complete(db.actor, db.actor)", false)
SteamGameManager():OnICustomScriptAction("tasks_defense.barrier_defense_zombie_complete(db.actor, db.actor)", false)
```

xrRazom currently handles this **partially** — `xrr_patch_quests.script` lines
688–691 block the underlying `barrier_defense_*` info_portions so they don't leak
across the network. But the positive-path broadcast (mark task complete on all
clients) is not replaced. Clients will see "mission failed" equivalents if the
host completes but no completion propagates.

**Action:** port as `xrr_tasks_defense.script` with typed RPC dispatch, or add the
two `barrier_defense_*_complete` handlers into the existing `xrr_patch_quests.script`.

**`tasks_agent_rescue.script`** (569 lines, 3 MP-API hits)

```lua
GameManager:OnICustomScriptAction("MPMain_GamePatches_STOGETHER", "remote_sync_npc_state",
                                  '"' .. npc:id() .. "," .. var.giver_comm .. '"', false)
GameManager:OnEntitySpawned(se_npc, 0)   -- netid 0 = broadcast
```

Full quest module not ported. Uses string-eval RPC + entity broadcast.

**Action:** port as `xrr_tasks_agent_rescue.script` using typed RPC
(`ENTITY_SPAWNED` from [protocol_spec.md](protocol_spec.md#message-type-table) already
covers the broadcast case).

### 🟢 Cosmetic — no functional impact

**`ui_main_menu.script`** (384 lines, 1 MP-API hit)

Single call to `GameManager:GetOurWebsite(url)` opening Discord / Boosty links in
the main menu. `GetOurWebsite` is on our Discovered-API list in
[re_findings.md](re_findings.md#additional-methods-on-steamgamemanager) — not in the
inventory we plan to implement.

**Action:** either reimplement with a plain Windows shell-open call on our side,
or drop the feature. Low priority. Decision point before Phase 3 (script cleanup).

---

## Scripts without MP-API usage that aren't ported

### Task definitions — 16 files, all zero MP-API hits

`tasks_anomaly_scanner`, `tasks_assault`, `tasks_bounty`, `tasks_chimera_scan`,
`tasks_clear_map`, `tasks_dominance`, `tasks_fate`, `tasks_fetch`, `tasks_guide`,
`tasks_measure`, `tasks_multifetch`, `tasks_pump_station_defense`,
`tasks_recover_item_on_corpse`, `tasks_recover_mutant_data`, `tasks_stash`,
`tasks_veh_destroy`.

These are pure Anomaly task definitions added by STogether. They don't call the
closed DLL API — they're just new quest content that happens to be shipped with
the mod. They should work standalone if copied into `xrRazom/gamedata/scripts/`
unchanged.

**Decision needed (before Phase 3):** does xrRazom intend to ship the STogether
task content as-is, reimplement with different mechanics, or skip and provide a
smaller quest set? Consult with the product side.

**Action if "ship as-is":** copy all 16 files into `xrRazom/gamedata/scripts/`
verbatim. They don't need renaming or MP adaptation.

### Utility / MCM ecosystem — likely not needed

| File | Purpose | Decision |
| --- | --- | --- |
| `dph_mcm_save_storage.script` | Persistent storage helper for MCM | skip unless MCM port surfaces a dependency |
| `item_tent.script` | Tent item behavior | audit — may be content, may be code |
| `mcm_log.script` | MCM logging helper | skip |
| `modxml_mcm_rus.script` | MCM Russian localization | skip (xrRazom is Ukrainian) |
| `rf_client.script` | Unknown ("rf" prefix) | audit — 43 lines, quick read |
| `ui_mcm.script` | Standard Anomaly MCM framework | should already be in vanilla Anomaly — skip unless STogether patched it |

Not part of the MP layer. Handle during Phase 3 cleanup or on demand.

---

## Recommended Phase-2 preflight

Before any C++ bindings are written, do two things:

1. **Fix the `tasks_delivery` runtime error.** Either stub it (create
   `xrr_tasks_delivery.script` with a no-op `is_delivery_task` that returns
   `false`) or port the file properly. This is a hard blocker for boot.
2. **Port `tasks_defense` and `tasks_agent_rescue`** or explicitly decide to
   drop those quests. Current state ships broken versions of those quests, which
   will surface as bug reports the moment players hit those missions.

`ui_main_menu.script` (Discord/Boosty links) and the 16 task-content scripts are
product decisions, not technical blockers. File them under Phase 3.

---

## Verification procedure

When the above is addressed, re-run the audit with:

```bash
cd "/c/Users/riabk/Desktop/prison/Enemy mod/gamedata/scripts/"
for f in *.script; do
    hits=$(grep -c -E "(SteamGameManager|SteamServer|SteamClient|PlayerManager|OnICustomScriptAction|OnEntitySpawned|GetMySNETID|BlockInfoPortion|OnIGetTask|OnForcedTaskState|OnQuestSpawner|SyncTaskWith|HasItem)" "$f")
    if [ "$hits" != "0" ]; then
        base=$(basename "$f" .script)
        xrr_candidates=$(ls "/c/Users/riabk/Desktop/prison/xrRazom/gamedata/scripts/" 2>/dev/null | grep -i "$(echo $base | sed 's/_STOGETHER//')" || echo "MISSING")
        printf "%-45s %2d hits -> %s\n" "$f" "$hits" "$xrr_candidates"
    fi
done
```

Should produce zero `MISSING` entries for any file where `hits > 0`.

---

## Resolution

All four gaps identified in this audit were addressed on 2026-04-17. New mapping:

| STogether file | xrRazom file | Notes |
| --- | --- | --- |
| `tasks_delivery.script` | `xrr_tasks_delivery.script` | Full port. `xrr_patch_quests.script:171` updated to reference the new module name. |
| `tasks_defense.script` | `xrr_tasks_defense.script` | Full port. `OnICustomScriptAction` RPC targets rewritten from `tasks_defense.*` to `xrr_tasks_defense.*` so both host and client dispatch to the new module. |
| `tasks_agent_rescue.script` | `xrr_tasks_agent_rescue.script` | Full port. STogether's `remote_sync_npc_state` RPC was removed — its target function never existed in either codebase (silent no-op bug). Replaced with a TODO pointing to the Phase-2 typed-RPC rewrite. |
| `ui_main_menu.script` | `ui_main_menu.script` (same filename — overrides vanilla) | Port with social-link callbacks (`btn_adst`, `btn_adst2`) and the `GetOurWebsite` DLL call removed. |

Re-running the verification shell script at this point should produce zero
`MISSING` entries.

### Known carry-forward items

Not blockers for Phase 2, but worth remembering:

- The dropped `remote_sync_npc_state` RPC means rescued spies still appear hostile
  to non-host clients (same bug STogether ships). Will be fixed in Phase 2 when
  the typed-RPC layer lands — either add a targeted `SET_NPC_RELATION` message
  type to `protocol_spec.md`, or make the companion transition use the existing
  `SyncTaskWith` channel.
- The 16 task-content files and other ecosystem scripts remain intentionally
  unported — see [unported_scripts.md](unported_scripts.md) for the full catalog
  and per-file rationale.
