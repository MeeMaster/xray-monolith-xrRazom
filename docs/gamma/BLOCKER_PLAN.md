# GAMMA support — blocker plan (MVP)

Generated 2026-07-04. Companion to `INVESTIGATION_RESULTS.md` (the inventory pass, verdict-only).
This doc is the **remediation plan** for what actually blocks a first playable GAMMA co-op session.
Verdict vocabulary and hook tiers: `INVESTIGATION_GUIDE.md`, `HOOK_SURFACE.md`.

Bar for "blocker" here is deliberately narrow: **a session can't start, a peer can't join, or the
game crashes.** Gameplay desync and per-mod compat notes stay in the REVIEW backlog — they are not
MVP blockers and are out of scope for this plan.

## MVP scope

**In:** deployment/VFS model, the three Tier-1 file-shadow collisions, and the one peer-side
crash class surfaced by re-scanning REVIEW.

**Out (deferred, not fixed for MVP):** `338- Soulslike Gamemode - Jabbers` — see "Deferred" at the
end. It must be **disabled in the synced profile** for MVP, not worked around.

All claims below were checked against the live install (MO2 `gamePath=D:\Anomaly`, active profile
`G.A.M.M.A`) on 2026-07-04.

## Blocker inventory

| ID | Blocker | Class | Confirmed | Fix shape |
| --- | --- | --- | --- | --- |
| B0 | MO2 USVFS shadows loose xrRazom files | Deployment | Yes | Ship xrRazom as top-priority MO2 mod |
| B1 | `ui_main_menu.script` ← MCM | Tier-1 shadow | Yes | Rebase our override onto MCM's copy |
| B2 | `tasks_stash.script` ← Tasks QoL Pack | Tier-1 shadow | Resolved † | xrRazom's copy deleted; GAMMA's applies |
| B3 | `tasks_pump_station_defense.script` ← Quests Rebalance | Tier-1 shadow | Resolved † | xrRazom's copy deleted; GAMMA's applies |
| B4 | Peer-side `alife():release`/`create` sweeps | Runtime CTD | Yes (exemplar) | One host-only structural guard |

B0 is foundational: until it is solved, B1–B3 don't manifest (our files never load) and can't be
tested. Fix order is B0 → B1 → B2/B3 (parallel) → B4.

---

## B0 — Deployment model (foundational)

**Problem.** xrRazom currently deploys its `gamedata/` **loose** into the real game dir; it is **not
registered as an MO2 mod** (confirmed: no xrRazom entry under `D:\GAMMA\mods\`). GAMMA launches
through MO2's USVFS, where an enabled mod's virtualized file wins over a loose file at the same
relpath. Result: every xrRazom `.script` whose name also exists in an enabled GAMMA mod is
**silently shadowed** — its behaviour vanishes with no error. This is why B1–B3 exist at all.

xrRazom's uniquely-named files (`xrr_*.script`) are unaffected — no GAMMA mod ships those names.
Only same-name overrides collide.

**Facts.** `gamePath=D:\Anomaly`; no `fsgame.ltx` override anywhere in GAMMA (stock loose-over-db
precedence holds inside the VFS); executables launch the real `bin\*.exe` **outside** the VFS, so
our exe/dll deploy is a plain overwrite race we win by copying last. No `modpack_patches` copy
supersedes any of the three colliding files (checked).

**Fix direction.** Deploy xrRazom's `gamedata/` as a dedicated MO2 mod at **top load-order priority**
(above MCM, Tasks QoL, Quests Rebalance) so our files win the VFS, then handle the three unavoidable
same-name overrides by rebase (B1–B3) rather than by winning the race — a rebase preserves the
GAMMA mod's own additions instead of clobbering them. `build.ps1 -SkipBuild` currently copies scripts
into the loose install; it will need a GAMMA deploy target that writes the MO2 mod folder instead.

**Verification.** Launch GAMMA through MO2 with xrRazom as a top-priority mod. Host/Join buttons
appear in the main menu (proves our `ui_main_menu` won and B1 is live). Absence of those buttons =
still shadowed.

---

## B1 — `ui_main_menu.script` shadowed by MCM

`109- MCM Mod Configuration Menu - RavenAscendant` ships `ui_main_menu.script` (411 lines). Ours is
568 lines: vanilla base + the co-op layer. Under B0 our copy is shadowed, so **Host/Join UI and the
`PendingError()` polling both disappear** — the peer can't initiate or see a rejected join.

**What our override adds (must survive the rebase):**

- Host/Join buttons + `ShowFactionUI` / `StartGame` / `LoadLastSave` co-op paths.
- `xrr_msg_box` (`CUIMessageBoxEx`) registration and the connecting/error dialog.
- The `Update()` polling block: `ConsumeShowConnecting`, `PendingError`/`ClearPendingError`,
  `ConsumePendingAutoRejoin`, nickname push — this is how a fingerprint-mismatch rejection surfaces
  to the peer.
- `XrrIsClient()` gating on save/disconnect handlers.

**What MCM's copy adds (must be preserved):** `OnButton_mcm_clicked` + its `InitControls` button and
callback wiring (the whole reason MCM ships this file).

**Fix.** Take MCM's 411-line file as the new base and re-apply the xrRazom delta onto it (largest
rebase of the three). Both feature sets are additive to vanilla and don't touch the same handlers,
so the merge is mechanical, not a redesign.

**Verification.** Host/Join **and** the MCM button both present; trigger a fingerprint mismatch and
confirm the reason string surfaces via the message box.

---

## B2 — `tasks_stash.script` shadowed by Tasks QoL Pack

`463- Tasks QoL Pack - Serious` ships `tasks_stash.script` (212 lines). Ours was 143 lines with a
light xrRazom delta (stash-task functor sync). Shadowed under B0 → stash-task sync override lost.

**Fix (done †).** xrRazom's `tasks_stash.script` is deleted, so QoL's copy applies. Its co-op duties
live in the `check_task` peer status-functor cut, `HOST_ONLY` (`drx_sl_create_quest_stash`),
`PASS_FUNCTORS` and `wrap_task_functors`
([quest_task_sync.md](../guides/quest_task_sync.md#what-a-peer-never-runs)).

**Sub-risks to close during rebase (not separate blockers, but ride this file):**

- QoL adds ~15 new task types → confirm `xrr_quest_serialize` covers their task-table shapes, or they
  won't replicate.
- QoL keeps an `npc:id()`-keyed pstor task cache — an **id-space desync candidate** (host and mirror
  id spaces differ). Flag for the quest-sync owner; verify keys resolve on the peer.

**Verification.** Accept and complete a stash task on the peer; marker + completion replicate.

---

## B3 — `tasks_pump_station_defense.script` shadowed by Quests Rebalance

`G.A.M.M.A. Quests Rebalance` ships `tasks_pump_station_defense.script` (491 lines). Ours was 480 —
near-identical, so our override very likely derived from a GAMMA copy. Shadowed under B0.

**Fix (done †).** xrRazom's copy is deleted, so Rebalance's applies. The pump-station status functor
is covered by `HOST_ONLY` and the `check_task` peer cut, as for B2.

**Verification.** Run the pump-station defense mission co-op; state replicates to the peer.

---

## B4 — Peer-side `alife():release` / `create` sweeps (from REVIEW re-scan)

**New blocker class, not in the original 4.** Re-scanning the 142 REVIEW items against the
CTD/join-break bar surfaced one genuine crash class the compat-note framing understated.

**Exemplar — `G.A.M.M.A. Snipers Remover`.** `grok_sniper_remover.script` registers
`actor_on_update` (`on_game_start`) — which fires on the **peer's** local actor too — and on a timer
iterates `db.OnlineStalkers`, matches NPCs by section (`"sniper"`), and calls
`alife():release(se)` on the server object. There is **no host guard**. On the peer,
`db.OnlineStalkers`/`db.storage` include **mirror NPCs** (local clones of host entities), so this
**releases a mirror's server object peer-side** — the exact destroy-cascade / server-object-release
path that has produced peer CTDs (cf. `rejoin-clientreceive-packet-corruption`). Confirmed live in
the file, unguarded.

**Why it's a class, not one mod.** Any GAMMA script that mutates alife server objects
(`alife():release` / `alife():create` / forced NPC teleport) from `actor_on_update` or
`actor_on_first_update` runs on both machines. The release side crashes; the create side duplicates.
REVIEW items in the same class (watch list, verify after the guard lands): `159- Extra level
transitions`, `Garbage Transition Point in Rostok CLOSER`, `Cypret's SafeSpawn`, `480- Squad Filler`,
`xcvb's Guards Spawner`.

**Fix — one structural guard, not per-mod patches.** Per the repo's "align with vanilla / fix the
model" principle, don't chase each mod. Gate peer-side alife server-object mutation once: on the peer,
script-initiated `alife():release`/`create` against host-owned or mirror objects must be suppressed
(host is authoritative; the outcome replicates). A Lua host predicate already exists
(`XrrNet():IsHost()` / `is_host`, used in `xrr_net_client.script`); the cleanest containment is at the
C++/bridge seam so it covers all callers, matching how mirror scheme-suppression is done. Snipers
Remover then needs no per-mod change — its release simply no-ops on the peer.

**Verification.** Peer runs a full session on a sniper-whitelisted level with Snipers Remover enabled;
no CTD, no mirror desync (host still removes the sniper, peer observes the removal via sync).

---

## Re-scan results (method + outcome)

Bar applied: **CTD or join-break only.** Full-module replacements the inventory already marked
"targets present/survives" were not re-litigated.

- **Promoted → blocker:** `G.A.M.M.A. Snipers Remover` (B4 exemplar) — verified peer-side unguarded
  `alife():release` on mirror server objects.
- **Examined → downgraded:** `Anomaly 1.5.2 fixes` (`task_functor.script` omits
  `spy_task_target_functor`). The inventory flagged a "nil-target" crash, but `xrr_patch_client:365`
  **assigns** `task_functor.spy_task_target_functor = function...` — it never reads an original, so a
  missing target can't nil-deref; our patch actually re-supplies the functor. Not a blocker.
- **Join-break check → none.** No REVIEW mod writes a `mod_system_*` / included-tree ltx into
  `pSettings` at runtime; ltx-writing mods (`3DSS`, `Laser Settings`) land at `$game_config$` outside
  the fingerprint. The config fingerprint stays viable for a matched install pair.

Net: the original 4 candidates minus Soulslike = **3 shadow blockers**, plus **1 promoted crash
class (B4)** and **1 deployment blocker (B0)** = **5 MVP blockers**.

---

## Deferred — Soulslike Gamemode (out of MVP)

`338- Soulslike Gamemode - Jabbers` replaces actor death/respawn with **per-client scripted
scenarios** (`soulslike.script`: `actor_on_before_death` interception, save/`load_state`) plus mass
world spawns (`soulslike_scenarios.script`: bulk `alife_create`, patches
`treasure_manager.box_in_same_map`). This is not a rebase — it is a second, client-local authority
over death/respawn and world state, fundamentally at odds with host-authoritative death/respawn.
Supporting it is a design effort, not a compat fix.

**MVP action:** disable it in the synced GAMMA profile (and cover it with the config fingerprint so a
peer that left it enabled can't join). Revisit post-MVP as its own design task.

---

## Execution order

1. **B0** — MO2 mod packaging + top-priority load order; add a GAMMA deploy target to `build.ps1`.
   Gate: Host/Join buttons visible in-menu under GAMMA.
2. **B1** — rebase `ui_main_menu.script` onto MCM's copy. Gate: Host/Join + MCM button both work;
   fingerprint-reject surfaces.
3. **B2 / B3** — resolved by deleting xrRazom's two copies (close the B2 serialize/id-space sub-risks).
4. **B4** — host-only guard on peer-side alife server-object mutation. Gate: peer survives a session
   with Snipers Remover enabled.
5. Disable Soulslike in the synced profile; confirm fingerprint parity across the install pair.

Each step is gated by its own verification — none is "done" until tested in-game (repo commit
discipline: no commits before in-game verification).
