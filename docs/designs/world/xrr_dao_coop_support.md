# DAO co-op support — Dynamic Anomalies Overhaul

Target mod: `234- Dynamic Anomalies Overhaul - Demonized` (`drx_da_main.script`, 3541 lines,
plus `drx_da_main_artefacts*.script`). GAMMA-only.

Split out of the dyn-anomaly seed migration design on 2026-08-10 (now
[anomaly zones](../../guides/world_sync_objects.md#anomaly-zones)). That doc kept the engine-side
story — vanilla dynamic anomalies becoming world-seed cargo (stage 1), and the
host-authoritative `ZONE_STATE` channel that replaced the on/off boolean. This doc keeps
everything DAO-specific: what the engine work already covers, what it does not, and the
ordered work list for the remainder.

Per the CLAUDE.md triage discipline every item is classified **general gap** (structural fix in
xrRazom proper, own commit) or **mod-specific** (dedicated patch).

## 0. What DAO already gets for free

Nothing in this doc needs re-deriving these — they shipped and are verified:

- **Existence, identity, real per-zone shape, release** — DAO zones are world-seed cargo. They
  are runtime-minted, parentless, `flCanSave`, zone-class, so they pass
  `xrr_is_static_world_seed_se` untouched; they ride the join walk, take the runtime delta
  when they come online host-side, and release through `STATIC_RELEASED`. DAO's randomized
  radii (`drx_da_main.script:1220-1243`) survive because the seed ships the real
  `Spawn_Write`, not a reconstruction. Seed migration doc §1, §2.
- **The whole engine state machine, on/off included** — `ZONE_STATE`
  (`sync/xrr_zone_state_sync.cpp`), host-authoritative for every `CCustomZone`. Seed migration
  doc §12.
- **A peer cannot mint anomalies.** The C++ alife-spawn gate blocks Lua `alife():create` on a
  connected peer (`alife_simulator_script.cpp:629-656`).

DAO reads `bind_anomaly_field.dyn_anomalies` and its own tables only to *classify* ids
(`drx_da_main.script:1806-1848`); seed-delivered zones land in its `vanilla_anomaly_cache`, so
detection/notify features work on the peer off live objects. No interference with the seed.

## 1. Provenance — section-number map

Commits and memory cite the old numbering. Mapping, for archaeology:

| Old (dyn-anomaly seed migration) | Here |
| --- | --- |
| §6 mechanism table + §13.1 corrected table | §2 (merged; §13.1's verdicts win) |
| §13.2 (#1 re-scored) | §3 |
| §13.3 (#2 call path) | §4 |
| §7a B4 release guard | §5a (**retargeted** — see §3) |
| §7b `ZONE_ACTIVE` edge channel | **superseded**, not implemented. Seed migration doc §11/§12 replaced it |
| §7c `npc_on_item_take` | §5b |
| §8 mod patch + §13.4 NOP audit | §6 |
| §9 deliberately not done | §7 |
| §10 stage-2 verification | §8 |
| §13.5 session evidence (DAO-relevant half) | §9 |
| §13.6 work list | §10 |

The seed/zone-state half of §13.5 (join-bulk re-run, channel health, GAMMA seed census) stayed
in the seed migration doc, where it closes that doc's own open verifications.

## 2. Runtime surface — investigated mechanisms

Verdicts current as of the 2026-08-10 re-audit, against shipped `1280c0961` + `193fe56d9` +
`33954590a`. **Line refs verified against the installed DAO copy** — the original §6 table's
refs were stale by 50–250 lines in several rows.

DAO's own `printf` is gated on `settings.debug_mode` (`drx_da_main.script:138-142`), which is
off in the test environment, so logs carry no DAO diagnostics. Every verdict below is read from
source; the log is used only for what it can prove independently (blocked spawns, zone census,
channel health).

| # | Mechanism | Evidence | Verdict |
| --- | --- | --- | --- |
| 1 | Zone spawn/respawn lifecycle: level entry + post-emission 50/50 global clean (`last_surge_time` vs per-level `time`) | `drx_da_actor_on_update_callback:1656-1698` → `drx_da_update_dynamic_anomalies:1607-1650`; clean at `:1626-1627`, spawn at `:1628-1629` | Host-side: **covered** (seed delta + `STATIC_RELEASED`). Peer-side: **CHANGED SHAPE, worse than the original read** — §3 |
| 2 | **On/off flicker**: per-zone random `time_active` 6.5–15 s / `time_cooldown` 2.2–3.8 s, rolled per machine per level entry, applied to online objects via `enable_anomaly`/`disable_anomaly` | `register_anomalies_behaviour:1714-1769` (flips at `:1758`/`:1765`); rolls at `generate_random_anomaly_properties:1015-1021` | **CLOSED by `ZONE_STATE`** — §4. Residual is skew, not divergence. Gate still unrun (§8 gate 1) |
| 3 | **Flash mine vs monster**: `safe_release_manager.release(alife_object(monster:id()))` | `anomalies_monster_hit_functions.zone_mine_flash:3036-3041`, dispatched from `monster_on_before_hit:3093-3100` | **GAP (B4 class), two-stage.** Fires on the peer for **mirror** monsters (zones are live locally). Stage one is NOT a release: srm's queue force-switches an online object **offline** first (sticky `set_switch_online(false)`; our fingerprinted callback copy, `xrr_patch_client.script:85-89`) and releases only after the binder dies — the mirror is torn down before any release verb runs. Stage two is the unguarded release (`alife_simulator_script.cpp:289-326`: only the mirror-torch guard `:302` + item-intent hook `:311`). §5a — the verb gate alone covers only stage two |
| 4 | **Flash mine vs actor**: time travel — `level.change_game_time(0, 3–8 h, 1–59 m)` + weather reselect + `time_forwarded` flags | `anomalies_hit_functions.zone_mine_flash:2947-2993`, `change_game_time` at `:2953` | **GAP.** A peer stepping in runs it locally → peer clock diverges from the host (host is time authority). Local health/thirst effects (`:2958-2992`) are fine. §6.2 |
| 5 | **Artefact table leak on peer pickup**: DAO artefacts spawn host-side (`spawn_artefact_on_smart:1477`, world-items channel covers them); the host's `updated_anomaly_levels[lvl].artefacts[id]` is cleaned only by the take callbacks | `clean_artefacts_on_level:1435-1448` releases table ids **without a parent check**; cleanup only via `actor_on_item_take:2930-2937` / `npc_on_item_take:2939-2941` | **GAP.** No host-side callback fires when a *peer* picks up a world item (**re-verified** 2026-08-10: nothing under `xrRazom/gamedata/scripts/` or `src/xrGame/xrRazom/` fires `npc_on_item_take`) → the id stays in the table → the next artefact refresh releases the item **out of the peer's inventory**. §5b |
| 6 | **Pstor-fed "old anomalies" sweeps**: `load_var(db.actor, "drx_da_anom_id_<smart>_<j>")` → release | `clean_old_dynamic_anomalies_on_level:771-803` (→ `remove_anomaly_obj`); **second arm** inline in `clean_dynamic_anomalies_global:911-937` (`sim:release` at `:924`); third in `force_clean_dynamic_anomalies_global:3417+` | **GAP — three sweep sites, two release verbs**, not the one the original table recorded. The host's `drx_da_anom_id_*` keys are outside the pstor essentials allowlist, so they never reach a peer ([session_lifecycle.md](../../guides/session_lifecycle.md#actor-pstor-and-m_data)); a peer's sweep reads only its own pstor, restored from PeerDb. Whatever ids that holds, the peer releasing them locally is the B4 shape, silenced by §6.1. Only fires for saves that ran old DAO versions — rare |
| 7 | Emission handler on the peer: `actor_on_interaction("anomalies", …)` fires locally (synced surge) → 50/50 global clean or artefact refresh | `actor_on_interaction:2901-2928`; arms at `:2916` and `:2923-2924` | **GAP — "mostly inert" was the wrong read.** *Both* arms mutate the world: `clean_dynamic_anomalies_global`, or `clean_artefacts_on_level` + `spawn_artefacts_on_level`. Untested — no emission occurred in the archived run |
| 8 | Artefact movement between anomalies (`move_artefact`, per-frame `update_artefacts`) | `drx_da_main_artefacts_movement.script:117-175` | Peer-side inert (empty tables). Host-side movement is script-driven position drift the item channels don't re-broadcast → cosmetic host/peer position skew, self-corrects on pickup (id-keyed). **Deferred**, unchanged |
| 9 | MCM force-clean button → `force_clean_dynamic_anomalies_global` | `:3417-3456`, `sim:release` at `:3452`; MCM hook `on_option_change:3161` | **GAP, and the widest of the sweeps**: iterates **every** level in `updated_anomaly_levels`, and unlike #6 has no `in_restrictions` check (`if true then`, `:3446`) |

## 3. #1 in detail — the premise that broke

The original table scored #1 as "peer-side: create side blocked by the C++ alife-spawn gate,
nil-safe — log spam only", resting on "DAO's own tables are empty on a peer that never spawned".

The GAMMA peer log disproves that premise as a *structural* claim. At `03:40:06.770` the peer
logged 20 blocked DAO creates:

```
! XRR: alife():zone_mine_gravitational_average blocked on client [3]
! XRR: alife():zone_mine_gravitational_weak    blocked on client [14]
! XRR: alife():zone_mine_blast                 blocked on client [2]
! XRR: alife():zone_mine_electric_weak         blocked on client
```

`zone_mine_*` is minted by no other mod in the modlist, and `zone_mine_blast` is a DAO
`anomaly_radii` key (`:385`). That create is reached **only** from
`drx_da_update_dynamic_anomalies:1628-1629` — whose first two statements, `:1626-1627`, are
`clean_dynamic_anomalies_on_level` and `clean_artefacts_on_level`. **Proof of spawn is proof of
clean.** The peer ran DAO's destructive half. Whether it *found* anything is a function of that
machine's save, not of the architecture. The create being nil-safe
(`drx_da_spawn_anomaly:1224-1228`) was never the protection it looked like.

The consequence the original audit could not have seen:

- `remove_anomaly_obj:760-766` prefers `g_obj:destroy_object()` for an **online** object, and
  falls back to `alife():release` only when offline.
- The `ZONE_STATE` design established that **zones are never offline**
  (`CSE_ALifeSpaceRestrictor::can_switch_offline()` is false; seed migration doc §12.1). So DAO
  always takes the `destroy_object` branch for a zone.
- `destroy_object` → `CScriptGameObject::DestroyObject` (`script_game_object3.cpp:2070-2073`)
  → `object().DestroyObject()`. **There is no xrRazom gate on that path at all.**

So §5a as originally designed — creature-scoped, sited in `CALifeSimulator__release` — covers
**neither the class (world object) nor the entry point (`destroy_object`)** of DAO's primary
zone-removal path. This is what retargets it.

**Not observed firing destructively.** In the archived run the peer logged exactly one
`[zonestate] queued id=10155 (offline)` line, applied 38 ms later on spawn; no zone went
missing, no CRC mismatch. The hazard is latent there, not live.

## 4. #2 — flicker: call path confirmed, and what is left

Confirmed end to end, all host-side:

```
drx_da_main.script:1758  obj:disable_anomaly()   (:1765 enable)
  → CScriptGameObject::DisableAnomaly     script_game_object3.cpp:1118-1130
  → CCustomZone::ZoneDisable/ZoneEnable   CustomZone.cpp:1372-1380
  → SwitchZoneState(eZoneStateDisabled=4 / eZoneStateIdle=0)   CustomZone.h:91-99
  → OnServer() && !xrr_zone_state_is_remote()   CustomZone.cpp:1322   [host: true]
  → GE_ZONE_STATE_CHANGE → drain → OnStateSwitch → xrr_on_zone_state_switch   :1312
  → ZONE_STATE broadcast   xrr_zone_state_sync.cpp:133-149
```

The seed migration doc's §12.11 emission signature — `->0` ×69, `->4` ×67, host and peer
agreeing in the same second — *is* this path exercised in bulk, since `->0`/`->4` is exactly
the `ZoneEnable`/`ZoneDisable` pair. DAO drives it through the same two bindings.

**The two divergence sources the original table named stop mattering, structurally:**

- *Per-machine `time_active`/`time_cooldown` rolls* (`:1015-1021`) — irrelevant. The peer's
  rolls drive `enable_anomaly` calls that `SwitchZoneState`'s gate (`CustomZone.cpp:1322`)
  turns into no-ops. A peer can no longer act on a schedule it rolled.
- *Empty `anomalies_properties` on a peer* — was the accidental protection, now redundant.
  `register_anomalies_behaviour:1716-1718` still early-returns on empty tables, but the engine
  gate means a *non*-empty table (§3 shows that happens) is equally harmless for state.

**Residual: skew, not divergence.** DAO's queue processes 5 ids per tick
(`process_queue(..., nil, 5)`, `:1768`), so a host flip lands one RTT plus one queue slice
later on the peer. The seed migration doc's §12.8 already accepted this class ("parity is
per-transition, skew is one RTT").

**Unverified — the one open item for #2.** §8 gate 1 (co-located players at a DAO cluster) has
**not been run**. The archived GAMMA session never put both players at a DAO cluster, and the
per-transition instrumentation was removed before commit, so the log cannot answer it
retroactively. #2 is closed by construction and by the vanilla-pair bulk evidence, not yet by
observation on DAO.

## 5. Structural fixes (general gaps — one commit each)

### 5a. Peer-side world-mutation guard (covers #3, #6, #7, #9, §3's destroy path, Snipers Remover, the whole B4 class)

**Original design, still the starting point.** In `CALifeSimulator__release`
(`alife_simulator_script.cpp:289`): during a peer session, a Lua-initiated release of a
**creature-class** server object (`CSE_ALifeCreatureAbstract`, `CSE_ALifeOnlineOfflineGroup`,
player dummies) becomes a logged no-op — creatures are host-authoritative end to end; the
host's own release replicates as the mirror teardown. Solo/host byte-identical
(`xrr_is_peer_session()` gate). DAO's `s_hit.power = 0` / `ret_value = false` still run
peer-side — harmless local cosmetics; the host's flash releases the real monster and the mirror
follows.

**What §3 changes.** The creature scope was argued from a real constraint: peers legitimately
Lua-release world objects in our own flows (`xrr_patch_client:831,867,1029`), so a blanket
block would break them. That argument survives — but §3 shows the class needing protection is
*world objects the host owns*, which a creature scope excludes by definition.
**Creature-vs-world is the wrong axis; ours-vs-the-mod's is the right one.**

**Resolved — release gets the create seam's treatment (decided 2026-08-10).** The create gate's
discriminator is not a type test but an **ownership boundary**, stated outright at
`alife_simulator_script.cpp:623-628`: actor-parented spawns (`id_parent == 0`) are exempt
because the peer owns its own inventory, and "the gate blocks only what the host owns: world
spawns and other-parented spawns." Release takes the same rule:

```
peer-session, Lua-facing release / destroy of id:
    ID_Parent == 0   → ALLOW   (the peer's own inventory)
    otherwise        → BLOCK + log   (world- or other-parented = the host's)
```

Why this is the right axis, not just a convenient one:

- **The wire half already exists.** `CALifeSimulator__release:311` already fires
  `xrr_on_alife_actor_item_release(object->ID, object->ID_Parent)` — ITEM_INTENT REMOVE — and
  the comment at `:304-311` says the hook sits at the Lua binding *precisely because*
  `ID_Parent` is still intact there. "Peer releases its own item → host is told" is implemented,
  at the exact site the gate occupies. Perfect mirror of the create side's "delta-inventory
  reporting syncs an item created inside the actor to the host exactly like a pickup".
- **The blocking objection dissolves.** All three cited flows are actor-parented and stay
  allowed: stash-creation's stashed item (`:830`), Quick Release's backpack (`:866`), and
  `use_place` (`:1028`) — which already guards on `p:id() == AC_ID` before releasing. The
  objection was only ever true for a *blanket* block.
- **We already hand-apply this rule.** `xrr_patch_client:981` cancels vanilla's local release
  of a host-owned box and asks the host instead; `alife_release_client`
  (`xrr_core.script:313-325`) is an entire helper whose job is "peer: request host to despawn".
  The gate makes structural what is currently re-implemented per call site.
- **It covers every known crasher with no creature test.** DAO flash vs monster (#3), the pstor
  sweeps (#6), force-clean (#9), §3's `destroy_object` on zones, `grok_sniper_remover` — all
  world- or other-parented. The creature scope was a proxy for "the host owns this";
  `ID_Parent` says it directly.

Rejected in favour of the above: `xrr_is_static_world_seed_se` (`xrr_world_seed.h:20`) requires
a runtime mint (`m_tSpawnID == -1`, `xrr_world_seed.cpp:40`), so it would not protect a
map-placed static zone a mod destroys; `is_se_mutation_eligible` (`xrr_world_seed.cpp:56-61`)
is broader but still a class test where an ownership test is what's wanted.

#### The parentless arm was wrong, and the second run said so

`ID_Parent == 0xFFFF` was read as "world-parented, therefore the host's". It is not: it means
only "in nobody's inventory". The peer runs its own a-life off its own save, so a parentless
entity is just as often *this machine's own* leftover.

Observed, 2026-08-10 verification run (§9b): `release_restr_in_x16.script` scans for
`yan_attack_zombies_space_restrictor` on `on_game_load`, releases it, then gives
`x16_restr_release`. The host had that info from an earlier session and early-returned, so its
copy was long gone; the peer's save still held id 10127. The gate refused the release — and the
script's `give_info` runs regardless of whether the release took, so the peer will never retry.
The entity is stranded in that save permanently.

The class is open-ended (any one-shot cleanup script, vanilla or modded), so per-call-site
exemptions — the `xrr_release_direct` treatment `release_shadow` got — do not scale. **Narrowed
2026-08-10 (user's call): parentless blocks only when the host actually voiced the entity here.**

```
ID_Parent == 0        → ALLOW  (the peer's own inventory)
ID_Parent != 0xFFFF   → BLOCK  (inside something that is not the peer's actor)
ID_Parent == 0xFFFF   → BLOCK iff  xrr_is_static_world_seed_se(se)   (host world fixtures)
                                || xrr_is_mirror_npc(id)             (host-driven creature)
                                || xrr_is_player_dummy(id)           (a peer avatar)
                        else ALLOW
```

Each arm is the channel's own ownership test, so this adds no second source of truth and no new
storage. Every case that motivated §5a still blocks: DAO's zones are runtime-minted seed cargo,
and so are the ids the pstor sweeps (#6) and force-clean (#9) name; `grok_sniper_remover`
releases creatures. Radiation Dynamic Areas is spawn-only.

**Knowingly given up:** host-dropped ground items and helicopters. Neither has a peer-side id
set, and minting one would be a new id-keyed registry carrying the recycled-id hazard
(`engine_deferred_id_keyed_queues`) — more cost than the class is worth while the one known
destructive ground-item sweep (`release_item_manager.clear`) stays hand-gated in
`xrr_patch_client.script`. Map-placed statics both machines hold are also no longer covered;
they diverge only when the two machines' script state has already diverged, which is the x16
situation — where blocking is the worse of the two outcomes.

The rule is one silent predicate (`xrr_is_host_owned_entity`, `xrr_entity_release.cpp`) shared by
the C++ gate and by the Lua binding `xrr_is_host_owned(id)`: the two Lua sites must decide before
they touch local bookkeeping (`alife_record`, the srm queue), so they cannot wait for the thunk.

**The guard must sit at both verbs.** Gating only `CALifeSimulator__release` leaves DAO's actual
zone-removal path (`destroy_object`, `script_game_object3.cpp:2070-2073`) wide open — which is
how #1 came to be mis-scored in the first place.

### The Lua-reachable destructive surface is five verbs, not two

Tracing where actor item **consume** lands (the highest-frequency actor-parented release there
is) exposed this. Consume itself is safe twice over — it is actor-parented, so the ownership
rule allows it, and it mostly does not reach the luabind binding at all. But *why* it doesn't
is the finding: **`_G.alife_release` is ours** (`xrr_core.script:268`, overriding vanilla
`_g.script:2196`), and in-session it routes to `xrr_release_entity`, which is itself Lua-bound
(`xrr_net_script.cpp:1326`). So the idiomatic Anomaly release helper — what nearly every
vanilla and mod script calls — reaches C++ by a completely different door than
`alife():release`.

| Verb a script can call on a peer | Reaches | Gated today |
| --- | --- | --- |
| `alife():release(se, true)` | `CALifeSimulator__release` (luabind glue) | no |
| `alife_release(se)` / `alife_release_id(id)` | `_G.alife_release` → `xrr_release_entity` | no |
| `obj:destroy_object()` | `CScriptGameObject::DestroyObject` | no |
| `xrr_release_entity(id)` | direct, `def(...)` at `xrr_net_script.cpp:1326` | no |
| `xrr_force_destroy_object(id)` | direct, `def(...)` at `:1325` | no |

Consequence: **gating only `CALifeSimulator__release` would catch DAO and miss the entire
`alife_release()` idiom.** DAO happens to use `sim:release(...)` directly
(`drx_da_main.script:765`, `:887`, `:924`, `:3452`), so it would be caught — but
`release_item_manager.script:77` releases world items by explicit `parent_id == 65535` filter
through `alife_release`, and on a peer that is a host-owned-world-item GC sweep. It is
**already peer-gated by hand** (`xrr_patch_client.script:109-129`) — the third instance of this
policy applied per call site, alongside `:981`'s box-release cancel and `alife_release_client`.
That is the smell the structural fix exists to remove.

**Shape: one predicate, gated thunks at each Lua-facing entry.** Exactly the create side's
pattern — `xrr_gated_create` / `xrr_gated_spawn_item*` wrap the real functions rather than
gating them (`alife_simulator_script.cpp:629-651`). Here that means wrapping the luabind
thunks and leaving the C++ symbols untouched, because `xrr_release_entity`'s ~10 C++ callers
are host-directed applies that must always run: ENTITY_RELEASED (`xrr_rpc_alife.cpp:86`),
STATIC_RELEASED (`xrr_alife_send.cpp:686,737`), mirror teardown
(`xrr_mirror_registry.cpp:104`, `xrr_mirror_torch.cpp:280`, `xrr_mirror_weapon.cpp:89`), peer
proxy teardown, pending restore. **Gate the door, not the room** — and that is also why no
scoped bypass window is needed on the release side, unlike create.

**The verb gate has a blind spot, and #3 lands squarely in it: `safe_release_manager`'s
offline arm.** srm never releases an online object directly — its queue callback first forces
it offline (`sim:set_switch_online(id,false)` + `sim:set_switch_offline(id,true)` +
`se_obj:switch_offline()`, our fingerprinted copy `xrr_patch_client.script:85-89`) and releases
only once the binder is gone. For a mirror monster queued by DAO's flash, the mirror is
destroyed by the offline switch **before the gated release is ever reached**, and
`set_switch_online(false)` is sticky — the id can never come online again locally. The switch
verbs are Lua-reachable destructive surface the five-verb table misses. Fix: the queue callback
is already ours — apply the same ownership rule there on a peer (host-owned id → drop the
entry + log; own-inventory id → vanilla). That is structural, not per-mod: srm is base-game
shared infrastructure and every srm caller funnels through this one callback. The raw
`set_switch_online` / `set_switch_offline` / `switch_offline` luabind verbs stay ungated for
now — srm is their only known Lua caller in the destructive role; gate them directly only if a
second exemplar shows up.

Four implementation points, cheap but not settled:

1. **One site breaks: `release_shadow`** (`xrr_net_client.script:19-23`) calls `alife():release`
   directly on peer-local shadow entities the host does not know about — parentless, therefore
   blocked. It needs an ungated alias binding (`xrr_release_direct`, the create side's
   `xrr_create_direct` precedent) or an explicit exemption — "route it through
   `xrr_release_entity`" is not an option: from Lua the only door to that function is the very
   thunk being gated. A choose-one, not an architectural problem.
2. **`destroy_object` needs an SE lookup, not `H_Parent()`.** `CScriptGameObject::DestroyObject`
   holds a `CGameObject`; `engine_deferred_state_seams` records that CSE `ID_Parent` and
   `H_Parent()` diverge, so that entry point must resolve the server entity by id
   (`xrr_server_entity(id)`, `xrr_entity_release.cpp:15-22`) and read `ID_Parent` off it.
   The gate goes in `CScriptGameObject::DestroyObject` (the script binding), never
   `CGameObject::DestroyObject` — engine-internal callers (`NeedToDestroyObject` →
   `shedule_Update` auto-destroy) must keep running.
3. **A blocked release must not leave local bookkeeping half-done.** `_G.alife_release` runs
   `alife_record(se_obj, false)` before calling the now-gated `xrr_release_entity`
   (`xrr_core.script:291-304`), and the srm callback does the same before its `sim:release`
   (`xrr_patch_client.script:94-95`) — a blocked release would unregister a live entity from
   the script-side registry. Both sites are ours: pre-check the ownership rule and bail before
   `alife_record`.
4. **Blocked-verb logging must aggregate.** DAO's force-clean iterates every level, and the
   radiation-areas precedent produced 388 blocked-create lines in one session — log per-sweep
   counts, not one line per id.

Open question worth one line of thought at impl time: the create gate is *armed* from Lua
(`xrr_set_client_alife_create_gate`) and then double-checks `xrr_is_peer_session()` anyway
(`xrr_mirror_registry.cpp:333-341`). Release can probably skip the arming flag and use the
predicate alone.

Once this lands, **no per-mod change is needed for #3** (`BLOCKER_PLAN.md` §B4's stated goal),
and §6's peer half shrinks from crash prevention to noise suppression.

### 5b. Host fires `npc_on_item_take` for peer pickups (covers #5 and the class)

At the host-side site where a peer's pickup completes. **The primary site is not a use-intent
verb** — no generic pickup verb exists (the registered set is `hf:*` + `xrr:stash_pickup`
only), and an ordinary ground pickup — exactly what a DAO artefact gets — rides the engine
take + delta-inventory report, applied host-side in C++ as a reparent onto the avatar. Fire
`SendScriptCallback("npc_on_item_take", avatar_obj, item_obj)` from that C++ apply — the
vanilla contract for "another agent took an item", so every mod tracking takes by id gets peer
pickups for free: DAO's artefact table (`:2939-2941`), DAO artefact movement's stop-on-take
(`drx_da_main_artefacts_movement.script:193`), and anything else in the 577. The Lua verb
handlers that also complete a pickup (`xrr:stash_pickup`, `hf:pickup`'s gift) get the same fire
only if the C++ site doesn't already see them — check at impl time. Session-only (the site
only executes in co-op); solo byte-identical. No wire.

Risk note: mods' `npc_on_item_take` handlers receive a `CActor`-backed avatar instead of a
stalker — DAO ignores the npc arg entirely (`:2939-2941` forwards only `obj`); the callback is
the correct world-model semantic regardless.

## 6. Mod patch — `xrr_patch_drx_da.script` (one dedicated patch, own commit)

GAMMA-only; guard registration on `drx_da_main` existing. Two halves.

Patch the **callees, not the registered callbacks** — DAO's registered callback values are
captured at `on_game_start`/`load_state` (`engine_lua_class_method_copy` class of trap), but
their bodies call these module functions *by name*, so module-table replacement redirects them
at call time.

### 6.1 Peer half — silence the world-mutating lifecycle

Session-gated wrappers (vanilla behaviour outside a session). **The list does not shrink under
`ZONE_STATE`** — the premise that much of it existed to stop the peer mutating zone state does
not hold. No entry was ever about zone state; all nine are existence/world mutation, and
`ZONE_STATE` owns none of that. Existence and state are different concepts.

| NOP on peer | Why it still earns its place |
| --- | --- |
| `drx_da_update_dynamic_anomalies` | `:1626-1627` clean + artefact-clean before the spawn. **Proven to run on the peer** (§3) |
| `clean_dynamic_anomalies_on_level` | → `clean_dynamic_anomalies_on_level_func:806-837` → `remove_anomaly_obj` → `destroy_object` |
| `clean_old_dynamic_anomalies_on_level` (#6) | pstor-fed → `remove_anomaly_obj` → `destroy_object` |
| `clean_dynamic_anomalies_global` | **Narrower under `ZONE_STATE`, not redundant.** Its current-level branch (`:875-878` → `disable_anomalies_on_level:690-695` → `disable_anomaly_obj:685 g_obj:disable_anomaly()`) *is* now a peer no-op — but `clean_artefacts_on_level(k)` (`:874`), the other-level `sim:release` (`:887`) and the pstor arm (`:924`) all still land |
| `force_clean_dynamic_anomalies_global` (#9) | `sim:release` `:3452`, all levels, no restriction check |
| `clean_artefacts_on_level` | `safe_release_manager.release` on table ids, no parent check |
| `spawn_artefacts_on_level` | Blocked by the alife-spawn gate → spam only. **Weakest entry**; keep for the noise, not the hazard |
| `update_dynamic_anomalies_on_level_after_surge` | opens with `clean_dynamic_anomalies_global()` (`:3330`) |
| `remove_anomaly_obj` | Was listed as "defence in depth" — §3 promotes it to the **primary** hazard |

Keep untouched: settings/psy handling, the behaviour queue, pos-tree build (feeds detection off
the vanilla cache, works on seed-delivered zones), hit effects.

The behaviour queue's old justification — "inert on empty tables" — is **upgraded** by
`ZONE_STATE`: it is now inert by construction, since its `enable_anomaly` calls generate no
event on a peer regardless of what its tables hold.

### 6.2 Flash time travel via the use-intent seam (#4)

On the peer, wrap `anomalies_hit_functions.zone_mine_flash`: keep all local actor effects,
replace the `change_game_time`/weather/`time_forwarded` block (`:2953-2956`) with a
`drx_da:flash_time` use-intent verb (obj_id = the zone id, args = `"h:m"` — the envelope
already carries a free-form args string, `handle_use_intent`, `xrr_rpc_world.cpp:151-176`).
Host half registers the verb in `xrr_use_intent.register`: apply `level.change_game_time` +
weather reselect + `time_forwarded` flags host-side; the existing time sync carries the jump to
every machine.

**The host half must dedupe, because co-located players are the normal co-op case.** The flash
hits each actor on its own machine: a host player and a peer (or two peers) caught in the same
blast would each contribute a jump — the host's vanilla function locally plus one verb per
peer. The apply therefore goes through one shared host-side function with a per-zone-id
cooldown window (~10 s; the zone id comes off `s_hit.draftsman`, with a global-window fallback
if it's nil): host wraps `zone_mine_flash` to call it directly, the verb handler calls the same
function, and repeats inside the window are dropped. Losing a *legitimate* second jump from
the same mine within 10 s is not a behaviour worth preserving. Peer-local actor effects
(`:2958-2992`) still run per machine — they use the same `change_hours`/`change_minutes` the
peer rolled and shipped in the args, so local thirst/sleep math matches the applied jump.

**No new `XrrMsgType`** — this reuses `WORLD_USE_INTENT` (0xB2).

## 7. Deliberately not done

- **Artefact movement drift** (#8) — cosmetic, self-corrects on pickup. Revisit only if
  reports.
- **Peer solo-continue orphans**: seed-persisted DAO zones in a peer's save are unknown to that
  machine's DAO tables, so its cleanup never removes them — orphan anomalies accumulate only
  across co-op world-sets, are thematically harmless, and reconcile on rejoin. Syncing mod mdata
  would be a new general seam; not worth it for this.
- **MCM parity — deferred pending a general mechanism (user's call, 2026-08-10).** The config
  fingerprint covers `pSettings`, not MCM state, so divergent DAO MCM settings between machines
  are unnoticed. This is not a DAO problem: MCM holds per-machine settings for a large share of
  the 577-mod list, and any two of them can disagree the same way. A DAO-specific sync would be
  exactly the per-mod treadmill the triage discipline exists to avoid, so nothing ships here
  until an MCM-settings seam is designed for the class. Until then divergence stays the
  operator's responsibility (docs note, no code).
- **Per-zone behaviour *properties* sync** (syncing DAO's random schedules) — rejected twice
  over: clock-based per-machine schedules can't stay aligned, and `ZONE_STATE` syncs the
  outcome instead, which is strictly better.
- **NPC-parented releases become blocked no-ops on a peer** (accepted consequence of §5a's
  ownership rule): companion-inventory mods feeding/stripping a companion from the peer's
  machine will silently not release — correct under host authority, since the host never saw
  the action either. Companion item flows need their own seam if ever wanted; not this doc's
  problem.

## 8. Verification gates

In-game, GAMMA host + peer. Static first: `luajit -e "assert(loadfile(...))"` per script,
`.\check-cpp.ps1` per C++ edit.

1. **Flicker parity (#2)** — co-located players at a DAO cluster: the same flash mine is
   dormant/active for both, driven purely by `ZONE_STATE`, no DAO patch involved.
   **Needs the per-transition instrumentation temporarily restored** to be conclusive.
   *Status: unrun.*
2. **Flash vs monster (#3)** — lure a mutant into a flash mine with the peer adjacent: no peer
   CTD; **the srm ownership check drops the queued mirror id** (log line) and the mirror stays
   online — it must NOT vanish locally via the offline switch; it despawns only via the host's
   release voice. (A "blocked release" line alone is NOT a pass — that is stage two, and it
   fires even when the offline switch already destroyed the mirror.)
3. **Flash vs peer actor (#4)** — peer steps in: both clocks jump by the same amount (verb rx
   in host log), no peer-local-only time change. Variant: host + peer both inside the blast —
   exactly one jump total (the dedupe window holds).
4. **Peer artefact pickup (#5)** — peer grabs a DAO artefact **by ordinary F-pickup** (the
   delta-take path, not a use-intent verb): host log shows the take (`taken created artefact`,
   needs `settings.debug_mode` on); trigger an emission artefact refresh: the item stays in the
   peer's inventory.
5. **Peer emission silence (#6, #7, #9)** — after an emission, peer log has no
   `Deleting anomaly … globally`, no pstor-arm releases, no spawn-failure spam beyond the known
   blocked-create lines.
6. **Zone survival (§3)** — with the guard in place, force a DAO clean on the peer (level
   re-entry with a populated `updated_anomaly_levels`): no zone disappears peer-side, guard
   logs the blocked `destroy_object`, subsequent `ZONE_STATE` deltas still apply (no
   `queued (offline)` storm).

Impl-time verifications (cheap reads, before coding the dependent piece): peer-side firing of
`actor_on_interaction("anomalies", …)`; the exact host-side pickup
completion site for §5b; the use-intent sender API on the peer.

**Turn on `settings.debug_mode` in DAO's MCM for any of these runs** — its `printf` is gated on
it (`:138-142`), and without it the mod is silent in the log.

## 9. Session evidence — 2026-08-10 GAMMA run

First GAMMA session on the zone-state refactor. Logs archived (the engine truncates on
relaunch):

- `D:\Anomaly\appdata\logs\xray_riabk_2026-08-10_zonestate-refactor_GAMMA-HOST.log`
- `D:\Games\Anomaly GAMMA Peer\appdata\logs\xray_riabk_2026-08-10_zonestate-refactor_GAMMA-PEER.log`

Both identified from their own `steam init context: cwd=` line (host `D:\Anomaly\bin`, peer
`D:\Games\Anomaly GAMMA Peer\bin`), not from the path they were opened at. Levels visited:
`k01_darkscape`, `l01_escape`. **No emission occurred**, so #6/#7/#9 went untested.

**DAO-specific findings** — §3 (20 blocked DAO creates proving the clean path ran peer-side,
and the `destroy_object` hole it exposed). That is the substance of this run for DAO.

**Taxonomy — not DAO, but it settles §5a's classification.** A *second* mod mints
`CCustomZone`s at runtime: `G.A.M.M.A. Radiation Dynamic Areas`
(`gamma_dynamic_radiation_areas_from_arzsi.script`), which spawns `zone_radioactive_*` per
smart terrain from its own persisted flag. On the peer it produced **388 blocked creates** this
session (174 `above_average`, 62 `below_average`, 59 `average`, 51 `very_weak`, 44 `strong`,
38 `weak`) alongside 428 `NO ANOMALY WERE SPAWNED` lines. It is **spawn-only — no release or
destroy path** (`:317-467`), so it is noise, not a hazard. Its value is taxonomic: "mod mints
`CCustomZone`s at runtime" is now a class of **three** (vanilla dyn, DAO, radiation areas),
which is the argument for §5a being a general gap rather than a DAO patch.

Minor, same mod: its `dynamic_radiation_zones_generated` flag lands `true` on the peer having
spawned nothing — benign here: a per-machine flag, the class the pstor and m_data ownership model
sorts by key ([session_lifecycle.md](../../guides/session_lifecycle.md#actor-pstor-and-m_data)).

Seed and channel health from this run (GAMMA seed census, join-bulk re-run, zero CRC
mismatches) closed the migration's own open verifications; the result is
[anomaly zones](../../guides/world_sync_objects.md#anomaly-zones).

### 9b. Verification run — items 1–4 deployed

Second GAMMA session, same day, on the build carrying items 1–4. Three game starts per machine
(initial / transition / reload), both identified from their own `steam init context: cwd=` line.
No crashes; the only script errors are three pre-existing GAMMA load-order ones
(`a_faction_prices`, `mags_patches`, `zz_ui_inventory_better_stats_bars`), identical host and
peer. `xrr_patch_drx_da` applied on both, all three starts.

- **Item 4 confirmed, by the §3 argument in reverse.** `zone_mine_* blocked on client`: 20 in the
  first run, **0** here. DAO's spawn arm never ran peer-side, so neither did the clean that
  precedes it. The 2183 remaining blocked creates are all `zone_radioactive_*` (Radiation Dynamic
  Areas), unchanged. Gate 5's level-entry half closed; no emission occurred, so its
  post-emission half is still open.
- **Item 1's C++ gate never fired** — item 4 removed DAO's `destroy_object` calls before they
  could reach it. Its only firing was the Lua pre-check, which produced the §5a regression above.
- **Items 2 and 3 unexercised.** No flash mine was found. The only two peer pickups were both
  refused by a pre-existing failure (`pickup: id 30733 (bolt) names nothing here` — a peer-local
  bolt slipping the routing predicate's exception list), so `npc_on_item_take` never fired.
- **Open, unresolved: rare peer-side anomaly visuals the host lacked**, players co-located on the
  same level. Ruled out from source: DAO's behaviour queue cannot be the cause (`ZoneEnable` /
  `ZoneDisable` reach `SwitchZoneState` only, and the peer's generation gate at
  `CustomZone.cpp:1322` returns before any event, so `Enable()`/`Disable()` — which own every
  particle start and stop — never run); and the join bulk is complete for the host's level
  (`xrr_join_sync.cpp:790` walks every live `CCustomZone`). Remaining candidates are the known
  pre-existing render leak landing peer-side for once (it is symmetric; only the host side had
  been observed), or a genuine late-online divergence. Not separable from these logs — the peer's
  zone-state apply path logs nothing, and only the three host-side join bulks (279 / 279 / 260
  zones) appear. This is §8 gate 1, and it needs the per-transition instrumentation temporarily
  restored.

### 9c. Verification run — debug-spawned flash mine, DAO artefact pickup

Third GAMMA session, on the build carrying items 1–4 plus the narrowed ownership rule. DAO's
`debug_mode` on. `run_string` is available (registered under the `-dbg` block, live because
`MASTER_GOLD` is defined in `xrCore/xrCore.h:6` — not in any project file, which is what made an
earlier reading of it as dead code wrong).

- **§5b / item 2 — PASS, end to end.** Peer ground-picked a DAO-created artefact; host, same
  millisecond:
  ```
  [xrRazom][possess] transfer af_kislushka(33795): parent 65535 -> 31093 flCanSave=0
  DRX DA: taken created artefact af_kislushka, id 33795, level_name l02_garbage
  ```
  `taken created artefact` prints only for ids in DAO's tracked table, so the host's artefact
  bookkeeping cleaned up on a peer pickup — the whole point of §5b. §8 gate 4's first half
  closed; the emission-refresh half is still open.
- **§5a / item 1 — the block side is confirmed, on a path §5a never named.** Eight refusals,
  all `sec=device_torch` parented to mirror NPCs: `sr_light`'s per-tick torch strip reaching
  `_G.alife_release` on the peer. The `alife():release` door already had a dedicated guard for
  exactly this (`xrr_is_mirror_torch_item`, `alife_simulator_script.cpp:302`); the ownership rule
  now covers the second door the same way. Eight events in thirteen minutes — no flood.
- **§8 gate 2 — passed, by a different mechanism than §5a predicted.** §5a assumed the peer
  would run `anomalies_monster_hit_functions.zone_mine_flash` for mirror monsters. It did not:
  `DRX DA: flash got hit dog_normal` appears on the **host** only, and the peer's
  `safe_release_manager` shows no queue activity all session. The srm offline-switch hazard never
  got the chance to fire. The stage-one risk is unproven, not disproven.
- **Runtime seed delta: id collision, 64 s to availability.** Host spawned `zone_mine_flash`
  10850 at 08:06:10; the peer's delta landed at 08:07:02 onto an id already worn by
  `ammo_12x70_buck` → `queued for retry`; retry applied 08:07:14, zone live and enabled
  (`state=3` = `eZoneStateAccumulate`) at 08:07:14.99. Worth remembering before concluding a
  runtime spawn failed to replicate.
- **Avatars match no DAO hit dispatch, and that is what protects them.** The mine hit the peer's
  avatar host-side. DAO dispatches by class — `monster_on_before_hit` (monsters),
  `npc_on_before_hit` (stalkers), `actor_on_before_hit` (`db.actor` only) — and a `CActor`-derived
  avatar is none of those, so no handler ran and the avatar was not queued for release the way
  the dog was. Correct, but thin: pre-actor-avatar-pivot, when avatars were `CAI_Stalker`-backed,
  the flash would have handed a player's avatar to `safe_release_manager`. Any mod keying
  destructive behaviour off `npc_on_before_hit` deserves the same check.
- **§8 gate 3 still unrun.** Item 3's code has never executed on either machine. It can only fire
  from the peer's own machine — the peer's *local* zone must blow out and hit the peer's *local*
  `db.actor`; the host's zone hitting the avatar is a different event that reaches no DAO
  handler. Why it did not fire is not separable from these logs: runtime `ZONE_STATE` applies are
  silent (`apply_state`, `xrr_zone_state_sync.cpp:85`, has no `Msg` — only the queued and
  crc-mismatch paths log), so "the peer's zone never left Accumulate" and "it blew out and the
  hit went elsewhere" look identical. God mode was on; every `AF_GODMODE` gate found is
  downstream in `ActorCondition` (`CanBeHarmed`, `ActorCondition.cpp:511`), but the
  `actor_on_before_hit` dispatch site was not located in the engine or any script layer, so god
  mode cannot be ruled out. DAO neutralises the hit itself (`s_hit.power = 0.001`), so the retest
  wants god mode off.

## 10. Work list, ordered and classified

No item needs a new `XrrMsgType`. #4 reuses `WORLD_USE_INTENT` (0xB2) with its free-form args
string; §5b is a host-local callback fire; the guard is an engine gate.

| # | Item | Class | Why here |
| --- | --- | --- | --- |
| 0 | **Run §8 gate 1** — host GAMMA + peer, co-located at a DAO cluster | verification | Free, blocks nothing else, and converts #2 from inferred-closed to observed-closed. Needs the per-transition instrumentation temporarily restored and DAO's `debug_mode` on |
| 1 | **Peer-side world-mutation guard** (§5a, retargeted) | **general gap** | Covers §3's destroy path, #3, #6, #7, #9 and the whole B4 class in one structural change. Four Lua-facing doors (`alife():release`, `destroy_object`, `xrr_release_entity`, `xrr_force_destroy_object` thunks) **plus the srm offline arm** — #3 never reaches a release verb at all, and `_G.alife_release` reaches C++ through the `xrr_release_entity` thunk. **Scope resolved**: the create seam's ownership rule (`ID_Parent == 0` → allow), not a class test. Four cheap impl points left in §5a |
| 2 | **`npc_on_item_take` for peer pickups** (§5b, #5) | **general gap** | Verified still open. Cheap, no wire, benefits every mod tracking takes by id. Primary site = the C++ delta-take apply (no generic pickup verb exists), not the use-intent handlers |
| 3 | **`xrr_patch_drx_da.script` — flash time travel** (§6.2, #4) | **mod patch** | Peer-side wrap → use-intent verb; host-side wrap → same apply, per-zone dedupe window (co-located players would otherwise double-jump) |
| 4 | **`xrr_patch_drx_da.script` — peer NOP half** (§6.1; #1, #6, #7, #9) | **mod patch** | Keep all nine entries. **Scope depends on item 1**: if the guard lands first this shrinks to noise suppression plus the artefact-table arms, rather than crash prevention. Do not write it before item 1 is decided |
| 5 | Artefact movement drift (#8) | deferred | §7 |

### 10a. Status after the §9b/§9c runs

Items 1–4 are **implemented and deployed, not committed** (items 3 and 4 share
`xrr_patch_drx_da.script`, so splitting them needs `git add -p`).

| Item | Evidence |
| --- | --- |
| 1 — release guard, provenance rule | block side **confirmed** (§9c torch strip); allow side never exercised — the x16 save already carries `x16_restr_release`, so that script no longer reaches a release verb. No regressions across eight world entries |
| 2 — `npc_on_item_take` | **PASS end to end** (§9c) |
| 3 — flash time travel | **never executed**; §8 gate 3 unrun. Deferred by the user, folded into next steps below |
| 4 — peer NOP half | **confirmed** (§9b, 0 DAO creates vs 20). Post-emission half of gate 5 still open |

Items 1–4 plus this doc are **committed** (`1a131633e`, `f65220edd`, `b5340b20c`, `de399e8d4`,
`48521c255`, branch `feat/runtime-world-seed`, unpushed). DAO's implementation work is closed:
every §2 mechanism has code except #8, which §7 parks.

**Parked — noted for the future, not queued work (user's call, 2026-08-10).** Further DAO
verification is not being pursued; pick these up when a session happens to make them cheap.

- **§8 gate 3 (flash vs peer actor) — item 3's code has never executed.** Retest wants god mode
  off (DAO neutralises the hit itself with `s_hit.power = 0.001`) and the peer standing in its own
  machine's copy of the mine. `host_apply_flash_time` logs on both the apply and the dedupe skip,
  so the attempt is self-reporting — but that logging is **committed and not yet deployed**:
  `build_gamma.ps1 -SkipBuild -SkipFlatten` first.
- **§8 gate 1 (flicker parity) — never run.**
- **The emission-driven halves** — gate 4's artefact refresh and gate 5's post-emission peer
  silence. Both need an emission; none occurred across three sessions.

**The one item worth promoting out of DAO, because it is not a DAO question.** Both gate 1 and
gate 3's failure mode are unanswerable today for the same reason: the `ZONE_STATE` channel is
silent end to end — `xrr_on_zone_state_switch` (`:133`) and the runtime `apply_state` (`:85`)
both log nothing; only the join bulk and the queued/crc-mismatch paths print. A temporary `Msg`
on each end, enough to line up `id → old→new` across machines, settles both.

What it would settle is bigger than DAO: on a peer `SwitchZoneState` is gated, so a peer's zone
generates no transitions of its own and can only follow broadcasts. Either the host broadcasts
every transition and peer zones cycle normally, or a peer's zone sits in the last state it
received — `Accumulate`, for the observed flash mine — and **never damages anyone**. The second
case would mean anomalies do not hurt peers at all, which is a property of the channel, not of
this mod.

⚠ That instrumentation is *logging only*. It is NOT the peer-side verify/confirm loop written
during the `ZONE_STATE` refactor and deliberately reverted — that stays dead; the generation gate
removed the race it existed for.
