# Ledger: docs/designs/world/xrr_seed_transition_skip.md

Package W1, group G2, target `docs/guides/world_sync_overview.md` ("When a cut is made") +
Decisions. Paths are relative to `src/xrGame/xrRazom/` unless stated otherwise.

## 1. Verdict

**SUPERSEDED as a mechanism, decision ABSORBED → `world_sync_overview.md`.** The seed burst it skips is
gone, but its rule carried over unchanged to the cut: `xrr_level_send_world_create`
(`net/xrr_net_send_level.cpp`) sends the cut (`xrr_world_rows_send`) and subscribes the peer to World
reach only when its `with_seed` argument is true, and every caller states it explicitly:

| Caller | `with_seed` |
|---|---|
| Transition broadcast (`net/xrr_net_level_change.cpp`, the `xrr_level_send_load_level` loop) | `same_level` |
| Host save load, DETACH `LOAD_LEVEL` (`xrr_level_on_host_save_load`) | `false` |
| The DETACH's destination, once the host's world is loaded (`xrr_level_send_world_create`) | `true` |
| `CLIENT_READY` level redirect (`net/xrr_rpc_join.cpp`) | `false` ("a cross-level ChangeLevel carries both across") |
| Lua `SendLoadLevel` (`net/xrr_net_script.cpp`) | `true` |

The overview's "When a cut is made" table already states exactly this (cross-level transition, redirect,
the peer's own level changer → no cut; the peer reloads its own autosave). **[in-guide]**.

## 2. Facts to fold

- `WORLD_CREATE`'s send log ends `cut=0|1` (`Sent WORLD_CREATE + actor snapshot to peer …`). Add to the
  guide's log lines (host) as the proof that a transition skipped the cut. **[missing]**.
- The transition decision is host-computable and symmetric: the host derives `same_level` in the
  transition loop; the group-transition model keeps every peer on the host's level. **[in-guide]**
  implicitly; nothing more needed.

## 3. Decisions worth keeping

- **No re-cut on a cross-level transition.** The peer's own `ChangeLevel` autosave already holds the host's
  non-creature registry with the host's flags; World facts that arrive while it reloads are exempt from the
  `LOAD_LEVEL` drop (`is_world_family`). **[in-guide]**.
- **Rejected: a location-scoped cut** (serve only the target level). It breaks "peer registry == host
  registry, all levels": cross-level story-id lookups, PDA stash spots on other levels, and id-keyed
  pending queues that assume the object eventually exists (a mutation for an unseeded level parks, times
  out, and the object later arrives without its state). It also turns one join cost into a top-up on every
  transition. → overview Decisions, merged with the static-seed ledger's "whole registry" decision.
- **The transition is no repair channel.** An object the peer loses to a failed delivery stays lost until
  the next cut (a rejoin or a host save load); don't design against a re-cut. → overview Decisions, one
  line.

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| Gate 4 (fixture placed while the peer sits in the transition load screen) | creation rows go World from the cut on and survive the `LOAD_LEVEL` drop (`is_world_family` includes `WORLD_FIXTURE`) | ask user whether to keep it as an untested note (SD10) |
| §8 side discovery: `s_released_statics` join replay deleted a box after a save load | no such list exists any more | drop |

## 5. Contradictions

- **SD10** Doc §8: gates 1–3 pass, gate 4 unrun. The skip now applies to the cut, which was not what was
  tested (the test was of the seed burst). Code: `with_seed=same_level` on the transition. OPEN — ask the
  user: has the world-cut era been tested on a cross-level round trip with a fixture placed mid-session
  (the creation rows' persistence through the peer's autosave)? If yes, nothing is untested here.

## 6. In-game test status

GAMMA 2-machine 2026-08-10, gates 1–3 PASS on the seed. See SD10 for the cut.

## 7. Drop list

§1 call-site table with line numbers (replaced by §1 above), §2 run evidence and stash details, §4
implementation, §5 interaction note, §6–§8.

## 8. Code findings

(a) Wrong code comments:
- `net/xrr_net_level_change.cpp`, `xrr_level_on_host_save_load` above `xrr_world_seed_clear()`: was "Spots
  and the seeded-id set outlive a transition but not a save load: they are keyed on the discarded world's
  ids and timeline." There is no seeded-id set: the call clears the creation-row queue, squad rows and the
  `SE_MUTATE` dirty / last-sent state. Proposed: "Spots, queued creation rows and the se_object send state
  outlive a transition but not a save load: they are keyed on the discarded world's ids and timeline."
- Naming (not a comment, listed only): the parameter `with_seed` on `xrr_level_send_load_level` /
  `xrr_level_send_world_create` (`net/xrr_net_level_change.h`) now means "with the cut"; the header says
  "with_seed only on a fresh world build". A rename to `with_cut` is a code change — propose, don't do.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/designs/world/xrr_living_fire_fixes.md` line 451 cites "`xrr_seed_transition_skip.md` §2" —
  its owner repoints to `world_sync_overview.md` "When a cut is made".
