# Prompt — Wave 6, Stage 0: instrumentation + the move primitive

Paste everything below the line into a fresh session.
Written 2026-07-28, after the Wave 6 scoping pass (commit `cd41e4908`).

---

## Task

Implement **Stage 0 of Wave 6** on branch `refactor/shared-id-space-refactor`.

**Read first: `docs/plans/xrr_wave6_reparent_verb.md`.** It is canonical for this
wave. §1 specifies the primitive, §7 the stage table, §8 the open questions.
`docs/plans/xrr_shared_id_space.md` §7 has the inter-wave ordering.

Stage 0 is deliberately **the one stage that only adds**. Three of the mechanisms
this wave touches are completely silent today, so "it did not happen" and "it
happened invisibly" are indistinguishable. Building the verb against that is how
the last three wrong theories of this refactor happened. **Do not delete anything
in this stage, and do not feel obliged to.**

**No wire change. No proto bump. `XRR_PROTOCOL_VERSION` stays 65.**

---

## Part A — instrumentation (five taps)

### A1. `s_pending_peer_destroys` — silent at both ends

`src/xrGame/xrRazom/sync/xrr_world_items.cpp`. Enqueue at `:442`
(`s_pending_peer_destroys.push_back({ item_id, {0,0,0}, Device.dwFrame });`),
drain at `:258-259` (`if (se && se->ID_Parent == u16(-1)) xrr_release_entity(...)`).
**Neither logs anything**, so the logs cannot distinguish "never fires" from
"fires silently" — §8 item 2.

- **Capture the section at enqueue** (widen the queue entry) and log
  `id + section + parent`.
- At the drain, log `id + section-as-of-now` immediately before the release.
- **Any pair whose two sections differ is a wrongful destroy on a recycled id.**

> The id+section pair you store here becomes T8's *fingerprint guard* in stage 2.
> Store it now, but **do not gate on it yet** — stage 0 measures, stage 2 acts.

### A2. The reconcile surplus loop is aggregate-only

`xrr_container_sync.cpp:1004-1011` releases surplus peer items and only reports
`released=N`. Which items were released is currently **arithmetic, not
observation** — that is how the corpse-42675 analysis had to be done.

Add a per-item diag naming `id + section + why-unmatched`, **capped**, mirroring
the spawn-side diag at `:991` and its `XRR_DIAG_MAX_LINES` (24). A from-empty
join sweep runs this 1293 times.

### A3. `apply_inventory_payload` logs nothing at all

`src/xrGame/xrRazom/mirror/xrr_npc_inventory.cpp:46`. On success or failure it is
silent. Add one line: `uid`, `client_id`, `to_release.size()`, spawned count.

**Why it matters:** `to_release` is expected to be empty (the channel is
join-only and mirrors spawn empty). **Any non-zero value is the reachable case**
for the release-before-spawn ordering hazard — §6.4 T7, and §8's open question
about whether a corpse mirror is ever the target of a second payload.

### A4. `ADOPT-OVER-RELEASED` cannot currently fire where it matters

`xrr_diag_note_released_id` is armed from exactly two sites, both in the
ghost-static drain (`xrr_alife_send.cpp:648` and `:702`). It is therefore **blind
to** the container surplus loop, the NPC-inventory clear, and every delta
release — the three paths this wave is about. The 202 hits in the last peer log
were all statics.

Arm it from **`xrr_release_entity` itself**
(`src/xrGame/xrRazom/sync/xrr_entity_release.cpp:22`), deriving `was_online`
there.

> ⚠ **Keep it capped.** The Stage 4 gate froze a peer for ~3 minutes because this
> family emitted 536 uncapped symbolised stack walks against a 27 MB PDB. The
> existing cap is 4. A diagnostic whose cost scales with a newly-bulk operation
> is a performance defect in the feature that made it bulk.

### A5. The avatar's neighbouring lease id is drawn by nobody visible

Found in the consistency audit. After a transition reload the peer logged six
`lease grant: id N already taken locally` collisions: `42625`/`42618` (the two
`xrr_avatar` mirrors), `42290`/`42532` (their fallback weapons) — and
**`42624`/`42617`, the id immediately below each avatar, which appear nowhere
else in the log.** Every non-avatar-adjacent id in the same contiguous spawn run
is absent from the collision list, so this is not coincidence.

Log every id the avatar spawn path draws (`xrr_mirror_spawn.cpp` avatar branch /
`spawn_peer_proxy`), so the second draw is attributable.

---

## Part B — `xrr_move_item`, built and called from nowhere

Implement the primitive exactly as §1 specifies. **No call sites.** The only
thing that exercises it in this stage is the spike in Part C.

```cpp
// Peer-side counterpart of xrr_transfer_item. Session-gated, peer-only.
// host_item_id and dest_host_id are HOST ids; resolution is internal.
// dest_host_id == 0xffff -> the world (world_pos mandatory).
// Returns false and changes NOTHING on failure.
bool xrr_move_item(u32 host_item_id, u32 dest_host_id,
                   const Fvector* world_pos,
                   u32 world_lvid = u32(-1), u16 world_gvid = u16(-1));
```

**The body already exists.** `xrr_transfer_item` (`xrr_possession.cpp:62`) is this
operation written for the host; its `new_parent == 0xffff` arm *is*
detach-to-world. It is unusable on a peer only because of the `is_host()` gate at
`:67`. The peer runs its own in-process `xrServer` (`Level_network.cpp:303`,
`psNET_direct_connect` → `Server->OnMessage` inline), so the same `GE_*` events
are processed synchronously there.

Borrow: the `GE_OWNERSHIP_REJECT` + `GE_CHANGE_POS` pair (world arm), the
`GE_TRADE_SELL` + `GE_TRADE_BUY` pair (owner→owner), the CSE placement writes,
and the rule that **parentage comes from the SERVER entity, never
`H_Parent()`**.

**Do NOT de-gate `xrr_transfer_item` and share it.** Seven duties differ per
machine; sharing would mean seven `is_host()` branches inside one function. Two
functions, one shared event vocabulary.

### The seven peer-side duties (§1 — each is a finding, not a preference)

1. **Resolve through `xrr_server_entity`, not the alife registry.** The engine's
   non-alife NPC bolt is a real parented server entity with **no registry entry**
   (`xrr_entity_release.cpp:49-55`). `try_link_existing_world_item` resolves
   registry-only (`xrr_world_items.cpp:758`) — a hook placed there would never
   fire for that class. Resolve as: `mirror_map` translation → `xrr_server_entity`
   → section cross-check.
2. **Exempt the move from `s_pending_peer_destroys`.** A verb-issued detach
   produces *exactly* the signature that queue selects for — an item detached from
   a non-actor parent, free-standing next frame. **Without an id-scoped one-frame
   exemption the verb undoes itself one frame later.** This is the single most
   important mechanical constraint in the stage.
3. **Force `flCanSave = FALSE`.** The current value is **TRUE** —
   `xrr_spawn_item_with_snapshot` never touches the flag. Mandatory, not
   defensive. Note the host's policy is the *inverse*
   (`to_avatar ? FALSE : TRUE`, `xrr_possession.cpp:200`); do not copy that line.
4. **Re-point or erase `m_weapons[client]`** when the moved item is that mirror's
   tracked weapon. `reconcile_active_weapon` **rebinds** the tracked id to any
   section-matching item (`xrr_mirror_weapon.cpp:142`), and `release_weapon`
   `GE_DESTROY`s whatever it names (`:85`) with **no parent check**. Proven live:
   `release_weapon: client_id=149 item_id=37732` destroyed a shared gear entity.
5. **Queue the physics fixup on the world arm.** Verb-moved items are already
   online, so they take neither `spawn_ground_item`'s runtime fixup (`:694`) nor
   the deferred-online one (`:176-178`).
6. **Write the N→N `mirror_map` row.** The arm the verb will eventually replace
   does (`:774`). Writing nothing is a *behaviour change*:
   `xrr_handle_world_item_remove`'s mapped path (`:896`) would miss, and
   `xrr_handle_join_explosives_auth`'s skip test (`:1035`) would stop skipping.
7. **Never touch the local actor's own items.** `is_player_dummy(0)` is TRUE on a
   peer (the host player's avatar registers at host id 0) and **0 is also the
   peer's own actor id.** Do not alias them.

### Preconditions the engine imposes

- **Both ends must be ONLINE locally.** `Process_event_ownership` gates the
  parent write behind `is_object_valid_on_svclient` for *both* ids (`:43/:51`),
  which requires a live, non-destroyed `CGameObject`
  (`xrServer_svclient_validation.cpp:6-22`). Mirror NPCs are unpinned and offline
  by distance (`xrr_mirror_spawn.cpp:221-227`) — **a distant mirror is not a legal
  source or destination.** Avatars are pinned. A *corpse* is legal.
- **A take into an owner can be refused**, and on a peer a refusal is destructive:
  `Actor_Events.cpp:57` gates on `CanTakeItem`, and the else-branch at `:73-79`
  fires `GE_OWNERSHIP_REJECT` — which lands in the queue from duty 2. Handle the
  refusal rather than assuming success.
- `GE_OWNERSHIP_TAKE` only works on a free-standing item
  (`if (0xffff != e_entity->ID_Parent) return;`), which is why owner→owner uses
  the SELL/BUY pair.

---

## Part C — the spike

Add a host console command **`xrr_spike_move`**, in the same family and file as
the existing `xrr_spike_take` / `xrr_spike_drop` (`console_commands.cpp`, next to
the other `xrr` cvars). Log under `[xrRazom][possess]`.

It should, on a **peer**, move a named mirror-held item to the ground — i.e.
exercise the detach-to-world arm, which is stage 1's first application.

---

## Gate (in-game, before any commit)

1. **The spike logs a successful move** in a live co-op session.
2. **The moved item is still there on the NEXT frame** — this is what proves duty
   2's exemption works. If it vanishes one frame later, the exemption is wrong.
3. **One corpse-heavy and one container-heavy session** produce
   `s_pending_peer_destroys` enqueue/drain pairs. Report whether the drain ever
   actually releases anything, and whether any pair's two sections differ.
4. **Report `to_release.size()` from A3** across both sessions. Non-zero is the
   finding.
5. **No behaviour change otherwise.** Adopt fallbacks, starved mints, contended
   intents, `fuzzy=`, `not materialised` all unchanged from the last three-machine
   gate (all were 0 except 1 adopt fallback per peer, which is stage 1's target
   and must still be there after stage 0).
6. No new crashes, no `WORLD-BUILD DIVERGENT`, no stack-trace floods.

---

## Constraints

- **The user triggers builds.** Never run `build.ps1` or MSBuild yourself.
- **Do not commit before the user has tested in-game.** "Implement this" ≠
  "commit this".
- Edit scripts only in `xrRazom/gamedata/scripts/` — never `D:/Games/...`.
- Every engine-side edit stays behind the `xrr_engine_bridge.h` predicates, so
  the baseline path is byte-for-byte unchanged when xrRazom is inactive.
- No wire change, no new `XrrMsgType`, no proto bump.
- Peer logs: `D:/Games/Anomaly xrRazom Peer/appdata/logs/` and
  `D:/Games/Anomaly xrRazom Peer - Copy/appdata/logs/`. **The Sandboxie paths in
  `CLAUDE.md` are stale** (removed 2026-07-21).

## Traps this refactor has already paid for

- **Handlers that log only on failure**: silence means success, not "untested" —
  except for A1, where silence currently means nothing at all.
- **A diagnostic's `(%s)` is whatever the caller passed.** In
  `host_id=N taken locally (wpn_sig550)` the section names the *incoming* item,
  not the occupant.
- **Parse, do not grep, across three machines** — attribute every line to a
  machine first. PowerShell matching is case-insensitive by default, and
  `release` contains `lease`.
- **Three confidently-argued wrong theories** have been published during this
  refactor, each corrected by a log line rather than by more code reading. State
  what the logs prove separately from what you suspect.
