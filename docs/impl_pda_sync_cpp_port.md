# PDA Sync — C++ Port

> Status: **complete** (2026-05-01). All four spot families ported; `xrr_pda_sync.script` deleted.
> Shipped across commits `b3afdad6` (skeleton) → `7bf32e1f` (sterrain) → `7016ba4f` (role markers) → `61381ee8` (faction + render) → stash + cleanup (this branch).

## Why we ported

PDA-sync logic was an 888-line Lua module (`xrr_pda_sync.script`) that:

1. Exposed filter rules, dedup, gating, render decisions in plaintext at runtime — closed-source-sensitive.
2. Hit two of the four [Lua-first → C++ promotion criteria](../../../C:/Users/riabk/.claude/projects/c--Users-riabk-Desktop-prison-xray-monolith-xrRazom/memory/feedback_lua_first_lifecycle.md):
   - Criterion 1: closed-source surface ✓
   - Criterion 3: stable test surface (PDA sync feature is settled) ✓
3. Shared patterns with upcoming work (info-portion peer→host runtime sync, quest event forwarding).

## Scope: bidirectional spots, info portions stay separate

Decided sync direction (option A from the discussion):

- **Spot deltas — bidirectional.** Peer↔host. PDA marker UX is symmetric; both PDAs show the same world state.
- **Info portion deltas — out of scope here.** Separate workstream after the port lands. Today we have host→peer at-join (`JOIN_INFO_PORTIONS`) and host→peer runtime (`rpc_info_portion`); peer→host runtime is missing and will be added on its own pattern.
- **Quest event forwarding — much later.** Depends on info-portion peer→host. Out of scope.

User's long-term vision: full coop, peer can accept/progress/complete quests. Faction-divergence weirdness accepted as future-debugging territory. PDA sync doesn't entangle with this — spots are visual world state, faction-independent.

## Engine hook point

The four luabind wrappers in [level_script.cpp:403-477](../src/xrGame/level_script.cpp#L403):

| Lua entry | C++ wrapper | CMapManager call |
|---|---|---|
| `level.map_add_object_spot(id, type, text)` | `map_add_object_spot` | `AddMapLocation(type, id)` + `SetHint(text)` |
| `level.map_add_object_spot_ser(id, type, text)` | `map_add_object_spot_ser` | `AddMapLocation` + `SetHint` + `SetSerializable(true)` |
| `level.map_remove_object_spot(id, type)` | `map_remove_object_spot` | `RemoveMapLocation(type, id)` |
| `level.map_remove_all_object_spots(id)` | `map_remove_all_object_spots` | `RemoveAllMapLocationsById(id)` |

**Hook here, not in CMapManager itself.** The engine has internal `AddMapLocation` callers ([Actor_Network.cpp:695](../src/xrGame/Actor_Network.cpp#L695) `actor_location`, [Actor_Weapon.cpp:262](../src/xrGame/Actor_Weapon.cpp#L262) `ENEMY_HIT_SPOT`, `GameTask.cpp:96`) that produce per-player tracking spots — these must NOT sync. Hooking at the Lua seam catches script-driven world-state spots only without filtering.

## New subsystem layout

`src/xrGame/xrRazom/sync/xrr_pda_sync.{h,cpp}` — namespace `XrrPdaSync` (matches `XrrJoinSync` precedent).

```cpp
namespace XrrPdaSync
{
    // Called from level_script.cpp wrappers (host AND peer)
    void on_lua_spot_added  (pcstr type, u16 id, pcstr hint, bool serializable);
    void on_lua_spot_removed(pcstr type, u16 id);
    void on_lua_spot_removed_all(u16 id);

    // Called from xrr_rpc_join.cpp / xrr_net_rpc.cpp dispatchers
    void recv_join_map_spot     (pcstr type, u32 srv_id);
    void recv_join_faction_begin();
    void recv_join_faction_spot (u32 squad_srv, u32 comm_srv, u8 fac_id);
    void recv_delta_role_add    (u32 srv_id, pcstr type);
    void recv_delta_role_remove (u32 srv_id, pcstr type);
    void recv_delta_faction_add (u32 squad_srv, u32 comm_srv, u8 fac_id);
    void recv_delta_faction_remove(u32 squad_srv);
    void recv_delta_sterrain_add(u32 srv_id, pcstr type);
    void recv_delta_sterrain_remove(u32 srv_id, pcstr type);

    // Called from XrrJoinSync at peer-join time (host-only)
    void emit_join_bulk_to(HSteamNetConnection conn, u64 netid);

    // Called from XrrNetManager::update each frame
    void update();

    // Lifecycle
    void on_session_start(bool as_host);
    void on_session_end();

    // Death hook — called from xrr_alife_send.cpp xrr_on_entity_die
    void on_entity_died(u32 host_id);
}
```

## State (file-scoped statics)

- Spot-family sets (`important_spots`, `faction_spots`, `sterrain_spots`, `warfare_spot_to_fac` reverse) — `std::unordered_set<shared_str>`.
- `local_known[id][spot] = true` — what's currently in CMapManager that we know about. Single table covers both host and peer roles.
- `pending_role[]`, `pending_faction[]` — defer queues for entries arriving before alife mirror is ready (becomes mostly dead with the timing fix below, kept as safety net).
- `faction_render_state[squad_srv]` — `{ fac_id, comm_srv, current_spot, last_loc_id }` for render decision.
- `comm_to_squad[host_id] = squad_srv` — death reverse lookup.
- `g_in_remote_apply` (thread-local bool) — set during `recv_*` calls, checked in `on_lua_spot_*` to suppress echo.

## Bidirectional fan-out

The same Lua-seam hook runs on host AND peer. Routing decision inside `on_lua_spot_added`:

```
if g_in_remote_apply: return                      // we just applied a remote delta, no echo
if not is_session_active(): return                // solo / pre-host

if family is role-marker:
    if host:  send_map_spot_role_add → all peers
    else:     send_map_spot_role_add → host (which fans out to all peers except originator)
elif family is faction:
    resolve squad metadata via alife()
    same routing
elif family is sterrain (direct-id):
    same routing
else:
    diag-log "unknown spot family seen: <type>"
```

Host's receive handlers re-broadcast to all peers except originator. Need new helper: `XrrNetManager::send_rpc_all_except(netid, type, payload)` — generalisation of existing `relay_player_state_to_all_except`.

## Render decision in C++

Existing engine APIs cover everything the Lua render does:

| Lua | C++ equivalent |
|---|---|
| `db.actor:item_in_slot(8)` | `Actor()->inventory().ItemFromSlot(PDA_SLOT)` |
| `pda_obj:section()` | `CInventoryItem::object().cNameSect()` |
| `level.name()` | `Level().name()` |
| `get_actor_true_community()` | `Actor()->CharacterInfo().Community().id()` |
| `game_relations.is_factions_friends(a, b)` | `RELATION_REGISTRY().GetCommunityGoodwill(a, b) > friend_threshold` |
| `level.map_has_object_spot(id, type)` | `Level().MapManager().HasMapLocation(type, id)` |
| `level.map_add_object_spot(id, type, hint)` | `Level().MapManager().AddMapLocation(type, id)` + `SetHint(hint)` |
| `game.translate_string(s)` | `CStringTable().translate(s).c_str()` |

Render runs from `XrrPdaSync::update()` (per-tick), throttled. Inventory equip/unequip events drive immediate re-render via existing engine inventory hooks (no Lua callback needed).

## Critical timing sub-design — sync-before-active

Discovered while planning the port: there's a **first-update race** that bites all join-time sync, not just spots.

### The race

[bind_stalker.script:215-230](C:/tmp/anomaly_unpacked/scripts/scripts/bind_stalker.script#L215) runs the entire first-update body in one Lua tick:

```
actor_binder:update(delta)
  if self.bCheckStart then
    bind_stalker_ext.actor_on_first_update(self, delta)  -- → SendScriptCallback("actor_on_first_update")
                                                          -- → xrr_callbacks.actor_on_first_update
                                                          -- → GameManager:SendClientReady(...)  [packet queued]
    self.object:give_info_portion("global_dialogs")
    self.object:give_info_portion("level_changer_icons")
    pda.fill_primary_objects()                           -- reads info portions — STILL EMPTY
    db.actor.afterFirstUpdate = true
```

`SendClientReady` queues the packet. `fill_primary_objects` runs **two lines later in the same Lua function**. Network can't insert anything between consecutive Lua statements — bulk physically cannot arrive between line 218 and line 227.

### Press-any-key isn't a window

User clarification: when "press any key" appears, the engine has fully loaded and paused the world; it's not a hold during which the bulk could arrive. By the time press-any-key is dismissed, CLIENT_READY has long since been sent and bulk has long since been applied — but `fill_primary_objects` already ran on empty data inside the first update tick before any of that.

### Fix: layered

1. **Move CLIENT_READY earlier — to `CActor::net_Spawn` or `actor_binder:net_spawn`.** Fires at level-load completion, before any actor update tick. Bulk has its full RTT window to arrive (potentially seconds, including any press-any-key pause).

2. **Defer the first-update body until `XrrNetManager::is_join_complete()`.** Patch `bind_stalker.script:215` first-update branch to gate on the flag. Vanilla solo: flag returns true immediately. Network coop: body runs whenever bulk has fully applied. Always correct regardless of RTT.

3. **Add `XrrMsgType::JOIN_COMPLETE = 0x2E`.** Host sends as the last message of `sync_join_all` after all bulk writers. Peer's handler sets `is_join_complete()` flag.

This generalises beyond PDA sync — every one-shot `actor_on_first_update` consumer (existing and future) sees full state on its first run.

User's stated ideal: "surgically delay engine loaded state, but before engine started to run updates via scripts." The bind_stalker first_update gate achieves exactly this — engine load completes, world is in paused/press-any-key state, bulk arrives in the gap, scripts then see full state when ticking begins.

## Final file layout

**Added:**

- `src/xrGame/xrRazom/sync/xrr_pda_sync.h` — namespace decl (all four families)
- `src/xrGame/xrRazom/sync/xrr_pda_sync.cpp` — full impl (~1200 lines)

**Modified:**

- `src/xrGame/level_script.cpp` — Lua-seam hooks in the four `map_*` wrappers
- `src/xrGame/xrRazom/net/xrr_net_rpc.cpp` — MAP_SPOT_DELTA routes all actions to `XrrPdaSync::recv_delta_*`
- `src/xrGame/xrRazom/net/xrr_rpc_join.cpp` — JOIN_MAP_SPOTS / JOIN_FACTION_SPOTS / JOIN_STASH_SPOTS route to `XrrPdaSync::recv_join_*`; LOAD_LEVEL calls `invalidate_stale_stash_anchors`
- `src/xrGame/xrRazom/sync/xrr_join_sync.cpp` — `role_markers()` / `faction_spots()` / `stash_spots()` delegate to `XrrPdaSync` writers
- `src/xrGame/xrRazom/net/xrr_net_manager.{h,cpp}` — calls `XrrPdaSync::update()` from `XrrNetManager::update()`
- `src/xrGame/xrRazom/sync/xrr_alife_send.cpp` — `xrr_on_entity_die` calls `XrrPdaSync::on_entity_died`
- `xrRazom/gamedata/scripts/xrr_net_client.script` — stripped all `OnMapSpot*` / `OnJoin*Spot` forwarders; added `xrr_resolve_anchor_for_pda` trampoline
- `xrRazom/gamedata/scripts/xrr_callbacks.script` — removed `xrr_pda_sync.on_game_start()` call

**Deleted:**

- `xrRazom/gamedata/scripts/xrr_pda_sync.script` — 888 lines → 0

## Remaining Lua dependency

One thin trampoline: `_G.xrr_resolve_anchor_for_pda` (defined in `xrr_net_client.script`) wraps `xrr_resolve_task_anchor` for stash shadow-spawn anchor resolution. Called from `XrrPdaSync::lua_resolve_stash_anchor` in C++. This stays in Lua because the shadow-spawn machinery (`xrr_alife_create_orig`, `xrr_shadow_dedup`) touches `xrr_patch_client.script` and task sync — a separate port surface.

## Resolved risks

1. **PDA equip/unequip render** — solved with throttled `update()` tick (500 ms). No inventory event hook needed.
2. **Faction relation API** — `RELATION_REGISTRY().GetCommunityRelation` with ±1000 thresholds matches Lua `game_relations.is_factions_friends/enemies`.
3. **Serializable stash spots** — peer calls `SetSerializable(true)` on stash markers (matching the Lua `_ser` variant).
4. **CLIENT_READY** — moved to `CActor::net_Spawn` in a prior commit (`de2d48ea`), with `fake_start` + `HasPendingJoin` guards.
5. **CObject spawn race** — role markers defer placement until `Level().Objects.net_Find(loc_id)` returns non-null, avoiding `stalker_generic.reset_show_spot` removal.
6. **Mirror lookup** — uses `MirrorRegistry::client_id(u32)` (all mirrors), not `XrrPlayerManager::get_local_id_by_server_id` (player dummies only).
