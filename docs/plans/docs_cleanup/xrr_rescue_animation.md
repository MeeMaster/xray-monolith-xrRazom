# Ledger: docs/designs/features/xrr_rescue_animation.md

Package P, cluster 3. Target `docs/guides/player_sync.md`, "Decisions that stand" (why-nots only).
`W` = `src/xrGame/xrRazom/sync/xrr_wounded.cpp`.

## 1. Verdict

**SUPERSEDED → `guides/player_sync.md` (Decisions).** Its mechanism (the `dinamit_0` / `dinamit_1`
stance pair) is gone: `git grep dinamit` over `src/xrGame/xrRazom` and `xrRazom/gamedata/scripts`
returns nothing. `xrr_rescue_first_person.md` replaced the clip with `xrr_leer_rescue_3rd` (one clip,
every stance) and the look-live / crouch-toggles lock with the talking-gate lock; the loot gesture
replaced the `dinamit_0` mutant-skinning gesture it cites (`xrr_callbacks.script` no longer has it).
What still stands from it is built and described in the first-person ledger: the hold-edge gesture on
`PEER_ANIM`, the `0x08` cancel sender (`xrr_player_send_anim_cancel`, `net/xrr_rpc_player_sync.cpp`),
the single teardown path, the own-body seam `xrr_wounded_full_body_clip`, and the `CanMove` lock.

## 2. Facts to fold

None as mechanism (covered by the first-person ledger). Facts checked while reading, for the writer:
- `PEER_ANIM` full-body gestures are held for `duration + 200 ms` (`CXrrPeerAvatar::play_use_anim`,
  `m_xrr_full_body_end_ms`), and the `0x08` cancel drops the prop, the torso overlay and the full-body
  override (`play_use_anim`). **[in-guide: Gestures]** (flags list has `0x08` cancel); the 200 ms tail is
  **[missing]** — one clause, it explains why a completed rescue's kneel covers the revive moment.
- `CActor::xrr_full_body_motion()` (the `PEER_ANIM` path) is checked ahead of
  `xrr_wounded_full_body_clip` in `CActor::g_SetAnimation`, so the two never stack on one visual.
  **[missing]** (one line, shared with the wounded ledger's crawl fact).
- Vanilla NPC helping/looting all route through `dinamit_1` under a hardcoded `move.crouch` state
  (`state_mgr_animation_list.script`, `state_lib.script` in the base game). Reference only; not folded.

## 3. Decisions worth keeping (the why-nots)

All **[missing]** from the guide's Decisions:
- **A one-clip gesture gets no sequencer.** The NPC `cr_medical_*` draw/hide bookends exist because an
  AI enters from arbitrary states; a player gesture of fixed length is one clip on the deadline-driven
  full-body channel. Rebuilding `state_mgr`'s sequencing for it is a hand-rolled engine substitute.
  (The loot gesture *does* phase a clip family — the standing rule is "one clip: none; a clip family:
  the handoff runs on the machine that renders it", see the loot-gesture ledger.)
- **One owner of "a hold is running": `s_hold_was_valid`** (`W`), no second deadline guarding it. A
  stuck lock is the worst failure this feature can have, and a second owner is how you get one. Every
  exit goes through `stop_rescue_gesture` / `end_hold` / `forget_hold`; key-up only clears `s_key_held`.
- **The hold lock reuses vanilla's conversation pin:** `CActor::CanMove()` (what `IsTalking()` uses),
  not a new movement gate.
- **Reversed later, say so:** this design kept mouse-look live (look away = cancel) and crouch toggling;
  `xrr_rescue_first_person.md` D1/D3 reversed both (hold kept by distance; look and actor keys locked).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| §5 "whether `dinamit_1` resolves is unverified" | **closed**: the clip is no longer used | — | drop |
| §4b remote copy rides `duration + 200 ms` after the local hold ends | yes, by design | — | guide fact (§2 above) |

## 5. Contradictions (prefix PW)

- **PW9 clip.** Doc §2/§4: `dinamit_0` standing / `dinamit_1` crouched, latched in `s_gesture_clip`;
  `xrr_callbacks.script:69` ships `dinamit_0` for mutant skinning. Code: constant `XRR_RESCUE_CLIP =
  "xrr_leer_rescue_3rd"` (`W`), no `s_gesture_clip`, no `dinamit` anywhere. Settled: code (the doc's own
  header marks it superseded in part).
- **PW10 lock scope.** Doc §4c: "Mouse-look stays live", "Crouch still toggles", only `CanMove`. Code:
  `xrr_wounded_rescue_locks_input` also gates `CActor::IR_OnKeyboardPress`, `IR_OnKeyboardHold`,
  `IR_OnMouseMove`, `IR_OnMouseWheel` (`ActorInput.cpp`). Settled: code.
- **PW11 prop.** Doc §3.2: the avatar holds the spent medkit section. Code: `XRR_RESCUE_PROP =
  "xrr_rescue_injector"` (`W`). Settled: code.
- **PW12 local body (internal).** Doc §3.3: "No local-side work … the rescuer's own body is never drawn";
  §4b reverses it. Settled: code (`xrr_wounded_full_body_clip` returns the rescue clip for `g_actor`
  while `s_hold_was_valid`).

## 6. In-game test status (verbatim-ish)

- §5: "Confirm on the first host+peer run by rescuing once standing and once crouched" — moot (clip
  replaced). No question for the user from this source.

## 7. Drop list

- §1 vanilla `state_mgr` survey (clip tables, line numbers in base scripts).
- §2 stance rationale, §3 plumbing with line anchors, §4 change sketch, §4a/§4b/§4c dated deltas (the
  surviving decisions are in §3 above), §5 verification item.
- Function names that no longer exist: `rpc_peer_anim_item`, `rpc_peer_anim_cancel`,
  `rescue_gesture_clip`, `xrr_wounded_crawl_clip`, `s_gesture_clip`.

## 8. Code findings

(a) Wrong code comments: none found from this source.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/plans/xrr_loot_gesture.md` §3 cites "`docs/designs/features/xrr_rescue_animation.md` §2" — the
  source is folded in this package; repoint at phase 3 (the loot plan itself is folded too).
- `docs/designs/features/xrr_rescue_first_person.md` header links this doc (folded too).
- `docs/journeys/xrr_wounded_rescue_impl_results.md` §3.4 "Rescuer animation … No special anim shipped"
  — stale (out of scope doc).
