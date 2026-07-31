# Wave 5 — creature + avatar mirrors adopt host IDs, the sync-uid dies

Status: **PLAN ONLY, nothing written.** Branch `refactor/shared-id-space-refactor`.
Parent design: `xrr_shared_id_space.md` §7 "Wave 5" (the origin bullet) — treat
**this** file as canonical for the wave; §8 below records where the parent doc is
wrong. Wave 6 is closed; `xrr_wave6_reparent_verb.md` §7 is the format this
staging copies (one commit per stage, each with its own in-game gate, each
deleting what it replaces).

Proto **67**, next free `XrrMsgType` slot **0xAA** (read from
`xrr_net_rpc.h` / `xrr_net_handshake.cpp:16` at planning time — re-read, never
cite from here). **No proto bump on this branch** — wire changes ride at
unchanged proto and both installs must be redeployed together.

---

## 0. What the recon established, and what it could not

A 7-dimension read of the live code plus the archived peer log
(`D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`, one LAN session).
Numbers marked **measured** come from that log or from a direct read; numbers
marked *counted* come from the recon's greps and were not re-walked line by line.

**The mint site is one line.** `MirrorRegistry::drain_pending_mirror_spawns`
calls `a->spawn_item(entry.section, pos, entry.lvid, entry.gvid, u16(-1), true)`
(`xrr_mirror_spawn.cpp:156`) — the `u16(-1)` is "any free id". The grenade path
in the *same function* (`:604`) already passes `xrr_adopt_host_id(...)` as the
7th argument. Both the NPC branch and the avatar branch (`planner_state == 254`)
go through that one call, so **creature adoption and avatar adoption are the same
edit**, not two efforts.

**The translation surface is peer-only.** Nothing on the host reads
`MirrorRegistry`'s id maps — the host branch of `xrr_on_entity_die` /
`xrr_on_crow_die` never touches them (`xrr_alife_send.cpp:843`). *Counted*: ~71
C++ call sites across 23 files, plus a 4-method Lua facade (`XrrMirrors()`) with
7 script call sites and one dead binding (`Remove`, zero callers).

**The wire cost is 20 messages.** *Counted*: 20 of ~140 `XrrMsgType` entries
carry a creature sync-uid — the two independent counts agree on 20 and disagree
on the split (5 dual-keyed + 15 uid-only vs 6 + 14). Messages that already carry
only a host id (`NPC_LOCK`, `MUTANT_LOOT`, `AI_AIM_TARGET`, the task/squad
anchors) need nothing.

**Pool pressure today is almost entirely mirrors.** **Measured**, one session:
259 mirror spawns over 87 distinct host ids; 113 peer-side fresh mints across 42
sections, of which the top entries are `sim_default_zombied_*`, `psy_dog_normal`,
`m_crow`, `device_torch` (mirror torches), `wpn_fake_missile` (grenades) and the
named NPCs — **~13 `xrr_squad_beacon` are the only genuinely peer-local mints**.
So after Wave 5 the 2048-id lease is drawn on by roughly a dozen ids a session.

**What could NOT be settled by reading — and it is the crux.** See §1.

---

## 1. The occupancy question — ANSWERED 2026-07-31 by the stage 0 gate

> **Result: 160 of 160 creature ids were free on the peer. The collision this
> section reasons about does not occur.** The three-class table below is still
> the right frame, but class A is EMPTY in Anomaly — the peer builds no creature
> roster at all, so there is nothing to release and stage 1 was deleted. Full
> record and the reason both pre-gate theories were wrong: §5.0.1. The reasoning
> below is kept because it is what the gate was designed to test, not because it
> is still load-bearing.

When the peer drains a mirror spawn for host creature id `H`, is `H` free in the
peer's own generator?

Established:

- `xrr_adopt_host_id` probes `xrServer::xrr_id_is_free`, a pure allocation-bitmap
  check (`xrServer.h`). A registered CSE keeps its bit set whether it is online or
  not.
- `xrr_peer_blocks_online` (`xrr_mirror_registry.cpp:580`) stops the peer's own
  native creatures and squads from going online, but **never releases them** —
  they stay registered, holding their ids, for the whole world entry.
- `STATIC_LIVE_SET`, the mechanism that frees peer-side ids so *item* adoption can
  succeed, **explicitly skips creatures at every filter**:
  `if (o->cast_creature_abstract()) continue;   // creatures: own channels`
  (`xrr_alife_send.cpp:613`, and again at `:675`/`:679` in the `[spawn]`-children
  sweep). Those "own channels" **do not exist** — that comment names the gap, it
  does not describe a mechanism.

So *if* the peer's world holds its own copy of a host all.spawn creature, it holds
it at a squatted id and the adopt fails. Whether it does is the open question, and
the recon split on it:

- The recon's D1 argued the peer's copies are there and at *divergent* ids,
  because `CALifeSpawnRegistry` seeds a per-instance RNG from `CPU::QPC()`
  (`alife_spawn_registry.cpp:24`) and group/squad spawn nodes gate on
  `randF(1.f) < weight()` (`alife_spawn_registry_spawn.cpp:140`). The verifier
  confirmed the mechanism exists and found no host/peer seed synchronisation.
- **That argument proves too much.** Ids come off one monotonic counter in
  traversal order, so a divergent group decision shifts *every later id* —
  statics and items included. The entire shipped shared-id space rests on statics
  matching, and it has **measured 0 adopt fallbacks** across the closing gates
  (one session sampled here: a single fallback, and its occupant was
  `xrr_squad_beacon`, a peer-local mint, not a spawn-registry object). If the
  traversal actually diverged, item adoption would have collapsed waves ago. The
  honest reading is that in practice the traversal is deterministic — the residual
  is the already-documented `randF()`-inclusive-of-1.0 slip (§8 item 3 of the
  parent doc, ~0.29 % per world build), not a per-session lottery.
- Which flips the conclusion rather than removing it: if the traversal is
  deterministic, the peer's copy of all.spawn NPC `X` sits at **exactly** the id
  the host mirrors `X` with. The collision is not random, it is systematic —
  and so is its fix.

This yields **three creature classes**, which the wave must treat separately:

| Class | Example (measured, from the peer log) | Peer-side occupant of `H` | Adoption |
| --- | --- | --- | --- |
| **A — all.spawn registry** | `guid_jup_stalker_garik` (host 19721), `jup_a6_freedom_trader_ashot` (19758) — a contiguous low band | the peer's own never-released copy of the same NPC, at (probably) the same id | blocked until the peer's copy is released |
| **B — runtime-minted** | `sim_default_zombied_*` (38706, 51101), `m_crow` (30225), `psy_dog_normal` — scattered high | nothing: the peer's Lua `alife():create` is gated (`alife_simulator_script.cpp:631-656`) | expected clean, like items |
| **C — avatars** | `xrr_avatar` | host-minted proxy ids: clean. **Except the host's own actor** — see §3 | clean but for one structural exception |

**Stage 0 exists to replace "probably" with a number**, and it needs no wire
change and no behaviour change to do it.

---

## 2. The sync-uid: what it does, and the one job that does not disappear

The uid is a monotonic `u32`, host-side minted, never reused in a session
(`xrr_sync_uid.h`, implemented at the top of `xrr_mirror_registry.cpp`). Its jobs:

| Job | Under adoption |
| --- | --- |
| primary peer-side identity key (`uid → client_id`) | **dies** — `client_id == host_id` needs no map |
| `PendingWeaponChange` deferral, `m_actor_goodwill` cache, `XrrNpcInventoryQueue` keying | **re-key onto the host id** — mechanical |
| `m_pending_dead` / `m_pending_released` ordering guards | **re-key, with care** — see below |
| **protection against HOST-side id recycling** | **does NOT die.** This is the wave's design problem. |

The recycling job is real, not aspirational. `vfFreeID` returns host ids to a
free pool mid-session, and three separate code comments record the bug it caused:
`xrr_mirror_registry.cpp:106-108` ("orphaned the live child CObjects + recycled
their ids… 'entity not found' reject spam"), `:146-150` ("a recycled host_id may
already have been re-pointed to a newer mirror — online beat a delayed release"),
and `xrr_rpc_alife.cpp:69-70` ("the delayed-despawn-destroys-the-wrong-NPC bug").
Making `client_id == host_id` does nothing about any of them.

Two refinements the recon added:

1. **The hazard is not uniform across the channel set.** Every reliable
   creature-lifecycle message rides one ordered GNS stream, where release-then-
   respawn cannot be observed out of order. **`ALIFE_NPC_STATE_BULK` and
   `CORPSE_POSE` are sent unreliable** (`xrr_ai_broadcast.cpp:1150`) and resolve
   purely through `client_id_by_uid` (`xrr_mirror_apply.cpp:902`) — those two are
   where a stale packet can drive the wrong NPC. That is the load-bearing half.
2. **Items already live with the same exposure and nobody noticed.**
   `PHYS_STATE_BULK` is unreliable, per-tick, and resolves by bare
   `net_Find(object_id)` with only a coarse class re-check
   (`xrr_physics_sync.cpp:1017-1058`). And a *creature* field on the state bulk
   itself already has an id-keyed fallback with no uid protection:
   `xrr_resolve_aim_target` falls back to `net_Find(host_id)`
   (`xrr_mirror_apply.cpp:783-811`), a hazard `xrr_tag_render.cpp:96-100`
   explicitly refuses to copy. So the project has already, twice, accepted this
   exact risk class for a per-tick channel. Wave 5 should make that decision
   *deliberately* rather than inherit it by accident.

Deliberately **not** the answer: minting a second never-recycled key. That is the
mistake the parent doc already names — "invariant plus detector, NOT another
correlation."

The `m_pending_dead` / `m_pending_released` guards deserve a specific note,
because the obvious transplant does not work. The item side protects deferred
id-keyed queues with a **section fingerprint** — but that works only because the
item's CSE already exists and can be compared against. For a queued mirror spawn
the CSE does *not* exist yet; the entry being drained **is** the not-yet-created
entity, so there is nothing to fingerprint. Their replacement has to come from
ordering (both notes and the spawn arrive reliable, in order) plus a
generation/epoch discriminator, not from a fingerprint. Verified: those two sets
have exactly one consumer (`drain_pending_mirror_spawns`), so the blast radius is
small.

---

## 3. Two structural cases that adoption cannot simply absorb

**A — the host's own actor is broadcast at `host_id = 0`.** Verified in code and
in the log. The join bulk emits the host's actor as an avatar entry with
`m_online_bulk.add_entity(a->ID(), proxy_section_for_faction(...), …,
PLANNER_PLAYER_DUMMY, …)` (`xrr_peer_proxy.cpp:369`), and `a->ID()` for the host's
`CActor` is `0` — the engine hard-assigns id 0 to the actor at world creation
(`alife_simulator_base.cpp:215`). On the peer, **id 0 is the peer's own actor**.
Measured in the log: `PlayerDummySpawn: owner_netid=… host=0 → client=35065
sec=xrr_avatar`, three times across the session.

This is not a probability, it is a certainty on every machine in every session,
and no sweep can free it. The fix is to stop putting a relative id on the wire —
the same move `XRR_PARENT_HOST_ACTOR` already made for item parentage in Wave 6:
the host mints a **stand-in avatar id for its own actor** at session start (an
ordinary generator mint, held for the session) and broadcasts *that* as the
avatar's identity, so every player is represented by a host-minted proxy id and
the avatar class becomes uniform. Peers keep addressing the host's actor by
whatever they address it by today; only the mirror's identity token changes.

**B — the peer's native creature roster is world-state divergence, not just an
id problem.** The peer holds a full set of creature CSEs the host may have killed,
moved or released long ago. They never go online, so they are invisible — but they
are wrong, they squat ids, and they are the only object class with no
reconciliation channel at all. Building that channel (§5 stage 1) is worth doing
on its own terms; adoption is what makes it urgent.

---

## 4. The surface, by the numbers

*Counted by the recon; re-verify before implementing each stage.*

- **~71 C++ translation call sites / 23 files.** ~24 keyed on the uid
  (`client_id_by_uid` / `uid_of_client` — the 9 in `xrr_rpc_monster_ability.cpp`
  are the largest cluster); ~19 on the plain `client_id`/`host_id` pair; 8 on the
  dead-table pair (`*_including_dead`), all in the corpse/container domain.
- **Most plain sites do not vanish — they collapse into presence checks.** Nearly
  every one branches on the `u16(-1)` / `0` sentinel immediately, so the call is
  doing double duty as translation *and* as "is this a registered live mirror".
  The correct replacement is `is_mirror(id) ? id : sentinel`, not deletion.
- **The dead-table group is the cleanest deletion**: those sites already fall back
  to "id unchanged" on a miss (`xrr_container_sync.cpp:152`, `:860`), so identity
  makes the lookup a no-op by construction.
- **`move_to_dead` survives with a different shape**: its translation duty dies,
  its state-transition duty ("stop being a live mirror, start being a known
  corpse") does not. It becomes `is_mirror.erase(id); known_corpse.insert(id);`.
- **FIVE id tables, not four — and the fifth is in Lua.** *(Corrected 2026-07-31
  by the stage 2 gate, §5.2.1.)* `_G.xrr_shadow_dedup[host_id] = local_id` in
  `xrr_net_client.script` maps a host creature id to a peer-local "shadow" NPC —
  a quest-target stand-in minted through `alife():xrr_create_direct`, which
  deliberately bypasses the C++ spawn gate. Neither the recon nor the C++ greps
  below could see it. It is **not** a stage 2 blocker (shadows draw leased ids,
  which the host's generator has already reserved, so they cannot collide with a
  future host mirror id), but stage 5 must count it, and §7 item 8 records the
  opportunity and its catch.
- **Four id tables die in C++.** The parent doc names only `MirrorRegistry`'s.
  `register_player_dummy` (`xrr_net_manager.cpp:1207-1229`) writes the same pair
  into **three** places — `XrrPlayerDummyRegistry` (its own `m_host_to_client`),
  `MirrorRegistry` (at `uid = 0`), and `XrrPlayerManager::register_id` — and that
  third one backs a **fourth** consumer the doc misses entirely:
  `pstor_read_value` rewrites `target_id` / `item_2_id` / `squad_id` through it
  (`xrr_pstor_serialize.cpp:104-134`).
- **Survives untouched**: `is_mirror` / `xrr_is_mirror_npc` / `is_player_dummy_local`
  (~18 C++ + 5 script sites) — "is this a host-owned clone" is a different
  question from "what is its id"; `player_dummy_host_ids()` enumeration (13+
  sites); netid keying everywhere (`PLAYER_STATE`, `PLAYER_DIED` — a netid is a
  transport identity); the per-mirror AI-delta state; torch/prop/detector
  lifecycle.
- **On the host, the avatar is already identity**: `register_player_dummy(peer_netid,
  proxy_id, proxy_id)` (`xrr_peer_proxy.cpp:515`) passes one id as both arguments.
  The avatar translation problem is peer-side only.

**A payoff the parent doc missed, and it is better than the one it cites.** An
avatar-held item today carries a host-canonical id (Waves 2/6) while its
`ID_Parent` is the avatar's **peer-local** id — a split identity that exists right
now, on every peer, for every item on every mirrored avatar, with a dedicated
fallback lookup built for it (`player_dummy_client_id_from_host`, used at
`xrr_possession.cpp:435` and `xrr_world_items.cpp:1694`). Adoption makes
`item.ID_Parent` the same number on every machine including the host.

---

## 5. Stages

Each stage is one commit with its own in-game gate. The game stays playable co-op
after every stage. Stage 2 onward degrade to *exactly today's behaviour* on
adoption failure, so no stage can regress below the current baseline.

| # | Stage | Wire | Deletes |
| --- | --- | --- | --- |
| **0** | ✅ **BUILT + gate-PASSED 2026-07-31 (uncommitted). Result: every creature id was already FREE — §1's collision does not exist. Record in §5.0.1.** Probe `xrr_id_is_free(entry.host_id)` before the mint in `drain_pending_mirror_spawns` and bucket the occupant; per-world-entry census; never adopts. | none | nothing — **stated, not disguised.** §1 was a "probably"; three wrong theories in this refactor died to a log line, not to more reading, and this one did too. |
| **1** | ~~**The creature roster reconcile.**~~ **DELETED 2026-07-31 by the stage 0 gate** — it was conditional on class A being non-zero and class A measured **0 of 160**. There is no creature roster in the peer's way, because Anomaly has essentially no spawn-registry creatures (1 both sides) and the peer's Lua create gate blocks the runtime mints that would otherwise make them. Not built. | — | — |
| **2** | ✅ **BUILT + gate-PASSED 2026-07-31 (`c0a8f3432`). 159/159 creature mirrors adopted, 0 fallbacks, 0 lease draws, 0 asserts. Record §5.2.1.** ⚠ The **host-side** teardown → re-adopt path is untested (peer-side dormancy is covered, §7 item 5); it rides the stage 3 gate. **NPC + monster mirrors adopt.** `spawn_item(…, adopt)` where `adopt = xrr_adopt_host_id(host_id, section)` for `planner_state != 254`; avatars keep the fresh mint until stage 3. Keep the uid, keep both maps, keep every call site. Refusal = today's path exactly. | none | nothing yet — this stage buys the *measurement* that licenses stages 4-6 |
| **3** | ✅ **BUILT + gate-PASSED 2026-07-31 (uncommitted). 77/77 host==client incl. the avatar; the `HOST-ACTOR` bucket is EMPTY. Record §5.3.1.** **Avatars adopt**, via the **host-actor stand-in id** (§3A): the host mints one bounded reservation per world entry and broadcasts it in place of `0`; the mint's avatar exclusion is then removed, so the branch is unconditional. | none — the field already exists, only its value changes | the `host_id = 0` relative id on the wire; the "0 is a valid dummy id" invariant |
| **4** | **The recycling answer — DECIDED 2026-07-31 (user): accept + detect.** See §5.4 for the decision and what it rejected. **Most of it is already shipped**: stages 0–3 put every detector in place as a side effect, and four gates validated them. What remains is small — the decision record itself, and a re-read of whether any *refusal* policy is worth writing for a case that has measured 0 in 397 probes. | none | nothing |
| **5** | **Delete the maps** — `m_host_to_client` / `m_client_to_host` / `m_dead_host_to_client`, `XrrPlayerDummyRegistry::m_host_to_client`, `XrrPlayerManager`'s id table, and the `pstor_read_value` rewrite. The ~19 plain sites become presence checks, the 8 dead-table sites are deleted outright, `move_to_dead` becomes a set transition. Gated on stage 2/3 telemetry showing sustained zero creature adopt fallbacks at **three** machines. | none | **four id tables** and ~47 call sites |
| **6** | **Delete the uid** — 20 messages, four-point symmetry each (enum, writer, reader, Lua handler), `uid_of_client` / `client_id_by_uid` / `remove_by_uid` / the whole `xrr_sync_uid.{h}` allocator, and the `u32 uid` field on every payload that carries it. | wire change at unchanged proto | `xrr_sync_uid`, ~24 call sites, 20 payload fields |

### 5.0 Stage 0 as built (2026-07-31) — and one deviation from the sketch

Four files, ~170 lines, all additive. `xrr::idspace::peer_probe_mirror_occupancy`
+ `reset_mirror_occupancy` in `core/xrr_id_space.{h,cpp}`; one call in
`mirror/xrr_mirror_spawn.cpp` immediately before the mint, after the
release/dead guards so it measures the spawns that actually happen; two
lifecycle hooks in `net/xrr_net_manager.cpp` riding the seams the mint census
already uses (world unload in `set_game_loaded`, `end_session`).

**Deviation: the a-priori A/B/C split was dropped for an occupant taxonomy.**
The plan asked the probe to classify the *incoming* mirror as class A/B/C, but
the peer cannot know that — the host sends no spawn id, so "is this an all.spawn
NPC" is not answerable at the probe. What the peer *can* see is what is standing
in the way, which is the more useful answer anyway:

| Bucket | Meaning | What it implies |
| --- | --- | --- |
| `FREE` | adoption would have succeeded | class B — the item playbook applies |
| `SAME-CREATURE` | the peer's own copy of this very NPC | class A confirmed; stage 1 clears it |
| `OTHER-CREATURE` | a different creature holds the id | the rosters diverge — much larger than numbering |
| `NON-CREATURE` | an item/static squats it | id-space overlap, not a roster problem |
| `NO-ENTITY` | bare reservation | lease pool (reported) or a destroy in flight |
| `HOST-ACTOR` | host id 0 | §3A, structural — counted apart so it cannot inflate `OTHER-CREATURE` |

Counted separately for NPC/monster and avatar spawns, plus a count of occupants
carrying `m_tSpawnID != -1` — the ones a roster reconcile could free, which is
what splits "the peer's world is in the way" from "the peer's runtime allocation
is in the way".

Only TAKEN probes print a line, capped at 16 per segment with a one-shot cap
notice; the census always reports, so an all-`FREE` run is still visible rather
than looking like code that never ran. That is the Wave 6 stage 0 lesson — a
diagnostic whose cost scales with the bulk operation it observes is a
performance defect in that operation, and the join drain runs hundreds of mirror
spawns.

**Gate.** Two machines, one session: join → walk into and back out of a mirror's
range (exercises the offline/online cycle, §7 item 5) → one cross-level
transition → clean exit. Read the peer's census. **Pass = the census printed and
its buckets are internally consistent** — the stage cannot fail on the *numbers*,
because the numbers are the deliverable. Zero new FATALs, zero CTDs, and the
existing `[idspace]` telemetry (lease grant, starvation, adopt fallbacks)
unchanged from the pre-stage baseline, since this stage changes no behaviour.

**What each outcome decides:** `FREE` dominant → stage 1 is deleted and stage 2
is nearly the one-line swap. `SAME-CREATURE` dominant → stage 1 is mandatory and
its shape is known (release the peer's copy, then adopt). `OTHER-CREATURE`
non-trivial → stop and re-open §1: the rosters, not the ids, are the problem.

Stage 1 does not exist (deleted by the stage 0 gate). Stages 5 and 6 must not be
merged: the maps become no-ops the moment adoption works, but the uid cannot die
until stage 4 answers recycling.

### 5.2 Stage 2 as built (2026-07-31) — and the gate that has a real signal

One expression and one argument in `drain_pending_mirror_spawns`:

```cpp
const u16 adopt = (entry.planner_state != 254)
                      ? xrr_adopt_host_id(entry.host_id, entry.section.c_str())
                      : u16(-1);
… a->spawn_item(entry.section.c_str(), pos, entry.lvid, entry.gvid, u16(-1), true, adopt);
```

Three decisions worth stating:

**Avatars are deliberately excluded** (`planner_state != 254`). Arming them now
would book a guaranteed adopt fallback every world entry for host id 0 (§3A) —
in the exact counter stage 5's map deletion gates on. Stage 3 gives the host
actor a real id first; then the branch is a one-word change.

**The decision goes through `xrr_adopt_host_id`, not a second probe.** Probing
before `PerformIDgen` is mandatory rather than defensive — a taken id there is an
`R_ASSERT` CTD, not a failure code — and routing creatures through the shipped
helper means they share one fallback tally and one `WORLD-BUILD DIVERGENT` alarm
with items instead of growing a parallel authority.

**The stage 0 probe stays, redundantly.** It re-tests the same id one call
earlier. That costs one free-list scan per mirror spawn (~160 a session) and buys
a clean before/after on an unchanged instrument, plus the occupant taxonomy that
tells you *why* any fallback happened — `xrr_adopt_host_id` logs the occupant but
does not classify it. Stage 5 removes the probe along with the maps.

**Two signals come for free, and both are falsifiable:**

- **Adopted mirrors vanish from the fresh-mint census.** `spawn_item` only calls
  `xrr_note_fresh_id_mint` when the requested id is `0xffff`
  (`alife_simulator_base.cpp`), so the ~95 creature sections that dominated the
  peer's session mint census must drop out, leaving `xrr_squad_beacon` and the
  torch/grenade children. If they are still there, adoption is not happening.
- **`draw-trace(npc-mirror-spawn)` must report 0 lease draws.** A requested id
  never reaches `PerformIDgen`'s fresh path, so it never draws. The Wave 6 stage 0
  trace already prints this per spawn window.

**A side effect that is not just numbering — watch it.** With `client_id ==
host_id`, every peer-side `net_Find(host_id)` on a creature now resolves to that
creature's mirror. Paths that previously got null or the wrong object start
getting the right one. The clearest case is `xrr_resolve_aim_target`
(`xrr_mirror_apply.cpp`), whose identity fallback `net_Find(host_id)` was flagged
as a live id-collision hazard by `xrr_tag_render.cpp:96-100` ("can hit an
unrelated local object whose id happens to collide") — that hazard closes here,
for free. The change is strictly toward correctness, but it means creature aim
targets and tags may start *working* where they previously silently did nothing,
so a behaviour difference there is expected, not a regression.

**Gate.** Two machines. Join → **stand among mirrors, walk away until they
`EntityOffline`, then walk back until they re-online** (this is the leg the stage
0 gate missed — §5.0.1 item 1) → **kill a mirrored NPC** and loot the corpse →
one cross-level transition → clean exit.

Pass: every `MirrorSpawn` line reads `host=N → client=N`; the occupancy census
stays all-`FREE` for NPC/monster; adopt fallbacks stay at 0; zero
`WORLD-BUILD DIVERGENT`; the two free signals above both fire; no CTD, no
`R_ASSERT`, no corpse/loot regression.

**The teardown hazard already has a detector — this gate is what arms it for
creatures.** `xrr_teardown_mirror` releases through `xrr_release_entity`, which
is where `xrr_diag_note_released_id` taps, so a mirror that re-adopts an id whose
destroy is still in flight prints `ADOPT-OVER-RELEASED` naming the creature
section. In the stage 0 run that detector fired 6 times (133 in the census) —
**all items, all `was_online=0`, all from the join-time ghost sweep**, which is
the known benign case the synchronous release ordering exists to produce. A
creature section appearing in those lines would be new, and would be the stage 4
recycling problem showing up early rather than a stage 2 defect.

### 5.3 Stage 3 as built (2026-07-31)

**No wire change.** The avatar spawn entry has always carried a host id; stage 3
only stops that id from being `0`. `XrrNetManager::host_actor_wire_id()` mints one
id per world entry through `xrr::idspace::host_mint_possession_id()` — the
existing bounded allocator, which places it above the peer frontier so the adopt
probe clears — caches it, and the join bulk sends that instead of `a->ID()`. With
the relative id gone, the mint's `planner_state != 254` guard is removed and the
adopt becomes unconditional.

**Why lazy, cached, and dropped-not-freed.** It needs the generator *and* the
joining peer's lease to exist, which is true by join-bulk time and not before, so
it mints on first use. It is cached because peer A and peer B must receive the
*same* number for the host. It is dropped (not freed) at `end_session` and at
`xrr_on_alife_load`, for the reason gear ids are: a reservation with no entity is
invisible to a rebuilt generator, and `vfFreeID` across that boundary is the
unchecked-free heap corruption. Cost is one leaked reservation per session per
world entry, which is what makes the number un-re-mintable for the world's life —
a property worth more than the id.

**It retires a documented invariant.** `xrr_net_script.cpp` carried "INVARIANT:
`host_id == 0` is a VALID id on the peer side (the host actor's stable AC_ID is 0,
stored as-is in the dummy registry) — never use 0 as 'not found' here." That is
false after stage 3, and it was the reason `player_dummy_host_id`'s 0-return was
ambiguous between "the host player" and "no dummy". Comment updated rather than
deleted: the sentinel choice is still right, it just no longer rests on a
collision.

**Two residuals, both named rather than fixed here:**

1. ~~**Other peers' proxy ids are unbounded.**~~ **FIXED 2026-07-31, same stage —
   §5.3.2, gate-PASSED on 3 machines §5.3.2a — UNCOMMITTED.**
   `spawn_peer_proxy` takes its id from `host_mint_possession_id` and
   materialises it with the free-then-request dance, so a peer proxy is
   adoptable by every other peer. Measured: `free=2` on both peers, 552/552
   spawns `host==client`.
2. **The stand-in leaks one reservation per session per world entry.** Bounded by
   sessions-per-entry (realistically < 5 of 65535) and deliberate — see above.

**Gate.** Two machines, and it must finally include the item stage 2 could not
produce.

Pass conditions, each one falsifiable:

- **`161/161` `MirrorSpawn` lines read `host=N → client=N`** — no exceptions now,
  where stage 2 had 2.
- **The occupancy census avatar row reads `free=1, host-actor=0`** per entry. The
  `HOST-ACTOR` bucket going empty *is* the proof the relative id left the wire.
- **`[xrRazom][idspace][w5] host-actor wire id minted: N`** appears once per world
  entry in the **host** log, and the peer's avatar mirror spawns at that same N.
- **`draw-trace(avatar-mirror-spawn)` reports 0 lease draws** (was 2 per window).
- Adopt fallbacks 0, no `WORLD-BUILD DIVERGENT`, no `Requesting ID has already
  been used!`, no CTD.
- **Host-side teardown → re-adopt, carried from stage 2 (§5.2.1).** ~~Kill a
  mirrored NPC.~~ **Corrected 2026-07-31 (user): killing produces no release.**
  `xrr_on_entity_die` sends `NPC_DIED` + a corpse snapshot, and the peer's
  handler calls `move_to_dead`, which deliberately *keeps* the id mapping — the
  corpse is a live entity still holding its id. A killed NPC's id frees only on
  Anomaly's corpse-removal timer, minutes later. The comment at
  `entity_alive.cpp:346` claimed the opposite and has been fixed.
  **Two things that do work:**
  - **Fight a psy-dog.** `CPsyDogPhantom::destroy_me` / `destroy_from_parent`
    both call `xrr_send_entity_released` (`psy_dog.cpp:383,399`), and phantoms
    spawn and despawn continuously — a true release *and* a re-spawn seconds
    apart, repeatedly. Cheapest full cycle available, and psy-dogs were already
    in the mirror set in both prior runs.
  - **Host walks away from NPCs and back**, peer connected throughout. The
    teardown half already fires (`EntityOffline`, 9 of them in the stage 2 run) —
    what was missing is the return, and it must be the **host** returning:
    the mirror set is host-driven, so the peer coming back re-onlines nothing.
    `xrr_teardown_mirror` treats `EntityReleased` and `EntityOffline` identically,
    so either edge exercises the same re-adopt.
  Watch for a creature section in `ADOPT-OVER-RELEASED` — that would be the
  stage 4 recycling hazard surfacing early.
- Sanity on the avatar itself: the host's body visible to the peer, its weapon and
  faction correct, PvP hit registers if FF is on (that path routes by netid and
  must be unaffected).

### 5.3.2 Stage 3 tail — peer proxy ids become adoptable (2026-07-31, UNTESTED)

Stage 3 gave the *host's* avatar an adoptable id. This gives every *peer's* avatar
one, which is the same problem one machine over: peer B mirrors peer A's avatar,
and peer A's proxy was minted by a plain `spawn_item` — unbounded, so on a mature
host it can land inside peer B's bootstrap statics. Two machines can never show it
(a peer only ever mirrors the host's avatar), which is why three prior gates read
clean.

`spawn_peer_proxy` now draws from `host_mint_possession_id()`, bounded above the
max frontier across **all** outstanding leases — the right bound precisely because
the id has to clear every connected peer, not just the joining one.

The allocator returns a **reservation**, and `PerformIDgen` on a taken id is an
`R_ASSERT`, so the id is freed and immediately re-taken through the requested
path: the `xrr_promote_leased_id` dance, safe for the same reason — both
statements run on the host main tick with nothing between them, and the free goes
back into the generator that just minted it (freeing across a *rebuilt* generator
is the unchecked-`vfFreeID` corruption).

**One defect caught in self-review, worth recording because it was silent.** The
first version guarded on `want != 0`. `host_mint_possession_id` returns `u16(-1)`
on failure, not 0 — so the failure path would have called `FreeID(0xffff)`, an
unchecked free of the invalid marker into the block array. It would not have
crashed at the call site. The guard is `!= u16(-1)`, and the sentinel is now named
in the comment. Related lesson already on file: `engine_vffreeid_unchecked`.

**Gate: this one needs three machines** — it is not observable on two. Host + peer
A + peer B, all on the same build (⚠ the second peer install drifts; compare exe
timestamps first). Pass: on peer B, peer A's avatar spawns with `host==client`;
adopt fallbacks stay 0 on both peers; the occupancy census avatar row reads
`free=2` on each peer (the host's avatar + the other peer's) with every other
bucket 0.

#### 5.3.2a Gate record — PASSED 2026-07-31 (3 machines: join, transition, save-load)

All three installs verified on the same 02:35 build before reading anything, and
each log attributed from its own `steam init context` line.

| Signal | Result |
| --- | --- |
| `MirrorSpawn host=N → client=N` | **552 of 552 across both peers — zero mismatches** |
| **Occupancy census, avatar row** | **`free=2`, every other bucket 0 — on both peers, all three world entries** |
| Census, NPC row | all `free`, every other bucket 0 |
| Host stand-in | minted 3×, dropped 3× — `alife load` twice (transition + save-load), `session end` once |
| Cross-machine agreement | the 3 avatar ids common to both peers — `{46441, 29603, 36829}` — are **exactly** the host's 3 stand-ins |
| The proxy fix itself | each peer's remaining 3 avatar ids are the *other* peer's proxies, at the ids the host registered (`register dummy … host=N client=N`) |
| FATALs / id assert / `WORLD-BUILD DIVERGENT` / starvation | 0 / 0 / 0 / 0 on all three |

`free=2` is the discriminator that could not exist on two machines: each peer
adopts the host's avatar **and** the other peer's, both at host ids. The
stand-in's three drop reasons also confirm the two seams fire as designed — a
transition and a save-load both route through `xrr_on_alife_load`.

**One adopt fallback, and it is not this wave's.** Peer 2 logged
`host_id=19457 taken locally (monolith_patch) — occupant xrr_squad_beacon
spawn_id=-1 parent=65535`. The incoming entity is an **item**, and the squatter is
a **peer-local** `xrr_squad_beacon` (the one genuinely-local mint class, ~13 per
session). Zero creature fallbacks, across every run of this wave. Two things make
it worth its own ticket rather than a footnote:

- It fired **0.6 s into the save-load entry** (host minted its stand-in at
  02:39:26.984; the fallback is at 02:39:27.572), i.e. at a world-entry boundary —
  the lease-persistence shape Wave 1 already knows.
- **The same id, 19457, squatted by the same beacon class, appears in an archived
  log from before this wave** (against `stimpack_scientic`). It is deterministic,
  not incidental.

It belongs to the beacon/lease interaction, not to creature adoption, and it will
matter for stage 5, whose criterion is zero fallbacks *of any class*.

#### 5.3.2b The pool-less rejoin window — root-caused and CLOSED 2026-07-31

**The beacon was never the point.** It was whatever drew first inside a window in
which *nothing* should have been drawing.

On a fresh join or a cross-level transition, `LOAD_LEVEL` arrives before the
peer's world build, so `xrr_inject_peer_gear` (`CLevel::net_start2`) applies the
stashed lease early — before any drain. On a **same-level rejoin** `LOAD_LEVEL`
lands *after* `net_start2` has passed, so the lease could only apply at the
fallback seam, `set_game_loaded(true)`. Measured gap: **58 ms**, and the entire
Phase A drain ran inside it at `game_loaded=0` — `JoinInfoPortions`, the task
drain, `JOIN_PRE_COMPLETE`. Two things in there **spawn**: shadow anchors
(`xrr_create_shadow_npc`, 8 of them) and squad beacons
(`XrrSquadSync::anchor_for_host_id`). Pool-less, they drew from the peer's own
generator at its bootstrap tail and walked straight through the frontier
(block 74 = id 18944) into the host's leased band — shadow ids 18751, **18944**,
19200–19204, 19456. Hence "10 at/above the frontier block", and hence a beacon
sitting on a host item id.

**Fix**: apply the stash in the `fresh_rejoin_in_flight()` branch of
`handle_load_level` instead of waiting. That branch is documented as "the one
`LOAD_LEVEL` that never leads to a boot or a `ChangeLevel`" — the peer's world is
already built and live, so the generator under it is the one the lease belongs to,
which is exactly the condition the deferral existed to avoid violating.

**The constraint that looked like a blocker, checked**: the second seam warns
"AFTER `peer_capture_frontier` — the capture must not count the 2048 reservations
as peer-local allocation." `peer_capture_frontier` is guarded by
`s_frontier_pending` and fires once per world lineage; on this path it ran during
the world rebuild seconds *before* `LOAD_LEVEL`, so the later call finds the flag
cleared. The seams are also explicitly idempotent, so the `set_game_loaded` one
degrades to a no-op.

**Gate PASSED 2026-07-31 (3 machines, transition + save-load), all installs on the
03:03 build:**

| Signal | Before | After |
| --- | --- | --- |
| PRE-GRANT mints at/above frontier, rejoin entry | **10** | **0** (both peers) |
| Adopt fallbacks | 1 | **0** (all three machines) |
| Shadow ids on the rejoin | 18751…19456 (through the frontier) | **27153–27173** (lease pool) |
| Lease apply vs drain | after, at `set_game_loaded` | **before** — `.102`, ahead of `JoinInfoPortions` |
| `MirrorSpawn host==client` | — | **556/556** across both peers |
| Census avatar row | — | `free=2`, all other buckets 0 |
| FATALs / id asserts / divergence / starvation | — | 0 / 0 / 0 / 0 |

**Stage 5's entry criterion — zero adopt fallbacks of any class — is now MET**, on
three machines, across join, transition and save-load.

### 5.4 Stage 4 — the recycling decision (2026-07-31, user)

**Decision: accept the residual exposure on the two unreliable channels, and rely
on the detectors. No generation byte, no reliability change.**

**What the hazard actually is.** Only `ALIFE_NPC_STATE_BULK` and `CORPSE_POSE` are
unreliable (`send_rpc_to_conn_unreliable`, `xrr_ai_broadcast.cpp:1150`). A stale
packet arriving after the host recycled an id would drive the successor entity.
Everything *discrete* is reliable and therefore ordered — `NPC_SHOTS` goes through
`send_rpc_all`, and death, weapon change, monster ability and planner edges are
all reliable — so the unreliable payload carries only continuous state (position,
yaw, body/mental flags). Worst case is one tick of wrong pose on one NPC,
superseded by the next packet.

**Why accepting is defensible, not lazy:**

- **The window is ~1 RTT.** Unreliable packets are never retransmitted, so a stale
  bulk simply dies. To fire, the host must free id N *and* re-mint N for a
  different entity inside that window, against a generator that allocates from the
  oldest-freed block first.
- **The notification path for this exact case is the covered one.** For the host to
  free an id a peer mirrors, it must have released that creature — which is what
  `ENTITY_RELEASED` / `ENTITY_OFFLINE` announce, on the ordered reliable stream,
  ahead of any respawn.
- **The peer barely mints creature ids any more.** Post-stage-2 the session census
  is 36 fresh mints, of which the creature-shaped ones are the 8 shadows.
- **Measured**: 397 occupancy probes across four gates, **zero** taken ids, zero
  adopt fallbacks, zero creature sections in `ADOPT-OVER-RELEASED`.
- **Items already accept the identical exposure twice** — `PHYS_STATE_BULK` resolves
  by bare `net_Find`, and `xrr_resolve_aim_target` has an id-keyed identity
  fallback. This is not a new tolerance, it is the existing one applied evenly.

**Rejected: making the bulk reliable + chunked.** It would close the hazard
completely, and it is still the wrong instrument. `ConfigureConnectionLanes` is
called nowhere — there is **one** ordered stream per connection, shared with the
join drain, `CONTAINER_SNAPSHOT`, `JOIN_WORLD_ITEMS` and every item intent — so a
per-tick state stream would queue behind all of it. This project already has that
scar: the lease refill queued behind the join drain on the same FIFO, which is why
the initial grant must cover a whole drain. Add that reliability retransmits state
already superseded by the next tick, and that a single loss would stall *every*
mirror for an RTT instead of one NPC skipping one frame.

**Rejected: a per-id generation byte.** It is a `uid mod 256` — another correlation
key, which is what the parent doc ruled out. It also spends back one of the two
bytes per entry that dropping the uid saves.

**Held in reserve, not built: a host-tick stamp.** If the hazard ever shows up, the
cheap closure is ordering rather than identity — the spawn message carries the host
tick at which the mirror was created, the bulk carries the host tick once per bulk,
and the peer drops any bulk older than a mirror's spawn stamp. A `u32` per bulk
amortised over ~76 entries, and a `u32` per mirror. Deterministic, no transport
change, not a per-entity key. Written down so it does not have to be re-derived.

**The detectors are already live** — stages 0–3 shipped them incidentally, and four
gates exercised them:

| Detector | Covers creatures since | Status |
| --- | --- | --- |
| `xrr_adopt_host_id` fallback log + counter | stage 2 routed creatures through it | 0 across 4 gates |
| `WORLD-BUILD DIVERGENT` (≥32 fallbacks/entry) | same | never fired |
| `ADOPT-OVER-RELEASED` | `xrr_teardown_mirror` releases via `xrr_release_entity`, where the tap sits | fires for items only; a creature section is the tripwire |
| Occupancy census (§5.0) | stage 0 | doubles as adopt-rate telemetry |

**One invariant the parent doc asserts is not actually true, and should not be
asserted in code:** "host is sole minter" is false for creatures — the Lua shadow
NPCs (`xrr_create_direct`) mint peer-local creature ids by design, 8 per world
entry. The honest invariant is narrower: *the host is the sole minter of ids that
appear on the wire as creature identities.*

**Consequently, a refusal policy is deliberately NOT written here.** The plan's
original row wanted adopt-over-live to force a teardown-then-respawn. On re-reading
that is wrong twice: the same-NPC case is already a no-op (the drain's `existing`
check catches it before the mint), and in the *other* case the occupant is an
unrelated entity — tearing it down would destroy something innocent, which is the
precise bug class this refactor keeps producing. With 0 occurrences in 397 probes,
writing that branch would be speculative error handling for an unobserved case.
Left as the loud fallback it already is.

### 5.3.1 Stage 3 gate record (2026-07-31, 2 machines, psy-dog fight)

Both installs on the 01:56 build. Peer joined, host spawned a psy-dog.

| Signal | Result |
| --- | --- |
| `MirrorSpawn host=N → client=N` | **77 of 77 — zero mismatches**, where stage 2 had 2 |
| The avatar | spawned at **28674**, exactly the id the host logged minting |
| Host stand-in lifecycle | `minted: 28674 (real actor id stays 0)` once; `dropped (session end): 28674` |
| **Occupancy census, avatar row** | **`free=1, host-actor=0`** — the bucket that fired every previous run is now empty |
| Census, NPC row | `free=76`, every other bucket 0 |
| Adopt fallbacks / `WORLD-BUILD DIVERGENT` / id assert | 0 / 0 / 0 |
| FATALs, both machines | 0 |

**The empty `HOST-ACTOR` bucket is the whole point**: it is the direct measurement
that a relative id no longer reaches the wire.

**One expectation of mine was wrong, harmlessly.** The gate predicted
`draw-trace(avatar-mirror-spawn)` would fall to **0** lease draws; it reads **1**
(from 2). The residual is the avatar's `device_pda` child, which draws its own id
and was never in this wave's scope — the *avatar's own* draw is the one that
disappeared, which is what the stage was for. The prediction should have been
"2 → 1". Mirror children (PDA, torch, detector, fallback weapon) stay lease draws
after Wave 5 — that is already §7 item 6, and this is it showing up in a log.

**The release path finally ran — first time across four gates.** The psy-dog
produced **5 `EntityReleased`** teardowns (0 `EntityOffline` this run), and every
line reads `host=N uid=U client=N`: the teardown resolved by uid and tore down the
right entity under identity. Nothing broke around it. `ADOPT-OVER-RELEASED` stayed
at the familiar shape — 4 named + 64 in the census, **all items, all from the join
ghost sweep at 01:57:52, zero creature sections**, and all of it before the fight
began at 01:58:23.

**What is still unexercised, and why it should stop being a gate item.** Zero
repeated host ids again: no mirror was ever spawned at an id previously released.
That is not a gap in the scenario — phantoms are destroyed and *new* phantoms get
*new* host ids, so the sequence that remains untested is specifically **the host
freeing id N and later re-minting N for an unrelated entity**. That is the
recycling case, i.e. stage 4's entire subject, and the generator makes it rare by
construction (fresh allocation prefers oldest-freed blocks). Four gates have now
failed to produce it on demand. **Conclusion: stop trying to gate it.** It is the
argument for stage 4 being an *invariant plus detector* rather than a test —
which is what the parent doc demanded from the start and what §5's stage 4 row
already says. The detector is already armed: a creature section in
`ADOPT-OVER-RELEASED` is the tripwire.

### 5.2.1 Stage 2 gate record (2026-07-31, 2 machines, Jupiter + Cordon)

Both installs on the 01:30 build. Peer joined, **both machines** teleported away,
then transitioned to Cordon.

**Adoption works, on every signal it was supposed to move:**

| Signal | Result |
| --- | --- |
| `MirrorSpawn host=N → client=N` | **159 of 161**; the 2 exceptions are `xrr_avatar` at `host=0`, excluded by design |
| Occupancy census | all-`FREE` again (94 + 65 NPC), `host-actor=1` per entry |
| Adopt fallbacks / `WORLD-BUILD DIVERGENT` | **0** |
| `draw-trace(npc-mirror-spawn)` | **159 windows, every one `0 lease draw`** |
| `draw-trace(avatar-mirror-spawn)` | 2 windows, 2 draws each — avatar still fresh-minting, as designed |
| Lease pool drawn per entry | **39 and 44**, down from 134 and 110 pre-stage — the predicted pressure collapse |
| `Requesting ID has already been used!` | **0** — the assert adoption risks never fired |
| FATALs / stack traces | 0 on both machines |
| `ADOPT-OVER-RELEASED` | 6, byte-identical to the stage 0 run: 4 named lines + census, **all items, all from the join ghost sweep, zero creature sections** |

**The mint census needed a caveat, and chasing it found a subsystem this plan
never scoped.** Peer fresh mints fell 113 → 36, but 8 creature sections remained,
one each — which should have been impossible if every mirror adopted. They are
not mirrors: they are **`[xrRazom][shadow]` NPCs**, a Lua-side peer-local
stand-in created by `xrr_create_shadow_npc` (`xrr_net_client.script:583`) so a
synced task can anchor a map spot on a target that is not in the peer's alife.
Shadow creations measured **8 per world entry, exactly matching the residual**.
Fully accounted for; every actual mirror adopted.

**What the shadow subsystem means for this wave** — see §4's corrected inventory
and §7 item 8. In short: it mints a peer-local id for a host entity and keys the
pair in a **Lua table**, `_G.xrr_shadow_dedup[host_id] = local_id`. That is a
**fifth** creature id-translation table, and the only one outside C++, which is
why both the recon and §4 missed it — the C++ greps could not see it and the
`XrrMirrors()` facade greps did not cover `xrr_create_direct`.

**The round trip: there are TWO offline/online paths, and this run exercised the
one that leaves no trace.** *(Corrected after the user confirmed both players
teleported away **and back to the same place** — an earlier version of this record
said the return leg never happened. It did; it is simply invisible.)*

- **Peer-side dormancy** — the peer's own alife offlines a distant mirror
  (CObject destroyed, CSE kept) and re-onlines it on return. Mirrors are left
  unpinned precisely so this happens. **This is what the teleport exercised**, and
  it logs nothing: the `[LSS] Destroying object` / `Going online` messages in
  `alife_switch_manager.cpp` are both `#ifdef DEBUG`. It also produces no
  `MirrorSpawn`, because the registry entry survives and the drain's
  `existing != u16(-1)` check returns early — which is why "zero repeated host
  ids" is the *expected* reading of a successful round trip, not evidence it
  was skipped. **§7 item 5 is closed by reading, not by gate** (see there).
- **Host-side teardown** — `EntityReleased` / `EntityOffline` destroys the mirror
  outright (maps erased, id freed through an async `GE_DESTROY`), and a later
  re-online spawns it fresh and **re-adopts** the id. **This is the untested one**,
  and it is the one with a real window: the adopt probe can run while the destroy
  is still in flight. Only 1 `EntityOffline` fired all session with no re-spawn
  behind it, and 0 `EntityReleased` — because both players moved *together* and
  returned together, so the host's alife never dropped the NPCs.

To force the untested path, the **host** must return to NPCs it left (the peer
returning re-onlines nothing — the mirror set is host-driven), or a **psy-dog
fight** can supply the whole cycle in seconds. *Not* a kill: see §5.3's gate for
why `NPC_DIED` is the opposite of a teardown. This is the same hazard stage 4
must solve, so it rides the stage 3 gate rather than blocking here.

### 5.0.1 Stage 0 gate record (2026-07-31, 2 machines, 1 session, 2 levels)

Host + Peer 1, both on the 01:10 build (exe timestamps compared; Peer 2 is two
days stale and was not in the run). Peer joined on Jupiter, teleported away and
back, then the host transitioned to Cordon and the peer followed. Peer log
`D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`.

| Segment | Probes | NPC/monster | Avatar |
| --- | --- | --- | --- |
| Jupiter (`session segment`) | 95 | **free = 94**, all other buckets 0 | `host-actor = 1`, rest 0 |
| Cordon (`session end`) | 67 | **free = 66**, all other buckets 0 | `host-actor = 1`, rest 0 |

**160 of 160 creature ids were free. `same-creature`, `other-creature`,
`non-creature` and `no-entity` are all ZERO across both entries.** Adoption
would have succeeded on every single NPC and monster mirror.

**§1 is answered, and neither of its two candidate explanations was right.** The
recon's D1 said the peer holds its own copies at RNG-divergent ids; my counter
said it holds them at identical ids because the traversal is deterministic in
practice. Both assumed the copies exist. They do not: Anomaly's spawn-registry
creature count is **1 on both sides** (already on record in the memory topic
file, from the Wave 2 Stage 0.5 census — "Anomaly NPCs are runtime mints") and
the peer's Lua create gate blocks the runtime mints, so the peer never builds a
creature roster to collide with. `STATIC_LIVE_SET`'s creature exclusion is
harmless for the id question — it skips a population that is empty.

**§3A confirmed, twice, exactly as predicted**: one `HOST-ACTOR` bucket hit per
world entry, `host=0 (xrr_avatar, avatar)`, and nothing else in the avatar row.
That is the only structural non-adoptable case in the whole measurement.

**Instrumentation validated**: probe count equals `MirrorSpawn` count exactly in
both segments (95/95, 67/67) — the probe fires once per mint with no gaps.

**Baseline unchanged** (this stage changes no behaviour, and the telemetry
agrees): 0 starved mints, 0 adopt fallbacks, 0 `WORLD-BUILD DIVERGENT`, 0 FATALs
and 0 stack traces on both machines. One host-side Lua warning at the transition
(`player_hud::StopScriptAnim() invalid script_anim_part 255`, from
`actor_effects.script` `stop_hud_motion`) is **pre-existing** — it appears in the
2026-07-29 build's log too.

**Two things this run did NOT cover — do not treat them as passed:**

1. **The mirror offline/online round-trip (§7 item 5) — half exercised.**
   *(Corrected: an earlier version of this record said "zero teardowns occurred".
   That was wrong — it rested on a grep for `ENTITY_RELEASED`/`ENTITY_OFFLINE`,
   but `xrr_teardown_mirror` logs the tags `EntityReleased` / `EntityOffline`,
   which that pattern cannot match.)* The teleport **did** tear mirrors down: 9
   `EntityOffline` (1 at 01:13:37, 8 at 01:13:57), 0 `EntityReleased`. What did
   **not** happen is the return leg — **zero host ids were re-spawned in either
   segment**, so no mirror ever came back online at an id it had previously held.
   That return leg is the half that matters for adoption, and it is untested.
   Moves to the **stage 2 gate** with an explicit step: after the mirrors offline,
   go back and stand among them until they re-online, and/or kill a mirrored NPC.
2. **A real peer avatar (class C).** `avatar free = 0` — the only avatar entry
   was the host's own actor. A second peer's avatar is host-minted at runtime, so
   structurally it is class B, but that is an inference and needs a third machine
   to measure.

---

## 6. What does not change

- **The mirror *set*.** `xrr_is_mirror_npc` is the most-used predicate in the
  engine-injection layer and answers a different question from "what is its id".
  Same for `xrr_is_player_dummy` / `is_player_dummy_local`, and for
  `xrr_peer_blocks_online`, which keys on membership, not on numbering.
- **Host-side `MirrorRegistry`.** Nothing on the host reads it.
- **netid keying.** Transport identity, untouched by the alife id space.
- **The lease.** It shrinks to near-zero draw (**measured**: ~13 genuinely-local
  mints a session) but must stay — the starvation fallback is what keeps a dry
  pool from becoming an `R_ASSERT`. Re-sizing 2048 downward is a post-Wave-5
  question the existing mint census answers for free; do not pre-empt it.
- **Vanilla SP.** Every path is peer-session-gated, as today.
- **`xrr_adopt_host_id` itself.** Creatures call the shipped helper; the probe
  stays forever (parent doc Wave 4).

---

## 7. Risks and open questions, with the experiment for each

1. ~~**Class A occupancy.**~~ **CLOSED 2026-07-31**: 0 of 160. §5.0.1.
2. ~~**Do host and peer produce the same creature roster at all?**~~ **CLOSED as
   an id question** — `other-creature` measured 0, so nothing diverged into the
   ids adoption wants. It remains open as a *world-state* question (does the peer
   carry creature CSEs it should not?), which is not this wave's problem and
   which the probe cannot see: it only looks at ids a mirror actually wants.
3. ~~**The unreliable channels.**~~ **DECIDED 2026-07-31 (user): accept + detect,
   §5.4.** The window is ~1 RTT (unreliable is never retransmitted), the payload is
   continuous self-correcting state only (every discrete edge is reliable), and 397
   probes across four gates found zero taken ids. Reliable+chunked and a generation
   byte were both considered and rejected there; a host-tick stamp is written down
   as the closure to reach for if it ever fires.
4. **Crows.** `CAI_Crow` is `CEntity`, not `CEntityAlive`, has its own corpse
   branch in the setup drain, and its CSE creation path was not traced. Stage 0
   did not bucket them apart, but they are inside the 160 free ids, so their
   *adoption* is not in question — only their teardown, with item 5.
5. **The dormant offline/online cycle — CLOSED 2026-07-31 by reading, which is
   what it deserved.** A mirror the peer walks away from is engine-offlined
   (CObject gone, CSE kept) and re-onlined on return. `switch_offline`
   (`alife_switch_manager.cpp`) does `Perform_destroy(object)` — which reaches
   `entity_Destroy` → `vfFreeID(ID)` — and then, in the very next statement,
   `object->ID = PerformIDgen(object_id)`, re-reserving **the same id** through
   the requested-id path with no allocation in between. Under adoption the id
   being freed and retaken is the host's, which is exactly the desired outcome,
   and it cannot be lost to another allocation because nothing runs in the gap.
   This is also the path single-player has always taken for every offline
   transition. The stage 2 run exercised it (both players teleported away and
   back) and logged nothing, as expected — both `[LSS]` messages there are
   `#ifdef DEBUG`. **What remains untested is the *host-side* teardown path**, a
   different mechanism: see §5.2.1.
6. **Mirror children.** Torch (`device_torch` — **measured**: 5 a session),
   detector, fallback weapon and props still draw fresh ids and have no host id on
   any channel (parent doc §6 lists them as unroutable). They stay lease draws
   after Wave 5. Not a blocker; worth stating so the pool is not assumed empty.
7. **`XrrMirrors():Remove`** has zero script callers in any of the three override
   layers. Deletable now, independently of this wave.
8. **Shadow NPCs — an opportunity with a catch** (found by the stage 2 gate,
   §5.2.1). `xrr_create_shadow_npc` fresh-mints a peer-local id for a host
   creature and keys it in `_G.xrr_shadow_dedup`. Under adoption a shadow could
   take its host id instead, which would delete that Lua table outright. **The
   catch**: a shadow exists precisely for a target that has no mirror, and the
   resolver chain is "mirror → … → shadow". If the NPC later comes online, the
   mirror wants that same id and the shadow is holding it — so shadow adoption
   only works together with releasing the shadow when its mirror arrives. That
   is a real design step, not a free win; scope it as its own small stage after
   stage 5, and measure first (**8 shadows per world entry** in this session).

---

## 8. Corrections to the parent doc (`xrr_shared_id_space.md` §7 Wave 5)

1. **"Dies: `m_host_to_client` / `m_client_to_host` / `m_dead_host_to_client`,
   `uid_of_client`."** Incomplete — three more tables carry the same pair
   (`XrrPlayerDummyRegistry`'s own map, `XrrPlayerManager`'s id table) and a fourth
   consumer depends on the last of them (`pstor_read_value`). A sweep that greps
   only for `MirrorRegistry`'s members will miss them.
2. **"Replace it the way the item side did — invariant plus detector."** Correct in
   spirit, but the item side's actual deferred-queue mechanism is a **section
   fingerprint**, and it does not transplant: a queued mirror spawn has no
   materialised CSE to fingerprint against. Stage 4 has to build ordering +
   generation, not copy the fingerprint.
3. **"Payoff is legibility… one NPC stops reading as `parent=42675` on one peer and
   `parent=31613` on another."** The direction is right and code-confirmed, but the
   numbers are rhetorical, not measured: `42675` comes from a host-side *item*
   reparent diagnostic in `xrr_wave6_reparent_verb.md:761`, and `31613` appears
   nowhere else in the repo. The real, verifiable payoff is stronger — the
   avatar-held-item parent split in §4.
4. **"Risk: adoption arrives on the highest-churn path… where today it *cannot*
   fail because it does not happen."** True, and understated in one direction and
   overstated in another. Understated: the host's own actor at `host_id = 0` is a
   guaranteed failure, not a risk (§3A). Overstated: **measured** volume on that
   path is 259 spawns / 87 distinct ids a session, not the churn of the item
   channel.
5. **The doc does not mention `STATIC_LIVE_SET`'s creature exclusion.** ~~It is the
   single largest unbuilt prerequisite the wave may have~~ — **corrected
   2026-07-31 by measurement (§5.0.1): it is a non-issue.** The exclusion skips a
   population that is effectively empty on the peer (spawn-registry creatures = 1
   both sides; runtime creature mints are blocked by the Lua create gate), so
   `// creatures: own channels` names a channel that does not exist *and does not
   need to*. This entry is kept as a correction to itself: it was the largest
   thing this plan got wrong before the gate, and it was wrong in the direction of
   over-estimating the work.
