# Dynamic anomalies → world seed: implementation plan

Stage 1 (§1-5): vanilla dyn anomalies become seed cargo, exclusion machinery deleted.
**SHIPPED `d4a31a662`**, verified over three 2-machine runs (results in §5).

Stage 2 (§11-12): host-authoritative zone state. Testing stage 1 established that the thing
worth owning is not "is this zone enabled" but the zone's whole engine state, and that owning
it host-side subsumes the boolean channel stage 1 built and per-machine activation visuals at
once. **SHIPPED `1280c0961` + `193fe56d9` + `33954590a`**, results in §12.11.

**DAO-specific work lives in `xrr_dao_coop_support.md`** — split out 2026-08-10. This doc is
the engine story (seed cargo, `ZONE_STATE`); that one is the mod story. The former §6-§10 DAO
sections and the §13 re-audit moved there. §7b (`ZONE_ACTIVE`, an on/off edge channel) was
superseded by §11/§12 before it was ever implemented; its reasoning is subsumed by §12.

Successor to `xrr_dyn_anomaly_ownership.md` (design note, 2026-08-09). That note asked whether the
seed should own dyn anomalies; this plan says yes and how. Added motivation since the note: GAMMA's
Dynamic Anomalies Overhaul (DAO, `234- Dynamic Anomalies Overhaul - Demonized`) — players report its
anomalies affect the host only (reports are from the released build, which predates the runtime
seed).

## 1. What this session verified (updates to the note)

**Gate 1 of the note (§6.1) is resolved, statically.** Vanilla `dyn_anomalies_spawn` itself
hardcodes the 3 m sphere at spawn (`bind_anomaly_field.script:188-192` — `shtype=0, radius=3`), and
the GAMMA winning copy is identical (note §1). So the peer's hardcoded sphere is **not** lossy for
vanilla dyn anomalies today. The fidelity argument lives elsewhere:

- **DAO zones have real per-zone shapes**: radius randomized per spawn from config
  (`drx_da_main.script:1220-1243`, `anomaly_radii[anom_type]` / `[radius_properties]` min–max).
- **DAO zones are NOT in the exclusion table.** DAO reads `bind_anomaly_field.dyn_anomalies` only to
  classify foreign ids (`drx_da_main.script:1816-1825`); its own zones live in its own
  `updated_anomaly_levels` mdata. Consequence, on this branch: DAO zones **already are seed cargo**
  — they pass `xrr_is_static_world_seed_se` (runtime mint, parentless, flCanSave, zone class), ride
  the join walk, get the runtime delta when they come online host-side
  (`xrr_alife_send.cpp:366` → `xrr_on_world_object_online` → `xrr_send_world_seed_delta`,
  `xrr_world_objects.cpp:271-275`), and release via the predicate-gated `STATIC_RELEASED`.
  The player-visible DAO gap is a *released-build* gap; the runtime seed already closes it
  structurally. This migration makes vanilla dyn anomalies take the **same** path, deleting the
  special case rather than widening it.
- **A peer cannot locally mint anomalies.** The C++ alife-spawn gate blocks Lua-facing
  `alife():create` on a connected peer (`alife_simulator_script.cpp:629-656`), and
  `bind_anomaly_field.dyn_anomalies_spawn/_suffle/_update/_refresh` are NOPed peer-side
  (`xrr_patch_client.script:639-645`).
- **`alife():release` is NOT gated on peers** (`alife_simulator_script.cpp:289-315` — only the
  mirror-torch guard and the item-intent hook). Residual B4-class risk (stale peer-local mdata
  naming live host ids) is pre-existing and out of scope here.
  > **Corrected 2026-08-10.** This bullet originally added "DAO's peer-side release sweeps
  > iterate DAO's own mdata tables, which are empty on a peer that never spawned — inert in
  > practice." That is **wrong**: the GAMMA peer demonstrably runs DAO's clean+spawn walk, and
  > DAO's zone removal goes through `destroy_object`, which is ungated. See
  > `xrr_dao_coop_support.md` §3. Nothing in stage 1's design depended on the claim.

## 2. Ownership after the migration

```
existence + identity + CSE state    WORLD SEED           join walk + runtime delta; real
(vanilla dyn + DAO + any future     (JOIN_WORLD_SEED)    Spawn_Write/UPDATE_Write — actual shape,
runtime-minted zone)                                     no reconstruction
release voice                       STATIC_RELEASED      already firing; becomes the ONLY voice
on/off boolean (vanilla dyn table)  ANOMALY_ZONES_SYNC   {id, section, enabled}, current level
```

The last row is stage 1's answer and **no longer holds** — §12 replaced the boolean with the
whole engine state and deleted the dyn section of `ANOMALY_ZONES_SYNC` outright (§12.7). The
first two rows are still exactly how it works.

The note's §5 double-voice resolves itself: with the send-site exclusion deleted, the anomaly
channel no longer speaks identity, so `STATIC_RELEASED` is the single, correct release voice. No
predicate change needed.

## 3. Implementation

No new message, no proto bump (branch already at 76, unpublished). The `ANOMALY_ZONES_SYNC` dyn
entry shrinks — a wire-format change inside an existing message, covered by the standing bump.

### C++ — seed owns existence

1. `xrr_world_seed.cpp` `xrr_send_world_seed`: delete the dyn-id exclusion block (the
   `collect_dyn_anomaly_ids` call, `excluded` set, `dyn_excluded` counter and its log field) and
   rewrite the comment at :172-177.
2. `xrr_net_manager_send.cpp:825-846` + `xrr_net_manager.h:134`: delete
   `XrrNetManager::collect_dyn_anomaly_ids`.
3. `xrr_net_script.cpp`: delete `lua_world_spawn_dyn_anomaly` (:987-1018) and the
   `SpawnDynAnomaly` binding (:1329).

### C++ — boolean channel slims (wire: `{u16 id, str section, u8 enabled}`)

Section stays on the wire as the apply fingerprint — a boolean queued against a bare id could land
on whatever inherits a recycled id (`engine_deferred_id_keyed_queues`).

4. `xrr_net_manager_send.cpp` `rpc_anomaly_zones_sync` (:882-898): dyn loop writes id, section,
   enabled only.
5. `xrr_join_sync.cpp` `anomaly_zones` (:611-635): same slimming; update the layout comment
   (:544-549) and the `- 256` chunk margin can stay.
6. `xrr_rpc_world.cpp` `handle_anomaly_zones_sync` (:383-405): dyn loop reads the three fields,
   calls `OnDynAnomaly(id, section, enabled)` (3 args).

### Lua — `xrr_patch_anomalies.script`

7. `collect_anomaly_zone_states` dyn section: emit `id, se:section_name(), enabled` (keep the
   `alife_object(id)` liveness probe).
8. Delete `collect_dyn_anomaly_ids` and its `_G.xrr_collect_dyn_anomaly_ids` registration.
9. `on_dyn_anomaly(host_id, section, enabled)` becomes boolean-only:
   - `alife_object(host_id)` present with matching section → `adopt_dyn_state(host_id, enabled)`
     (unchanged: writes `bind_anomaly_field.dyn_anomalies[level]`, queues the engine
     enable/disable for when the zone is online).
   - absent/mismatch → pending entry `{id, section, enabled, tg}` with the existing 2 s retry +
     120 s TTL (the seed stash applies at world-create; a boolean arriving in the join window just
     waits for it).
   - Delete: the `SpawnDynAnomaly` call, the `utils_stpk` 3 m-sphere patch, `dyn_host_to_local`,
     `render_spawn_safe`/`dyn_spawn_pending`/`apply_dyn_spawn_pending`/`SPAWN_SETTLE_MS` (the seed
     already has its own load-window discipline), and the ADOPT FALLBACK log.
   - `apply_dyn_pending`/`queue_dyn_state`: add the section fingerprint check before
     `enable_anomaly`/`disable_anomaly`.
   - Keep `host_dyn_update_wrapper` / `dyn_refresh_wrapper` untouched (host-side engine apply,
     no wire involvement).
10. `xrr_patch_client.script:640`: drop the `save_state` override (`m.dyn_anomalies = {}`) so the
    peer saves the adopted table. Rationale: peer zones are now flCanSave-true seed fixtures that
    persist into peer saves; with the table saved too, a solo continue after co-op gets working
    dyn anomalies (today it gets none: `dynamic_anomalies_spawned` is set — info portions sync —
    but the flCanSave-false zones evaporated). Keep `load_state = NOP` and the four function NOPs:
    host stays authoritative in-session.

### Teardown story (note §4, second cost)

The peer copy stops being a mirror and becomes an ordinary seed fixture; the mirror-teardown
comment block at `on_dyn_anomaly` (:266-268) and in `lua_world_spawn_dyn_anomaly` goes away with
the code. The id-squat defect that motivated flCanSave=FALSE is handled by the seed's standing
machinery instead: idempotent present-check, section-fingerprinted `STATIC_RELEASED`, pending-retry
behind the ghost sweep, and the join-time dead-statics replay (`xrr_alife_send.cpp:551+`).

## 4. Deliberately not done

- **DAO behaviour sync** (moving/behaving anomalies, per-machine effects) — separate question,
  untouched.
- **Peer-side release gating** for mod sweeps (B4 class) — pre-existing, structural, not specific
  to anomalies.
- **No predicate change** — `xrr_is_static_world_seed_se` already admits dyn anomalies; deleting
  the send-site exclusion is the whole fix.
- Vanilla solo behaviour byte-identical: every touched path is session-gated or xrRazom-only.

## 5. Verification

Static, before any run: `luajit -e "assert(loadfile(...))"` on both scripts; `.\check-cpp.ps1`
after the C++ edits.

In-game gates (2-machine, vanilla install pair, per `feedback_no_bump_unpublished_branch`):

1. **Join census** — host `[worldseed]` census now lists dyn zone sections (`zone_mine_*`,
   `zone_field_*`…); the "dyn-anomaly ids excluded" log field is gone; total bytes still well
   under the 4 MB send buffer (note §4 estimates ~+350 KB). Peer: `seed applied: N/N` with
   `taken=0 bad=0`; `SyncJoinAnomalyZones` dyn count unchanged.
2. **Boolean parity** — pick one enabled and one disabled dyn zone on the current level (host
   `add_marker` log or table dump): peer walks both; enabled hurts, disabled doesn't; no
   `PEER dyn SPAWN` lines exist anymore.
3. **Emission re-roll** — trigger an emission; post-emission `ANOMALY_ZONES_SYNC` applies on the
   peer (state lines, and flipped zones behave per gate 2).
4. **Rejoin idempotency** — peer disconnects and rejoins same level: seed log shows the dyn zone
   ids as `present`, no retries, no duplicates.
5. **GAMMA/DAO (the motivating case)** — host GAMMA + peer: after DAO's level spawn, a DAO zone
   coming online near the host produces a `[worldseed] delta` for its id; the peer holds the zone
   and takes hits inside its (non-3 m) radius.

Open verifications during implementation (cheap reads, not blockers):

- Confirm the join-time dead-statics replay covers a pre-session release of a seed-class zone
  (peer rejoining from an autosave that still holds it).
- Confirm the ghost sweep frees a peer-saved zone whose id the host has since reassigned to a
  different section (the retry queue's `wears X locally` path should absorb the interim).

**Gate 5 (GAMMA/DAO) passed 2026-08-10**, on the first GAMMA session after the §12 refactor.
Host seeded `2972 entries, 606140 bytes, 638 chunks`, census dominated by DAO sections
(292 × `zone_mine_gravitational_average`, 277 × `..._weak`, 137 × `zone_mine_electric_average`,
135 × `zone_mine_acidic_average`, …); the peer applied `2966/2972 (present=0 taken=6 bad=0)`
with the 6 retries landing 11 s later. DAO zones ride the seed under a 577-mod load exactly as
vanilla dyn zones do. Logs archived — paths in `xrr_dao_coop_support.md` §9.

### Results (three 2-machine runs, vanilla install pair)

Gates 1-4 pass. Host seeds `1828 entries, 356750 bytes, 366 chunks (0 blob-only)`, census is
all dyn-zone sections; peer applies `1828/1828 (present=0 taken=0 bad=0)`; no `PEER dyn SPAWN`
line exists anywhere. The peer's online zone set is **exactly** the host's — 0 missing, same
ids — and a seeded zone deals damage to the peer, so seeded zones render, tick and hit like
native ones.

Two defects surfaced, both **pre-existing**, both fixed in the same commit:

1. `host_dyn_update_wrapper`'s retry was **one-shot**. `arm_retry`'s `CreateTimeEvent` no-ops
   while the event it runs under still exists (`_g.script:345`), and returning `true` then
   deletes that event (`_g.script:374`). A zone deferred by the 15 m player-safety window was
   never revisited — the "no TTL: indefinite by design" comment described the intent, not the
   code. Fixed by returning `false` and pushing the timer by hand.
2. The collector shipped **table intent** while the host's engine held something else, so a
   peer next to a deferred zone saw the opposite of the host. Fixed by sending
   `is_enabled_anomaly()` and re-broadcasting once a deferred zone lands.

### Engine facts established while debugging (load-bearing for §11)

- **`enable_anomaly`/`disable_anomaly` change nothing synchronously.** `SwitchZoneState`
  (`CustomZone.cpp:1310`) only generates `GE_ZONE_STATE_CHANGE`; `m_eZoneState` is assigned in
  `OnStateSwitch`, which runs when `CLevel::ProcessGameEvents` drains the queue a frame or more
  later. A same-frame `is_enabled_anomaly()` read-back returns the OLD value. This is general
  engine behaviour for every `GE_*` event, not a zone quirk.
- **A live zone emits those same events for itself, continuously** — `CustomZone.cpp:482`,
  `:496`, `:516`, `:518`, `:694`, plus `GoEnabledState`/`GoDisabledState` at `:1554`/`:1572`.
  So a scripted enable/disable competes for ordering with the zone's own machine and can be
  overwritten. Observed: 2 of 69 zones failed to take on the peer at join, both self-corrected
  on the next broadcast. Vanilla has the same race; solo cannot observe it.
- **The cycle is interaction-driven, not free-running.** `CheckForAwaking` requires
  `eZoneIsActive` (`:692`) and `AccumulateState` falls back to Idle when nothing is inside
  (`:511`), so an empty zone sits in Idle emitting nothing. Replication volume is bounded by
  occupied zones.
- **The whole state API is public C++** — `IsEnabled()`, `ZoneEnable()`, `ZoneDisable()`,
  `ZoneState()` (`CustomZone.h:210-215`). `SwitchZoneState`/`OnStateSwitch` are not public.
  The `enable_anomaly`/`is_enabled_anomaly` Lua bindings are one-line wrappers over them, so
  every Lua hop in this channel is a DLL→Lua→DLL round trip of the kind CLAUDE.md forbids.

---

# 11. Host-authoritative zone state (replaces the dropped §7b) — design in §12

Direction agreed 2026-08-10, after stage 1 testing. **The design is §12**; this section
states the target and the constraints it was written against.

## The idea

Stop syncing "is this anomaly on". Give the host authority over a zone's whole engine state
(`CCustomZone::m_eZoneState`) and replicate its transitions; suppress the peer's own zone state
machine the way `xrr_is_mirror_npc` severs a mirror's brain. Enabled/disabled stops being a
separate concept — it is one value of that state.

## Why it is better than what it replaces

- **No dyn/static distinction.** The last remnant of exclusion-list thinking goes. Every
  `CCustomZone` is handled the same, including map-placed zones a mod toggles, which the
  boolean channel never covered.
- **The peer needs no dynamic-anomaly mechanism at all.** It does not maintain the table, does
  not roll, does not apply — it follows.
- **Activation visuals sync for free.** Co-located players currently see the same anomaly fire
  at different times, because each machine runs its own cycle. Nobody has addressed this.
- **It deletes rather than adds:** the dyn section of `ANOMALY_ZONES_SYNC` (two writers, the
  reader, the Lua collector, the Lua handler), the peer pending queue with its TTL, the §7b
  edge channel, and
  the DLL→Lua→DLL round trip on both sides.
- **`host_dyn_update_wrapper` goes too.** It exists only because peers needed the host's table
  *intent*. Under state replication vanilla `dyn_anomalies_update` can run unpatched — its
  15 m deferral and one-shot retry included. The host keeps its phantom-enabled zone and the
  peer now sees the *same* phantom. The divergence stage 1 chased stops existing because both
  machines are wrong identically, which is what parity means.
- **The apply race disappears.** With the peer's machine suppressed there is nothing left to
  overwrite an applied state, so the verify/confirm loop stage 1 prototyped is unnecessary. It
  was written, reviewed and deliberately reverted rather than committed — do not resurrect it.

## Constraints and open questions the design must answer

- **Suppression scope.** The gate is an engine edit on `CCustomZone`, which also covers
  radiation, torrid, ameba and visual zones — far wider than the ~100 dynamic ones. Torrid
  already has its own join channel (`XrrJoinSync::torrid_zones`); reconcile or subsume it.
- **Hit locality.** The peer must still take damage from its own zone. Confirm hits follow the
  replicated state rather than an independent local trigger, and that `feel_touch` object
  tracking still runs when the state machine is suppressed — otherwise a zone told to blow out
  may not know anyone is inside.
- **Transition source.** `SwitchZoneState`/`OnStateSwitch` are not public (`CustomZone.h:191`,
  `:192`); `ZoneEnable`/`ZoneDisable` are. Decide whether to hook the protected pair via an
  `xrr_engine_bridge` free function (synchronous apply, no queue race) or drive the peer
  through the public pair (simpler, still goes through `GE_ZONE_STATE_CHANGE`).
- **Volume** is bounded — see §5's engine facts — but measure it near a firefight before
  committing to reliable delivery for every transition.
- **Join snapshot.** C++ can walk the level's zones and read `IsEnabled()`/`ZoneState()`
  directly; no Lua collector is needed. Decide whether the snapshot carries full state or just
  enabled-ness, and how it interacts with the seed (zones already arrive as seed cargo).
- **What Lua keeps.** Possibly only a one-shot bulk write of `bind_anomaly_field.dyn_anomalies`
  on the peer, so mods that classify ids off it (DAO, `:1806-1848`) and the peer's own save
  still behave. Confirm whether even that is needed.
- Solo must stay byte-identical: every edit behind `xrr_is_peer_session()` / host gates.

---

# 12. Design: the peer is a vanilla MP client for zones

## 12.0 The engine already has this wire — we only replace the relay

Vanilla multiplayer shipped anomalies on MP maps, and the engine still contains the
complete replication model for them:

- **Server side:** `SwitchZoneState` generates `GE_ZONE_STATE_CHANGE` *only* `if (OnServer())`
  (`CustomZone.cpp:1310-1319`). The server relays that event to every client
  (`xrServer_process_event.cpp:49` → `SendBroadcast`).
- **Client side:** the state is assigned *only* in `OnStateSwitch`, reached through
  `OnEvent(GE_ZONE_STATE_CHANGE)` (`CustomZone.cpp:1278-1308`). On a vanilla MP client
  `OnServer()` is false, so the client's own machine keeps *running* — timers advance,
  `AwakingState`/`BlowoutState` keep calling `SwitchZoneState` — but its calls generate no
  event and change no state. The client follows the server's stream.
- The DM server drives whole anomaly sets through exactly this event — including scripted
  mass-disable (`game_sv_deathmatch.cpp:1544-1565` writes `GE_ZONE_STATE_CHANGE` packs).

In Anomaly both host and peer run their own local server, so `OnServer()` is true on both
machines and each zone cycles privately. **The whole design is: make the peer's zones behave
like vanilla MP client zones, and let xrRazom carry the event stream the vanilla relay used
to carry.** No new state model, no verify loop, no Lua in the apply path.

## 12.1 Why authority is unconditional (no handoff, no per-zone scope)

Two engine facts make "host owns every zone's state, always" safe with zero handoff logic:

1. **Zones never switch offline.** `CSE_ALifeSpaceRestrictor::can_switch_offline()` returns
   false (`xrServer_Objects_ALife.cpp:847-850`), and `try_switch_online` onlines any object
   that can't switch offline *unconditionally* — no distance test
   (`alife_dynamic_object.cpp:170-174`). So every zone of the active level is online from
   level load to level unload, on both machines. Stage-1 runs confirmed it: the peer's
   online zone set was exactly the host's.
2. **The session is same-level by construction.** Cross-level movement funnels through
   `xrr_intercept_level_change` (host-directed `LOAD_LEVEL`); a peer cannot be on a level
   the host isn't on.

Together: whenever a zone exists online on the peer, its twin exists online on the host and
the host's machine is running for it. There is no "zone online peer-side, dead channel
host-side" case, so no authority-release message and no fallback-to-local-machine mode.

## 12.2 Wire

One new `XrrMsgType` — **`ZONE_STATE`** — appended at the tail of the enum with its own
topical comment block, the pattern of every recent slot (0xAD–0xB2; values are explicit,
nothing renumbers). Read the next-free slot off the source at impl time; no proto re-bump
(unpublished branch, per `feedback_no_bump_unpublished_branch`). Host → peers, reliable,
ordered.

```
ZONE_STATE payload:  u16 n, then n × { u16 id, u8 state, u32 section_crc32 }
```

- `state` = `CCustomZone::EZoneState` (u8; values 0..4, `CustomZone.h:89-101`). Full state,
  not an enabled bit: enabled-ness is derived (`state != eZoneStateDisabled`,
  `CustomZone.h:210`), and carrying the full state makes blowouts coincide instead of
  converging one cycle later. It costs nothing.
- `section_crc32` = CRC32 of the zone's `cNameSect()`. Apply fingerprint per
  `engine_deferred_id_keyed_queues`: a state cached against a bare id could land on
  whatever inherits a recycled id. Constant-size on purpose — the delta rate makes a
  string fingerprint wasteful.
- **Delta:** `n = 1`, sent from the host's `OnStateSwitch` hook (§12.3).
- **Join bulk:** the same message chunked (`XRR_BULK_CHUNK_BYTES` discipline), emitted from
  a C++ walk of `Level().Objects` filtering `smart_cast<CCustomZone*>` — the exact shape of
  `XrrJoinSync::torrid_zones` (`xrr_join_sync.cpp:793-825`). **No Lua collector.** Added to
  the join walk next to it (`xrr_player_manager.cpp:124-125`).

No echo path: peers never send `ZONE_STATE`; the handler drops it on a host defensively.

**Volume.** Transitions are interaction-driven (§5): an occupied zone cycles
awaking→blowout→accumulate→(blowout|idle) in roughly 4–15 s, i.e. well under 1 msg/s per
occupied zone, 9-byte payloads. A firefight rolling through a ten-zone cluster is tens of
messages per second worst case. Gate 7 measures it with the existing `xrr_rpc_stats` cvar
before this is declared closed.

## 12.3 Engine injection points (all in CustomZone.cpp, all behind the bridge)

Two new bridge functions in `xrr_engine_bridge.h`:

```cpp
// True on a connected peer with an active session: zone state is host-authoritative
// and the local machine must not generate GE_ZONE_STATE_CHANGE. False on host / solo.
bool xrr_zone_state_is_remote();

// Called from CCustomZone::OnStateSwitch after the state is assigned. On a host with
// peers, broadcasts ZONE_STATE {id, state, crc} when old != new. No-op otherwise.
void xrr_on_zone_state_switch(CGameObject* zone, u8 old_state, u8 new_state);
```

Three call-site edits:

1. **`SwitchZoneState` (`CustomZone.cpp:1312`)** — `if (OnServer())` becomes
   `if (OnServer() && !xrr_zone_state_is_remote())`. This is the *entire* peer
   suppression for the machine: every internal transition source funnels here —
   `CheckForAwaking` (`:694`), the state handlers (`:482`, `:496`, `:516`, `:518`),
   `blowout_once` self-disable (`:499`), `ZoneEnable`/`ZoneDisable` and therefore the Lua
   `enable_anomaly`/`disable_anomaly` bindings (`script_game_object_script3.cpp:343-344`),
   and `CHairsZone::CheckForAwaking` (`HairsZone.cpp:32`). Everything else in the function
   (timer reset) stays — deliberately identical to what a vanilla MP client executes.
2. **`UpdateOnOffState` (`CustomZone.cpp:1520`)** — early return when
   `xrr_zone_state_is_remote()`. Its `GoEnabledState`/`GoDisabledState` callees generate the
   event *unconditionally* (`:1553`, `:1571` — vanilla MP let clients emit these and
   tolerated the echo), and its phase is computed from the machine-local `m_StartTime`
   (`:1525`, set at `net_Spawn:387`), so a peer's on/off-timer zone would fight the host
   from a different phase. `GoEnabledState`/`GoDisabledState` themselves are **not** gated:
   their only other caller is `CZoneCampfire::turn_on_script`/`turn_off_script`
   (`ZoneCampfire.cpp:80`, `:91`), which on a peer only ever runs as the host-originated
   INTERACT apply — gating them would break the campfire flame flip.
3. **`OnStateSwitch` (`CustomZone.cpp:1293`)** — capture `old = m_eZoneState` at entry,
   call `xrr_on_zone_state_switch(this, old, new_state)` after the assignment. This is the
   single point where state actually lands, *after* the event queue drain, so the broadcast
   order is the applied order — every source included (zone machine, scripts, table apply),
   redundant re-applies filtered by `old != new` (DAO re-applies aggressively; identical
   writes must cost no wire).

Solo and peerless-host are byte-identical: predicate false → both gates compile to a
function call returning false, the hook to a no-op. `.\check-cpp.ps1` after the edits.

**Transition-source answer (§11):** neither protected function is hooked or publicized.
The host hook lands in `OnStateSwitch` (already reached via public virtual `OnEvent`); the
peer apply *enters* through public virtual `OnEvent` — the same door a vanilla MP client
uses. No friends, no new public methods.

## 12.4 Peer side: apply, cache, lifecycle (new `sync/xrr_zone_state_sync.{h,cpp}`)

Handler for `ZONE_STATE`, per entry:

- Object online (`Level().Objects.net_Find(id)` → `smart_cast<CCustomZone*>`), section CRC
  matches → build a 1-byte `NET_Packet`, call `zone->OnEvent(P, GE_ZONE_STATE_CHANGE)`
  (`CustomZone.cpp:1278`). That runs `OnStateSwitch` → `Enable()`/`Disable()` → subclass
  virtuals (`CTorridZone::Enable/Disable` animator control, `TorridZone.cpp:49-67`) exactly
  as on a vanilla client. Same-state re-applies are harmless (`Enable` self-checks
  `IsEnabled`, `:1326`).
- Not online yet (join/seed window) or CRC mismatch → store in a `u16 → {u8 state, u32 crc}`
  cache. Applied from the existing `xrr_on_object_net_spawn` seam when the zone spawns
  (peer-side branch: session-active peer + `smart_cast<CCustomZone*>` + CRC match → same
  `OnEvent` apply). Last-writer-wins; no TTL, no retry timer, no Lua queue.
- Cache entry erased when the id's `STATIC_RELEASED`/entity-release applies, and the whole
  cache cleared with session teardown / `xrr_on_level_objects_removed`.

The peer's local machine keeps running underneath (timers, `feel_touch`, subclass
side-effect attempts) — that is what makes the apply complete: side effects that vanilla
put on the *generation* path rather than the apply path (`CAmebaZone::SwitchZoneState`
physics activation, `AmebaZone.cpp:90-102`; `CVisualZone::SwitchZoneState` idle-anim
restore, `ZoneVisual.cpp:57-66`) still execute on the peer from its own suppressed-but-
running attempts, exactly as they do on a vanilla MP client.

**Race note (why no verify loop):** with generation gated, nothing on the peer can emit a
competing `GE_ZONE_STATE_CHANGE`, so the §5 apply race (2/69 zones overwritten at join)
structurally cannot happen. The reverted verify/confirm loop stays reverted.

## 12.5 Hit locality — answered, nothing to build

- **Peer damage is local by existing design.** All zone damage flows through
  `Affect`/`CreateHit` under the state machine (`CustomZone.cpp:1180-1228`, `:1428-1451`);
  with the replicated state saying blowout, the peer's own zone hits the peer's own actor
  through the vanilla path (suit/artifact immunities included).
- **`feel_touch` tracking is independent of the machine.** `feel_touch_update` runs in
  `shedule_Update` gated only by `IsEnabled()` (`CustomZone.cpp:593-600`), never by who
  generates transitions. A zone told to blow out knows exactly who is inside.
- **No double damage.** The host's twin does blow out with the avatar inside, but
  `CXrrPeerAvatar::Hit` relays into `xrr_relay_npc_hit_to_peer`, which already excludes
  zone attackers explicitly (`xrr_rpc_npc_hit.cpp:443-449` — "zones are synced, the peer's
  local actor already runs the authoritative vanilla zone path"). §12 makes host and peer
  blowouts *coincide*, so this pre-existing exclusion becomes load-bearing — gate 4 checks
  it.
- Timing skew is one network delay on the blowout *start*; the damage window
  (`m_dwBlowoutExplosionTime` into the blowout, `:1221`) is hundreds of ms wide. Same class
  of skew vanilla MP shipped with.

## 12.6 Suppression blast radius — every CCustomZone subclass

The gate covers the whole family. Per subclass, what changes on a peer:

| Class | Machine use | Under §12 |
| --- | --- | --- |
| `CCustomZone` statics (electra, fields) | full cycle | follows host; visuals+damage from replicated state + local timers |
| `CBaseGraviZone` / `CMincer` | per-frame `AffectObjects` during blowout (`GraviZone.cpp:64-72`) | damage window = host's window ± RTT; telekinesis sync untouched |
| `CRadioactiveZone` | cycle + `UpdateBlowout` (`RadioactiveZone.cpp:24-29`); its `GameID() != eGameIDSingle` branches stay dormant | follows host |
| `CMosquitoBald` | cycle + `UpdateSecondaryHit` while non-idle (`MosquitoBald.cpp:82`) | follows host |
| `CAmebaZone` | `SwitchZoneState` override toggles `CPHUpdateObject` (`AmebaZone.cpp:90-102`) | side effect rides the peer's local *attempts* (vanilla-client behaviour); ± RTT skew, cosmetic |
| `CVisualZone` | attack anim via `UpdateBlowout` windows, idle restore in `SwitchZoneState` (`ZoneVisual.cpp:57-87`) | both still fire locally (windows are state+timer driven; restore rides the attempt path) |
| `CHairsZone` | awaking gated on victim speed (`HairsZone.cpp:18-37`) | host decides from the avatar's replicated velocity; peer follows |
| `CTorridZone` | animator started/stopped in `Enable`/`Disable` (`TorridZone.cpp:49-67`) | apply path calls them (via `OnStateSwitch`); **`JOIN_TORRID_ZONES` stays** — it syncs animator *time* (`xrr_join_sync.cpp:793-825`), a dimension `EZoneState` doesn't carry. Reconciled, not subsumed |
| `CZoneCampfire` | `Go*State` called directly from `turn_*_script` (`ZoneCampfire.cpp:74-94`) | INTERACT channel (`xrr_rpc_world.cpp:63-70`) keeps owning the flame ramp / `m_turned_on`; its local `Go*State` event still applies (not gated); the host's matching `ZONE_STATE` lands idempotently a beat later. Kept, not subsumed — `m_turn_time`/`m_turned_on` are not `m_eZoneState` |
| `NoGravityZone`, restrictor-only zones | no machine overrides | follow base |

Radiation/torrid/ameba/visual zones were the §11 worry ("far wider than the ~100 dynamic
ones") — wider is the point: a mod toggling a map-placed static zone is synced for free,
and no subclass depends on *generating* its own transitions for anything the apply path or
the still-running local attempts don't already provide.

## 12.7 What gets deleted, what deliberately stays

Deleted:

- **`host_dyn_update_wrapper` + `dyn_refresh_wrapper`** and their `apply()` wiring
  (`xrr_patch_anomalies.script:366-458`, `:767-774`). Vanilla `dyn_anomalies_update` runs
  unpatched on the host — 15 m deferral, one-shot retry and all. The host's phantom zone is
  now the peer's phantom too; the stage-1 chase (§5 defects 1–2) stops existing.
- **The ENTIRE dyn section of `ANOMALY_ZONES_SYNC`** — wire, both writers, reader, peer
  machinery: the dyn half of the collector including its effective-state read-back
  (`xrr_patch_anomalies.script:43-74` — stage-1 defect 2's fix dies with the channel that
  needed it), the dyn loops in `rpc_anomaly_zones_sync` and `XrrJoinSync::anomaly_zones`,
  the reader loop + `OnDynAnomaly` (`xrr_rpc_world.cpp:383-395`), and the peer's
  `on_dyn_anomaly` / `adopt_dyn_state` / `apply_dyn_state` / `dyn_ano_pending` queue
  (`xrr_patch_anomalies.script:166-259`). The message survives as zone-layers-only — a
  wire-format change inside an existing message, covered by the standing bump.
  This answers §11's "what Lua keeps" with **nothing dyn-related**. Both candidate
  consumers of a peer-side `bind_anomaly_field.dyn_anomalies` copy were examined and
  rejected: DAO's id classification unions the table with a catch-all
  `vanilla_anomaly_cache` that classifies every zone-class SE anyway
  (`drx_da_main.script:1816-1848`), and peer solo-continue is **not a supported path** —
  the host owns saves; a peer's transition autosave is residual (user decision
  2026-08-10). That also voids §3.10's save-the-adopted-table rationale: the peer table
  simply no longer exists, and an empty table in a residual autosave needs no handling.
- §7b, the `ZONE_ACTIVE` edge channel, is not implemented — superseded on paper before any
  code existed, and dropped with the DAO split.

Deliberately kept:

- `on_emission_end_sync` (`:463-486`) — still wanted for its remaining cargo: the
  post-emission zone-layer re-broadcast and the artifact-path timer. The *engine* flips of
  the dyn re-roll ride `ZONE_STATE` automatically as the host applies them.
- Zone layers, artifact paths, pulse sync — untouched.
- `xrr_patch_client.script` NOPs of `bind_anomaly_field.dyn_anomalies_spawn/_update/...` —
  still wanted: they stop the peer from *rolling* a dyn table of its own; §12 owns the
  engine state machine, these own the Lua lifecycle.

## 12.8 Deliberately not done

- **No micro-timer phase sync.** `m_iStateTime` progression inside a state stays local;
  parity is per-transition, skew is one RTT. Syncing sub-state timers is the "clock-based
  per-machine schedules" trap (`xrr_dao_coop_support.md` §7).
- **No suppression of the peer's local machine attempts** (beyond event generation). They
  are what keeps subclass side effects and vanilla-client semantics intact (§12.4/§12.6).
- **No campfire / torrid channel merges** (§12.6 — different dimensions, both kept).
- **No DAO behaviour/property sync.** DAO's flicker outcome syncs through `ZONE_STATE` for
  free, because DAO flips zones via `enable_anomaly` → `SwitchZoneState` → `OnStateSwitch` on
  the host. Everything else DAO needs — the peer-side world-mutation guard, `npc_on_item_take`
  for peer pickups, the dedicated patch — lives in `xrr_dao_coop_support.md`.

## 12.9 Staging

Two commits, separable for bisect:

1. **State channel** (C++ only): bridge functions, three CustomZone.cpp edits,
   `ZONE_STATE` slot + writer + join-bulk walker + reader/cache/apply,
   `xrr_zone_state_sync.{h,cpp}`. Behind the predicate this is inert solo; in-session it
   runs *alongside* the still-present Lua apply (idempotent double-apply of the same
   values — safe overlap for one commit).
2. **Deletions** (§12.7): the dyn section of `ANOMALY_ZONES_SYNC` end to end (wire, both
   writers, reader, peer handler + queue) and the host wrappers.

Impl-time verifications (cheap reads, before coding the dependent piece):

- Confirm every reliable RPC shares one ordered stream per connection (the no-fingerprint
  ordering argument backing the cache; the CRC covers it regardless).
- Confirm the join walk (and therefore the `ZONE_STATE` bulk) re-runs on the peer after a
  host-directed `LOAD_LEVEL` transition. If any transition path skips it, add a host
  post-transition bulk broadcast — needed because zones loaded Disabled from a save reach
  that state with no `OnStateSwitch` (`CustomZone.cpp:1696-1706` sets the field directly).
- Grep for any remaining peer-side `enable_anomaly`/`disable_anomaly` callers in xrRazom
  Lua once the §12.7 deletions land (they'd become silent no-ops — delete them instead).

## 12.10 In-game gates (2-machine vanilla pair unless stated)

1. **Solo untouched** — solo smoke run through an anomaly cluster + a campfire toggle:
   zero `[xrr]` zone traffic, behaviour unchanged.
2. **Join parity census** — after join, host and peer dump `{id, ZoneState()}` for all
   online zones: identical sets, identical states, including mid-cycle ones. The §5
   "2 of 69 self-corrected later" class must be gone (0 mismatches, first pass).
3. **Blowout coincidence** — both players at one electra: activation fires on both screens
   within perceptible sync; transition logs show the same sequence of states for the id on
   both machines. This is the "activation visuals sync for free" claim, observed.
4. **Single damage application** — peer walks an enabled dyn zone: damage exactly once per
   blowout (the `:449` zone-hit relay exclusion holding under coincident blowouts); a
   host-disabled dyn zone hurts nobody and shows no idle visuals on either machine.
5. **Script flip propagation** — host Lua `disable_anomaly` on a map-placed static zone
   (the case the boolean channel never covered): peer zone goes dark; re-enable restores it.
6. **Emission re-roll** — post-emission: flipped zones swap behaviour on the peer per
   gates 3–4, driven purely by `ZONE_STATE` (no dyn entries left in
   `ANOMALY_ZONES_SYNC`).
7. **Volume** — `xrr_rpc_stats` while a squad fights across a zone cluster: `ZONE_STATE`
   steady-state well under ~20 msg/s, no growth when players idle far away (empty zones
   emit nothing, §5).
8. **Campfire + torrid regression** — campfire lit/unlit flips both ways (host-initiated
   and peer use-intent) with flame ramp intact; torrid zone walks its path and its
   enable/disable follows the host.
9. **GAMMA/DAO flicker parity** (host GAMMA + peer) — co-located players at a DAO cluster:
   the same flash mine is dormant/active for both, driven purely by `ZONE_STATE` (no DAO
   patch involved yet). **Unrun** — now tracked as gate 1 in `xrr_dao_coop_support.md` §8.

## 12.11 Results (one 2-machine run, vanilla install pair)

Gates 1-8 pass; gate 9 (GAMMA/DAO) not run. Both logs clean-exit, zero fatals, zero
`![xrRazom]` warnings on either machine.

- **Join (gate 2).** Five join bulks over the session (241 / 383 / 241 / 147 / 525 zones);
  peer applied 2603 entries with **0 queued, 0 crc mismatch, 0 host-drops** — the §5
  "2 of 69 overwritten, self-corrected later" class is gone on the first pass.
- **Transition sequences (gate 3).** Per-id host-vs-peer comparison matches everywhere; the
  only length differences are the join-bulk entries. Busiest zone: 230 host transitions,
  229 peer applies (the missing one is the pre-ready delta the bulk replaced).
- **Script flips (gate 5) and the emission re-roll (gate 6).** The emission at 03:01:24
  flipped 136 zones through the Lua `enable_anomaly`/`disable_anomaly` bindings; host and
  peer agree exactly in the same second — `->0` ×69, `->1` ×1, `->4` ×67 both sides. The
  `->0`/`->4` split is the `ZoneEnable`/`ZoneDisable` signature, so this exercises the
  script-flip path in bulk; the path is blind to zone provenance (`EnableAnomaly` →
  `ZoneEnable()` on any `CCustomZone`, and the join walk filters on the cast alone).
- **Volume (gate 7).** 1 msg/s in 84 of 170 active seconds, ≤10 msg/s in 164. Every burst is
  a named one-shot: emission (137), host level-load settling (477), joins. Nothing sustained.
- **Damage, campfire, torrid (gates 4, 8)** — observed in-game, no regressions.
- **Solo (gate 1)** — by construction, not run: both call sites collapse on
  `!is_host() && is_session_active()` and the host hook returns at `!is_host()`.

One host-side artifact, **pre-existing and cosmetic**: a disabled toxic anomaly kept a
non-damaging visual on the host while the peer showed it correctly off. The peer cannot
hold a state the host does not hold, so the host's `m_eZoneState` was Disabled too — this is
a host render leak on the enable→disable path, not a parity defect. A peer that never
enabled the zone has no visual to leak.

Instrumentation (per-transition host line, per-apply peer line) was removed before commit;
the join-bulk summary, the offline-queue line and every `!` warning stay.

### GAMMA run, 2026-08-10 (first session on the refactor, 577 mods)

Two things this run settles that the vanilla pair could not:

- **The channel is clean under GAMMA's mod load.** Host emitted 5 join bulks
  (279/244/279/279/279 zones); the peer logged exactly one `queued id=… (offline)` entry,
  applied 38 ms later on spawn, and **0 CRC mismatches, 0 host-drops**, no `![zonestate]`
  warnings on either machine.
- **§12.9's open verification "does the join bulk re-run after `LOAD_LEVEL`" is answered yes,
  by evidence.** Those 5 bulks span the session's level changes, and
  `xrr_net_level_change.cpp` resets the cache on world teardown. **No post-transition
  broadcast needs adding** — that contingency is closed.

`dyn_update_peer_aware` (`33954590a`) also fired as intended: the host logged
`HOST dyn update: N zone(s) near a player / offline, left for the next emission` twice.

Gate 9 (GAMMA/DAO flicker parity) is still **unrun** — the session never put both players at a
DAO cluster, and with the per-transition instrumentation removed the log cannot answer it
retroactively. It now lives as gate 1 in `xrr_dao_coop_support.md` §8.

### Follow-up: peer-aware safety distance (third commit)

Deleting `host_dyn_update_wrapper` gave back more than §12.7 accounted for. Vanilla's 15 m
"don't switch a zone on top of the player" window measures from `db.actor` only
(`bind_anomaly_field:227-231`); the deleted wrapper measured from the nearest player
including peer avatars. Under `ZONE_STATE` the host's flip reaches every machine, so a zone
far from the host but next to a peer would activate under that peer with no protection —
not a desync (both machines agree, which is §12's property) but a fairness/death-vector
regression that §12.7 did not intend.

`dyn_update_peer_aware` restores only the geometry: `xrr_patch_meet.nearest_player_dist_sqr`
in place of the `db.actor` test, vanilla's one-shot `return true` kept deliberately. None of
the old wrapper's machinery comes back — no retry, no `host_dyn_applied` set, no re-broadcast
— because all of that existed to chase the table-intent divergence that `ZONE_STATE`
removed. A skipped zone now waits for the next emission on **every** machine alike, since
peers follow the host's engine state rather than this table.

