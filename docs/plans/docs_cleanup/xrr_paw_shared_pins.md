# Ledger: docs/designs/features/xrr_paw_shared_pins.md

Package U, target `docs/guides/coop_ui.md` (Decisions section).

## 1. Verdict

**SUPERSEDED → `guides/coop_ui.md`** (by map marks + PAW switch-off, `xrr_coop_map_marks.md` §6).
Nothing of this design is built:

- **P (host-owned pin board in `xrr_patch_paw`)** — not built. No `xrr_paw_pins` key, no `paw:pin_*`
  intent anywhere in `xrRazom/gamedata/scripts/`, repo-root `gamedata/scripts/` or `src/xrGame/`
  (grep). `xrr_patch_paw.script` instead switches PAW off in sessions (`switch_off_in_session`) and
  declares the waypoint task local.
- **G2 (`xrr_on_world_mdata_applied` script callback)** — not built (grep: no hit in scripts, engine or
  guides).
- **G1 (off-level seed announce from `spawn_item` + peer `add_online` level gate)** — not built in the
  designed form; the problem it targeted (a fixture created off the active level mid-session never
  reaching a peer) is now carried by creation rows: `CALifeSimulatorBase::register_object`
  (`alife_simulator_base2.cpp`) → `xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`
  (`sync/xrr_creation_rows.cpp`), which per `guides/world_sync_objects.md` "Runtime creations" has no
  level filter. Hook and drain existence confirmed by grep; the absence of a level filter was read
  from the guide, not from the drain code — package W1 owns that check.

## 2. Facts to fold

None as mechanism. Only the why-not below.

## 3. Decisions worth keeping (the why-not)

`coop_ui.md` today carries **no** PAW why-not (its Decisions section covers tags and the map arrow
only; PAW appears nowhere in the guide). The hosting guide has the player-facing line only. Add one
decision, merged with the map-marks ledger's PAW decision:

- **PAW is switched off in co-op, not shared.** Sharing PAW's own pins was designed (host-owned board
  in the world m_data manifest, peer edits as use intents, each machine rendering through its own PAW)
  and dropped because:
  - every free-position PAW pin is anchored on a `script_zone` PAW mints itself; only the host can
    mint, so a peer's empty-map pin silently fails and every peer placement would need a host round
    trip plus a re-implemented menu entry;
  - the anchor entities make pins id-pool and seed traffic: PAW's map ping mints ~300 `script_zone`s,
    host empty-map right-clicks mint temp zones, and PAW leaks anchors after a reload (`script_zones`
    is not saved);
  - it needed two structural changes for one mod (off-level seed announce, a manifest-apply callback)
    plus a large diff/reconcile/park layer over PAW internals (`pins`, `syscall` semantics, temp-pin
    expiry, clear-on-death) — a hand-rolled substitute fighting the mod;
  - engine-native ownerless point spots (map marks) give the same player value with no entity minted,
    on every machine, solo too.

(The mint and failure facts are the design's investigation, cited at that time against
`register_script_zone` and the peer's nil `alife_create`; not re-verified here since nothing is built
on them. The ~300-zone ping figure is the design's.)

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| PAW waypoint for a peer (free-position waypoint) | n/a — PAW off in sessions | — | none; map-mark selection replaces it |
| PAW pins placed solo are invisible in a session, back in solo | yes, by design (`m_data.pawsys` untouched) | design T6 "PAW back in solo" reported passed | guide known gaps / decision |

No other open item survives: G1's gap is covered by creation rows (see §1), G2 and P are moot.

## 5. Contradictions

None against the code: the doc's status line ("superseded … Never implemented") matches the tree.
Its §2 "current state" and line refs (`xrr_patch_client.script:137`, `xrr_pda_sync.cpp:58`,
`xrr_world_seed.cpp:486`, `xrr_world_objects.cpp:222`) describe a pre-creation-rows tree and were not
re-checked; they are dropped, not folded.

## 6. Drop list

Everything except the why-not: §2 state table, §3 anchor-delivery investigation, §4 classification,
§5 design (G1/G2/P), §6 defaults, §7 commits, §8 gates, §9 known limits (all PAW-internal, moot with
PAW off).
