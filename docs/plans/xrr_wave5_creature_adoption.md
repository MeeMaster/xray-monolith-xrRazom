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

> **Resolved by stage 6 (§5.6), and by deletion rather than by replacement.** The
> two guards were never re-keyed: the note sets were removed and the death/release
> handlers now mutate the pending-spawn queue directly. Because both messages and
> the spawn ride one ordered reliable stream, every entry a note could affect is
> already queued when it arrives — so no key is needed and no state is left behind
> to alias anything. The same shape (id-keyed + invalidated by the reliable
> teardown edge) covers `XrrNpcInventoryQueue`, the other structure the uid was
> protecting.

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

*Counted by the recon; **both halves have now been re-walked and corrected by the
builds — translation by stage 5 (§5.5), the uid by stage 6 (§5.6).***

- **~71 C++ translation call sites / 23 files.** ~~~24 keyed on the uid~~ —
  **measured: 32 peer-side lookups across 12 files, plus 22 host-side mints
  across 11 and 3 host-side resolves — 59 sites in all** (§5.6); the 9 in
  `xrr_rpc_monster_ability.cpp` were indeed the largest single cluster, and they
  all collapsed onto one `resolve_obj` call each.
  ~~~19 on the plain `client_id`/`host_id` pair; 8 on the dead-table pair~~ —
  **measured: 24 plain, 13 dead-table** (§5.5).
- **Zero of the 20 uid-carrying messages has a Lua handler** (§5.6). The
  "four-point symmetry" the stage 6 row promised was three points throughout.
- **Most plain sites do not vanish — they collapse into presence checks.** Nearly
  every one branches on the `u16(-1)` / `0` sentinel immediately, so the call is
  doing double duty as translation *and* as "is this a registered live mirror".
  The correct replacement is `is_mirror(id) ? id : sentinel`, not deletion.
  **Confirmed by the build**, with two exceptions worth knowing: two sites had a
  registry chain in which every arm returned the same number, so they collapsed
  to a bare `net_Find` / a bare assignment, and one (`resolve_fact_parent`) needs
  the presence answer for a reason other than the value.
- ~~**The dead-table group is the cleanest deletion**~~ — **half of it is.** Seven
  of thirteen fall back to "id unchanged" on a miss, so identity makes them
  no-ops and they went. The other six **refuse** on a miss (`xrr_teardown_mirror`,
  `rpc_mutant_loot_request/close`, both MUTANT_LOOT peer handlers,
  `resolve_fact_parent`) and became membership checks — not because an id could
  collide (it cannot, and that invariant must not be hedged against) but because
  two of them separate host-owned corpses from peer-local ones, and two are
  detectors for the invariant itself. §5.5.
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
| **5** | ✅ **BUILT + gate-PASSED 2026-07-31 (`5a8f466ec`), 3 machines. Records §5.5 / §5.5.1.** **Delete the maps** — `m_host_to_client` / `m_client_to_host` / `m_dead_host_to_client`, `XrrPlayerDummyRegistry::m_host_to_client`, `XrrPlayerManager`'s id table, and the `pstor_read_value` rewrite. Plain sites become presence checks, the identity-fallback sites are deleted outright, `move_to_dead` becomes a set transition, the Lua facade trades three translators for two predicates. Entry criterion (zero adopt fallbacks of any class, 3 machines) was met by §5.3.2b. | none | **5 std containers across 3 classes** + 46 C++ and 7 script call sites |
| **6** | ✅ **BUILT + gate-PASSED 2026-07-31 (3 machines). Records §5.6 / §5.6b.** **Delete the uid** — 20 messages (6 dual-keyed lose the field, 14 uid-only take a `u16` entity id), `uid_of_client` / `client_id_by_uid` / `remove_by_uid` / the whole `xrr_sync_uid.h` allocator, and five struct fields. `m_pending_dead` / `m_pending_released` are **deleted, not re-keyed**: the notes become direct mutation of the spawn queue, which needs no key at all. Every surviving deferred queue is id-keyed + invalidated by the reliable teardown edge. | wire change at unchanged proto | `xrr_sync_uid`, 59 call sites, 20 payload fields, 2 note sets, 1 dead Lua binding |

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

### 5.6 Stage 6 as built (2026-07-31) — the sync-uid is gone

**The wire decision, stated first because everything else follows from it.**
Two shapes, applied uniformly:

- **Dual-keyed messages** (`ALIFE_ONLINE_BULK` / `ALIFE_ENTITY_ONLINE` entries,
  `ENTITY_RELEASED`, `ENTITY_OFFLINE`, `NPC_DIED`, `CONTAINER_SNAPSHOT` kind=npc):
  the uid field simply goes. The surviving `host_id` keeps its existing `u32`
  width — re-widthing fields that were never the uid is a different change with
  no payoff, and touching them would have put the spawn-entry reader at risk for
  nothing.
- **uid-only messages** (14 of them): the `u32` uid becomes a **`u16` entity id**.

*Why u16 rather than keeping u32.* Alife ids are `u16` and every other id field
on the wire is `u16` — but the decisive argument is that this is a **restoration,
not a narrowing**. Four of these fields carry the comment `// was u16 host_id;
uid is u32 (reader matches)` (`xrr_ai_broadcast.cpp`, `xrr_mirror_apply.cpp`,
`xrr_telekinesis_sync.cpp` ×2): they were widened *by* the uid and go back to the
width they had before it. It also removes the `u32 → u16` range-guard tax stage 5
had to pay seven times (§5.5 item 3), and it is 2 bytes × ~76 entries off every
`ALIFE_NPC_STATE_BULK` tick. `XRR_MAX_ENTRY_BYTES`'s worst-case comment drops
44 → 42 B; the constant stays 48 (the `static_assert` only loosens).

**What was deleted.**

| Thing | Where |
| --- | --- |
| `xrr_sync_uid.h` | file removed |
| `s_next_uid` / `s_host_to_uid` / `s_uid_to_host` + the four allocator functions | were at the TOP of `mirror/xrr_mirror_registry.cpp`, not in their own TU |
| `m_uid_to_client` / `m_client_to_uid`, `client_id_by_uid`, `uid_of_client`, `remove_by_uid` | `MirrorRegistry` |
| `m_pending_dead` / `m_pending_released` + `note_pending_dead` / `note_pending_released` | `MirrorRegistry` — replaced, see below |
| `PendingWeaponChange::sync_uid`, `PendingMirrorSpawn::sync_uid`, `CorpseEntry::uid`, `XrrNpcInventoryQueue::Entry::sync_uid`, `m_peer_drag_uid` | five struct fields |
| `xrr_sync_uid_reset()` call | `xrr_net_level_change.cpp` |
| `XrrAlife():SendPeerNpcKilled` | dead binding, see item 4 |

**Real counts vs. the measured estimate in the prompt.** Closer than stage 5's
were, and wrong in the same direction on one row:

| Group | Estimated | Measured (**call sites only** — declarations and definitions excluded) |
| --- | --- | --- |
| peer-side lookups (`client_id_by_uid` / `uid_of_client` / `remove_by_uid`) | 40 / 13 files | **32 / 12 files.** The estimate counted the three definitions and two declarations; the 13th "file" was `xrr_mirror_registry.cpp` holding them |
| host-side mints (`xrr_uid_for_host_id`) | 19 / 11 files | **22 / 11 files** — file count exact, sites undercounted by 3 (all in `xrr_alife_send.cpp`, which has 8) |
| `xrr_host_id_for_uid` resolves | 3 | **3** — exact, and at the three named line numbers |
| release + reset | 1 + 1 | **1 + 1** |
| **total C++ sites** | ~64 | **59** |
| messages carrying a uid | ~20 | **20** (6 dual-keyed, 14 uid-only) |
| **Lua handlers to change** | "if it has one" | **zero.** Not one of the 20 has a Lua handler — the four-point change was a three-point change throughout |

*The lesson §6 warned about held, in the mild direction: the estimate was ~8 %
high overall and its error was concentrated in one file. The one number that was
wrong in a way that mattered was the file count for lookups — 12, not 13 — and
noticing why (the 13th was the definition site) is what confirms the sweep was
complete rather than lucky.*

**The pending-dead / pending-released replacement — the part §2 said would not
transplant, and it did not.** Neither a fingerprint nor a generation counter is
in the answer. **The notes were deleted and replaced with direct mutation of the
spawn queue:**

```cpp
void MirrorRegistry::queued_spawn_died    (u32 host_id);  // e.alive = 0 on matching queued entries
void MirrorRegistry::queued_spawn_released(u32 host_id);  // erase matching queued entries
```

The insight is that the note set was always a *proxy* for "the queue" and a
strictly weaker one. Spawn and death/release ride one ordered reliable stream, so
every entry a note could legitimately affect is **already queued** when the note
arrives. Acting on the queue directly means an id that matches nothing names
nothing this peer is waiting for, and **no state is left behind at all** — so
there is nothing that could survive to mis-flag a future entity that inherits the
id. That is what makes the never-recycled key unnecessary rather than merely
tolerable.

It also fixes a latent bug the uid was hiding. `ENTITY_OFFLINE` deliberately
*keeps* the host entity, so its uid survives. A note left by an OFFLINE that
found no queued spawn therefore persisted with a **still-live uid** — and the
matching re-online arrives carrying that same uid, so the drain would have
dropped a legitimate re-online. Not observed in any gate (the window is narrow),
but structurally real and now impossible.

Ordering within the pair is preserved without the old explicit "release
supersedes death": death sets `alive = 0`, release erases the entry, so
death-then-release and release-then-death both converge on "gone". The
`planner_state != 254` avatar exemption moved into the two functions.

**Every remaining deferred structure got the same treatment: id-keyed plus an
explicit invalidation edge.** `XrrNpcInventoryQueue` was the other structure the
uid was protecting, and its header said so ("a host-id key would be the unsound
deferred-id-keyed-queue pattern"). It now keys on the id and gains `drop(id)`,
called unconditionally from `xrr_teardown_mirror` — which rides the ordered
reliable stream ahead of any re-mint, on **both** its branches (the mirror may
never have materialised). So the guarantee is the same one the spawn queue gets:
nothing addressed to the old entity survives to meet a new one. The 5 s timeout
stays as the backstop for an entity that simply never onlines.

**One new helper replaced 20 of the 32 lookup sites.** `MirrorRegistry::resolve_obj(u16)`
= `is_mirror_or_corpse(id) ? net_Find(id) : nullptr`. This is the exact semantic
of what it replaced — the uid map covered live **and** dead mirrors, and
`uid-mapped ⟺ in m_client_ids ∪ m_corpse_ids` — and it is deliberately **not** a
bare `net_Find`. §5.5 collapsed `xrr_resolve_aim_target` and `resolve_tag_entity`
to bare `net_Find` because those only *read*; these handlers *drive* the object
(animations, ragdoll shoves, weapon equips), so membership stays as the thing
that keeps a wire id this peer does not mirror from reaching a local object that
happens to wear it.

**Things that needed care:**

1. **The unqualified-member-call trap fired exactly where §5.5 item 2 predicted,
   and the bare-name sweep caught all six** — `client_id_by_uid` / `uid_of_client`
   are called unqualified inside `MirrorRegistry` members in `xrr_mirror_spawn.cpp`
   (the spawn drain's `existing` check), `xrr_mirror_weapon.cpp` (three) and
   `xrr_mirror_registry.cpp` (two).

   **A different sweep gap got through to the compiler, and it is worth naming
   because §5.5's lesson does not cover it.** One compile error:
   `xrr_mirror_weapon.cpp:463`, an arm-timeout `Msg` printing `uid=%u` from a
   local named plain `uid` — three lines below the `const u32 uid =
   uid_of_client(...)` I deleted. Every grep in this stage keyed on the *API*
   names (`uid_of_client`, `client_id_by_uid`, `sync_uid`, `xrr_uid_for_host_id`);
   none of them can see a **local variable** whose initialiser was the call. The
   general rule: **after deleting a local, grep its bare name within its own
   file** — the enclosing function is the blast radius, and diagnostics are where
   the stragglers hide because they read the value without naming the API.
   The same pass then found nine stale plain-"uid" *comments*
   (`xrr_engine_bridge.h` ×3, `xrr_net_manager.h`, `xrr_alife_send.cpp` ×4,
   `xrr_container_sync.h`) that the `sync-uid` / `never-recycled` grep had also
   missed for the same reason.
2. **The `existing` check had to become `is_mirror_or_corpse`, not `is_mirror`.**
   The old uid arm covered corpses, and a corpse-on-join mirror lives in the
   corpse set after `drain_pending_mirror_setups` calls `move_to_dead`. Narrowing
   to `is_mirror` would have let a repeat online edge spawn a **duplicate corpse**
   at a fallback id (the adopt would refuse, the corpse holding the id). This is
   §6's warning — "a lookup whose caller branches on the sentinel is doing double
   duty" — landing on the single most load-bearing site in the stage.
3. **Two id-0 widenings I introduced and then closed.** Deleting
   `xrr_host_id_for_uid` removed a guard nobody had labelled as one: it returned
   `0` for an unknown uid and both host-side callers took that as "refuse". With
   the peer sending the id directly, a `0` on the wire would reach
   `net_Find(0)` — **the host's own actor**, which stage 3 did not change (only
   the wire id changed, the local id is still 0). `PEER_NPC_KILLED` would have
   killed the host; `PEER_NPC_HIT` would have damaged it. Both now refuse id 0
   explicitly, with the reason in the comment. The same class in
   `xrr_npc_snapshot_arrived` / the inventory drain is guarded too — the drain's
   old `if (!obj && it->host_id)` was that guard, unlabelled; it is now named.
4. **`XrrAlife():SendPeerNpcKilled` was dead *and* wrong, and went.** Zero callers
   across all three script layers. It also passed a **host id** into a parameter
   the C++ read as a **sync-uid**, so had anything called it the host would have
   resolved garbage. Under identity it would have become correct by accident;
   deleting a zero-caller binding is the §5.5 item 5 precedent (`XrrMirrors():Remove`).
5. **`xrr_is_mirror_corpse` unified onto `is_corpse`** — §5.5's explicit
   hand-off, and the cleanest edit in the stage.
6. **The `relation_sync` `if (uid == 0) continue` guard was already dead** (the
   allocator started at 1). It is gone rather than translated into
   `if (st->ID() == 0)`, which would have been a guard against the host's actor
   appearing in a `CAI_Stalker` iteration — it cannot.
7. **`m_actor_goodwill` is now erased in `remove_client`.** Keyed on the uid it
   never needed to be (a fresh spawn got a fresh uid); keyed on the id it does,
   or a stale goodwill would apply to a re-adopted mirror.

**What was left standing, deliberately:**

- ~~**The stage 0 occupancy census probe**~~ — kept through this stage because it
  was the instrument the gate read, then **RETIRED once the gate passed: §5.6c.**
- **Every stage 4 detector** — the `xrr_adopt_host_id` fallback counter,
  `WORLD-BUILD DIVERGENT`, `ADOPT-OVER-RELEASED`. Untouched.
- **The recycling exposure**, per §5.4. `ALIFE_NPC_STATE_BULK` and `CORPSE_POSE`
  resolve by `is_mirror_or_corpse` + `net_Find` with no ordering protection, which
  is the accepted one-tick-of-wrong-pose. No generation byte was added. The two
  peer→host resolves (`PEER_NPC_KILLED`, `PEER_NPC_HIT`) lost the "uid unknown"
  refusal and now resolve by bare `net_Find` — same class, and both are reliable
  and ordered, so the window is the host releasing *after* the peer sent.
- **`XrrPlayerDummyRegistry`'s pairwise-identical sets** (§5.5) and
  **`_G.xrr_shadow_dedup`** (§7 item 8) — both still out of scope.

**Staging.** This is **one commit, not several.** The peer's identity key and the
wire that carries it are the same fact; there is no ordering in which the game is
playable with one changed and not the other. The honest statement is that stage 6
is atomic and the gate is the only checkpoint.

#### 5.6a Gate proposal

**⚠ Before anything else: compare `bin\AnomalyDX11AVX.exe` timestamps across all
three installs.** `Anomaly xrRazom Peer - Copy` is not a `build.ps1` target and
drifts silently; a stale peer answers a different question. **This is a wire
change** — every install must be redeployed together (no proto bump on this
branch, so a stale install will *mis-parse* rather than reject cleanly, which is
exactly the failure this check prevents).

**Three machines**, because the avatar/dummy path is touched: the spawn-entry
reader (avatars ride it), `queued_spawn_*`'s `planner_state != 254` exemption,
and `register_player_dummy`'s `m_mirrors.add`.

**Matrix** — one item per channel group that lost its uid, so a silent
mis-parse cannot hide behind an untouched path:

| Step | Channels it proves |
| --- | --- |
| Join, both peers | `ALIFE_ONLINE_BULK` entry reader (2 fewer bytes/entry — a mis-parse here corrupts *every* field after it) |
| Stand among mirrors: they walk, aim, shoot, change weapons | `ALIFE_NPC_STATE_BULK` (u16 key), `NPC_SHOTS`, `ALIFE_NPC_WEAPON_CHANGE`, `STALKER_PLANNER_EDGE` |
| Watch a stalker play an animation / hold a prop (guitar, vodka, radio) | `ALIFE_NPC_SCRIPT_ANIM` + its 3 sentinel flags |
| **Fight a mutant** — burer, poltergeist, controller, psy-dog | `MONSTER_ABILITY_EFFECT`, `MONSTER_CONTROL_EDGE`, `TELE_GRAB` |
| **A peer kills a mirrored NPC**; a mirrored NPC hits a peer | `PEER_NPC_KILLED`, `PEER_NPC_HIT`, `NPC_HIT_PEER` — the three that lost their `xrr_host_id_for_uid` refusal |
| Shoot and **drag a corpse** | `CORPSE_POSE`, `CORPSE_DRAG` |
| Loot a corpse, trade with a live NPC, open a mutant corpse | `CONTAINER_SNAPSHOT` kind=npc/corpse, the re-keyed inventory queue |
| Provoke an NPC and check the crosshair colour | `RELATION_SYNC` (goodwill re-keyed onto the id) |
| Watch a host NPC throw a grenade | `GRENADE_THROW` |
| **Host walks away from NPCs and back**, peer connected throughout | `ENTITY_OFFLINE` → `xrr_teardown_mirror` → re-online re-adopt, incl. `drop_npc_inventory` |
| Cross-level transition, then a save-load rejoin, then clean exit | the whole lifecycle at a world-entry boundary |

**Pass conditions, each falsifiable:**

- **`MirrorSpawn host=N → client=N` on every line**, both peers. A field-offset
  mis-parse in the spawn entry surfaces here first and loudest.
- **Occupancy census unchanged**: NPC row all `free`, avatar row `free=2` on each
  peer with every other bucket 0 (§5.3.2a's discriminator — 3 machines is what
  makes `2` rather than `1` the expected number).
- **Adopt fallbacks 0**, no `WORLD-BUILD DIVERGENT`, no `Requesting ID has already
  been used!`, 0 starved mints.
- **Zero `![xrRazom]` lines naming a resolve failure** — `GRENADE_THROW: no
  stalker mirror for thrower id=`, `inventory queue timeout: id=`, `weapon-change
  retry timeout: id=`, `no local mirror for host_id=` (the §5.5 MUTANT_LOOT
  detectors). Under identity these should never fire; each one is now a direct
  report that a u16 field was read at the wrong offset.
- **The two new `[xrRazom][rel]` lines are the *only* place a queued spawn is
  dropped or corpsed**, and each names a section that makes sense. Their absence
  is also fine — they are rare by construction.
- **Behaviour parity**: mirrors animate, monsters use abilities, corpses ragdoll
  and drag, trade and loot resolve, the crosshair colours correctly.
- 0 FATALs, 0 stack traces, 0 CTDs on all three machines.

**The signal that this stage is *correct* rather than merely non-crashing** is
the mutant fight plus the corpse drag: nine of the fourteen narrowed fields live
on `MONSTER_ABILITY_EFFECT` / `MONSTER_CONTROL_EDGE` / `TELE_GRAB` / `CORPSE_*`,
and those are the paths four previous gates in this wave never exercised.

#### 5.6d The rest of the wave instrumentation goes (2026-08-01)

Same instruction as §5.6c, one commit later: the wave is closed, so the
instruments whose only remaining output is *"the normal thing happened"* go with
it. **55% of the peer-side `[xrRazom]` log volume**, measured by replaying the
§5.6b gate logs through the removal set (peer 1: 6518 → 2955 lines; peer 2:
6647 → 2941; host 2262 → 2131 — the host ran few of these).

| Removed | Volume in the 5.6b gate | Why it can go |
| --- | --- | --- |
| `peer_begin_draw_trace` / `peer_end_draw_trace` + all 8 arm sites (`xrr_mirror_spawn`, `xrr_mirror_weapon`, `xrr_peer_proxy`) and the MINT-SITE tap inside `xrr_note_fresh_id_mint` | 404 window lines + 385 MINT-SITE lines per peer | Its A5 question is answered and recorded (§5.6b: `npc-mirror-spawn` **159 windows, every one 0 draws**; `avatar-mirror-spawn` 2 draws each, *by design*, wave 6 §1060). An armed window that only ever confirms the design is not an instrument. |
| Per-mint census lines (`[mint] #N id= section=`, `[mint] running total:`) | 461 per peer | The census itself **stays** — `dump_mint_stats` still prints the sorted section table at every segment reset and at session end. Only the per-event chatter goes; the aggregate was always the answer. |
| Container `[diag] census id=` + its `skip id=` detail, `CensusSkip` | 261 per peer | Its own comment said *REMOVE once the class is identified*. The class was identified, and `skipped` measured **0 across every line of three gate logs**. |
| Container `[diag] spawn #N …` | ≈500 per peer | Replaced by the one case it could report that nothing else does: `adopt` granted but the spawn took a different id, now a `!` line. `adopt_fail` only counts a *refused* probe, so that gap was real. |
| `[Client] MirrorSetup done: client=N` | 333 per peer | Says nothing the `MirrorSpawn host=N → client=N` line above it did not. |
| `[se-data] applied N/N keys to item id=` | 426 per peer / 115 host | Full success is the norm and a partial apply is already logged loudly by `xrr_lua_pcall`. |
| `[AnomalySync] PEER dyn SPAWN` success half | ≈340 per peer | Kept as **failure-only** — the `ADOPT FALLBACK` suffix is alarm 12 and stays. The gate condition flips from "`local_id == host_id` on all 340" to "the line is absent", which is the stronger reading. `xrr_multipeer_log_analysis_prompt.md` §Anomalies updated to match. |

**Kept, deliberately**, and re-verified present after the removal: every `!`
alert, `WORLD-BUILD DIVERGENT`, `ADOPT-OVER-RELEASED` (capped at 4 + census —
it fired **12 times with a 148-adoption census** in the 5.6b gate, i.e. it is a
live tripwire, not a settled one), `lease pool DRY` / starved-mint reporting,
`xrr_adopt_host_id`'s fallback log, `log_high_water` + the static census (twice
per host session), `MirrorSpawn host=N → client=N` (the wave's primary record),
and `reconcile_set`'s counter line. The capped per-world-entry `[diag]` censuses
in `xrr_world_items.cpp` (peer-destroy, item-creation, item-state,
worlditem-link) also stay: each is line-capped with a summary, and none
exceeded 70 lines in a gate.

**Not removed, worth naming:** `recv_container_snapshot` (261/peer) duplicates
the `kind`/`id` of the `reconcile_set` line that immediately follows it and adds
only `flags`. It is now the top remaining line on a peer. Left alone because it
is a protocol receipt rather than wave instrumentation — cut it if the flags
field stops earning its place.

#### 5.6c The occupancy probe is retired (2026-07-31) — the wave is closed

Announced rather than allowed to vanish, per §5.6's own instruction. The stage 0
instrument (§5.0) is **gone**: `peer_probe_mirror_occupancy` /
`reset_mirror_occupancy` and their bucket taxonomy in `core/xrr_id_space.{h,cpp}`,
the call in `drain_pending_mirror_spawns`, and the two lifecycle hooks in
`net/xrr_net_manager.cpp` (`set_game_loaded` world unload, `end_session`) — the
same four files stage 0 added, back out. 192 lines, plus the `<cstring>` include
stage 0 brought in for the probe's `strcmp` and nothing else uses.

**Why now and not earlier.** It answered §1's question in one gate and then spent
five more stages as a redundant free-list scan per mirror spawn, justified only
by being the unchanged before/after instrument across the commits that moved the
measured quantity. §5.6b was the last measurement that needed it. Its standing
cost was real — one scan per mirror spawn, and the join drain runs hundreds.

**What replaces it: nothing, deliberately.** Every question it answered is now
either settled (`same-creature`, `other-creature`, `non-creature`, `no-entity`
and `host-actor` measured **0 across six gates**) or covered by an instrument
that survives. Explicitly kept, and verified present after the removal:

| Detector | Still answers |
| --- | --- |
| `xrr_adopt_host_id` fallback log + counter | an adoption was refused, and which section held the id |
| `WORLD-BUILD DIVERGENT` (≥32 fallbacks/entry) | the two worlds' id spaces have diverged |
| `ADOPT-OVER-RELEASED` | an adoption landed on a recently-released id — the stage 4 recycling tripwire |
| `peer_begin_draw_trace` / mint census / starvation | lease pressure and where draws come from |

The one thing genuinely lost is the *taxonomy* — `xrr_adopt_host_id` logs the
occupant but does not classify it. That is the right trade at 0 occurrences in
six gates: if a fallback ever fires, the occupant's section and spawn_id are in
its own line, and this probe is 170 lines of git history away.

#### 5.6b Gate record — PASSED 2026-07-31 (3 machines: host + 2 peers, 22:37–22:48)

All three installs verified on the same **21:52:48** build before reading anything
— including `Anomaly xrRazom Peer - Copy`, which was hand-updated this time — and
each log attributed from its own `steam init context` line (one `Detected CPU`
header each, so no stale file masqueraded as fresh).

Exercised: watched stalkers, spawned and fought **military stalkers**, a **burer**
and a **controller**, plus bloodsuckers / psysuckers / chimeras; one cross-level
transition; one save-load; clean exit.

| Signal | Result |
| --- | --- |
| `MirrorSpawn host=N → client=N` | **702 of 702** across both peers (353 + 349) — zero mismatches |
| `PlayerDummySpawn host=N → client=N` | **12 of 12** — zero mismatches |
| Occupancy census, NPC row | all `free` (129+108+110 / 129+104+110), every other bucket 0 |
| **Census, avatar row** | **`free=2` on both peers in all three segments**, every other bucket 0 |
| Probe count vs `MirrorSpawn` | **353/353 and 349/349** — the probe still fires once per mint, no gaps |
| Adopt fallbacks / `WORLD-BUILD DIVERGENT` / `Requesting ID has already been used` | **0 / 0 / 0** |
| Lease starvation | `0 starved mints`, 1994–2024 of 2048 undrawn |
| `reconcile_set` | 261 + 259 lines, **every one `adopt_fail=0 spawn_fail=0`** |
| `CONTAINER_SNAPSHOT` kind=npc received | **181** on peer 1 — the arm that lost its `sync_uid` field, exercised hard |
| FATALs / stack traces / CTDs | **0 / 0 / 0** on all three |

**Every stage-6 resolve-failure diagnostic stayed silent** — no `GRENADE_THROW: no
stalker mirror for thrower id=`, no `inventory queue timeout: id=`, no
`weapon-change retry timeout: id=`, no `no local mirror for host_id=`, no
`MirrorSpawn failed`, no `npc_snapshot: npc N not found`, no `not CInventoryOwner`.
Each of those is now a direct report that a `u16` field was read at the wrong
offset, so their silence across 702 spawns and 181 npc snapshots is the
field-offset proof.

**The replaced mechanism was exercised, not merely absent — this is the record's
strongest single line.** `queued_spawn_released` fired **4 times** on peer 2 at
`22:45:44.325`, a world-entry boundary:

```
[xrRazom][rel] DROP queued mirror spawn host=21542 sec=bloodsucker_weak (release beat the drain)
[xrRazom][rel] DROP queued mirror spawn host=30627 sec=psysucker_3_weak   (release beat the drain)
[xrRazom][rel] DROP queued mirror spawn host=30684 sec=psysucker_3_strong (release beat the drain)
[xrRazom][rel] DROP queued mirror spawn host=33258 sec=burer_weak         (release beat the drain)
```

All four are creatures, all four are sections that were legitimately in flight,
and nothing downstream complained. The direct-queue-mutation replacement for
`m_pending_released` is live and correct, not just compiled. (`queued_spawn_died`
did not fire — no `NPC_DIED` beat a queued spawn this run.)

**`xrr_teardown_mirror` ran 35 times** (34 `EntityOffline` + 1 `EntityReleased`
across the peers) in its rewritten form — new one-field log shape
(`EntityOffline: host=N`), each call also invoking `drop_npc_inventory`. Zero
errors from any of them.

**`ADOPT-OVER-RELEASED` — the stage 4 tripwire stayed silent, but the number
deserves precision.** *(Corrected: an earlier draft of this record said "12 per
peer". That was a count of matching log **lines** — 8 named + 2 cap notices + 2
census lines — not of events.)*

- **8 named per peer**, hard-capped at 4 per world entry: `inv_backpack`,
  `recipe_drug_4`, `prt_i_transistors`, `wpn_mp133` at join; `inv_backpack`,
  `jewelry_box`, `ammo_11.43x23_hydro_bad`, `ammo_5.56x45_ss190_bad` after the
  save-load entry. **All items, zero creature sections** — which is exactly and
  only what the stage 4 tripwire asks. All `was_online=0`, both clusters at
  world-entry boundaries, and **the same ids on both peers** (deterministic, the
  §5.3.2a shape).
- **251 per peer in the census** (148 + 103), across 1434/1368 and 1436/2047
  tracked releases — i.e. **~12–17 % of releases have their id re-adopted**.

**Why `was_online=0` is the safe case, from the code and not from precedent.**
`xrr_release_entity` documents the discriminator: an **ONLINE** release goes out
as `GE_DESTROY`, which frees the id server-side immediately but destroys the
CObject a frame later — so an adoption in between lands on an id whose destroy is
still in flight. An **offline** release is the synchronous `alife().release()`,
with no deferred destroy and therefore no window. Every line visible here is the
safe branch.

**⚠ But the census does not split by `was_online` — `s_aor_total` is a single
counter (`xrr_mirror_map.cpp`).** So 8 of 251 events per peer are classified and
**243 are not**. Nothing here suggests the unsafe branch fired; nothing here
rules it out either. **This is a gap in the detector, not a finding about stage 6**
— stage 6 touched neither the item id space nor the release path, and these
counts are the same shape as every pre-stage-6 run (§5.2.1, §5.3.1, §5.3.2a). The
cheap closure is a second counter: split the census by `was_online`, so an
`online=0` total is proof rather than a sample. Worth doing before the item-side
id space is called closed.

**Four warnings investigated and cleared as not-stage-6:**

1. `mirror weapon arm timeout: client=50284 want=bolt` (peer 2, ×1). **50284 is an
   avatar**, registered as a player dummy — this is the `xrr_avatar_gear_pending`
   path, untouched here, and it is paired with its own deliberate
   `weapon arm for avatar 50284 (bolt) found no inventory item — NOT minting one`
   (the Wave 6 stage 3 no-duplicate rule). Not the re-keyed NPC inventory queue.
   *This is the line whose `uid=%u` field the build error removed, so seeing it
   render correctly is incidental confirmation of that fix.*
2. `reconcile_set: not found id=2051 kind=0` (peer 2, ×1). **kind=0 is Box**; only
   the kind=npc arm lost a field. Untouched path.
3. `[xrRazom][possess] move: host N -> local N is not a live inventory item`
   (57 / 92). The Wave 6 reparent verb, untouched by this stage — and note the
   ids read `host 51727 -> local 51727`, i.e. the shared id space working. Volume
   is worth its own look on the item side; **it is not a stage 6 signal** and no
   baseline exists in this run to compare it against.
4. `PLAYER_STATE: no avatar for peer=N` (33+8 / 26+11). Routes by **netid**, which
   this stage did not touch; the known join-window transient.

**What this run did NOT cover, stated rather than glossed:** the **host-side
teardown → re-adopt at the same id** cycle. All 19 torn-down ids on peer 1 were
spawned *before* their teardown; **0 re-adopt cycles** occurred. That is now five
consecutive gates that have failed to produce it on demand, which is exactly what
§5.3.1 concluded should stop being a gate item — it is stage 4's accept+detect
subject, and `ADOPT-OVER-RELEASED` with a creature section is its standing
tripwire. Also not covered: a corpse **drag** (`CORPSE_DRAG`), and `TELE_GRAB`
(no poltergeist/burer telekinesis lift observed in the log).

### 5.5 Stage 5 as built + gate-PASSED (2026-07-31, 3 machines) — record §5.5.1

**What went.** Five `std` containers across three classes, plus the nine lookup
methods they backed:

| Class | Deleted | Replaced by |
| --- | --- | --- |
| `MirrorRegistry` | `m_host_to_client`, `m_client_to_host`, `m_dead_host_to_client`, and `client_id` / `host_id` / `client_id_including_dead` / `host_id_including_dead` | `m_corpse_ids` (a `set<u16>`), `is_corpse()`, `is_mirror_or_corpse()` |
| `XrrPlayerDummyRegistry` | `m_host_to_client`, `client_id_from_host()` | the existing `is_dummy()` / bare id |
| `XrrPlayerManager` | `m_id_table`, `IdPair`, `register_id` / `unregister_server_id` / `local_id` / `server_id` | nothing — every consumer had a better key |

Downstream of the third: `XrrNetManager::get_local_id_by_server_id` /
`get_server_id_by_local_id`, the `pstor_read_value` `ID_FIELDS` rewrite (and with
it the function's `ids` / `key_for_id` / `key_len` parameters), and its Lua twin
in `xrr_quest_serialize.script`. `add()` lost an argument, `remove()` and
`move_to_dead()` changed from `u32 host_id` to `u16 id`.

**The real site count vs. the estimate.** The total was almost exactly right and
the split was not:

| Group | Estimated | Measured |
| --- | --- | --- |
| dead-table pair (`*_including_dead`) | 8 | **13** (+1 internal) |
| plain pair (`client_id` / `host_id`) | ~19 | **24** |
| `client_id_from_host` | not counted | **5** |
| `XrrPlayerManager` id table | 1 (as "a consumer") | **4** |
| **total C++** | ~47 | **46** |
| Lua facade call sites | 7 | **8** (3 deleted, 5 converted — the eighth is item 6 below) |

**The dead-table group is not one shape, it is two.** §4 called it "the cleanest
deletion" because those sites fall back to "id unchanged" on a miss. **Seven of
the thirteen went outright**: the six `xrr_container_sync.cpp` sites of exactly
that shape (`if (hid != 0) host_id = hid;`), plus `xrr_move_item`'s destination
arm, which collapsed into the stash+identity chain. **The other six refuse on a
miss** — `xrr_teardown_mirror`, `rpc_mutant_loot_request`, `rpc_mutant_loot_close`,
both MUTANT_LOOT peer handlers, and `resolve_fact_parent` — and became
`is_mirror_or_corpse(id)` membership checks.

*Why they were not deleted too, stated precisely, because the first draft of this
section got the reason wrong.* It is **not** that an id could collide. Under
adoption it cannot: a host-owned corpse id is above the static watermark and
outside the peer's leased band, so no peer-local mint can wear it — that
invariant is the point of the wave and it must not be hedged against. The
membership question survives for two other reasons:

- **The two senders genuinely need it.** `rpc_mutant_loot_request/close` ask "is
  this corpse host-owned at all". A crow or a peer-local corpse must fall back to
  the untouched vanilla local loot path, not send MUTANT_LOOT for something the
  host has never heard of. That has nothing to do with ids.
- **The two receive handlers are detectors, not guards.** Under the invariant
  they always pass. When one does not, it prints `no local mirror for host_id=%u`
  — which is exactly the signature of the §5.3.2b failure (a peer-local mint that
  walked through the frontier into the host's band) recurring. That is stage 4's
  "accept + detect" posture applied one channel further, at the cost of one set
  lookup on a UI-open edge. If the wave's invariant is ever considered proven
  enough to stop instrumenting, these two are the right things to delete — but
  they should go as *instrumentation being retired*, not as *translation being
  removed*, and the log line above is what would have to be silent first.

**Four sites collapsed further than "presence check":**

- `xrr_resolve_aim_target` is now a bare `net_Find`. Its three arms (mirror
  registry → dummy registry → identity fallback) all returned `net_Find` of the
  same number once avatars and mirrors adopted, and the third arm already made
  the identity result reachable — so the collapse cannot widen anything. This is
  where §5.2's predicted "aim targets may start *working* where they silently did
  nothing" finally has no machinery left to go wrong in.
- `xrr_move_item`'s destination resolve dropped from four arms to two. Mirror,
  corpse and peer avatar all return the input; only the runtime stash anchor is
  still a peer-local mint, and identity stays last.
- `resolve_dummy_object` (`xrr_rpc_player_sync.cpp`) lost its host/peer split
  entirely: the host registers its proxy as `(proxy_id, proxy_id)` and the peer's
  avatar adopts that same id, so `player_dummy_client_id(netid)` is the answer on
  both sides.
- **`resolve_tag_entity` (`xrr_tag_render.cpp`) collapsed too, on the second
  pass.** It was the one function whose comment explicitly refused
  `xrr_resolve_aim_target`'s identity fallback as an id-collision hazard — and it
  was written when that hazard was real. It is not any more, for the reason above,
  so keeping the guard while collapsing the aim resolver would have been
  incoherent. Observationally identical either way: `xrr_tag_keypress` only ever
  tags a host-online entity, which is by definition mirrored on the peer.

**Three guards that look like the same thing but are NOT, and stay:**
`resolve_fact_parent`, `xrr_pda_role`'s three sites, `xrr_squad_sync`'s two. None
of them protects against a stale or colliding id. Each preserves an *existing
behavioural choice* about the peer's own dormant copy of an NPC the host has not
put online: the role spot waits, the squad anchors on its beacon (which gets MOVE
deltas) rather than on a copy that does not, and the fact parent gets a class
sanity filter. Under a shared id space those choices could all be revisited —
anchoring on the peer's own copy is now a *coherent* option where it used to be
meaningless — but that is a behaviour question, not a deletion, and it does not
belong in this stage.

**Things that needed care, recorded because they were not obvious:**

1. **`add()` registers the id the entity actually came up at, not the host id.**
   Under adoption they are the same; under a fallback they are not, and the mirror
   *set* must key on the real `CObject` id or `xrr_is_mirror_npc()` goes false for
   a live mirror and its un-gated vanilla brain crashes. So a fallback now
   degrades to "an inert mirror that the host-keyed channels miss" rather than to
   a wrong-id map. That is stage 4's accepted degradation, and
   `xrr_adopt_host_id`'s fallback counter is still the detector.
2. **The call-site sweep must cover UNQUALIFIED member calls — mine did not, and
   the compiler found two.** Greps keyed on `mirrors().host_id(` /
   `MirrorRegistry::host_id(` cannot see a bare `host_id(entry.client_id)` inside
   a `MirrorRegistry` member, and `xrr_mirror_spawn.cpp` has two (the crow and
   NPC corpse-on-join arms of `drain_pending_mirror_setups`). Both were the same
   translate-then-guard shape, and both collapsed to `move_to_dead(entry.client_id)`
   — the `hid != 0` guard is already inside `move_to_dead`. **This matters for
   stage 6**: `uid_of_client` and `client_id_by_uid` *are* called unqualified in
   `MirrorRegistry` members. The reliable sweep is "grep the bare name across
   every file that defines a method of that class" — for `MirrorRegistry` that is
   the five `mirror/*.cpp`, nothing else (verified).
3. **`u32 → u16` range guards, seven of them.** The wire and several signatures
   carry ids as `u32` while the registries key on `u16`. A missing lookup used to
   fail harmlessly on a >0xFFFF key; a truncating cast would alias. Guarded at
   `drain_pending_mirror_spawns`, `xrr_teardown_mirror`, `xrr_pda_role::mirror_here`,
   `xrr_squad_sync::commander_mirror_here`, `xrr_npc_snapshot_arrived`, and both
   new Lua bindings.
4. **`move_to_dead` now takes the uid-resolved client id, not the wire host id.**
   Small correctness gain in `NPC_DIED`: the uid names exactly the entity that
   died, where the old `move_to_dead(host_id)` went back through a map that could
   have been re-pointed. The wire field is still read (order) but no longer used.
5. **The Lua facade was renamed, not preserved.** `ClientId` /
   `ClientIdIncludingDead` / `HostId` became `IsMirror` / `IsMirrorOrCorpse`, and
   `Remove` (zero callers, §7 item 7) went. Keeping the old names as
   identity+presence — the Wave 4 `GetLocalItemIDByHostID` precedent — was
   rejected here because one caller was `HostId(obj:id()) == 0`, i.e. the exact
   "0 means both a valid id and not-found" ambiguity stage 3 retired. A `bool`
   has no sentinel to misread. `XrrAlife():GetServerIDByLocalID` /
   `GetLocalIDByServerID` went too — zero callers in all three override layers.
6. **⚠ One LIVE behaviour change, and it was not in the plan:
   `xrr_patch_workshop.script`'s `host_release`.** The eighth Lua caller — missed
   by the prompt's count of seven and by my own first sweep, because I grepped
   the C++ wrapper names (`ServerToLocal`) instead of the Lua binding names
   (`GetServerIDByLocalID`). `host_release(local_id)` translated a peer-local
   **item** id through `XrrAlife():GetServerIDByLocalID`, which was backed by
   `XrrPlayerManager`'s table — and that table only ever held **player-dummy**
   pairs (`register_id` has exactly one caller, `register_player_dummy`). So for
   an item it always returned `0xFFFF` and the function's guard returned early:
   **a peer crafting with an NPC/workbench-owned ingredient never asked the host
   to release it.** Under identity the id needs no translation and the despawn
   now actually goes out. This is a fix, not a regression, but it is the only
   place in stage 5 where deleting a dead map turns a silent no-op into a real
   network action — so **the gate must include a peer crafting/repairing at a
   workbench**, and if the ingredient release misbehaves, this line is the
   suspect. (Reverting it to the old no-op is one line, if the workshop path
   turns out to need its own handling.)
7. **One deliberate semantic change, in `xrr_quest_serialize.script`.** The three
   `target_id` / `item_2_id` / `squad_id` rewrites also *dropped the field to nil*
   when the host target had no mirror. That behaviour is gone with the rewrite: an
   unmirrored host id now rides through. This makes the Lua twin agree with the
   C++ twin, which always left an unresolved value alone — they disagreed before,
   and under a shared id space keeping the host's number is strictly more
   informative than erasing it.

**What was deliberately left standing:**

- **The stage 0 occupancy census probe** in `drain_pending_mirror_spawns`. §5.2
  said stage 5 would remove it. It stays until stage 6: it is the only instrument
  that says *why* a fallback happened, and it costs one free-list scan per mirror
  spawn.
- **`xrr_is_mirror_corpse`** still answers via the uid (`!is_mirror(id) &&
  uid_of_client(id) != 0`) rather than the new `is_corpse(id)`. The two are
  equivalent today; unifying them is stage 6's job, along with the uid itself.
- **`XrrPlayerDummyRegistry`'s `m_host_ids` / `m_client_ids` and `m_netid_to_host`
  / `m_netid_to_client` are now pairwise identical in content.** Collapsing them
  means touching `player_dummy_host_ids()` (13+ sites) and the
  `is_player_dummy` / `is_player_dummy_local` pair, both explicitly out of scope
  as membership questions. Left as a follow-up, noted so it is not mistaken for
  an oversight.
- **`_G.xrr_shadow_dedup`** — a real non-identity map, §7 item 8, untouched.
- **The sync-uid and all 20 messages carrying it** — stage 6.

**Found while editing, a stage 3 residual — fixed separately, see §5.3a.**
`lua_players_is_peer_host_at` (`xrr_net_script.cpp`) answered "is this party
entry the session host" with `host_id == 0`. Stage 3 stopped the host's avatar
riding the wire as `0`, so the party-HUD leader star had been dead since
`248e14251`: on a peer, `player_dummy_host_ids()` holds the host's minted
stand-in plus other peers' proxy ids, and none of them is 0. Kept out of this
deletion stage on purpose — a UI behaviour change would muddy the gate.

**Gate.** Two machines minimum; three, because the avatar and player-dummy path
is touched (`resolve_dummy_object`, `resolve_fact_parent`, the proxy-id
enumeration in the party HUD). ⚠ Compare `bin\AnomalyDX11AVX.exe` timestamps
across all three installs first.

Matrix: join → mirrors spawn and behave → **kill something and loot the corpse**
(the dead-table path, the largest converted group) → **open a mutant corpse**
(the seven refuse-on-miss sites) → container/trade with a live NPC → talk to a
quest NPC and take a task → **peer crafts or repairs at a workbench** (the one
live behaviour change, item 6) → cross-level transition → save-load rejoin →
clean exit.

Pass: behaviour identical to today; `MirrorSpawn` still `host==client`; occupancy
census unchanged (`free` everywhere, avatar row `free=2` on three machines);
adopt fallbacks still 0; no CTD, no `R_ASSERT`, no new `!`-prefixed lines. The
strongest signal that the deletion is *correct* rather than merely
non-crashing: `[xrRazom][quest]`, corpse, container and trade all still resolve
their targets — they were the heaviest consumers of what was deleted.

### 5.3a Stage 3 residual — the party-HUD leader star (cosmetic)

**Decision: identify the host by netid, comparing the two places the join bulk
already names it. No new field, no new message.**

The peer stores the host's netid twice over, out of the same bulk:

- the avatar entry's `owner_netid` — the host emits its own avatar with
  `owner_netid = get_my_snetid()` (`xrr_peer_proxy.cpp`, the
  `PLANNER_PLAYER_DUMMY` branch), and `drain_pending_mirror_spawns` registers
  the dummy under it, so `player_dummy_peer_netid(host_id)` returns it;
- the bulk header's sender — `OnlineBulkAccumulator::begin` writes
  `get_my_snetid()`, and the peer keeps it in `inbound_source_netid()`.

`lua_players_is_peer_host_at` returns true when those two agree. Nothing else on
the peer holds the host's identity: HELLO travels peer→host only, `join_host`'s
steam64 has no LAN counterpart, and `XrrPlayerManager::peers()` is host-side —
so this is the whole of what a new field would have had to be seeded from anyway.

Two consequences, both intended, both matching the pre-stage-3 behaviour:

- On the host `inbound_source_netid()` is 0 (a host never receives a bulk), so no
  entry matches and its party list stays guests-only.
- `clear_level_sync_state` zeroes `inbound_source_netid`, so the marker is a plain
  dot between a peer's level transition and the bulk the host re-emits on its next
  `CLIENT_READY`. The party HUD is hidden across that whole window.

**Gate.** Cosmetic and single-consumer (`xrr_peer_hud.script:228`), so it rides
along with whatever run comes next rather than earning its own: on a peer, the
host's row carries the leader star and every guest row a dot; on the host, every
row a dot.

#### 5.5.1 Gate record — PASSED 2026-07-31 (3 machines, 2 peers)

All three installs verified on the same 15:24 build before reading anything, and
each log attributed from its own `steam init context` line.

| Signal | Result |
| --- | --- |
| `MirrorSpawn host=N → client=N` | **247 of 247 across both peers — zero mismatches** |
| Occupancy census, NPC row | all `free` (121 + 123), every other bucket 0 |
| Census, avatar row | all `free`, **`host-actor=0` on both** — the bucket that proves the relative id stays off the wire |
| Corpse reconcile | every `reconcile_set` line `adopt_fail=0` |
| Adopt fallbacks / `WORLD-BUILD DIVERGENT` / `Requesting ID has already been used` | 0 / 0 / 0 |
| Lease starvation | `0 starved mints`, 2013 + 2020 of 2048 undrawn |
| FATALs / stack traces | 0 / 0 on all three |

Exercised: NPC mirrors, **mutant corpse loot** (all four MUTANT_LOOT sites plus
`move_to_dead` and the corpse set end-to-end), peer avatars on the host, item
facts peer↔peer (the outfit move at 18:44:37 applied through the restructured
`resolve_fact_parent` on both peers), tags, and off-bubble quest targets.

The avatar row reads `free=1` on peer 1 and `free=2` on peer 2. The asymmetry is
almost certainly the census being per-world-entry and peer 1 outliving peer 2 by
~20 min, so its final segment saw only the host's avatar — not independently
confirmed, and worth a glance on the next 3-machine run.

**Two defects found by this gate, neither caused by it, both ticketed:**

1. **Peer workbench craft/repair lost on save-load.** ✅ **CLOSED — root-caused
   and fixed in `5309eac32` + `f955d766f`, neither cause anything to do with
   stage 5 or with `host_release`. Full record in §5.5.2.**
2. **The host taking an item from a shared container does not replicate** —
   peers keep showing it. ✅ **Addressed by `27a8f9106`** (the sentinel now
   decodes to the host's avatar mirror via the new `host_avatar_host_id`).
   **Root-caused, and it is a stage 3 regression, not a stage 5 one.** `xrr_world_items.cpp` decodes `XRR_PARENT_HOST_ACTOR` back to
   literal `0` (`:1826`, `:1882`) on the documented assumption that the host's
   avatar registers at host id 0 on a peer. Stage 3 retired that — the peer logs
   register only the two proxy ids, nothing at 0 — so the decoded 0 falls to the
   identity arm, resolves to the peer's own actor, and duty 7 refuses it
   (`move <id>: destination 0 resolved to THIS peer's own actor`). Stage 5's
   deleted arm (`player_dummy_client_id_from_host(0)`) could only have rescued it
   if something were registered at 0; nothing is, so pre- and post-stage-5 refuse
   identically. Peer-initiated takes are unaffected (they ride
   `XRR_ITEM_DEST_SELF` through the verb).

**The pattern behind #2, worth stating once:** stage 3 retired the "host actor is
id 0 on the peer" invariant and swept only one of its consumers. Three are now
known — the `INVARIANT` comment in `xrr_net_script.cpp` (updated),
`lua_players_is_peer_host_at` (missed → the party-HUD leader star has been dead
since `248e14251`), and this sentinel decode (missed → host loot does not
replicate). All three want the same missing capability: **the peer being able to
name which of its registered avatars is the host's.** Build it once.

#### 5.5.2 Defect 1 — root-caused and CLOSED (2026-07-31, `5309eac32` + `f955d766f`)

**It was two independent defects wearing one symptom, and neither was ours.** The
gate reported "a peer's craft and repair are reverted by a save-load". The craft
half and the repair half turned out to share nothing but the report.

**First, what it was NOT.** §5.5 item 6 flagged the `host_release` change as the
suspect. It is dead code for both repros, provable by reading: `release_item`
only reaches `host_release` when the item's parent is not the actor, and every id
it is handed comes from `db.actor:iterate_inventory` — craft ingredients
(`ui_workshop.script:1885`) and repair spare parts (`ListSpareParts`, `:604`)
alike. Confirmed at runtime afterwards: every release logged `actor-owned`,
`host_release` never fired. **The pre-branch bisect the ticket asked for could not
have discriminated anything** — it would have failed identically. Reading beat
building here.

**Also not what the ticket assumed.** "The host is never told the craft happened"
is false — the reporting seams all exist (`OnItemTake` → `ITEM_INTENT ADD`,
`alife_release` → `REMOVE`, plus host-side promotion into the avatar). The ADD
half was working the whole time: the gate's own `avatar-promote census` showed
`made=1` and the crafted box was in the sidecar. Only the REMOVE half was lost.

**Cause A — the peer never emitted `ITEM_INTENT REMOVE`, ever, for a
script-consumed item.** `_G.alife_release` (`xrr_core.script`, from `09e77d886`,
which predates the branch point) routes an in-session release through
`xrr_release_entity` instead of `alife():release`. The Lua binding it replaced was
the **only** seam firing `xrr_on_alife_actor_item_release` while `ID_Parent` was
still intact; `Process_event_destroy` rejects the item from its holder before
reaching `CALifeSimulatorBase::release`, so the one surviving call always read
`0xFFFF` and refused — a trap `alife_simulator_script.cpp` already documents in
so many words. Scope was far wider than the workbench: cooking, disassembly,
depleted toolkits, a `menu_scope` detach's pre-swap weapon. Fixed by firing the
hook inside `xrr_release_entity`'s online arm, peer only (the host's copy is
broadcast by `xrr_on_world_item_destroy`, which already receives the pre-reject
parent). **Recorded as a standing trap in the `online-alife-release-must-use-
ge-destroy` memory: a hook needing the holder must fire before that dispatch.**

**Cause B — the per-part table hung off the wrong trigger.** The parts resync was
enqueued from the condition write and inherited its 1% rate cap. The two
quantities move independently: swapping one part of five leaves the *averaged*
condition unchanged (a barrel reading 0.48 → 0.48), so the table never shipped.
Fixed by triggering from the seam that actually rewrites it,
`item_parts.set_parts_con`, via a new `XrrPlayers():ResyncItemParts` binding —
which also gave the host a trigger it otherwise lacked (see below).

**Two dead ends worth recording so they are not re-run.**

- *A capped probe hid the answer for a full cycle.* The `condition gated` diag
  capped at 20 lines and exhausted itself 15 s before the repair, so the repair's
  own gated line was suppressed and the surviving lines — all a battery item —
  read as "the cap is not the cause". It was. **A diagnostic cap that can be
  consumed by unrelated traffic is worse than no cap**: prefer filtering to the
  id under test.
- *Widening the enqueue to every discrete write crashed the peer on join.* The
  join restore writes a condition per restored item, so hundreds of first-time
  captures each fired `ITEM_INTENT MUTATE(SE_DATA)` mid-join; the handler's own
  comment warns that a MUTATE for an unknown pid trips drift recovery. The peer
  died in the reconcile drain with a null parent in
  `CALifeSimulatorBase::register_object`. Content-dedupe does **not** save this —
  it suppresses repeats, never the initial flood. Reverted; the precise trigger
  replaced it.

**The host mirror, found while fixing B and closed with it (`f955d766f`).**
`xrr_tick_pending_parts_resync`'s host arm was unreachable — its only call site
was guarded on `!m_is_host` — so the host queued parts resyncs nothing drained,
and peers kept pre-repair damage on their copy of a host-repaired item. The tick
now runs under `(m_is_host || m_client.is_connected())`. The host runs *vanilla*
`UIWorkshopRepair:Repair`, so it passes no xrRazom seam after the write, but it
does pass through the writer — which is why the trigger belongs on
`set_parts_con` rather than at the repair site. The condition-driven enqueue was
removed at the same time: with the host draining, it would have turned every
battery / artefact tick crossing the 1% cap into a full-blob broadcast.

**Gate.** 2 machines; build timestamp checked on both installs before reading
anything, after one cycle was wasted on a stalled build that left a stale exe.
Craft: 9 releases each `InvRemove sent … parent=0 (hops=0)`. Sidecar decoded
directly: `kulya` 680 → 671 with exactly the consumed items gone (−2 ammo, −7
`prt_i_ammo`, −1 barrel, +1 crafted). Repairs both directions: peer → host
`se-data applied`, host → peer two `ItemState … mask=0x200 → applied`, each
~110-120 ms behind its condition message. Parts table read out of the sidecar:
`prt_w_barrel_9` 16 → 100, `prt_w_bolt_carrier_3` 13 → 100, untouched parts
unchanged. **Exactly two `0x200` broadcasts in 12 minutes with battery items
ticking throughout** — the measurement that licenses removing the
condition-driven enqueue. 0 refused, 0 FATALs, 0 stack traces.

**Known and ACCEPTED, not regressed by any of the above:
`item_parts.evaluate_parts` is a fourth writer of the parts table and it rolls
dice.** It writes straight to `se_save_var`, bypassing `set_parts_con`, so
re-evaluations do not sync. And whenever the live condition has drifted from the
`data[sec]` stored beside the table, it redistributes the delta **randomly**
(`random_key_table` re-evaluating, `math.random` generating). `xrr_patch_client`
— peer only — suppresses it whenever a table already exists, so the host
re-evaluates and the peer does not: the same weapon carries different per-part
splits on the two machines. Cosmetic (per-part condition drives the repair UI,
repair cost and disassembly yield, not damage), and any real repair resyncs it.
Two vanilla display quirks sit on top and account for most of what a player
notices: `utils_item.get_cond_static` buckets the pre-insert view to
25/50/75/100, while `ReplacePart`'s refresh shows raw values — so the numbers
appear to jump on inserting a part without anything having changed. If the
divergence is ever worth closing, the coherent move is host-authoritative:
hook `evaluate_parts` on the host and resync after it rewrites, at the cost of a
blob broadcast on UI opens.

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
