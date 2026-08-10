# Dynamic anomalies → world seed: implementation plan

Stage 1 (§1-5): vanilla dyn anomalies become seed cargo, exclusion machinery deleted.
**SHIPPED `d4a31a662`**, verified over three 2-machine runs (results in §5).

Stage 2 (§6-10): DAO gap coverage. **§7b is superseded** — see §11. Testing stage 1
established that the thing worth owning is not "is this zone enabled" but the zone's
whole engine state, and that owning it host-side subsumes §7b, the boolean channel
that stage 1 built, and per-machine activation visuals, all at once.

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
  mirror-torch guard and the item-intent hook). DAO's peer-side release sweeps iterate DAO's own
  mdata tables, which are empty on a peer that never spawned — inert in practice. Residual B4-class
  risk (stale peer-local mdata naming live host ids) is pre-existing and out of scope here.

## 2. Ownership after the migration

```
existence + identity + CSE state    WORLD SEED           join walk + runtime delta; real
(vanilla dyn + DAO + any future     (JOIN_WORLD_SEED)    Spawn_Write/UPDATE_Write — actual shape,
runtime-minted zone)                                     no reconstruction
release voice                       STATIC_RELEASED      already firing; becomes the ONLY voice
on/off boolean (vanilla dyn table)  ANOMALY_ZONES_SYNC   {id, section, enabled}, current level
```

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

# Stage 2 — DAO gap coverage

Target mod: `234- Dynamic Anomalies Overhaul - Demonized` (`drx_da_main.script`, 3541 lines, plus
`drx_da_main_artefacts*.script`). Stage 1 already gives DAO zones existence/shape/release parity
(they are seed cargo). This stage covers what the seed cannot: live behaviour divergence and
peer-side lifecycle hazards. Per the triage discipline, every item below is classified
**general gap** (structural fix, own commit) or **mod-specific** (dedicated patch).

## 6. DAO runtime surface — investigated mechanisms

| # | Mechanism | Evidence | Co-op status after stage 1 |
| --- | --- | --- | --- |
| 1 | Zone spawn/respawn lifecycle: level entry + post-emission 50/50 global clean (`last_surge_time` vs per-level `time`) | `:1607-1698`, `:2901-2927` | Host-side: covered (seed delta + `STATIC_RELEASED`). Peer-side: create side blocked by the C++ alife-spawn gate, nil-safe (`:1225-1228`, `:1480`) — log spam only |
| 2 | **On/off flicker behaviour**: per-zone random `time_active` 6.5-15 s / `time_cooldown` 2.2-3.8 s, rolled per machine per level entry (`generate_random_anomaly_properties` `:1015-1021`), applied to online objects via `enable_anomaly`/`disable_anomaly` (`:1739-1768`) | `:1714-1768` | **GAP.** Peer's `anomalies_properties` is empty → behaviour queue never registers (`:1716-1718`) → peer copies stay permanently enabled while the host's flicker. Host walks a dormant mine; peer gets zapped |
| 3 | **Flash mine vs monster**: `monster_on_before_hit` → `safe_release_manager.release(alife_object(monster:id()))` | `:3036-3041` | **GAP (B4 class).** Fires on the peer for **mirror** monsters (zones are live locally). Lua `alife():release` is unguarded on peers (`alife_simulator_script.cpp:289-315`) → mirror server-object release, the B4 crash path. B4's release guard is designed (`BLOCKER_PLAN.md` §B4) but **not yet implemented** |
| 4 | **Flash mine vs actor**: time travel — `level.change_game_time(0, 3-8h, 1-59m)` + weather reselect + `time_forwarded` flags | `:2947-2956` | **GAP.** A peer stepping in runs it locally → peer clock diverges from the host (host is time authority). Local health/thirst effects (`:2958-2992`) are fine |
| 5 | **Artefact table leak on peer pickup**: DAO artefacts spawn host-side (`:1477`, world-items channel covers them); host's `updated_anomaly_levels[lvl].artefacts[id]` is cleaned only by `actor_on_item_take`/`npc_on_item_take` (`:2930-2941`) | `clean_artefacts_on_level` `:1435-1448` releases table ids **without a parent check** | **GAP.** No host-side callback fires when a *peer* picks up a world item (verified: nothing in our scripts fires `npc_on_item_take`) → the id stays in the table → next artefact refresh releases the item **out of the peer's inventory** |
| 6 | **Pstor-fed "old anomalies" sweeps**: `load_var(db.actor, "drx_da_anom_id_<smart>_<j>")` → `remove_anomaly_obj`/`sim:release` | `:771-803`, `:911-934`, force-clean variant `:3417+` | **GAP (B4-adjacent, DAO-specific trigger).** The actor pstor replicates host→peer (`xrr_actor_pstor_synced_to_peers`), so a peer reads the HOST's legacy DAO keys and releases those ids locally. Only fires for saves that ran old DAO versions — rare but live |
| 7 | Emission handler on the peer: `actor_on_interaction("anomalies", …)` fires locally (synced surge; our own `on_emission_end_sync` host-gates against exactly this callback) → 50/50 `clean_dynamic_anomalies_global` + artefact respawn | `:2901-2927` | Mostly inert on peer (own tables empty) **except** #6's pstor arm and blocked-create log spam |
| 8 | Artefact movement between anomalies (`move_artefact`, per-frame `update_artefacts`) | `drx_da_main_artefacts_movement.script:117-175` | Peer-side inert (empty tables). Host-side movement is script-driven position drift the item channels don't re-broadcast → cosmetic host/peer position skew, self-corrects on pickup (id-keyed). **Deferred** |
| 9 | MCM force-clean button → `force_clean_dynamic_anomalies_global` | `:3161-3165` | Same sweep class as #6; peer-side must be inert |

DAO reads `bind_anomaly_field.dyn_anomalies` and its own tables only to *classify* ids
(`:1806-1848`); seed-delivered zones land in its `vanilla_anomaly_cache`, so detection/notify
features work on the peer off live objects. No interference with stage 1.

## 7. Structural fixes (general gaps — one commit each)

### 7a. B4 release guard, creature-scoped (covers #3, Snipers Remover, the whole class)

In `CALifeSimulator__release` (`alife_simulator_script.cpp:289`): during a peer session, a
Lua-initiated release of a **creature-class** server object (`CSE_ALifeCreatureAbstract`,
`CSE_ALifeOnlineOfflineGroup`, player dummies) becomes a logged no-op — creatures are
host-authoritative end to end; the host's own release replicates as the mirror teardown.
Deliberately creature-scoped: peers legitimately Lua-release world objects in our own flows
(`xrr_patch_client:831,867,1029`), so a blanket block would break them; every known crasher in the
class (DAO flash `:3040`, `grok_sniper_remover`) releases creatures. Solo/host byte-identical
(`xrr_is_peer_session()` gate). DAO's `s_hit.power = 0` / `ret_value = false` still run peer-side —
harmless local cosmetics; the host's flash releases the real monster and the mirror follows. **No
per-mod change needed for #3 once this lands** (BLOCKER_PLAN's stated goal).

### 7b. `ZONE_ACTIVE` edge channel — **SUPERSEDED by §11, do not implement**

Kept for the reasoning only. It syncs one derived bit (`enabled`) of a state the host already
owns in full, still lands the apply through Lua, and leaves activation visuals per-machine.
§11 replicates the state itself and gets this for free. Original text follows.

Every script flipper goes through one seam: `CScriptGameObject::EnableAnomaly` /
`DisableAnomaly` (`script_game_object_script3.cpp:343`). Hook both via an `xrr_engine_bridge`
free function: host + session-active + **state actually changes** (read the zone's current active
flag first — DAO re-applies aggressively and identical writes must cost no wire) → broadcast
`{u16 id, str section, u8 active}` reliable, new `XrrMsgType` slot at the end of the world section
(read the next-free slot off `xrr_net_rpc.h` at impl time; no proto re-bump — unpublished branch).
Peer apply in `xrr_patch_anomalies`: object online → apply directly; offline → the existing
2 s-retry/TTL pending queue, **fingerprinted with the wire section** per
`engine_deferred_id_keyed_queues`. No echo risk: the broadcast site is host-gated, and peer-side
applies go through the same Lua methods but never broadcast.

Interplay with the boolean channel: `ANOMALY_ZONES_SYNC` remains the owner of the vanilla dyn
**table** (persistent roll, join snapshot, offline zones); the edge channel mirrors **live engine
flips**. When `host_dyn_update_wrapper` applies table state, the edge fires too — same value on
the peer, idempotent, not two owners (table vs live state are different concepts). Join-time DAO
flicker state converges within one flicker period (≤ ~19 s) per online zone; acceptable.

Volume: only online zones flip (`:1747-1748`), cycle ≥ ~9 s → tens of msgs/s worst case near
players. Trivial for the reliable stream.

### 7c. Host fires `npc_on_item_take` for peer pickups (covers #5 and the class)

At the single host-side site where a peer's pickup verb completes (the use-intent pickup /
`xrr:stash_pickup` handlers), fire `SendScriptCallback("npc_on_item_take", avatar_obj, item_obj)`
— the vanilla contract for "another agent took an item", so every mod tracking takes by id gets
peer pickups for free: DAO's artefact table (`:2939-2941`), DAO artefact movement's stop-on-take
(`drx_da_main_artefacts_movement.script:193`), and anything else in the 577. Session-only (the
site only executes in co-op); solo byte-identical. Risk note: mods' `npc_on_item_take` handlers
receive a CActor-backed avatar instead of a stalker — DAO ignores the npc arg entirely; the
callback is the correct world-model semantic regardless.

## 8. Mod patch — `xrr_patch_drx_da.script` (one dedicated patch, own commit)

GAMMA-only; guard registration on `drx_da_main` existing. Two halves:

**Peer half — silence the world-mutating lifecycle.** Session-gated wrappers (vanilla behaviour
outside a session), patching the **callees, not the registered callbacks** — DAO's registered
callback values are captured at `on_game_start`/`load_state` (`engine_lua_class_method_copy`
class of trap), but their bodies call these module functions *by name*, so module-table
replacement redirects them at call time:

- NOP on peer: `drx_da_update_dynamic_anomalies`, `clean_dynamic_anomalies_global`,
  `clean_dynamic_anomalies_on_level`, `clean_old_dynamic_anomalies_on_level` (#6),
  `clean_artefacts_on_level`, `spawn_artefacts_on_level`,
  `update_dynamic_anomalies_on_level_after_surge`, `force_clean_dynamic_anomalies_global` (#9),
  `remove_anomaly_obj` (defence in depth).
- Keep untouched: settings/psy handling, behaviour queue (inert on empty tables), pos-tree build
  (feeds detection off the vanilla cache, works on seed-delivered zones), hit effects.

**Flash time-travel via the use-intent seam (#4).** On the peer, wrap
`anomalies_hit_functions.zone_mine_flash`: keep all local actor effects, replace the
`change_game_time`/weather/`time_forwarded` block (`:2953-2956`) with a
`drx_da:flash_time` use-intent verb (obj_id = the zone id, args = `"h:m"` — the envelope already
carries a free-form args string, `handle_use_intent`, `xrr_rpc_world.cpp:151-176`). Host half
registers the verb in `xrr_use_intent.register`: apply `level.change_game_time` + weather
reselect + `time_forwarded` flags host-side; the existing time sync carries the jump to every
machine. Host player hitting the flash runs DAO's vanilla function unchanged.

## 9. Deliberately not done (stage 2)

- **Artefact movement drift** (#8) — cosmetic, self-corrects on pickup. Revisit only if reports.
- **Peer solo-continue orphans**: seed-persisted DAO zones in a peer's save are unknown to that
  machine's DAO tables, so its cleanup never removes them — orphan anomalies accumulate only
  across co-op world-sets, are thematically harmless, and reconcile on rejoin. Syncing mod mdata
  would be a new general seam; not worth it for this.
- **MCM parity**: the config fingerprint covers `pSettings`, not MCM state. Divergent DAO MCM
  settings between machines stay the operator's responsibility (docs note, no code).
- Per-zone behaviour *properties* sync (syncing DAO's random schedules) — rejected: clock-based
  per-machine schedules can't stay aligned; the edge channel syncs the outcome instead.

## 10. Stage 2 verification

Order: 7a → 7b → 7c → 8 (the patch depends on 7b for parity and 7c for the artefact table).
Static: `luajit` parse per script, `check-cpp.ps1` per C++ edit. In-game (GAMMA host + peer):

1. **Flicker parity** — host + peer at the same DAO zone cluster: edge broadcasts in host log,
   peer applies matching ids; the same mine is dormant/active for both players.
2. **Flash vs monster** — lure a mutant into a flash mine with the peer adjacent: no peer CTD;
   guard logs exactly one blocked release; mirror despawns via the host's release voice.
3. **Flash vs peer actor** — peer steps in: both clocks jump by the same amount (verb rx in host
   log), no peer-local-only time change.
4. **Peer artefact pickup** — peer grabs a DAO artefact: host log shows the take
   (`taken created artefact`); trigger an emission artefact refresh: the item stays in the peer's
   inventory.
5. **Peer emission silence** — after an emission, peer log has no `Deleting anomaly … globally`,
   no pstor-arm releases, no spawn-failure spam beyond the known blocked-create lines.

Impl-time verifications (cheap, before coding the dependent piece): peer-side firing of
`actor_on_interaction("anomalies", …)` (assumed from our own host-gate on that callback); whether
a host-side `change_game_time` auto-broadcasts or the verb handler must call
`XrrWorld():SendTimeChanged()`; the exact host-side pickup completion site for 7c; the zone
active-flag getter for 7b's edge detect; the use-intent sender API on the peer.

---

# 11. Host-authoritative zone state (replaces §7b) — design in §12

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
  reader, the Lua collector, the Lua handler), the peer pending queue with its TTL, §7b, and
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
   writes must cost no wire, carried over from §7b's reasoning).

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
- §7b is not implemented (already superseded on paper).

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
  parity is per-transition, skew is one RTT. Syncing sub-state timers is the §9 "clock-based
  per-machine schedules" trap.
- **No suppression of the peer's local machine attempts** (beyond event generation). They
  are what keeps subclass side effects and vanilla-client semantics intact (§12.4/§12.6).
- **No campfire / torrid channel merges** (§12.6 — different dimensions, both kept).
- **No DAO behaviour/property sync** — §7a (B4 guard), §7c (`npc_on_item_take`), §8 patch
  still own their pieces of stage 2; §12 replaces only §7b. DAO's flicker outcome now syncs
  through `ZONE_STATE` because DAO flips zones via `enable_anomaly` → `SwitchZoneState` →
  `OnStateSwitch` on the host.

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
9. **GAMMA/DAO flicker parity** (host GAMMA + peer; supersedes §10 gate 1) — co-located
   players at a DAO cluster: the same flash mine is dormant/active for both, driven purely
   by `ZONE_STATE` (no DAO patch involved yet).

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
