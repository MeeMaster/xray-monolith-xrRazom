# Prompt — Wave 6 (the re-parent verb): scoping + staged plan

Paste everything below the line into a fresh session.
Written 2026-07-28, after the three-machine gate. Branch
`refactor/shared-id-space-refactor` (**never push — the design is private**).

---

## Task

Produce a **staged plan for Wave 6** — the peer-side re-parent verb — in the
style of `docs/plans/xrr_track_b_possession.md`: numbered stages, each with its
own in-game gate, each deleting the machinery it replaces in the same commit.

**This is scoping and planning only. Change no code.** The deliverable is a plan
document plus the scope tables that justify its stage boundaries. Where the
scope depends on a fact you cannot establish by reading, say so and name the
experiment or instrumentation that would settle it — do not assume.

Read the code before asserting anything about it. Where this prompt and the code
disagree, the code wins and you say so.

## Read first

- `docs/plans/xrr_shared_id_space.md` §7 — **canonical for wave ordering**. Wave
  6 is step 1; Waves 3+4 sit behind it; Wave 5 (creature/avatar adoption,
  sync-uid deleted) and Wave 2 Stage 6 (vanilla routing) follow.
- `docs/plans/xrr_track_b_possession.md` — canonical for Wave 2 status, and the
  format to imitate. Stages 0–5 shipped; its Stage 6 section states the hard
  dependency on this wave.
- `docs/plans/xrr_multipeer_log_analysis_prompt.md` — the log families and the
  reading traps.
- `CLAUDE.md` — especially *"align with vanilla, don't reinvent it"*. It is the
  test this whole wave exists to satisfy.

## The verb

> Given a **host item id** the peer already holds, and a destination the peer can
> resolve, **move the existing entity there** — instead of destroying the local
> copy and letting another channel spawn a fresh one.

Two constraints that are already decided, not open questions:

1. **The signature takes HOST ids and resolves internally.** Wave 5 deletes the
   creature registry's translation maps; if callers pass local ids, that deletion
   becomes a call-site sweep instead of a body edit.
2. **`MirrorRegistry::move_to_dead` must keep NOT wiping the mirror's inventory**
   (`xrr_mirror_registry.cpp:196`). The old wipe double-freed and forced full
   corpse respawns. The verb has to move an item out from under a mirror that
   legitimately still owns its inventory — it must not race a wipe.

## Origin, and the first gate case: the death drop

Verified on the 2026-07-27/28 three-machine logs. Do not re-derive it; do
re-verify anything you intend to build on.

On NPC death the engine ejects the NPC's items. Non-weapon items are re-parented
back into the corpse; **the active weapon legitimately stays on the ground** —
vanilla behaviour, stated at `xrr_world_items.cpp:456`, and the one-frame
broadcast defer there exists precisely to filter the items that go back. So the
host is right to broadcast `WORLD_ITEM_SPAWN` for the weapon.

The peer cannot adopt that host id, because **its own stale copy — the mirror
NPC's inventory item at the same host id, adopted via `xrr_npc_inventory.cpp:118`
— is still parented to the mirror.** The only thing that releases it is the
corpse reconcile, which runs **262 ms later**. Destroy-after-adopt: the inverse
of the spawn-before-destroy ordering every reconcile depends on. The
fallback-minted entity is not a phantom; it is the ground weapon wearing a
fallback id.

Under the verb this becomes: *detach the existing entity from the mirror to the
world.* That is the first thing to build and the first thing to gate.

> **A wrong theory was published for this defect first** ("the host
> double-publishes a transient — suppress it"), and that fix would have deleted
> the weapon from both peers' worlds. It was the third confidently-argued wrong
> theory of this refactor. What settled it was one log line, not more code
> reading: next world entry the weapon arrives in the `JOIN_WORLD_ITEMS` bulk
> (bare `[LSS] Spawning object`, no `census`, no `spawn #N … into=`) and adopts
> its host id cleanly. **Ground path, not container path — so the corpse never
> had it.** When you are unsure which channel owns an item, ask *where does it
> arrive on the peer next world entry*, not *what does the code do*.

## Prerequisite investigation — settle this BEFORE staging

**Do peer-side avatars hold real inventories, or only a streamed visual weapon?**
The whole transfer model for player-to-player cases depends on the answer, and
it is not established.

What is known:

- On the **host**, Stage 1 gave each peer avatar a real inventory — the logs show
  `avatar 1637 ('kulya') given a real inventory: 640 item(s), 0 not materialised`.
- On a **peer**, another peer's avatar arrives as a mirror:
  `PlayerDummySpawn: owner_netid=… host=149 → client=42625 sec=xrr_avatar`. Note
  the local id is lease-drawn, **not** the host id (creature mirrors do not adopt
  — that is Wave 5).
- The visible weapon on such a mirror comes from the mirror-weapon stream, which
  fallback-spawns only when the section is absent
  (`avatar_already_holds_desired`, `xrr_mirror_weapon.cpp:234`) — that guard
  exists because the fallback once minted literal duplicates.
- Today, when peer A takes an item, peer B **releases** its local copy rather
  than moving it into its mirror of A. Recorded as deliberate, on the grounds
  that a second writer would fight the snapshot stream. **Re-examine that
  rationale** — the stream only materialises when the item is absent, so giving
  the mirror the real item may remove the reason it ever spawns, collapsing two
  mechanisms into one.

Answer, with evidence: what does a peer-side avatar mirror actually contain; what
would have to be true for it to accept a transferred item; and does the
mirror-weapon stream then reduce to activation/pose only.

## Scope to map

Produce a table per group: current mechanism → proposed mechanism → what gets
deleted → what the gate is.

**A. Actions that become transfers (move an existing entity).**
Pick up, drop, **death drop**, and probably `CONTAINER_DELTA`. For each, identify
who owns the move, what the destination is, and how the destination is resolved
today. Include the biggest and least obvious one: the NPC inventory snapshot,
which currently does a **clear + respawn of the whole inventory**
(`xrr_npc_inventory.cpp:129`) where `reconcile_container` already demonstrates
the keep / move / spawn-only-what-is-new shape.

**B. Actions that become mutation requests (not transfers).**
Dismantle, unload, detach-addon **performed on an item inside a corpse or
container**. These are not ownership changes — they are mutations of an entity
the peer does not own, so they route to the host and come back on the domain's
existing channel. Note that `xrr_patch_client.script` already discovered this
predicate three times independently (`parent:id() ~= AC_ID` in
`utils_item.detach_addon`, `UIInventory.Action_Unload`, and
`item_parts.func_disassembly`, the last of which **refuses** with a UX message
rather than forwarding). Decide whether B is Wave 6 or belongs to Stage 6, and
justify it — they are close, and B without routing may be half a mechanism.

**C. Quest tracking and quest-item removal.**
`reanchor_task_item` (`xrr_patch_quests.script:224`) exists **only** because
"every host→peer→host transfer respawns the item under a new id". Under the verb
the host's own instance keeps its id, so tracking can key on it directly.
Establish what else in `xrr_patch_quests.script` is compensating for unstable
ids — start at `xrr_strip_quest_items_on_complete` (:322) and the
`has_item_by_id` uses (:1287+). **Out of scope, explicitly:** the
`actor_has_item` / `_amount` / `_count` team wraps (:1082–1099). Those are the
*actor-singleton* class, not the identity class; they belong with
`docs/plans/xrr_nearest_player_actor_gates.md` §4.2 and shared ids do nothing for
them.

**D. Forced item removal becomes host-authority-only.**
Anything that destroys an item outside a player action — quest-complete
stripping, script releases, `release_item_manager` / `safe_release_manager`
paths, session cleanup. These should run on the host and replicate as a removal,
not run independently per machine. Map every site; note which are already gated
and which run on both machines today.

**E. Exit criterion — the avatar inventory goes back to hidden.**
Stage 3 opened avatar-corpse looting by wrapping `UIInventory:IsInvOwner` to
accept `XrrPlayers():IsPlayerDummy(npc:id())` (per the Stage 3 notes in
`xrr_track_b_possession.md` — verify the current wrap and its file). **The
desired end state is that this wrap is removed.** Establish what it is currently
load-bearing for, what must exist before it can go, and what "hidden" should mean
for looting a dead player — that is a design question, so surface the options
rather than picking one.

**F. Sweep for dirty creates and removes on the peer side.**
You are walking every entity-lifecycle site anyway, so audit while you are there.
The established invariant is: **no channel mints a persistent world entity from
the peer's own generator.** It currently holds with no exceptions, but it was
verified against the channels that existed then. Find anything that:

- **creates without a proper id** — no adopted host id and no lease draw, i.e. a
  raw local mint that some later message will name and fail to resolve;
- **creates persistently when it should not** — missing `flCanSave=FALSE` on a
  host-authoritative mirror, so it survives into the peer's own save and
  resurrects untracked next session;
- **removes locally what the host owns** — a peer-side destroy of an entity whose
  lifetime belongs to the host, which under the verb is usually a *move* it
  failed to recognise.

Known bypass sites to start from and confirm still sound: the three
`xrr_create_direct` callers (shadow NPCs — non-persistent; level_changer /
explicit-id — adopts; dynamic anomalies — fixed in proto 64), `alife():create`
and `spawn_item` (gated on a peer), the peer branch of
`xrr_on_world_item_reject` which queues `s_pending_peer_destroys`, and — per the
Stage 2 notes, verify against current code — `MirrorRegistry::release_weapon`
destroying a real gear entity at teardown and broadcasting a `WORLD_ITEM_REMOVE`
naming a shared id (blocked today only by the receiver's free-standing guard;
the noted fix is a "minted by us" flag), plus `xrr_mirror_torch.cpp`, which was
deliberately left out of the temp-CSE requested-id fix because it draws no
requested id.

Report each finding as: site → which of the three faults → is it reachable today
→ does the verb subsume it or does it need its own fix. Do not fix any of them;
several will turn out to be Wave 6 stages and the rest are their own tickets.

**G. Catalogue the actions that would become requests (Stage 6 surface).**
Not to build — to size, and to make sure Wave 6 does not accidentally foreclose
it. There is a shortcut: **the sender-exclusion sites are the index.** Stage 6's
mechanism is that the originator stops being excluded from the broadcast, so
every `send_rpc_all_except(sender, …)`, `pop_world_item_exclude`, sender-scoped
`xrr_suppress_world_item`, and peer-side `xrr_suppress_if_container` marks a
place where the peer already acted locally and the host's echo is being
withheld. Enumerate them; that list *is* the Stage 6 scope.

Also list the optimistic-local-mutation + corrective-send pairs (detach, unload)
and the one capability gap wearing a UX message
(`item_parts.func_disassembly`'s refusal). Flag any site where Wave 6's receive
path would make the later removal of the exclusion harder rather than easier —
that is the only thing here that changes Wave 6's own design.

## Measure of success

**Deletion, not addition.** A Wave 6 stage that only adds code has probably
missed its own point. Candidates already identified: `reanchor_task_item`, the
mirror-weapon fallback spawn, the sender-exclusion suppression layer,
`s_pending_release`'s multiclick guard, the `IsInvOwner` wrap, the disassembly
refusal and its UI string.

Log signature to design the gates around: `[LSS] Spawning object` for things that
demonstrably already existed approaches zero, and reconciles shift from
`spawned=N` toward `kept=N`. Corpse 42675 in the last session was
`kept=7 spawned=20`; under a converted NPC-inventory path most of those 20 are
already present and should be kept.

## Constraints

- **Not a mechanical sweep.** Some destinations may have a real reason to release
  rather than move. Each conversion is its own stage with its own gate; a merged
  gate makes a failure ambiguous.
- **No band-aids.** The narrow fix for the death drop — release the stale
  occupant inside `spawn_ground_item`, then adopt — would zero the fallback
  counter without building the verb. It is deliberately rejected as one more
  guard on a hand-rolled substitute for an ownership change. Do not re-propose
  it as a shortcut.
- **Do not build Stage 6 (routing) inside this wave.** Wave 6 is the receive
  side; Stage 6 is the send side and comes last. Say where the seam is.
- **Waves 3+4 unblock as soon as the first verb application zeroes the last
  fallback class** — they do not need the whole rollout. If your staging can put
  that first, say so.
- Proto/wire: state for each stage whether it changes the wire. `XRR_PROTOCOL_VERSION`
  is canonical in `xrr_net_handshake.cpp`, the next free `XrrMsgType` in
  `xrr_net_rpc.h` — read them, never assume.

## Traps

- Handlers that log **only on failure** — silence means success, not "untested".
  `spawn_ground_item` logs nothing on success, which is why the death-drop
  channel was identified by elimination rather than directly.
- A diagnostic's `(%s)` is whatever the **caller** passed. In
  `host_id=N taken locally (wpn_sig550)` the section names the *incoming* item,
  not the occupant.
- PowerShell string matching is case-insensitive by default, and `release`
  contains `lease`. Parse, do not grep — especially across three machines.
- Do not conflate the two maps: the item `mirror_map` (Waves 3/4) and the
  creature registry (Wave 5) are different things on independent schedules, and
  the verb needs destinations *resolvable*, not *identical*.

## Output

1. The prerequisite answer (peer-side avatar inventories), with evidence.
2. Scope tables A–E.
3. The **F sweep** as its own list — site, fault class, reachable today, subsumed
   by the verb or not. This one is an audit result, not a plan input: some of it
   will be Wave 6 stages, some will be separate tickets, and some will be sound
   already. Say which is which rather than folding it all into the plan.
4. The **G catalogue** — the Stage 6 surface, sized, with anything Wave 6 must
   avoid foreclosing called out separately.
5. A staged plan: stage boundaries, what each deletes, the in-game gate for each,
   and the wire impact.
6. What you could not establish from the code, and the experiment for each.

Do not change code until I have read the plan and asked for it.
