# Ledger: docs/designs/peer-authority/xrr_peer_item_take_seam.md

Package I, target `docs/guides/item_sync.md` ("Takes"). `PO` = `src/xrGame/xrRazom/sync/xrr_possession.cpp`;
`PS` = `src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp`; `NS` = `xrRazom/gamedata/scripts/xrr_net_server.script`;
`GS` = `xrRazom/gamedata/scripts/xrr_patch_game_setup.script`.

## 1. Verdict

**ABSORBED → `guides/item_sync.md`** (proposed FOLD), with small additions. The guide's "Takes" section
states the seam order, the handler list, the "never replay `actor_on_item_take`" rule and the
synchronous-write rule correctly. The mod-author contract (may / must not, the binder-table rule, the
eager bake setters, the drop seam) is already in `modding_guide.md` §4.6. What the guide lacks: the
pickup handler's refusal checks, the drop seam's existence, the eager bake as a mechanism (one
paragraph + pointer), and the host's free-standing voicing that came with it.

## 2. Facts to fold

### The seam (`xrr_peer_take_item`, `PO`)
- Order: resolve the live item (`net_Find`); `before = from_item(itm, false)`; Lua
  `xrr_host_on_peer_item_take(avatar_id, item_id)` (`NS`, fans out `SendScriptCallback`); if the item
  is not `getDestroy()`, `after` + `xrr_inv_fields_diff` → `xrr_broadcast_item_state(id, mask)`; then
  `xrr_transfer_item(…, refresh = mask ? &after : nullptr)`. **[in-guide: Takes]** steps 1–5.
- A missing Lua entry logs `take: xrr_host_on_peer_item_take missing — … taken with no take callback`
  and the transfer still runs. **[missing]** (log line).
- No live item on the host → no seam, but the transfer is still attempted (`xrr_transfer_item` with no
  refresh). **[guide-wrong: "Without one, there is no seam and no take."]** — code: `if (itm) {…}` wraps
  only the seam; `xrr_transfer_item` runs regardless. (The ground handler only calls it when
  `m_bOnline || live`, so "no take" is true there for an offline CSE; a container take with an
  online-CSE-but-no-CObject item gets a take without a seam.) Write: "Without one there is no seam;
  the take itself still runs."
- `xrr_inv_fields_diff` (`PO`): condition, count, ammo elapsed, addon state *or scope index* →
  `ADDON_STATE`, remaining uses, upgrades, ammo type, launcher grenades, and `SE_DATA` only when both
  blobs are non-empty (never here: captured without blob). No `ATTACHED` (a torch toggle would fight
  `PLAYER_EQUIPPED`). **[missing]** (the helper is named in the guide; its field list is not; one line
  is enough).
- Callers: the ground pickup (`xrr_handle_player_item_pickup`, `PS`) and the container take
  (`xrr_apply_container_take`, `sync/xrr_container_intent.cpp`). Trade is not a take. **[in-guide: ops
  table]** for TAKE/TAKE_GROUND; "trade is not a take" **[missing]**.

### Ground pickup refusals (`xrr_handle_player_item_pickup`, `PS`) — **[missing]**
- id names nothing on the host (a-life registry, then `xrr_server_entity` for unregistered fake
  missiles) → `pickup: id … names nothing here — refused`;
- already parented → contended, silent (`xrr_note_possession_contended`; the winner's move converges the
  loser);
- not a `CSE_ALifeItem` or another section → `id collision, ignored`;
- more than 16 m from the peer's pickup point (live position, else `o_Position`) → `id collision,
  ignored` (a bootstrap loadout can match id+section by accident);
- no avatar, or neither `m_bOnline` nor a live object → `not transferable … REFUSED, nothing moved
  anywhere`.
  These belong in "Takes" (one list) and two of the log lines in "Logs and debugging".

### Drop seam — **[missing]** in item_sync
- `raise_peer_item_drop` (`PS`) → Lua `xrr_host_on_peer_item_drop` (`NS`): fires **after** the transfer,
  with the item on the ground; `avatar_id` 65535 when the dropper has no avatar. Consumer:
  `xrr_patch_release_item_manager.script`. The guide's "Drops" section should name it; contract is
  `modding_guide.md` §4.6.

### Eager bake (host) — **[missing]** in item_sync (contract **[in: modding_guide §4.6]**)
- `XrrAlife():SetItemCondition(id, c)` (clamped 0..1) / `SetAmmoCount(id, n)` (`net/xrr_net_script.cpp`,
  `host_bake_item`): refused on a peer in session; snapshot the CSE, change the one field,
  `xrr_apply_item_refresh` onto CSE and live object; a live item also `ITEM_STATE`.
- `GS` host arm (only `XrrWillHost()` and not a client): wraps `game_setup.try_spawn_world_item` to
  `bake_pending` after each spawn, and runs it once on `actor_on_first_update`. `bake()` writes
  `bind_item.item_condition` / `item_uses` and `item_device.dev_condition` beside the entity (the
  binder-table authority, `engine/alife-objects-ids.md#items`). Baked entries leave `world_itm_num`, so
  the mod's own take takes its normal branch. The peer-take arm releases the spot, reseeds
  (`try_spawn_world_item`), bakes a still-pending roll, removes the marker, logs
  `[xrRazom][world-loot] peer avatar … took …`. File-locals reached by
  `configs/unlocalizers/unlocalizer_xrr_game_setup.ltx` (also `[bind_item]`, `[item_device]`); the
  patch skips itself with a log line when they are not unlocalized.
  Guide: one paragraph under "Takes" ("Rolls the mod parks until pickup") naming `GS` and pointing to
  modding_guide §4.6; it is the worked example of "write a roll synchronously".

### Host voicing of free-standing items — **[missing]** in item_sync
- `xrr_own_item_to_voice` on the host also admits a live free-standing item (`xrr_host_free_standing_item`,
  `net/xrr_item_intent_send.cpp`), because `bind_item`'s first-update restore writes ground items after
  peers already received the spawn. Belongs in `world_sync_objects.md` "Item facts" (`host_voices_item`
  says "items the host owns"); item_sync needs no copy. → §9.

## 3. Decisions worth keeping

- **Never replay `actor_on_item_take` on the host** (in the guide). The why the guide gives is enough;
  add one clause: handlers cannot be told apart by registration, so a filtered replay is impossible,
  and the identity swap gives an animation / HUD line / input lock no avatar target.
- **The seam fires before the transfer**, so a handler's bake rides the move (`ITEM_STATE` then
  `ITEM_MOVE` on the same reliable stream). In the guide implicitly; keep.
- **No rollback if the transfer refuses** after the seam: the spot is released, the item stays with its
  baked state; harmless and logged. **[missing]** (one line).
- **Rejected:** shipping `world_itm_*` to peers (per-mod wire for one mod's tables); per-mod `parent_id`
  polling (rf_packages and radio moved onto the seam; NTA's Baba Yaga read stays, it is inside a
  periodic task functor, `xrr_patch_nta.script install_baba_yaga`).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Agroprom quest case (`main_story_1_quest_case`): the bloodsucker squad never spawns when a peer takes it (itms_manager's story case, squad creation stubbed on peers) | yes: no adapter on the seam (grep `quest_case` hits only the `xrr_patch_quests` party-count branch) | doc §8 | `item_sync.md` known gaps or a quest note |
| Ammo / multi-use take gates; artefact surviving an emission (`xrr_patch_anomalies`); DAO artefact (`xrr_patch_drx_da`) | — | not verified in-game (doc §8) | ask user; else `†` on those adapters |
| Container-take with an online CSE but no CObject: take without the seam | yes, by code shape (`xrr_peer_take_item` transfers without seam) | — | known gaps, low (handlers expect `level.object_by_id`) |

## 5. Contradictions (prefix VB)

- **VB6 free-standing voicing.** Doc §4.5 lists "widen `xrr_own_item_to_voice` to free-standing items on
  the host" as a rejected alternative; doc §4.4 and the code (`xrr_host_free_standing_item`) adopted it.
  Settled by code.
- **VB7 seam location.** Doc §4.2: the seam is in the pickup handler (`PS`). Code: moved into
  `xrr_peer_take_item` (`PO`), shared with the container take (doc §5 says so). Guide right. Settled.
- **VB8 "no live object, no take".** Guide "Takes" step 1 says no take without a live item; code
  still transfers (see §2). Settled by code; guide wording to fix.
- **VB9 drop follow-up.** Doc §5: "`actor_on_item_drop` for peers (release_item_manager never marks a
  peer's litter)" open. Code: `xrr_on_peer_item_drop` exists and `xrr_patch_release_item_manager`
  registers it. Settled (built).

## 6. In-game test status

- README row: `implemented †`.
- Doc §8: "Merged and GAMMA-verified: the roll holds across the binder restore and peer tooltips show
  it; a fate-task PDA taken out of a corpse clears the RF target on both machines." Not verified: ammo
  and multi-use gates, an artefact surviving an emission, any DAO artefact case; the reseed is not
  visible in the log.
- No memory note records a run.
- **Questions for the user:** given §8's verified list, can the guide's "Takes" section drop the `†`
  (README's `†` predates §8)? Has a peer taken a zone artefact or DAO artefact and kept it through an
  emission / DAO cleanup? Has the peer drop seam (release_item_manager litter) been seen working?

## 7. Drop list

- Status header, branch/commit refs, all line-number anchors, §1 mechanism walk (now in the guide in
  short), the GAMMA handler survey table (cited by the guide as "the design's §3" — that link goes
  with the source; keep only the one-sentence conclusion), §4.3 code listing (the file is the source),
  §6 gate list, §7 file table, the 2026-09-08 three-run narrative of the authority chain (the chain
  itself is in `engine/alife-objects-ids.md#items`).

## 8. Code findings

(a) Wrong code comments: none found (`xrr_peer_take_item`, `NS` contract comment, `GS` header and
`host_bake_item` comments match).

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` "Takes": "a survey of GAMMA's is in the design's §3" and the design link
  at the end — dangling after the delete; replace with the one-line conclusion (§3 above).
- `docs/guides/world_sync_objects.md` "Item facts" (W1): `host_voices_item` "covers items the host owns"
  — should say that on the host this includes live free-standing items (`xrr_host_free_standing_item`),
  because of `bind_item`'s first-update restore.
- `docs/guides/modding_guide.md` §4.6 (M): agrees with the code (fires only for a live item, bake rules,
  setters, drop seam).
