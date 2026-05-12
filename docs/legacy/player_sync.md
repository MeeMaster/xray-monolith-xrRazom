# Player Sync — current shipped state

> Status: shipped 2026-04-26.
> Historical implementation notes live in [`player_sync_plan.md`](player_sync_plan.md), [`player_sync_impl.md`](player_sync_impl.md), [`player_sync_fixes.md`](player_sync_fixes.md). This doc is the canonical reference for the system as it works today.

## Model

A peer's player avatar is rendered on every other client as a **CAI_Stalker dummy NPC** ("player dummy"). The same mirror infrastructure used for NPC sync handles the dummy: `PendingMirrorSpawn`, `register_mirror`, `apply_stalker_flags`, `ensure_mirror_weapon`, `m_mirror_last_flags` edge detection — all reused unchanged.

Differences from NPC sync:

| NPC mirror | Player dummy |
|---|---|
| Host A-Life drives the NPC; host broadcasts `ALIFE_NPC_STATE_BULK` (0x1D) | Host A-Life is suppressed via `xrr_is_mirror_npc()`; the peer is the source of truth |
| Visual/weapon set at spawn, runtime changes via `ALIFE_NPC_WEAPON_CHANGE` (0x1F) | Runtime changes via `PLAYER_EQUIPPED` (0x23, reliable, on-change) |
| Position from `ALIFE_NPC_STATE_BULK` | Position from `PLAYER_STATE` (0x22, 50 Hz unreliable) |

Section used for the dummy spawn: `stalker_xrr_proxy`, defined via DLTX overlay in [`xrRazom/gamedata/configs/mod_system_xrr_proxy.ltx`](../xrRazom/gamedata/configs/mod_system_xrr_proxy.ltx). It inherits `sim_default_stalker_0` and overrides only `character_profile = default`, which resolves to the vanilla `stalker_general_default` specific_character (empty `<supplies>`). The proxy therefore spawns with no inventory, and the late-supplies handling in [`Late-arriving-default-supplies handling`](#late-arriving-default-supplies) becomes a no-op for player proxies (still relevant for NPC mirrors).

## Wire protocol

### `PLAYER_STATE = 0x22` — peer→host→all peers, unreliable

Per-tick delta stream. Mask layout matches `AiStateMask` (so the receiver re-uses `apply_net_update` / `apply_stalker_flags` unchanged):

```
u64 sender_netid
u16 mask
[AI_POS]          float x, y, z
[AI_YAW]          float body_yaw
[AI_AIM]          float torso_yaw, torso_pitch
[AI_HEALTH]       float health
[AI_FLAGS]        u8 flags, u8 active_slot, u8 vtier
[PLAYER_RADIATION] float radiation
```

`mask` is the full set on heartbeat (every 25 ticks ≈ 500 ms) and on the very first send; otherwise only fields whose value crossed a delta threshold are included. While the actor is in motion (`vtier > 0`) `AI_POS` is sent every tick regardless of the position threshold so the receiver's NET deque always has a fresh sample. Heartbeat keeps the host's view of an idle peer no more than 500 ms stale, so the catch-up slide when the peer transitions from idle → moving is over a small distance.

`PLAYER_RADIATION = 0x0200` is player-only — NPCs don't carry it.

### `PLAYER_EQUIPPED = 0x23` — peer→host→all peers, reliable

Sent on visual/armor/weapon/addon change.

```
u64 sender_netid
str visual           // actor:get_visual_name()
str armor_section    // outfit slot 7 section, or "" if none
str weapon_section   // active weapon section, or "" to deactivate
u8  active_slot      // current actor:active_slot()
u8  addon_state      // CWeapon::m_flagsAddOnState bitfield (scope/silencer/GL)
```

Empty `weapon_section` means "holster" (`Activate(NO_ACTIVE_SLOT)` on the proxy).

### `CLIENT_READY = 0x14` — extended

Now also carries the peer's initial weapon section + active slot, so the host can equip the proxy correctly the moment it spawns:

```
... existing fields ...
str weapon_section
u8  active_slot
```

### `ALIFE_ONLINE_BULK = 0x19` — header extended

Each chunk header now carries the source host's `snetid` (u64) so the peer can key player-dummy registration to the right host on join.

```
u16 entity_count
u64 source_host_snetid    // NEW
[entity_count entries...]
```

### Flags byte (within `AI_FLAGS` payload)

```
FLAG_CROUCH    = 0x01
FLAG_RUN       = 0x02
FLAG_SPRINT    = 0x04
FLAG_MENTAL_LO = 0x08
FLAG_MENTAL_HI = 0x10  (LO+HI encode 2-bit mental state: Free/Danger/Panic)
FLAG_STRAPPED  = 0x20
FLAG_FIRING    = 0x40
FLAG_RELOAD    = 0x80   // NEW — set when GetState() == CWeapon::eReload
```

Both `FLAG_FIRING` and `FLAG_RELOAD` are edge-detected on the peer in `apply_firing_state` to call `inventory().Action(kWPN_FIRE/kWPN_RELOAD, CMD_START/STOP)` directly. Mirror NPCs bypass the AI brain so we have to drive the inventory action manually.

## Code layout

```
src/xrGame/xrRazom/
  net/
    xrr_rpc_player_sync.cpp       PLAYER_STATE + PLAYER_EQUIPPED handlers (host apply + relay; peer apply)
    xrr_net_manager.{h,cpp}       player dummy registry: register_/release_/is_player_dummy,
                                  player_dummy_client_id/host_id, m_player_sync (XrrPlayerSyncState),
                                  generic send helpers (send_to_host_*, relay_player_state_to_all_except)
    xrr_net_send_level.cpp        send_client_ready packs weapon section + slot
    xrr_net_script.cpp            Lua bindings: SendPlayerEquipped, SendPlayerSyncFull,
                                  Register/ReleasePlayerDummy
  sync/
    xrr_player_sync.{h,cpp}       XrrPlayerSyncState struct;
                                  xrr_player_sync_tick      — per-tick PLAYER_STATE send
                                  xrr_player_sync_poll_addon — per-tick addon-state poll
                                  xrr_player_sync_send_full  — full state to specific peer (join)
                                  xrr_player_sync_send_equipped — PLAYER_EQUIPPED entrypoint
                                  xrr_player_sync_reset       — clears baseline
    xrr_mirror_apply.cpp          apply_firing_state extended with FLAG_RELOAD edge detection
    xrr_mirror_registry.cpp       MirrorWeapon { section, item_id, slot, addon_state };
                                  ensure_mirror_weapon takes addon_state, in-place updates;
                                  drain_pending_slot_activations strips late defaults +
                                  force-places via Slot(strict_placement=true) +
                                  applies SetAddonsState + UpdateAddonsVisibility
    xrr_ai_flags.h                FLAG_RELOAD = 0x80
xrRazom/gamedata/scripts/
  xrr_player_sync.script          peer-side: xrr_on_player_equipped (visual swap),
                                  Lua poller for weapon section/slot changes (event hooks +
                                  10-frame periodic check_weapon_change)
  xrr_net_server.script           OnClientReady spawns proxy, registers player dummy,
                                  queues initial weapon, calls SendPlayerSyncFull
```

## Subtle issues solved

These bit us during development. Documented for the next time something similar comes up.

### Late-arriving default supplies

Stalker character profiles that ship a loadout (e.g. `sim_default_stalker_0`) spawn their supplies *asynchronously over multiple ticks* after the NPC comes online. A one-shot strip at `MirrorSetup` time misses items that arrive later, so when we spawn the player's actual weapon and call `Activate(slot)`, the engine picks the late-arriving default instead.

Player proxies now spawn from `stalker_xrr_proxy` (empty supplies), so this only matters for NPC mirrors. The handling below is kept in place because NPC mirrors legitimately inherit their host's loadout.

**Fix**: strip at activation time too, on every retry tick. In [`drain_pending_slot_activations`](../src/xrGame/xrRazom/sync/xrr_mirror_registry.cpp), find any item with `BaseSlot() == entry.slot` whose ID isn't our tracked `keep_id` and release it via `a->release(item_se, true)`. Because `release()` is async (the item is still in `m_all` for at least one more tick), we *also* force our item into the slot via `inventory().Slot(entry.slot, our_item, /*bNotActivate=*/true, /*strict_placement=*/true)` and only declare success when `ActiveItem()->ID() == keep_id`.

### Holster/equip transition race in the Lua poller

`actor:active_slot()` and `actor:active_item()` desync briefly during slot switches. If we naively pack `(active_item:section(), active_slot())` we send impossible pairs like `weapon=wpn_pm slot=3`.

**Fix**: in `check_weapon_change`, verify `actor:item_in_slot(active_slot) == active_item` before sending. If not consistent, return — next tick the values will agree.

### Cross-slot weapon placement (primary in pistol slot)

Anomaly lets the player drag a weapon into a slot different from its config slot. After `CInventory::Slot()` runs, only `m_ItemCurrPlace.slot_id` updates — `base_slot_id` (what `BaseSlot()` returns) keeps the config value. So filtering by `BaseSlot() == target_slot` to find our spawned item misses it.

**Fix**: find `our_item` by ID alone (regardless of BaseSlot), then `Slot(target_slot, our_item, ..., strict_placement=true)` force-places it bypassing `CanPutInSlot`.

### Dangling pointer in `release_mirror_weapon`

The proxy's AI inventory cleanup may release a tracked mirror weapon (e.g. a bolt) on its own. `Level().Server->ID_to_entity(item_id)` then returns a dangling pointer, and inside `CALifeSimulatorBase::release` the `objects().object(abstract->ID)` lookup returns null — followed by an unguarded `object->children` deref (the `VERIFY` is a no-op in release builds).

**Fix**: validate via the alife object registry directly, not Server: `ai().get_alife()->objects().object(item_id, /*not_null=*/true)` returns null cleanly when the entity is gone.

### Double-activation animation

`CInventory::Slot(slot, item, bNotActivate=false, ...)` auto-calls `Activate(slot)` when the slot is already active. Followed by our own explicit `Activate()` call, this fires the holster→draw animation pipeline twice.

**Fix**: pass `bNotActivate=true` to `Slot()`. Our explicit `Activate()` is the single source of truth.

### `SetAddonsState` doesn't refresh model bones

The comment in `Weapon.h` literally says *"dont use!!! for buy menu only!!!"*. Without `UpdateAddonsVisibility()` afterward, attaching a silencer doesn't show up on the proxy weapon (scope happens to refresh via other engine paths — that's why it appeared to work for the first few test runs).

**Fix**: always pair `SetAddonsState()` with `UpdateAddonsVisibility()`.

### Hallucinated section name

Earlier work used `stalker_xrr_mirror` as the player-proxy section. The host's `alife_create` succeeded silently because nothing validated against the configs at that path; the peer crashed the moment `CALifeSimulatorBase::spawn_item` couldn't find the section. Lesson: *every* new NPC section must have a real `.ltx` definition + character profile before it's used. Just referencing the name in scripts is not enough.

### `host=0` for actor proxy in ALIFE_ONLINE_BULK

The actor's ALife ID is 0. When the host added itself to the bulk for a new peer, `host_id=0` was sent as the proxy's identifier — and the receiver's player-dummy registration keyed on host_netid (the bulk header's source field) instead of host_id. Solved by extending the `ALIFE_ONLINE_BULK` header to carry the source host snetid; player dummies key on that, NPC mirrors continue to key on host_id.

## Smoothness machinery

`PLAYER_STATE` arrives at variable cadence (sender frame-rate variance, network jitter), so the receiver has to keep the proxy moving smoothly even when packets aren't perfectly periodic. Three pieces:

**Receive-time NET timestamping** (`xrr_rpc_player_sync.cpp`). Each sample's `dwTimeStamp` is `Level().timeServer()` at the moment of receive (with a strict-monotonic guard). This makes NET sample spacing match real-time spacing — the engine's bracket interp speed = peer's actual ground speed, regardless of how irregular packet arrivals are. An earlier "logical clock" that advanced timestamps by a fixed 20 ms per arrival was wrong: when arrivals jittered to 100 ms but logical timestamps still said 20 ms, the engine lerped 5× the position over the bracket window → visible TP during what should be normal motion.

**Discontinuity handling in `apply_net_update`** (`xrr_mirror_apply.cpp`). Three triggers:

- **fresh_proxy**: deque has only the two engine-spawn-seeded entries (peer just connected).
- **spatial_jump** (>1 m vs newest sample): scripted teleport, vehicle exit, level transition. Action: overwrite all NET positions to the new sample → engine snaps without sliding meters.
- **temporal_jump** (>200 ms gap): peer was idle long enough that the next packet shouldn't slide across the gap. Action: compress stale entry timestamps into a 110 ms window before the new sample → engine lerps smoothly from the previously-rendered position to the new one over ~50 ms wall-clock.

NET is never emptied — `CAI_Stalker::net_Export` runs on the autosave thread and asserts `!empty()`, so any transient empty window is a crash race.

**Receiver-owned movement_type** (`CAI_Stalker::UpdateCL`). Animation cadence (Walk/Run cycles) is classified from a 5-sample (~100 ms) NET-deque velocity window with hysteresis, NOT from sender-shipped `vtier`. Reasons:

1. The same data the engine renders position from drives animation cadence → guaranteed match (no more "running in place" when intent says Run but body moves at walk speed because of terrain/encumbrance).
2. Sender's `GetVelocityActual()` swings 0–9 m/s per tick from physics sub-stepping → unreliable as a classification source.
3. The 150 ms freshness guard treats peer as Stand when no fresh `AI_POS` has arrived (so animation doesn't keep cycling on stale post-stop NET data).

`apply_stalker_flags` no longer calls `set_movement_type`; the wire `vtier` byte is informational only for player proxies (kept on the wire for AI broadcast compatibility and HUD use).

**Mirror position is unconditional**. `XFORM().translate_over(NET_Last.p_pos)` runs every frame for mirror NPCs without checking `animation_movement_controlled()`. The Run animation engages an animation movement controller meant to drive translation toward an AI planner's destination; mirror NPCs have AI suppressed so the controller stops translating the body while legs cycle in place. Forcing the translate every frame ensures position is strictly NET-driven.

**Reliable peer↔host send_full handshake on join**. Host's `spawn_peer_proxy` calls `xrr_player_sync_send_full(peer)` reliably right after `register_player_dummy`. When peer receives that first `PLAYER_STATE` from host, it fires its own `xrr_player_sync_send_full(host)` reliably back (one-shot via `m_player_sync.sent_initial_full_to_host`). This guarantees both sides have each other's full state immediately after their respective mirrors are registered, eliminating the early-session TP that previously persisted until the first heartbeat arrived.

## Performance

Outbound on each peer:

- `PLAYER_STATE`: per-tick send capped at 50 Hz (XRR_PLAYER_SYNC_PERIOD_MS = 20). Heartbeat every 25 ticks (~500 ms). Unreliable. Mask-driven payload, typically 20–35 bytes. ~1.5 KB/s during motion.
- `PLAYER_EQUIPPED`: only fires on weapon/slot/visual/armor/addon-state change. Reliable. Payload typically 60–120 bytes.

Receiver overhead per `PLAYER_STATE` is one `apply_net_update` + optional `apply_stalker_flags` — same as a single NPC mirror tick.

## Logging

Per-event spam is removed. What's kept (for further polishing diagnosis):

- One-time per peer: `register dummy peer=...`, `release dummy peer=...`, `PlayerDummySpawn: ...`, `send_full to peer=...`
- Errors: `PLAYER_STATE: no dummy / no client_id / no mirror / not a monster`, `PLAYER_EQUIPPED: no mirror`, `activate_slot timeout`, `spawn_item failed`, `Process_spawn failed`, `MirrorSetup timeout`
- Diagnostic: `PLAYER_EQUIPPED: empty weapon ... skip` (rare, intentional holster path)
- Lua: `FAILED to spawn dummy`, `spawned dummy`, `released dummy`, `EQUIPPED: no object for client`

## Deferred follow-ups

See [`.tasks/player_sync_followups.md`](../.tasks/player_sync_followups.md):

1. **Custom no-supplies NPC section** — would eliminate the activation-time strip churn during proxy spawn. Needs a creature `.ltx` + character profile XML; deferred until we have a verified template.
2. **Consolidate Lua and C++ pollers** — currently the Lua poller catches section/slot changes and the C++ poller catches addon-state changes. Could be one C++ poller; deferred (works correctly, just architecturally split).

## Future direction (long-term)

The CAI_Stalker dummy proxy works for typical Anomaly play, but has visual fidelity limits — it can show the actor's full character visual (which encodes outfit) but can't drive separate body/head meshes from individual equipped items. Long-term direction (per project_peer_actor_proxy memory): a custom CSE + game object with a humanoid rig where body and head meshes are driven independently by equipped items. Significant work; deferred until other gameplay sync pieces (damage, inventory share, multi-player 3+) are in.
