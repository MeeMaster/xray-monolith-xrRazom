# Prompt — Wave 6, Stage 1: death drop becomes a detach-to-world

Paste everything below the line into a fresh session.
Written 2026-07-28, after Stage 0 shipped + gate-passed (`e17d4ecf6`).

---

## Task

Implement **Stage 1 of Wave 6** on branch `refactor/shared-id-space-refactor`.

**Read first: `docs/plans/xrr_wave6_reparent_verb.md`.** §7 is canonical for the
stage table, §1 for the verb's contract and its seven duties, §8 for what is
still open. Stage 0's findings are folded into §6.1 Q4, §7 and §8 items 1–2 —
**read those before touching code, they overturn one of this stage's stated
premises.**

Stage 1 is the verb's first real caller. It is also the first stage that
**deletes** things, so unlike Stage 0 the diff is not append-only.

**No wire change. No proto bump. `XRR_PROTOCOL_VERSION` stays 65.**

---

## What Stage 0 established that changes this stage

All of this is measured, not argued. Do not re-derive it, and do not plan
against the pre-Stage-0 version of these claims.

1. **§8 item 1's premise is dead.** *"The verb can rely on the mirror still
   holding the weapon when the host's `WORLD_ITEM_SPAWN` arrives"* is **false**.
   Measured: ~20 weapons per peer per session are detached from mirror NPCs
   (`parent → 65535`) and destroyed by `s_pending_peer_destroys` within ~12 ms.
   The eject is invisible only because the queue erases it that fast.
2. **What the mirror holds is usually NOT the host's entity.** All 20 ejected
   items were **peer-side fallback mints** (`spawn_weapon_entity`) — no shared
   identity, no `mirror_map` row. Moving one would move the wrong thing.
3. **`s_pending_peer_destroys` is load-bearing. Do not delete it.** ~4000
   enqueues / 20 releases per peer per session; the bulk is the level-teardown
   flood (2911 enqueues, 0 releases — the world dies before the drain runs).
4. **The releases are `external`, `ours=0`.** The detach is **not** xrRazom's own
   `GE_DESTROY` cascade (`xrr_release_in_flight` discriminator). What *does*
   detach them is **unidentified** — the corpse's re-enabled brain
   (`move_to_dead` → `xrr_is_mirror_npc` false → `brain().update()`) is the
   leading candidate. **This is an exclusion, not an identification.** Settling
   it is task 0 below.
5. **The corpse censuses EMPTY** right after the eject
   (`census id=34015 corpse=1: listed=0 cse_children=0`), and the host's contents
   then arrive and adopt host ids into it (`adopt=42714 -> got=42714`).
6. **Do not gate anything on the adopt-fallback count.** It read 1 / 0 / 6 across
   three runs. It moves with gameplay.

---

## Task 0 — settle the external detach FIRST (it scopes the rest)

Stage 0 proved the detach is not ours and could not say what it is. **This stage
cannot be scoped correctly without that answer**, because it decides whether the
mirror still holds anything at the moment `WORLD_ITEM_SPAWN` lands.

The cheap experiment, per §8 item 1's own note: a `Msg` in
`CStalkerActionDead::execute` and on the `can_drop_active_weapon()` result
(`stalker_death_actions.cpp:111`), **gated on a mirror-corpse predicate**
(`xrr_is_mirror_corpse`, already in the bridge). Pair it with the existing
`cause=external` enqueue line — if the two coincide on the same id, the corpse
brain is confirmed and §8 item 1's mechanism question closes.

If it turns out something else detaches, **stop and report before implementing** —
the rest of this stage is written assuming the mirror is empty or near-empty by
the time the host's SPAWN arrives, and a different mechanism could invalidate
that.

---

## The change

Current anchors (re-measured 2026-07-28 **after** Stage 0 shifted this file by
~190 lines — the numbers in older docs are stale):

| What | Where now |
| --- | --- |
| `spawn_ground_item` | `xrr_world_items.cpp:837` |
| its runtime physics fixup | `:896` |
| **the `source_npc_id` → `release_weapon` arm** | `:900-908` |
| `try_link_existing_world_item` | `:953` |
| its **registry-only** resolve | `:960` |
| **the `return false` this stage replaces** | `:964` |
| its N→N `mirror_map` row | `:976` |
| caller — runtime SPAWN | `:1069` |
| caller — join bulk | `:1150` |
| `xrr_move_item` | `xrr_possession.cpp:229`, decl `xrr_possession.h:73` |

### 1. Move the resolve to `xrr_server_entity`

`:960` is registry-only. The engine's non-alife NPC bolt is a real parented
server entity with **no registry entry**, so a hook placed at `:964` would never
fire for that class (§1 duty 1, and §9 correction 1). The verb already resolves
this way internally; the caller must agree with it or the two will disagree about
what exists.

### 2. Replace the refusal at `:964` with the verb

`:964` is `if (existing->ID_Parent != u16(-1)) return false;` — the check exists,
it just has no action. That is the **one-line replacement** this stage is named
for: the host is telling us this item is now on the ground, and the peer already
holds it parented somewhere, so **move it** instead of refusing and minting a
duplicate.

```
xrr_move_item(host_item_id, 0xFFFFu, &pos, lvid, gvid)
```

Return `true` on success so the caller links rather than spawns.

**On failure the verb changes nothing and returns false** — fall through to the
existing `spawn_ground_item` path exactly as today. That is the whole safety
story for this stage: every refusal degrades to current behaviour.

### 3. Pass the section

`xrr_move_item` cross-checks only its own CSE against its own CObject — it takes
no section, by §1's signature. **This caller HAS the wire section** and must
verify it itself before calling, exactly as `:967-975` already does for the link
path. An id alone is only trustworthy while identity holds.

### 4. Deletes

- **the fallback mint + its `mirror_map` row** on this path (§7)
- **the `source_npc_id` → `release_weapon` arm (`:900-908`)** — ⚠ **verify before
  deleting.** Stage 0 measured `release_weapon` firing for **0 of 20** releases,
  so this arm may already be inert; if so, say that in the commit message rather
  than implying the deletion fixed something. `release_weapon`'s **other** call
  sites are untouched (`xrr_mirror_registry.cpp`, `xrr_mirror_spawn.cpp`).

**Do NOT delete:** `s_pending_peer_destroys`, its verb exemption, or any Stage 0
diagnostic. XRR_DIAG stays until all stages are done (§7).

### 5. Decide, and state the decision: does the join bulk get the verb too?

`try_link_existing_world_item` has **two** callers — the runtime SPAWN (`:1069`)
and the join bulk (`:1150`). The join bulk is additive and defers `add_online`.
Whether the verb belongs on that path is a genuine question, not an oversight.
Pick one, implement it, and write down why in the code.

---

## The seven duties are the verb's, not yours

They are implemented inside `xrr_move_item` and gate-verified. Do not re-implement
them at the call site. In particular the **`s_pending_peer_destroys` exemption
(duty 2)** and the **physics fixup (duty 5)** are already handled — a second
fixup queued by the caller would fight the first.

The two arms this stage does **not** exercise have **never executed**: owner→owner
and ground→owner. Stage 1 uses only detach-to-world.

---

## Gate (in-game, before any commit)

1. **A death-dropped weapon appears on the ground on the peer, once**, and is
   lootable. No duplicate next to it.
2. **`[possess] move … parent N -> 65535 (world)`** appears with the host's id,
   and the moved id **never** appears in a `peer-destroy DRAIN … -> RELEASE`.
3. **The adopt fallback for that item is gone** — no
   `host_id=N taken locally (wpn_…)` for the dropped weapon. This is the one
   number that should move, and it is the stage's whole point. (It is *not* a
   stable session-level invariant — judge it per-item, not by session count.)
4. **`WorldItemRemove BLOCKED` does not increase.** It ran 1–4 per peer in the
   Stage 0 runs; the free-standing guard is situational and this stage changes
   what is free-standing.
5. **No regression in the Stage 0 census lines.** `fingerprint_mismatch` stays 0;
   `s_pending_peer_destroys` still releases (it is load-bearing — a drop to 0
   means something upstream changed, investigate rather than celebrate).
6. No new crashes, no `WORLD-BUILD DIVERGENT`, no stack-trace floods.

**Gate tooling exists**: `C:\Users\riabk\wave6-s0\tools\wave6-stage0-gate.ps1`
already parses every marker this stage touches, attributes lines per machine, and
compares invariants against a saved baseline. Extend it rather than re-grepping.

---

## Constraints

- **The user triggers builds.** Never run `build.ps1` or MSBuild yourself.
- **Do not commit before the user has tested in-game.**
- **The engine truncates the log on every launch** — archive host + peer logs
  between sessions or the previous run is destroyed. Canonical paths:
  `D:/Games/Anomaly xrRazom/appdata/logs/`,
  `D:/Games/Anomaly xrRazom Peer/appdata/logs/`,
  `D:/Games/Anomaly xrRazom Peer - Copy/appdata/logs/`.
  **The Sandboxie paths in `CLAUDE.md` are stale** (removed 2026-07-21).
- Edit scripts only in `xrRazom/gamedata/scripts/` — never `D:/Games/...`.
- Engine-side edits stay behind `xrr_engine_bridge.h` predicates.
- No wire change, no new `XrrMsgType`, no proto bump.
- **One peer is enough** for anything peer-local — Stage 0 measured both peers
  producing identical numbers (17/17 releases, 1409/1409 enqueues). Use two only
  for join-gap / colocation classes.

## Traps this refactor has already paid for

- **Line numbers in the docs go stale fast.** The table above was re-measured
  after Stage 0; re-measure again before quoting any other file.
- **A diagnostic's `(%s)` is whatever the caller passed** — in
  `host_id=N taken locally (wpn_sig550)` the section names the *incoming* item,
  not the occupant.
- **Parse, do not grep, across machines** — attribute every line to a machine
  first. PowerShell matching is case-insensitive by default, and `release`
  contains `lease`.
- **Count the right unit.** Stage 0's A5 analysis was published wrong once
  because *collisions* were counted where *unattributed collisions* was the
  meaningful unit. Thirteen of seventeen were already explained.
- **An exclusion is not an identification.** `cause=external` proves the detach
  is not ours. It does not name the culprit, and must not be written up as if it
  does.
- **Four confidently-argued wrong theories** have been published during this
  refactor, each corrected by a log line rather than by more code reading. State
  what the logs prove separately from what you suspect.
