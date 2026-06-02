# Progress — Peer NPC Lifecycle Rework (sync-uid + shadow registry)

> **⤷ For how the lifecycle works NOW (as-built, ours + a-life), read
> [`npc_lifecycle.md`](npc_lifecycle.md). THIS doc is the staging *history* (incl.
> designs built then reverted) — useful for "why", not "how it works".**
>
> Companion to `npc_shadow_registry_brief.md` (the design). This is the **live
> implementation state** — read this first when resuming. Last updated 2026-06-02.
>
> Branch: `develop`. Builds triggered by the USER only (`build.ps1`). Do NOT build
> or commit without explicit instruction. Each milestone is verified in-game by the
> user, then committed, before the next starts.

---

## TL;DR status

**Stage A (sync-uid migration) is functionally complete** for every hot / lifecycle /
combat / death channel — 7 commits (A.1–A.7), each verified in-game with no
regression. The recycle-induced "random missing / extra mirror NPC" instability is
fixed where it actually occurs, and the 5 s pending-note TTL is deleted.

**Next: architecture stages B → C → D.** Stage E (peer engine guard) is
**VERIFIED in-game** (peer native `alive=0`, no regression). See its section below.

**Deferred by user decision:** the "grind" — migrating the corpse/loot/trade/PDA/
world-item/Lua host-id surface and deleting the dead-table + live dual-map — happens
*after* the architecture stages.

---

## Commits so far (all on `develop`, all verified in-game)

| Stage | Hash | What |
|---|---|---|
| A.1 | `1cb13e95` | sync-uid foundation + lifecycle: `ALIFE_ONLINE_BULK`, `ALIFE_ENTITY_ONLINE`, `ENTITY_RELEASED` |
| A.2 | `64eae290` | `ALIFE_NPC_STATE_BULK`, `NPC_SHOTS`, `STALKER_PLANNER_EDGE` |
| A.3 | `95a841f4` | `ALIFE_NPC_SCRIPT_ANIM` (+prop), `MONSTER_CONTROL_EDGE`, `MONSTER_ABILITY_EFFECT` |
| A.4 | `168b369a` | `ALIFE_NPC_WEAPON_CHANGE`, `ALIFE_NPC_INVENTORY`, `GRENADE_THROW`(thrower), `TELE_GRAB`(monster) |
| A.5 | `54f30a03` | `NPC_DIED` |
| A.6 | `09cb022e` | **deleted** the 5 s `pending_dead`/`pending_released` TTL (uid-keyed sets now) |
| A.7 | `270bc996` | `PEER_NPC_KILLED`, `PEER_NPC_HIT`, `NPC_HIT_PEER` |
| E   | `d18353a4` | peer engine guard `xrr_peer_blocks_online` in the two alife switch-online paths |
| D.1 | `e0cde469` | peer-autonomous mirrors (unpinned) + true-release seam + offline-CSE reposition + NPC_DIED dead-on-offline; proto 11 |

**Uncommitted (intentionally):** `xrr_probe_npcs.script` + its `xrr_callbacks.script`
activate line (the temp diagnostic probe — see bottom), and `docs/npc_shadow_registry_brief.md`.

**`XRR_PROTOCOL_VERSION` is now `10`** ([xrr_net_handshake.cpp](../src/xrGame/xrRazom/net/xrr_net_handshake.cpp)). Both host and peer must run the same build.

---

## The model that now exists

**`xrr_sync_uid.h`** (declarations) — implemented in
[xrr_mirror_registry.cpp](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp) (host-side
free helpers, next to `xrr_nearest_actor_distance`; no new `.cpp` to avoid vcxproj churn):
- `u32 xrr_uid_for_host_id(u32 host_id)` — host mints a monotonic u32 (never reused in a session, starts at 1); stable per entity.
- `u32 xrr_host_id_for_uid(u32 uid)` — host-side reverse (0 = unknown/released).
- `void xrr_release_uid_for_host_id(u32 host_id)` — drop the pair (called from the offline/ENTITY_RELEASED path).
- `void xrr_sync_uid_reset()` — session/level teardown (called in `clear_level_sync_state`).

**`MirrorRegistry`** ([.h](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.h) /
[.cpp](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp)):
- **Primary identity:** `m_uid_to_client` / `m_client_to_uid` — **persist through death**
  (`move_to_dead` does NOT erase them), so `client_id_by_uid(uid)` resolves live AND corpse mirrors.
- **Legacy (kept, dual-map):** `m_host_to_client` / `m_client_to_host` — still populated at
  `add()`; used by the not-yet-migrated host-id surface (see below).
- `add(u32 sync_uid, u32 host_id, u16 client_id)` — populates both (uid only if non-zero).
  **Player dummies/proxies are registered with `sync_uid = 0`** (lifecycle = proxy teardown, not `ENTITY_RELEASED`).
- `remove(u32 host_id)` (legacy) and `remove_by_uid(u32 sync_uid)` both route through the shared
  `remove_client(u16)` body, which has a **"only erase the host-map forward entry if it still
  points to THIS client"** guard against the recycle race.
- `client_id_by_uid(uid)`, `uid_of_client(client_id)` are the new accessors.

**Wire rule:** **creature (stalker/monster/crow) ids → sync-uid.** **Item / physics-object /
world-object ids keep the `xrr_mirror_map` host-id translation** (unchanged). Telekinesis &
grenade carry *both* (monster/thrower = uid; grabbed/thrown object = item-map).

**Both-ids pattern** (used by `NPC_DIED`, `ENTITY_RELEASED`): the wire carries `host_id + uid`.
The uid drives the recycle-safe client lookup (`client_id_by_uid`); the host_id still feeds the
host-id-keyed `move_to_dead` / pending machinery. Safe because these are **reliable + ordered**,
so they always arrive before the release+recycle that would alias the id.

---

## Per-channel migration status

**uid-keyed (DONE):** `ALIFE_ONLINE_BULK`, `ALIFE_ENTITY_ONLINE`, `ENTITY_RELEASED`,
`ALIFE_NPC_STATE_BULK`, `NPC_SHOTS`, `STALKER_PLANNER_EDGE`, `ALIFE_NPC_SCRIPT_ANIM` (+ prop
sentinels 0xFE/0xFD), `MONSTER_CONTROL_EDGE`, `MONSTER_ABILITY_EFFECT`, `ALIFE_NPC_WEAPON_CHANGE`
(+ `PendingWeaponChange` queue), `ALIFE_NPC_INVENTORY` (+ queue + `has_pending`/`npc_inventory_pending`),
`GRENADE_THROW` (thrower), `TELE_GRAB` (monster), `NPC_DIED`, `PEER_NPC_KILLED`, `PEER_NPC_HIT`,
`NPC_HIT_PEER`.

**TTL deleted (A.6):** `pending_dead` / `pending_released` are `std::unordered_set<u32>` (uid),
no timed expiry, consumed on spawn-drain, cleared on level transition.

**STILL host-id-keyed (the deferred "grind"):**
- container/corpse sync — [xrr_container_sync.cpp](../src/xrGame/xrRazom/sync/xrr_container_sync.cpp) (161, 531, 790)
- trader sync — [xrr_rpc_npc_trade.cpp](../src/xrGame/xrRazom/net/xrr_rpc_npc_trade.cpp) (130), [xrr_trade_sync.cpp](../src/xrGame/xrRazom/sync/xrr_trade_sync.cpp) (348, 496, 580)
- PDA role/faction markers — [xrr_pda_role.cpp](../src/xrGame/xrRazom/sync/xrr_pda_role.cpp), [xrr_pda_faction.cpp](../src/xrGame/xrRazom/sync/xrr_pda_faction.cpp)
- world-item corpse-drop source — [xrr_world_items.cpp](../src/xrGame/xrRazom/sync/xrr_world_items.cpp) (526)
- `aim_target` (`AI_AIM_TARGET` in the state bulk) — references a third entity (NPC/proxy/actor); resolver handles all three; cosmetic recycle risk
- Lua bindings: `XrrMirrors():ClientId(host_id)` ([xrr_patch_quests.script:727](../xrRazom/gamedata/scripts/xrr_patch_quests.script#L727) — quest target), `XrrMirrors():ClientIdIncludingDead`
- **The dead-table** (`m_dead_host_to_client` + `client_id_including_dead` + `host_id_including_dead`) and the **live `m_host_to_client`/`m_client_to_host` dual-map** stay for the above.

**Why deferred / kept:** these are lower-frequency, lower-stakes (loot/trade/markers, not the
"missing NPC" bug), and the Lua quest binding fundamentally feeds host-ids — so the live dual-map
can't fully go without migrating quest target sync. Corpses/containers also **hold their host-id
until cleanup** (cleanup sends a reliable-ordered `ENTITY_RELEASED` that removes the mapping
before the id recycles), so the recycle window there is essentially nil. User decision: migrate
this surface *after* the architecture stages.

---

## Foundational engine facts (verified in source)

- **online↔offline PRESERVES the alife id.** `CALifeSwitchManager::remove_online` does
  `Perform_destroy` (frees the id) then `object->ID = PerformIDgen(object_id)` which re-reserves
  the *same* value (only `0xffff` mints fresh — `id_generator.h tfGetID`).
- **The id is freed for reuse ONLY on `release()`** → `xrServer::entity_Destroy` → `vfFreeID`
  ([xrServer.cpp:872-873](../src/xrGame/xrServer.cpp#L872)). Death = corpse that keeps its id
  until corpse cleanup `release()`s it. Level change = offline, keeps id (alife graph is global).
- Host & peer are **independent engines / id spaces** — the peer runs a real new game (full
  all.spawn graph), so a host id is meaningless in the peer's id space (hence the translation maps).
- `send_rpc_all` = `broadcast_reliable`; lifecycle was union-broadcast to all peers (Stage B fixes this).

## Probe findings (temp `xrr_probe_npcs.script`, `run_string xrr_probe()`, k00_marsh)

- **Peer brings up ZERO of its own native NPCs alive** (peer `mirror`==host `alive`; native
  `alive=0`; the only "native" entries are dead mirror corpses). Current suppression is fragile
  Lua ([xrr_patch_client.script:208-229](../xrRazom/gamedata/scripts/xrr_patch_client.script#L208)) —
  **Stage E hardens this into an engine invariant.**
- **Offline NPCs are packed inside squad group objects** (`CSE_ALifeOnlineOfflineGroup`/`sim_squad`),
  not individual offline CSEs. Marsh = 38 squads / 98 members (14 online, 84 offline). So Stage D
  streams the ~38-squad layer, not per-NPC.

---

## Architecture stages — taxonomy consolidated 2026-06-02

> The brief's 5 stages (A/E/B/C/D) assumed an OFFLINE-message + persistent-CSE design.
> We pivoted to the **peer-autonomous** model, which collapsed the taxonomy:
> - **A** (sync-uid) — done. **E** (peer engine guard) — done.
> - **D.1** (peer-autonomous mirrors + release seam) — done. **Replaced briefed C** (the
>   OFFLINE-message persistent-record approach is dead) and **absorbed briefed B's goal** for
>   the *online* tier — the peer's engine autonomously onlines only what's near it, i.e. per-peer
>   relevance for free.
> - **D.2** (offline dynamic layer) — next. The briefed D, and it **subsumes what C was reaching
>   for** (persistent peer-side knowledge of offline entities) — implemented as host-streamed
>   offline population, not an OFFLINE message.
> So there is **no separate "C"** anymore; "the offline layer" is one concept split into D.1
> (entities near the peer) + D.2 (entities offline/far on the host). Residual **B** = trimming
> host→far-peer bandwidth, a low-priority optimization, not a correctness stage.

### Stage E — peer engine guard  ← DONE (`d18353a4`)
Make "only host-driven mirror creatures may go online on the peer" a **hard engine invariant**
(replaces reliance on the fragile Lua NOPs).

**As built (3 edits + 1 doc):**
- **Predicate `bool xrr_peer_blocks_online(u16 id)`** — declared in
  [xrr_engine_bridge.h](../src/xrGame/xrRazom/core/xrr_engine_bridge.h) (next to `xrr_session_active`),
  implemented in [xrr_mirror_registry.cpp](../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp)
  (next to `xrr_session_active`). Returns true **only** when `session active && !host && !is_mirror(id)
  && !is_player_dummy_local(id)`; false on host / solo / for mirrors+proxies. It does **not** see the
  CSE type or the actor — the caller filters those (see below).
- **Individual-creature path:** [alife_dynamic_object.cpp](../src/xrGame/alife_dynamic_object.cpp)
  `CSE_ALifeDynamicObject::try_switch_online`, inserted right after the schedulable block and **before**
  the `can_switch_online()` check (so it also pre-empts the `!can_switch_offline()` force-online branch):
  `if (cast_creature_abstract() && ID != alife().graph().actor()->ID && xrr_peer_blocks_online(ID)) { on_failed_switch_online(); return; }`.
  `cast_creature_abstract()` (virtual on `CSE_Abstract`, returns non-null only for creature CSEs — no
  smart_cast/include needed) filters out items/physics/world objects so those still come online natively;
  the **`ID != actor->ID` exclusion is load-bearing** — the peer's own actor is a `CSE_ALifeCreatureAbstract`
  and would otherwise be blocked.
- **Squad-group path:** [alife_online_offline_group.cpp](../src/xrGame/alife_online_offline_group.cpp)
  `CSE_ALifeOnlineOfflineGroup::try_switch_online`, after the `m_members.empty()` check:
  `if (xrr_peer_blocks_online(ID)) { on_failed_switch_online(); return; }`. A group id is never a
  mirror/proxy, so the predicate reduces to "this is a peer" → blocks every native squad on the peer.
- **No wire change** → `XRR_PROTOCOL_VERSION` stays `10`.

**Coverage proof:** the autonomous a-life update reaches creatures only via
`CALifeSwitchManager::try_switch_online` → `I->try_switch_online()`
([alife_switch_manager.cpp:203](../src/xrGame/alife_switch_manager.cpp#L203)), which resolves to one of
the two guarded overrides. The respawner path (`CSE_ALifeGroupAbstract::try_switch_online`) delegates to
`base()->try_switch_online()` → the guarded base. No bypass. Manual `switch_online` (mirror spawn) is a
different path and intentionally unguarded.

**Why it's safe re: mirrors:** mirrors are spawned `switch_online`'d **manually** and pinned
`can_switch_online(false)` ([xrr_mirror_spawn.cpp:205-210](../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp#L205)),
so they never reach the *autonomous* `try_switch_online` path; and even if one did, the predicate clears it
(`is_mirror` → false-block). The guard only blocks the peer's *native* creatures/squads.

**Acceptance:** `run_string xrr_probe()` on peer shows native `alive=0`. Stronger proof (optional): temporarily
remove the Lua NOPs in `xrr_patch_client` and confirm native `alive=0` still holds (engine guard alone).
Then keep the Lua NOPs as defence-in-depth.

### Stage B — per-peer lifecycle routing  ← LARGELY ABSORBED by D.1
The briefed plan: move `ALIFE_ENTITY_ONLINE`/`ENTITY_RELEASED` from `send_rpc_all` to per-peer sends.
**Now mostly moot:** with peer-autonomy (D.1) the peer's engine onlines only NPCs near *its* actor, so
"extra NPCs mirrored near peers who aren't there" no longer happens regardless of the broadcast fan-out.
The CSE spawn/release is still union-broadcast (cheap — offline CSEs, no CObject), and the *state* stream
is already per-peer (the LOD). Residual = trimming host→far-peer state bandwidth; low-priority optimization.

### Stage D.1 — peer-autonomous mirrors (gap-closer) + true-release seam  ← IMPLEMENTED, PENDING IN-GAME TEST (uncommitted)
**Final design (user calls 2026-06-02):** there is no `ALIFE_ENTITY_OFFLINE` message. The peer's own
a-life manages mirror online/offline by distance (NPC mirrors spawn **unpinned**); the host only says
the mirror EXISTS (`ALIFE_ENTITY_ONLINE`) and when it is truly gone (`ENTITY_RELEASED`). Static
all.spawn NPCs already share ids host↔peer (Sidorovich, heli) — untouched. Dynamic NPCs are
host-positioned. Protocol bumped to **11**. (The briefed OFFLINE-message / persistent-CSE machinery
was built then fully **reverted** — see below.)

**The three bugs the old force-online+pin guarded, each now closed differently:**
- *Resurrect-on-return* (host `NPC_DIED` hits a null `net_Find` while the mirror is engine-offline):
  the **NPC_DIED handler** zeroes the offline CSE health (`set_health(0)`) so it onlines dead.
- *Missing-NPC-on-travel* (NPC online on host near host, walks to the peer while the peer's mirror is
  engine-offline → its CSE pos is frozen → the peer never re-onlines it): **closed by the position
  branch** — the peer applies the host's streamed state-bulk **position** to the offline CSE (the host
  already streams all online NPCs to all peers via the LOD, throttled by distance), so the offline CSE
  tracks the real NPC and the engine onlines it at the right spot on approach. Position ONLY — never
  AI/anim/health onto an offline entity (the online↔offline data-separation invariant; `net_Find` is
  the tag).
- *Stale position for host-OFFLINE NPCs* (offline on the host too): can't be seen by anyone (nobody's
  near) → fine; the host onlines + streams when a player approaches. Replicating them anyway (for
  **offline role-marker** display on big maps) is **Stage D.2**.

Player dummies (proxies) stay **PINNED** (proxy-teardown lifecycle). **Stage E** exempts mirrors from
the native-creature online block; the `remove_online`/`add_online` hooks the peer's switch fires are
host-gated → no-op on the peer.

**As built (7 files):**
- Host **offline seam** ([xrr_alife_send.cpp](../src/xrGame/xrRazom/sync/xrr_alife_send.cpp) `xrr_on_alife_npc_offline`): just `prune_entity`. **No message.** Keeps the uid pair (uid released only on true release()).
- Host **true-release seam (NEW)**: `xrr_on_alife_entity_release(CSE_Abstract*)` from [CALifeSimulatorBase::release](../src/xrGame/alife_simulator_base.cpp#L287). Creatures only (`cast_creature_abstract()`), host+session+`g_pGameLevel`+not-dummy → `ENTITY_RELEASED` + release uid. **Plugs the real leak** (release-while-online sent the peer nothing before).
- Peer **mirror spawn** ([xrr_mirror_spawn.cpp](../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp)): force-online once + **NPC mirrors UNPINNED** (proxies pinned). "Already mirrored?" → uid no-op.
- Peer **state-bulk apply** ([xrr_mirror_apply.cpp](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp) `xrr_apply_npc_state_bulk`): when `net_Find` is null (mirror offline) but the uid maps → write `AI_POS` to the offline CSE's `o_Position` and `continue` (the missing-NPC gap-closer above).
- Peer **NPC_DIED** ([xrr_rpc_alife.cpp](../src/xrGame/xrRazom/net/xrr_rpc_alife.cpp)): `!obj` branch also `set_health(0)` on the offline CSE.
- `ENTITY_RELEASED` handler unchanged (true teardown). No new message type.

**Reverted (built then undone):** `ALIFE_ENTITY_OFFLINE` enum/sender/handler, `rpc_entity_offline`,
`m_pending_offline`/`note_pending_offline`, the drain re-online branch + `want_offline`. So
`xrr_net_rpc.h`, `xrr_net_manager.h`, `xrr_mirror_registry.{h,cpp}` are back at HEAD.

**In-game test (single-peer, 2026-06-02):** ① peer TP to far base → mirrors spawn correctly ✓.
② kill bandit while together, TP peer away+back → no alive NPC (no resurrect) ✓. ③ peer far, host
spawns+kills an NPC near host, TP peer to host → **corpse not visible** (known gap — see below).

**Known non-critical gaps (NOT band-aided — left for the proper later stages, per user 2026-06-02):**
- *Offline-death corpse not visible (test ③):* when the host kills an NPC while the peer's mirror is
  engine-offline, `NPC_DIED` only zeroes the CSE health (prevents the *critical* resurrect-alive), but
  the engine builds a ragdoll from the **Die() event**, not a health-0 spawn — so no visible corpse
  appears when the peer later approaches. Expected to be covered by **Stage D.2** (full offline map
  population streams the host's offline/dead entities). A force-online+Die band-aid was written then
  **reverted** on user direction (don't patch non-critical mid-rework gaps the full solution will cover).
- *Re-online stale state:* a mirror that engine-offlines then re-onlines gets no fresh full snapshot
  (host's per-peer `m_peer_sent` baseline unchanged across the peer's local offline), so weapon-slot /
  stance / invuln re-sync only on the next host change or ~2 s heartbeat → brief wrong stance on
  re-approach. Proper fix = host-side per-peer online tracking (**Stage B**).

**NOT done (deferred):** `move_to_dead` + dead-table (Lua-quest grind); `alive=1` runtime-online
hardcode; multi-peer stale position (Stage B); full offline-world replication (Stage D.2 = current-level
offline dynamic layer for role markers + offline corpses).

### Stage D.2 — current-level offline dynamic layer (role markers)  ← INVESTIGATED; plan written, NOT STARTED
Stream the current level's **offline dynamic** NPCs (sync-uid + position/graph) so the peer pre-spawns
them as **offline mirror CSEs** → medic/technician/trader (dynamic stalker) **map markers** + warfare
faction spots show even when the NPC is offline-and-far (Marsh/Zaton), and they online correctly on
approach (D.1 handoff, same sync-uid → no duplicate). Scope: current level, dynamics — NOT
warfare/cross-level (wire shaped to extend later, not cornerstoned).

**Full investigation + staged plan + open questions:** [npc_offline_layer_d2_brief.md](npc_offline_layer_d2_brief.md).
Key finding: online bulk is online-only; faction bulk already enumerates offline squads but the peer
can't render without the anchor mirrored; role markers need the offline mirror + a `net_Find` relax in
`apply_add_local`. Key open question: does the host keep the role map-spot when the NPC offlines (if yes,
role sync already covers it once the peer can resolve the mirror).

**Test (single-peer):** (1) NPC walks far from BOTH players → mirror engine-offlines; walk back →
SAME mirror reappears correct (weapon/state/alive), no duplicate, no missing. (2) Kill an NPC near
you, walk away (mirror offlines), walk back → it's a **corpse**, not resurrected alive. (3) Kill an
NPC, let the corpse clean up / scripted-despawn → corpse mirror disappears on the peer (release-seam
fix). (4) General no-regression on fights / spawn-despawn churn.

### Stage D — offline-squad streaming (`JOIN_SQUADS` / `SQUAD_DELTA`)
Replicate the host's ~38-squad layer so the peer's registry knows offline NPCs; online transition
spawns the local mirror via the existing path. Makes OFFLINE unambiguous (never mistaken for release).

---

## Implementation gotchas learned (avoid re-hitting)

- **`printf(fmt, ...)` does NOT format in this build** — pre-build with `string.format` and pass one
  string (Lua probe lesson).
- **`on_console_execute` only fires for *registered* commands** — for a Lua pseudo-command use
  `run_string fn()` against a `_G` global (pattern from removed commit `4a2512a4`).
- **Rename-leftover bug class:** when renaming a local (e.g. `host_id`→`uid`), grep the WHOLE
  function for stray refs — hit it twice (`xrr_mirror_weapon.cpp` timeout `Msg`, `xrr_npc_inventory.cpp`
  `it->host_id`). The compiler catches it, but it costs a build cycle.
- `IsStalker`/`IsMonster` accept `(obj)` OR `(nil, clsid)`. Player proxies use clsid `proxy_stalker`
  which `IsStalker` does NOT match.
- Benign noise: git `LF→CRLF` warnings; IDE "undefined global" for `XrrNet`/`XrrMirrors`/`game_graph`/
  `sim_board` (C++/engine bindings) and "undefined-field `distance_to`" (valid vector method).
- Every wire-shape change bumps `XRR_PROTOCOL_VERSION` so a stale install rejects cleanly.

## Temp probe — REMOVE before final
- `xrRazom/gamedata/scripts/xrr_probe_npcs.script` + the `xrr_probe_npcs.activate()` line in
  `xrr_callbacks.script` (`actor_on_first_update`). Invoke in-game: `run_string xrr_probe()`.
  Useful for verifying Stage E (native alive=0) and sizing Stage D (offline squad count).

## Memory
`investigation_npc_shadow_registry.md` (index: MEMORY.md) carries the condensed version of the
findings + this status for cross-session recall.
