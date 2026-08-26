# Peer container contents — completing the seeding model

Status: **Stage 1 implemented and verified 2026-08-26 — G1/G3/G8 pass, G2
unexercised (§10). Stage 2 done, all its gates pass. Stage 3 (the §4.6 hash)
parked as a sized, unscheduled bandwidth option.** Seed every box
at join from the CSE, keep the contents alive across the a-life offline cycle,
and let the existing fact channel maintain them. No new edge, one seeding
location.

This doc has been through several reversals; §8 is the ledger of what each one
got wrong, deliberately kept so none of it is re-derived. Everything marked
*verified* is code-read against the tree on 2026-08-25; §2 and §6 are runtime
evidence.

## 1. The corrected problem

The premise the investigation started from — *"a box the peer never opened
reads empty"* — is **false**. The join flow has shipped container contents
since May (`27a1d6a6a`): `XrrJoinSync::containers` walks every **online**
`CInventoryBox` with non-empty `m_items` and pushes a full
`CONTAINER_SNAPSHOT` to the joining peer (`xrr_join_sync.cpp:662-681`), and the
same flow re-runs on a level-transition re-join. Two review passes inherited
the claim without grepping the join flow for snapshot sends.

The real stale class is narrower: **a box that is offline on the host at the
peer's join edge.** Such a box is skipped by the push (it walks
`Level().Objects`, which offline boxes are absent from), and re-onlining
announces nothing — `add_online` re-spawns children as *existing* entities
(`alife_dynamic_object.cpp:251`), so the creation seam never fires. §5 locates
the boundary exactly: a box goes offline once it is more than **495 m** from
every player and the throttled a-life sweep reaches it.

Two further defects compound it, both found while designing the fix:

- **The peer's copies are destroyed, not parked, when the box offlines** (§4.1)
  — so the symptom is an *empty* box, not a stale one, and the peer pays a
  full teardown-and-re-mint on every cycle that the host never pays.
- **Offline-window mutations are dropped** (§4.2): create-into and
  release-out-of an offline box both fail a `net_Find`-based parent gate
  (`xrr_world_items.cpp:1210-1222`, `parent_is_container` behind `:1267`), so
  even a correctly-seeded box drifts while offline.

## 2. The runtime falsification (host + peer logs, 18:40 run, 2026-08-25)

Host created a backpack stash (`inv_backpack` id 61359, 18:42:16) and stocked
it with 3 toolkits *before hosting*; peer joined 18:43:25 and read the tools
at a workbench without ever opening the stash. The logs show why:

- host `18:43:25.812  send_container_snapshot: id=61359 kind=0 items=3` —
  16 ms after `SyncJoinStashSpots`, i.e. the Phase-B `SyncJoinContainers`
  push, unsolicited;
- peer `18:43:32.403  recv_container_snapshot ... items=3 flags=0x01` +
  `reconcile_set ... spawned=3`;
- the second session (18:46 reload) repeats both lines — the transition
  re-join re-seeds;
- host later takes two kits; the peer applies clean `[possess] move` lines
  (`itm_expertkit ... parent 61359 -> 43199`) — no "no server entity" drops,
  because the join push had materialized the children.

## 3. The seeding model as it exists (verified 2026-08-25)

- **Join / transition edge**: `SyncJoinContainers` — every **online** non-empty
  box, full snapshot, per join and per re-join (§2).
- **Maintenance**: the online mutation surface is fully seamed at three engine
  chokepoints — creation (`xrServer_process_spawn.cpp:152`,
  `alife_simulator_base.cpp:145`), arrival (`xrServer_process_event_ownership.cpp:87`,
  `InventoryBox.cpp:45`), removal (destroy/reject/release,
  `alife_simulator_base.cpp:298`) — every **online** box mutation emits a fact
  to all peers regardless of who drove it. Peers cannot spawn into boxes
  (client-create gate), and NPCs never loot them, so the only writers to an
  *offline* box are scripted spawns and quest rewards.
- **Open backstop**: `CONTAINER_OPEN` → solicited snapshot, peer-side
  TTL-debounced (5 s, session-local), destructive set-reconcile
  (spawn-before-destroy, FINAL-chunk surplus release) that repairs any
  divergence wholesale.
- **Eager loot**: every `CInventoryBox` onlining on the host queues
  `xrr_ensure_box_loot` (`xrr_alife_send.cpp:368-372`, drained 6/tick at
  `xrr_container_sync.cpp:435-457`) — treasure content exists before anyone
  asks, and those spawns cross the creation seam.
- **Peer copies never reach the peer's save**: reconcile-spawned children are
  `flCanSave=FALSE` (`xrr_container_sync.cpp:1163-1172`). That exclusion is
  correct and stays. What is *not* correct is the offline path reading the same
  flag as a lifetime verdict — see §4.1.

So the model reads **join seeds, transitions re-seed, facts maintain, open
repairs**, and every clause holds *for online boxes only*. The design below
extends each clause to offline boxes rather than adding a fifth.

## 4. The design

Three changes make the existing model cover offline boxes, plus one fallback.
Nothing new is added to the wire, no proto bump, and the open trigger,
corpse/NPC arms, eager loot and TTL are untouched.

### 4.1 Keep peer container children alive across the offline cycle

`CSE_ALifeInventoryBox::add_offline` (`alife_dynamic_object.cpp:296`) does not
merely park children: it tests `can_save()` per child and calls
`alife().release(child)` on every failure. Peer container children are
`flCanSave=FALSE` by policy, so **a box going offline on a peer destroys its
entire mirrored content**, and it comes back with an empty `children` list. The
host is unaffected — its children are saveable and take the
`clear_client_data()` + re-register branch.

The cost asymmetry per offline→online cycle:

| | host | peer (today) |
| --- | --- | --- |
| offline | N × park, CSE survives | N × `release`, full teardown |
| online | N × re-spawn from the existing CSE | box onlines empty |
| then | — | N × adopt probe + `spawn_item` + `Process_spawn` + deferred-props entry, synchronously in one reconcile, plus a full snapshot on the wire |

At the measured ~385 items/box (§6) a box on the edge of the players' reach
makes the peer re-mint hundreds of entities every time it flips.

**This is a known bug with the fix already in the tree.**
`alife_trader_abstract.cpp:269` — the NPC-inventory twin of the same loop —
guards its `release(child)` with `&& !xrr_is_mirror_or_corpse(...)`, under a
comment naming the principle: *"a mirror's loadout is flCanSave=FALSE only to
stay out of the peer's save. Reading that as a lifetime verdict stripped the
mirror on every a-life offline."* The box path never got the same treatment.

Fix: guard that release the same way, via a bridge predicate that is inert
outside a peer session. On a peer every box child is host-mirrored by
construction (§3), so the predicate is effectively "peer, session active".
`flCanSave` itself is **not** touched — it keeps meaning save policy, the
peer's save stays clean, and the `[spawn]`-children sweep keeps working.

The blanket form is deliberate (vs the trader guard's per-object
`xrr_is_mirror_or_corpse`): it also parks the rare vanilla
`can_save()==false` child that is *not* host-mirrored (the anim-item class —
bolts, glowsticks), which is harmless — box contents are owned by the
destructive reconcile, and those items were being deleted outright before.
One trap for the writer: the release branch does `--i; --n` (`:299`) because
the release mutates the aliased children vector — guarded children must take
the keep-branch untouched and leave that indexing alone.

### 4.2 Let facts reach offline boxes

Both maintenance seams drop their fact when the parent box is offline, and for
the same reason — they resolve the parent with `net_Find`:

- the pending-creation drain (`xrr_world_items.cpp:1210-1222`) writes the fact
  off as *"parent never came online"*, counted in `s_create_offline_parent`;
- the release hook's gate (`:1267`) goes through `parent_is_container`, which
  is `net_Find`-based and returns false for an offline box.

Give both a CSE fallback and the facts flow while the box is offline. The peer
can apply them once §4.1 keeps its children alive: the spawn side already has
an offline-parent branch that bakes fields onto the CSE
(`xrr_container_sync.cpp:697-705`), and releasing an offline child is what the
static sweep does routinely.

Two constraints on the fallback. The drain's live-NPC exclusion is currently a
`smart_cast` on the `CObject` (`:1232-1235`); the CSE arm needs the same test
at CSE level — box, or dead `CSE_ALifeCreatureAbstract` — so live-NPC parents
stay excluded (their inventories belong to the snapshot channel). And the
bounded wait (`:1205-1209`) stays in front of it: "CSE exists" is true from
the first frame, so consulting the CSE immediately would misread a
materialising `spawn_supplies` holder as offline — wait first, then fall back.

This is the clause of §3's model that was actually broken. It is needed under
any seeding shape, so it is not a design variable.

### 4.3 Widen the join seed to every box, sourced from the CSE

With §4.1 in place the join seed is paid **once** and then maintained forever,
which is what makes the single-location shape right: widen
`SyncJoinContainers` from "every online non-empty box" to **every non-empty box
on the level**, serving offline boxes from `CSE_Abstract::children`.

The per-item capture already exists: `xrr_item_snapshot_of_se`
(`xrr_world_items.cpp:729`) falls back to the CSE when no live object exists
and carries condition, upgrades, ammo, weapon state — including `gl_grenades`,
read off `CSE_ALifeItemWeapon::a_elapsed_grenades` (`:751`) — and the se blob.
The new work is only the box level: when `xrr_send_container_snapshot` fails
`net_Find` (`:1985`), walk `CSE_Abstract::children` instead of live `m_items`
and feed each child's CSE through that function. The arm lives there, in the
shared send path, not in the join walk: the open backstop and the treasure
carrier then serve a box the *host* has offline too (the sweeps run per
machine, so "peer opens a box the host offlined" is real; today that solicit
dies at the bail). Only `remaining_uses` has no CSE home and lags until the
box onlines; `gl_grenades` lags for a different reason — the receive-side
`bake` deliberately skips it (`:684-689`) — the capture side is complete.

**The receive side most likely needs nothing.** A join push always follows a
peer level load, and that load runs the all-online window (§5), so the peer's
boxes are online when the push lands and `xrr_reconcile_set` works unmodified.
Not guaranteed — a slow GAMMA load can push the container phase past the 10 s
window — but after it closes the peer's sweep only offlines ~6-18 objects/s, so
in practice nearly everything is still online. §4.4's CSE apply covers the
rare miss.

Why this rather than announcing on the box's online edge: an online-edge
broadcast would re-send the whole set every time a boundary box flips — at
~385 items/box, hundreds of KB to say "unchanged" — and it needs a new edge,
per-box deferred/poll integration, and (to avoid the churn) per-peer seeded-box
bookkeeping. Seeding once at join and maintaining by facts has none of that.

Payload is the one number never measured (§6 explains why the census missed
it). Accepted as a known unknown: a late join into a settled world is the only
case that pays it, and it is rare.

### 4.4 Apply a snapshot whose local box is not online — on the CSE

The Box receive arm hands straight to `xrr_reconcile_set`, which needs a live
local box and otherwise drops the snapshot with `reconcile_set: not found`
(`:938`). Give that branch a CSE-side apply: release the box CSE's existing
children, then spawn each snapshot entry through the offline branch
(`spawn_item` + `bake`, `xrr_container_sync.cpp:697-705`). This is the same
machinery §4.2's peer side needs, not a second mechanism, and it means no part
of the design ever *waits* for an online edge when the CSE is right there.
Multi-chunk snapshots accumulate before the apply exactly as the live path
does.

A parking queue (the Npc-arm model) was considered and rejected in review: a
parked seed races the §4.2 fact channel — a fact CSE-applied after parking is
destructively reverted when the stale parked set finally applies — and until
the box onlines the peer's CSE has no children at all, so a workbench read of
that box stays empty indefinitely: the exact symptom this doc exists to fix,
surviving in the miss case. The CSE apply has neither problem; facts landing
after it mutate the same CSE state in order.

### 4.5 Considered and dropped

- **Lifting `flCanSave` on peer container children.** Would stop the
  destruction, and is *not* blocked by id reuse — `add_offline` re-reserves the
  same id via `PerformIDgen(item_id)`, so the offline/online cycle is
  id-stable. Dropped because §4.1 fixes the fault at its actual site: the lift
  would instead make container content the one mirrored class that persists
  into the peer's save, handing a *previous session's* unvalidatable contents
  to exactly the boxes the peer has no authority over. It would also need the
  `[spawn]`-children sweep changed, which uses `can_save()` as its provenance
  test.
- **Announcing on the box's online edge** (the former "Path 1"). See §4.3.
- **Peer-side proximity scanners, host range loops, radii, anchors** — the
  candidates A–D of the superseded design, all obsoleted by the a-life switch
  already being the range gate.

### 4.6 Follow-up, not part of this work

**Hash the open request — open option, measured 2026-08-26, not scheduled.**
Send a content fingerprint with `CONTAINER_OPEN`; the host compares and replies
"unchanged" instead of a full set. Kept open deliberately as the next
optimisation to reach for if container bandwidth ever matters. Do not re-measure
it — the numbers below are exact, off the peer's own RPC accounting.

- **What one open costs.** Peer opened `workshop_stash47117` (1212 items) 41 s
  after the join had already pushed it: `CONT_SNAP:48(41891B)` on the wire, and
  the apply was `kept=1212 spawned=0 released=0` — **41 891 bytes to say nothing
  changed**. That is 34.6 B/item, cross-checking §6's independent census
  (214 897 B / 6156 items = 34.9).
- **What it would scale to** at that rate: ~81 KB for the 2352-item box, ~61 KB
  for the 1750-item one, ~208 KB to open all 16 boxes of a hoarder base once.
  The hash replaces each with a fingerprint plus a few dozen bytes. Expect a
  high hit rate now that Stage 1 seeds and maintains contents — both solicited
  opens on record were pure no-ops — but that is n=2, directional only.
- **What it is NOT.** It buys no frame time and no perceived latency. The 362 ms
  stall next to that open is GAMMA's loot UI building a 1212-item list: the long
  frame begins after the UI opens and ends *before* the chunks land. The
  snapshot itself parses and reconciles 1212 entries in **2 ms**, and the peer
  never waits on the reply — the UI opens off local contents immediately. For
  scale, `AI_STATE_B` runs 36-62 KB per 5 s window, so 42 KB is a few seconds
  of ambient traffic. On a LAN this is minor; over the SMB/remote peer or a real
  link it is the difference between a stash open being free and costing a 40-80
  KB reliable burst.
- **The design catch — decide before building.** What the fingerprint covers is
  the whole question. `remaining_uses` and `gl_grenades` already lag on
  CSE-sourced boxes (§11) and condition drifts, so a full-fidelity hash would
  miss most often on exactly the boxes it most wants to help. The fingerprint
  that works is the multiset of item ids, because under shared ids that is what
  the set-reconcile keys on and field maintenance belongs to the `ITEM_STATE`
  fact channel. But that is a real semantic change: today an open repairs
  *everything*, and an id-only hash would repair membership only.
- **The bigger target is the join push**, not the open: ~208 KB per join and per
  transition, versus 42 KB per open. §11 already names extending the hash there
  as a fallback; it needs a per-box manifest from the peer, which is a larger
  design than the open-request hash.

Also open:

- **The sweep's `can_save()` provenance proxy.** One flag carrying
  save-exclusion, offline-survival and provenance at once. §4.1 removes the
  offline-survival meaning; the provenance one is tracked separately and must
  not ride on this work.

## 5. What the a-life switch actually does to boxes

Reference for anyone testing this — every number here is engine + active GAMMA
config, not inference.

1. **Boxes are not pinned online.** For `CSE_ALifeInventoryBox`,
   `can_switch_offline()` = `!match_configuration() || flSwitchOffline`, and
   `CSE_Abstract::match_configuration()` returns **true**
   (`xrServer_Object_Base.h:155`) — the `return false` override belongs to
   `CSE_ALifeGraphPoint`, a different class. So the distance branch of
   `try_switch_offline` (`alife_dynamic_object.cpp:188`) is live for boxes.
2. **The offline radius is smaller than a level.** The active MO2 profile
   (`G.A.M.M.A`, `ModOrganizer.ini`) enables *G.A.M.M.A. Alife optimization*,
   whose `alife.ltx` sets `switch_distance = 450`, `switch_factor = 0.1` →
   `offline_distance = 450 × 1.1 = ` **495 m**
   (`alife_switch_manager_inline.h:39`). Anomaly levels are ~1 km across, so a
   distant on-level box **is** eligible to go offline.
3. **Level load deliberately onlines everything.** The same config sets
   `auto_switch = true`, `auto_switch_distance_start = 1250`,
   `auto_switch_timer = 10000`, implemented by vanilla `xr_patch.script`, whose
   own header states the intent: *"setting alife to a max value then restore it
   … this will force all objects inside the level to go online"*. For the first
   10 s after every load — **and after sleeping** — the radius covers the whole
   level.
4. **The drain back to offline is very slow.** After the radius drops, a box
   only goes offline once the switch loop *visits* it — `CALifeLevelRegistry`
   holds every on-level object with no distance filter
   (`alife_level_registry_inline.h`), and GAMMA throttles the sweep to
   `objects_per_update = 3` per `schedule_min/max = 170/470 ms` tick, i.e.
   roughly 6-18 objects/second across the level's entire alife registry.

Consequence for testing: **a box is only offline after minutes of continuous
time on the level, at >495 m from every player, with no sleeping in between.**

## 6. Measurements — GAMMA host, mature save, 2026-08-25 20:25-20:28

One host+peer session: join at a base, then two level transitions (each a
re-join, so three censuses), via temporary instrumentation since removed.

| | boxes | items | bytes |
| --- | --- | --- | --- |
| join 1 (base) — push | 16 | 6156 | 214 897 |
| join 1 — on-level offline | 0 | 0 | 0 |
| join 1 — other levels, offline | 101 | 262 | 26 150 |
| join 2 (after transition) — push | 9 | 35 | 2 144 |
| join 3 (after transition) — push | 8 | 15 | 2 344 |

Two things this **does** establish:

- **Transitions are already fully covered.** Every non-empty box on the new
  level was online and pushed (9 of 9, then 8 of 8), because the level load
  onlines everything (§5.3). Only a *late join into a settled world* has an
  offline population to miss — which is why §4.3's payload is a rare cost.
- **Today's join push is already the heavy item**: 215 KB across 6156 items in
  16 boxes at a hoarder's base, ~385 items/box. If join payload ever becomes a
  concern, that is where it lives.

What it does **not** establish is the all-boxes payload. Every census ran
26-51 s after a level load (join 1 at 20:25:02 vs `LOAD_LEVEL … l05_bar`
20:24:24, log line 8147; join 2 at 20:26:58 vs the jupiter change at 20:26:07,
line 8904; join 3 at 20:27:56 vs `-> l01_escape` at 20:27:29, line 23836), so
the world was still in its load-time all-online state and the offline column
read zero for that reason alone. Accepted as unknown per §4.3.

Method note, in case it is ever worth rebuilding: the census measured the
all-boxes arm by building an `XrrItemSnapshot` from CSE data and calling the
real `write()` — exact, not an estimate, because only `section`, `upgrades` and
`se_data_blob` are variable-length and all three read off the CSE. It validated
against the live send exactly on two joins and 0.03 % low on the third, and the
total box population held at 1207 across all three censuses.

## 7. Plan

- **Stage 0 — measure and decide.** ✅ done 2026-08-25. Numbers in §6, switch
  mechanics in §5, design in §4. Instrumentation removed.
- **Stage 1 — the four changes of §4, in this order.** ✅ done 2026-08-26;
  results and the two implementation notes in §10.
  1. **§4.1 engine seam** — peer mirror children park instead of being
     destroyed. Smallest change, removes the empty-box symptom on its own, and
     makes everything after it cheap.
  2. **§4.2 fact channel** — CSE fallback on the two `net_Find` parent gates;
     per-item CSE-side apply on the peer. Read `s_create_offline_parent` off a
     build first to size it — the writer set is small (§3), so it may be cheap
     insurance rather than the main event.
  3. **§4.3 widened join seed** — every non-empty box, CSE-sourced serializer
     arm for the offline ones.
  4. **§4.4 CSE apply** — the reconcile's not-found branch applies to the CSE;
     shares §4.2's offline spawn/bake machinery, so it lands naturally after it.
- **Stage 2 — the §9 retirements.** ✅ done 2026-08-26. Both solicits gone;
  the HF 0.1 s timer turned out to be the mod's own and stays (§9).
- **Stage 3 — the §4.6 open-request hash. OPEN, unscheduled, deliberately
  parked.** Sized 2026-08-26 against a real session: 41 891 B to re-send a
  1212-item box that had not changed, ~208 KB to open a 16-box base once. It is
  a bandwidth win only — 2 ms of frame time, no perceived latency — so it is
  worth reaching for when a link, not a frame, is the constraint. Read §4.6
  before starting: the fingerprint's granularity is the whole design question,
  and the numbers there are exact so nothing needs re-measuring.

## 8. Corrections ledger

What this cycle got wrong, so none of it is re-derived:

- *"No join-time container content sync"* — **false**, `SyncJoinContainers`
  since 2026-05-06. Inherited across two review passes; nobody grepped the join
  flow.
- *"Proximity-soliciting world treasures would pre-roll loot"* — stale; eager
  online-edge generation already rolls, deliberately.
- *"A peer's save persists spawned children"* — false, `flCanSave=FALSE`.
- *"Unsolicited box snapshots are a receive class nothing exercises"* — false,
  the join push is exactly that.
- *"Zero offline on-level boxes, therefore widening the join push adds
  nothing"* — **false, and it briefly killed the right design.** The zero was a
  sampling artifact of measuring 26-51 s after a level load (§5, §6).
- *"An offline box's contents go stale on the peer"* — understated; they are
  **destroyed** (§4.1).
- *"Path 1 needs zero peer-side code"* — false; the two machines online the
  same box on independent sweeps, so the snapshot routinely lands before the
  peer has a box to apply it to (§4.4).
- *"Persisted peer contents would collide on recycled ids"* — wrong for the
  offline/online cycle, which re-reserves the same id (§4.5).
- *"The `[spawn]`-children sweep blocks lifting `flCanSave`"* — true but not
  the reason to reject it; the sweep's `can_save()` test is a provenance proxy
  that deserves its own fix (§4.6).
- *"The CSE-sourced serializer needs writing (~40 lines)"* — it exists:
  `xrr_item_snapshot_of_se` has been the SE fallback since stage 6, and it
  reads `gl_grenades` off `a_elapsed_grenades` — the "no CSE home" claim was
  half wrong (only `remaining_uses` qualifies; the gl lag is receive-side).
- *"Park the seed until the box onlines"* — rejected in review: a parked seed
  races the fact channel (a later fact is destructively reverted when the
  stale set applies) and leaves the peer blind until approach. §4.4's CSE
  apply replaced it.
- §3b's violation ("pre-session container children reach only the peer whose
  snapshot solicited them") over-stated: they reach every ready peer at every
  join/transition. §4.3 closes the remainder — every peer holds every box
  child from Phase B on. The snapshot-carrying take-confirm extension stays a
  deferred follow-up.

## 9. What retires

Done 2026-08-26, ahead of G6/G7 — those are gates *on* the retirement, so the
timers have to be gone before there is anything to test.

- `xrr_patch_hideout_furniture.script` — **the pre-open solicit only**. The
  0.1 s `CreateTimeEvent` is not ours and stays: the active mod's own
  `UseWorkshop` is `GetStash(id)` followed by
  `CreateTimeEvent("hf_workshop","open_workshop_"..id,0.1,OpenWorkshop,stash_id)`
  (`Serious Workshop optimization/…/ui_furniture_workshop.script:2-5`, which
  outranks `245- Hideout Furniture - Aoldri` in the profile). It waits for a
  stash `GetStash` may have just minted with `alife_create`, not for a
  snapshot — deleting it would make the peer diverge from the host. This
  section previously called it a guess of ours; that was wrong.
- `xrr_patch_common.script` — the arena gear-box solicit + 3 s retry sweep,
  whole block. Its own comment named exactly the cause this work removed:
  *"the join push covers online boxes only; this one can lag it or have been
  offline at the edge."*

Stays: the box-arm open trigger (`xrr_callbacks.script:90` solicit + engine
hook) as the freshness backstop and treasure poll-send carrier — free under the
TTL when a push just landed, and the natural home for §4.6's hash. It is now
the only `RequestContainerContents` call site left in Lua.

## 10. Verification gates

- **G0 (repro first, current build)** — both players stand at a stocked box,
  walk >495 m away, stay on the level long enough for the sweep to offline it
  (§5), then return. Expect the peer to read **empty** and the host correct.
  ⚠ Run it too soon after a level load, or sleep in between, and everything is
  still online and the bug will not appear — which reads exactly like "no bug".
  `Level().Objects.net_Find` returning null for the box id is the ground truth;
  its absence from the host's `SyncJoinContainers` count is the cheap proxy.
- **G0b (the late-join case)** — host stays on a level for several minutes so
  distant boxes drain offline, *then* the peer joins and travels to one alone.
  Expect empty today.
- **G1 (§4.1)** ✅ — repeat G0 on the new build: the peer's box comes back with
  its contents intact and no re-mint. Log observable: no `reconcile_set …
  spawned=N` burst on the return.
- **G2 (§4.2)** ⚠ not exercised — mutate an offline box host-side (a
  scripted/quest spawn) and confirm the fact lands on the peer instead of
  being counted in `s_create_offline_parent`.
- **G3 (§4.3)** ✅ — repeat G0b: the peer reads correct contents at a workbench
  without opening. The box appears in the widened `SyncJoinContainers` count.
- **G4 / G5 (carried)** — first-paint component counts match at a workbench
  beside a never-opened stash; crafting consumes out of it on both machines
  and survives save/load.
- **G6 / G7** ✅ — HF workshop first-use (GAMMA) and arena deposit restore
  (base Anomaly) both work with the solicits deleted, 2026-08-26.
- **G8 (cost)** ✅ — a big box on a reach boundary: expect no bulk traffic on
  flips at all now that the seed is join-only, and no entity churn on the peer.
  Also watch the join payload on a settled level (§4.3's accepted unknown).

### Stage 1 results — GAMMA host + peer, 2026-08-26 00:06-00:16

Both logs flushed and cwd-attributed. **G1, G3, G8 pass; G2 was never
exercised.** No xrRazom `!` line on either machine, no `spawn_fail` /
`adopt_fail` anywhere, no crash.

- **G3.** Host `SyncJoinContainers: 10 boxes (7 offline)` — the widened walk
  found 7 boxes the sweep had drained and served every one off its CSE. All 7
  applied on the peer with `spawn_fail=0 adopt_fail=0 released=0 fuzzy=0`; item
  counts match the send exactly. The treasure bit survives the CSE arm
  (`esc_treasure_16` id=15689, `flags=0x08` out, `0x09` in, 10 items). §6's
  census had read 0 offline on all three of its joins — that zero really was
  the sampling artifact §8 says it was.
- **G1.** Box 15664 completed the whole cycle on the peer: join set applies
  (`spawned=4`) → box offlines 00:15:37, all four children logged
  `peer-destroy DRAIN … now_parent=15664 -> kept (re-parented)` → a teleport
  re-onlines it 00:15:54 → the player opens it 00:16:01 and the solicited set
  reads `kept=4 spawned=0 released=0`. Session-wide: 38 `kept (re-parented)`,
  4 `kept (entity gone)`, **0 destroyed**. Before §4.1 that box came back empty
  and the re-open read `spawned=4`.
- **G8.** No snapshot at all on the flip; the only one after the join was the
  solicited open. The CObject teardown/rebuild still happens — vanilla, and
  unchanged — what the guard removes is the CSE release plus the re-mint and
  adopt storm. The widened walk added 7 boxes / 23 items to the join payload,
  nowhere near §11's feared settled-world burst.
- **G2 unexercised.** Nothing scripted-spawned into or released out of an
  offline box, so §4.2's two arms have still never run. The 17 host
  `parent never came online` drops are all `device_pda` + primary + sidearm +
  bolt quads into offline **live NPCs** — the deliberate exclusion, unchanged.
- **§4.4 never ran.** No `reconcile_set: OFFLINE CSE apply` line: the peer's
  boxes were online when the push landed, exactly as §4.3 predicted. The CSE
  apply stays an untested rare-miss backstop, not the load-bearing path.

Two implementation notes not in §4, both found while writing it:

- `reconcile_box_cse` needs an `m_bOnline` guard. A CSE that is online but not
  yet in `Level().Objects` is mid-`add_online`, and releasing a child there
  sends `GE_DESTROY` at an id whose CObject does not exist yet. That window
  keeps the old drop.
- The widened `parent_is_container` does **not** make the host's own box
  offline switch emit a remove per child: `Perform_destroy` rejects every child
  first (`xrServer_sls_clear.cpp:29-40`), so `add_offline`'s release reaches
  `xrr_on_host_alife_item_release` with `parent_id == 0xffff` and returns there.

Log noise ruled out, so it is not re-investigated: the host's eight Lua
`STACK TRACEBACK`s are `liz_fdda_redone_consumables_ssfx_dof.script`
registering nonexistent FDDA callbacks (GAMMA mod, pre-existing); the peer's
`ADOPT-OVER-RELEASED` census is the Wave 6 stage-0 tap over the ghost-static
drain, present in a pre-change peer log too and naming only statics.

**Stage 2 result.** G6 (HF workshop first-use, GAMMA) and G7 (arena deposit →
fight → restore, base Anomaly) both pass with the solicits gone. G4/G5 stay
carried: component first-paint counts and craft-consume across save/load were
never measured separately.

## 11. Risks

- **Join payload on a settled level** (§4.3) — unmeasured by choice. Watch it
  at G8; if it bites, the fallbacks are a per-box size cap with the remainder
  left to the open backstop, or §4.6's hash extended to the join seed.
- **`remaining_uses` / `gl_grenades` lag** on CSE-sourced offline boxes until
  the box onlines. Both are client-only fields; `gl_grenades` is already not
  round-tripped through the CSE anywhere.
- **Peer box offline when the seed lands** — handled by §4.4's CSE apply,
  which is part of Stage 1 rather than a fallback.
- **`xrr_defer_item_props` across a park/unpark** (§4.1) — verify entries do
  not expire while their box is offline.
- **Stale comment flagged in passing**: `xrr_container_sync.cpp:1594-1598`
  still calls the section-swap destroy a "KNOWN RESIDUAL";
  `xrr_world_items.cpp:1431-1459` covers it. Separate cleanup chip.
