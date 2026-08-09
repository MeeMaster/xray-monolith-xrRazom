# Dynamic anomalies → world seed: implementation plan

Stage 1 (§1-5): vanilla dyn anomalies become seed cargo, exclusion machinery deleted.
Stage 2 (§6-10): DAO gap coverage — three structural gap fixes + one dedicated mod patch.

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

### 7b. `ZONE_ACTIVE` edge channel (covers #2 for DAO, SSFX, and any future zone-flipping mod)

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
