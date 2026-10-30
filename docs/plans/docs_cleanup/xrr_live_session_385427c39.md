# Ledger: docs/audits/xrr_live_session_385427c39.md

Package C (routing only; different topic from the C guide). Findings of the first live session after the
shared-id refactor (build `385427c39`, 2026-08-03). Paths relative to `src/xrGame/xrRazom/` unless engine.
Live log checked for recurrence: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`, mtime
2026-10-30 10:43 (one local install, a co-op session with avatar `kulya`).

## 1. Verdict

**HISTORY → delete.** All six §6 fixes landed, and four of them have since been superseded by the
connect-spawn/rows model and wave 6. Code no longer contains the machinery they patched
(`xrr_handle_static_live_set`, `STATIC_LIVE_SET`, the ADOPT-OVER-RELEASED census,
`xrr_world_items.cpp`, `xrr_schedule_npc_snapshot`, `note_snapshot_expected`, `TRADE_OPEN_DELAY_MS`,
`STOCK_RECONCILE_COOLDOWN_MS`, `xrr_tick_restock_diffs`). Two items are still live:
- one engine guard that survived (§2), which belongs in an engine doc as a proposal;
- one cosmetic defect from §5, which becomes a new `code_issues` row (§7).

Nothing goes to `code_architecture.md`.

## 2. Facts to fold

- **`CObjectList::net_Unregister` clears `map_NETID[id]` only if the slot still holds `O`**
  (`xrEngine/xr_object_list.cpp`, `CObjectList::net_Unregister`, xrRazom comment). Fix 1b. The id can
  be re-issued while the old object's destroy is still queued. Without the guard, the old object's
  unregister would null the new object's slot, and `net_Find` could never reach it again. In vanilla the
  guard is a no-op. **Not in any guide or engine doc** (grep for `map_NETID` / `net_Unregister` in
  `docs/engine` and `docs/guides`: nothing). Proposal: one line in `docs/engine/alife-objects-ids.md`
  (release and destroy), owned by package E, which is closed.
- **Trader stock solicit is a 5 s TTL, not a latch** (`sync/xrr_trade_sync.cpp`, `TRADER_SYNC_TTL_MS`,
  `s_synced_traders`, `xrr_trade_is_synced`). From the §8 retest. **Already in
  `guides/world_sync_objects.md`** (container/trader TTL paragraph). Nothing to route.
- **A peer's trade window opens from the frame poll, with no readiness gate**
  (`sync/xrr_trade_sync.cpp`, `xrr_schedule_trade_open` / `xrr_tick_trade_open`). Items still landing
  fill the open window through the arrival refresh. This supersedes fix 2b's readiness gate with its
  2 s cap. **Already in `guides/world_sync_objects.md`** (the trade waits for `CONTAINER_READY`, then
  opens the pending trade next frame).
- **An NPC mirror's weapon is never minted locally** (`mirror/xrr_mirror_weapon.cpp`,
  `MirrorRegistry::spawn_weapon_entity`). Only an avatar's machine-local bolt is minted. For an NPC it
  logs "mirror weapon NOT minted … empty-handed until the host's item lands". This structurally closes
  the fallback-mint class behind finding 3 / fix 3. **Absent from `guides/npc_mirror_sync.md`**
  (grep `NOT minted|spawn_weapon_entity`: nothing). Proposal: one line there, since the package is closed.

## 3. Decisions worth keeping

- **A stale forward-reference in a comment is worse than no comment.** §4 method note: the comment
  "Stage 6 … takes this class with it" ended an investigation at the wrong place. CLAUDE.md's global
  comment rule already covers this ("no dev-process labels", "never write session chronology"). Nothing
  new to keep.

## 4. Open items

| Item | Code / log confirms open? | Home |
|---|---|---|
| §1 adopt-over-released CTD (`Process_update` size mismatch) | **superseded**: the static-live-set release path and `xrr_adopt_host_id`'s ghost window were replaced by connect-spawn rows. The engine guard (§2) remains as insurance | drop |
| §2 stalker-class trader stock drift (2a register-all, 2b readiness gate, TTL) | **superseded**: restock reaches peers through creation rows and facts (`net/xrr_rpc_npc_trade.cpp`: "The reply follows the restock's own rows and facts on the wire"). Only the TTL survives, and it is documented | drop |
| §3 runtime-mirrored NPCs had no inventory snapshot (weapon fallback, `possess move … not a live inventory item`) | **superseded**: mirrors come online from rows with their children (`sync/xrr_online_bulk.h` `xrr_creature_rides_rows`), and NPC weapons are never minted (§2). `xrr_possession.cpp`'s move now returns `InFlight` ("online with no object yet … deferred") before the `!` refusal. 0 hits in today's log | drop |
| §4 "stage 6's class" comment | **gone** (`xrr_world_items.cpp` deleted; no "stage 6" in `src/`) | drop |
| §5.1 `possess materialize … owned by the loaded world` | still in code (`xrr_materialize_avatar_inventory`). Today's log shows "0 not materialised". **Already in `guides/item_sync.md`** (materialise step and Known gaps "No host-side alias table") | drop |
| §5.2 `CInventory::Drop item not found in ruck` ×34 | symptom of §2's churn; 0 in today's log | drop |
| §5.3 `Can't find sound 'xrr_avatar\die0..3'` | **live**: 4 hits at 10:39:58 in today's log. Mechanism: `CActor::Load` (`Actor.cpp`) builds `sndDie[0..3]` from `cName()` + `"\\die0".."\\die3"`, so the `[xrr_avatar]` section looks for `sounds\xrr_avatar\die*.ogg`. `xrRazom/gamedata/sounds/` ships only `xrr_rescue/` | **`code_issues_to_revalidate.md` row (§7)**; known gap for `guides/player_sync.md` (avatar) as a proposal |
| §5.4 `player_hud::StopScriptAnim() invalid script_anim_part 255` | still prints (1 hit today). The only xrRazom caller (`sync/xrr_wounded_view.cpp`) guards on `script_anim_part != u8(-1)`. The unguarded caller is the Lua binding `StopHudMotion` (`level_script.cpp`), used by vanilla and mod scripts. Upstream noise, not xrRazom | drop |
| §5.5 `alife():object(id) ! invalid id specified` ×67 | 0 in today's log | drop |
| §5.6–5.8 one-off host errors, `treasure_manager` config warning | not re-checkable; the last is vanilla config | drop |

## 5. Contradictions

- **C3-19** §6/§8: fix 2b is a "readiness gate on `xrr_tick_trade_open` (2 s hard cap)". The code has no
  gate and opens from the frame poll; the arrival refresh fills late items. The doc is stale, and the
  code reflects a later redesign.
- **C3-20** §6 fix 3: `xrr_schedule_npc_snapshot` / `MirrorRegistry::note_snapshot_expected` / the 3→5 s
  expect window. None of these exist. Rows and the no-mint rule replaced them.
- **C3-21** §1 "decided fix — drain" (`ProcessGameEvents` at the end of `xrr_handle_static_live_set`).
  The handler is gone, and no xrRazom code calls `ProcessGameEvents`. Superseded.

## 6. Code comments

- `xrEngine/xr_object_list.cpp`, `CObjectList::net_Unregister`: the 6-line xrRazom comment names
  "adopt-over-released", a detector that no longer exists. The mechanism it describes (an id re-issued
  while the old destroy is queued) is still the right reason. It could shrink to 2 lines without the
  dead label. Low.

## 7. Suspected code defects

| Issue | Where | Status | Found by |
|---|---|---|---|
| The peer avatar's death sounds are missing: `CActor::Load` loads `sndDie[0..3]` as `<section>\die0..3`, so `[xrr_avatar]` asks for `sounds\xrr_avatar\die0..3`, which xrRazom does not ship. Each load logs four `! Can't find sound`, and the avatar dies silently | `Actor.cpp` `CActor::Load`; `xrRazom/gamedata/sounds/` | confirmed in the 2026-10-30 log (4 lines), cosmetic. Fix: ship or alias the four files, or point the avatar's die sounds at `actor\die*` | C |

## 8. Questions for the user

1. Avatar death sound: should a dying peer avatar play the vanilla actor death sounds (alias
   `xrr_avatar\die*` to `actor\die*`), or stay silent on purpose? The code can't tell which is intended.
