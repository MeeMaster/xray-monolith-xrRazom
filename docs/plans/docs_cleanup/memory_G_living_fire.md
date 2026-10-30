# Memory proposal: project-living-fire-peer-shot-and-explosions.md

Package G. Source checked: `xrr_living_fire_fixes.md` ledger (this folder). The design doc is deleted at
close-out, so the note repoints to `docs/gamma/mods/new_tasks_itheon.md` and the fix-3 guide home.

## The four review findings, against current code

| # | Finding (PR 88 body) | Now | Anchor |
|---|---|---|---|
| 1 | A runtime explosive detonating far from a peer parks its replay 600 frames against the offline copy, then logs a drop | **still open** → `code_issues_to_revalidate.md` CI-G-1 | `sync/xrr_destroyable_sync.cpp` `xrr_handle_explosive_explode` |
| 2 | The news share scope covers all of `check_task`, so a tip from functors/condlists peers also run shows twice | **likely moot**: the peer `check_task` cut nulls the status functor and (non-local) condlists on the peer; residual untraced | `xrr_patch_quests.script` `CGeneralTask:check_task` |
| 3 | A peer runs the rest of the mod's death effects; `destroy_with_explosion`'s release is refused with a line | **by design**: one `[srm] refused host-owned` `printf` per death. Close as accepted | `xrr_patch_client.script` `safe_release_manager.release` |
| 4 | Script `explode` on a peer returns silently | **still open** → CI-G-2 (low) | `src/xrGame/script_game_object2.cpp` `CScriptGameObject::explode` |

Other "Open" items in the note body: host exit crash — unchanged; `ITEM_STATE` before `ITEM_SPAWN` —
probably gone (creation rows + `merge_into_parked`), unverified; stale saved explosives — now ride the
cut, display unchecked; G14 — reshaped (no seed); stale-tombstone follow-up — moot.

## Proposed new text

```markdown
---
name: project-living-fire-peer-shot-and-explosions
description: "New Tasks' Living Fire: PR 88 merged 2026-10-02 (proto 116), all five fixes in the tree; open: two explosive review findings (code_issues CI-G-1/2), untested gates, an unanalysed exit crash"
metadata:
  node_type: memory
  type: project
---

GAMMA `403- New Tasks - iTheon`, The Living Fire. Merged as PR 88 (2026-10-02, proto 116). Mechanism:
`docs/gamma/mods/new_tasks_itheon.md` (the patch), `engine/actor-avatar-npc.md` (info forwarding,
invulnerability on relayed hits), `world_sync_objects.md` (unsaved zones ride the cut), and
<fix-3 guide home> (runtime explosives).

Tested in-game (GAMMA, host + 1 peer): G1, G2, G4, G6, G7, G9, G15, plus a review-fix run.
D1 stands: the revenge is a real death for a peer too.

Open:
- Gates never run: G2b (soulslike), G5, G8 (joiner gets the ring), G10–G13 (barrels, mines, dropped
  explosives), G12 (solo), G14 (ring re-spawned on the host's return to the level; no cut on a
  cross-level transition, the ring leaves as a creation row).
- Review findings 1 and 4 → `docs/plans/code_issues_to_revalidate.md` (offline runtime explosive
  parks 600 frames then logs a drop; peer `explode` refusal is silent). Finding 2 (share scope over
  `check_task`) likely moot after the peer check_task cut — confirm. Finding 3 is by design.
- Host exit crash 2026-10-02 (`Feel::Touch::~Touch` ← `~CCustomDetector` ← `OnGameEnd`), dump in
  `xrr-logs\2026-10-02_living-fire-gates_gamma`, unanalysed, did not recur.
- Saved runtime explosives reach a joiner through the cut; whether they show as loose grenade models
  is unchecked.

Related: [[project-perk-based-artefacts-investigation]].
```

Dropped from the old text: the commit range, the per-run narrative, the pose/news/weather
implementation detail (each is in its guide), the seed wording, the tombstone follow-up, the
`ITEM_STATE` ordering line (unless the user wants it kept as "unverified gone"), and
`[[gotcha-worktree-build-needs-local-config-and-submodule]]` (unrelated to this work's open items).
