# Ledger: docs/designs/peer-authority/xrr_parts_ownership.md

Package I, target `docs/guides/item_sync.md` (§What an item carries → Parts). `IIS` =
`src/xrGame/xrRazom/net/xrr_item_intent_send.cpp`.

## 1. Verdict

**FOLD → `guides/item_sync.md` §Parts** (confirmed; close to ABSORBED). The model (evaluation follows
ownership, mint on look, peer gate, `se_save_var` as the one runtime seam) is built and the guide states its
core. Two parts of the design are superseded: the container snapshot it hooks (`xrr_send_container_snapshot`
/ `XRR_SNAP_SOLICITED`, `xrr_reconcile_set`) is gone — the mint now runs in `xrr_send_container_ready` —
and its "drain drops live-NPC and world-parented items" routing was widened (trader stock, companion
inventory and ground items are voiced now). What the guide lacks is the runtime voice: the `se_save_var`
wrap, the classifier and the drain's routing per role. That is shared machinery for every se_data write,
not only parts, so it may sit one level up (the "Lua item data" subsection), with Parts pointing at it.

## 2. Facts to fold

- **Peer gate:** `xrr_patch_client.script` `apply()` captures `item_parts.evaluate_parts` (inside `apply`,
  not at file scope) and replaces it: the original runs only when `obj:parent():id() == AC_ID`.
  **[in-guide: Parts]**; capture-inside-`apply` (Momopate's Anti Savecum / Loot Stabilizer replace
  `evaluate_parts` at file scope) **[missing]**.
- **Mint on look** (`xrr_mint_parts_on_look`, `sync/xrr_item_se_data.cpp`), called from
  `xrr_send_container_ready` (`sync/xrr_container_sync.cpp`) for every item of an online box (`m_items`), a
  corpse (`m_all`) or a trader (`m_ruck`, the trade stock). An offline box is not minted: its children
  already carry their blobs. The mint requires an active session, a live `CInventoryItem` (evaluate reads
  `obj:condition()` first), a parent that is not a peer avatar, `xrr_se_data_ready()`, and no `parts` key
  yet; it calls Lua `xrr_evaluate_parts_for_capture` (`xrr_patch_workshop.script`) and logs `[parts] minted
  on look id=… con=…`. **[in-guide: Parts]** for box/corpse/trader and the avatar skip; the offline-box rule,
  the gates and the log line **[missing]**.
- **The runtime voice for every `se_save_var` write** (parts and any other se var):
  - `xrr_patch_se_store.script` wraps `_G.se_save_var` on both roles (`XrrIsHosted() or XrrIsConnected()`,
    numeric ids only) → `XrrWorld():MarkSeObjectDirty(id)`.
  - `xrr_mark_se_object_dirty` (`sync/xrr_world_seed.cpp`) drops it during a remote apply
    (`xrr_se_apply_in_progress`), and outside a session; a `CSE_ALifeItem` → `xrr_enqueue_parts_resync`; a
    world fixture on the host → the fixture channel (`s_se_dirty`).
  - `xrr_enqueue_parts_resync` (`IIS`) coalesces: ready 100 ms later, re-armed per write, and remembers
    whether the peer-chain window was open (`in_window`).
  - `xrr_tick_pending_parts_resync` (`IIS`): host → `xrr_broadcast_item_state(id, INV_F_SE_DATA)` when
    `host_voices_item` (own item, container-held, companion-held, NPC ruck / trader stock) or the item rides
    the world channel (ground item, `xrr_item_rides_world_channel`); peer → `MUTATE(SE_DATA)` for its own
    actor's item, or `CONTAINER_MUTATE(SE_DATA)` for a container-held item when the write was in the window.
  **[missing]** (the guide mentions `in_window` under container-held writes only).
- `set_parts_con` routes through `se_save_var`, so the WPO verbs need no voice of their own
  (`xrr_patch_wpo.script`: "the host broadcasts set_parts_con's se_data write as ITEM_STATE on its own").
  **[missing]** (one line; the WPO verbs themselves are `peer_world_actions.md`'s).
- **Silent apply:** `xrr_own_item_to_voice` and `xrr_peer_container_mutate_parent` (`IIS`) return nothing
  while `xrr_verb_applying()`. **[in-guide: Parts]**.

## 3. Decisions worth keeping

- **No peer-side fallback mint.** "Mint locally if the table is missing" fixes only the nil-table CTD and makes
  the peer improvise host state; a host item without a table is a delivery bug to fix at the channel.
- **Roll on look, never at capture** (already in the guide): a capture also serves fixtures (non-items raise
  `GetCondition`) and runs while `death_manager` is still writing loot condition — WPO's first roll is
  permanent, so freshly killed stalkers dropped pristine weapons.
- **One runtime seam**: the old `set_parts_con` wrap in the workshop patch and `XrrPlayers():ResyncItemParts`
  were deleted (grep: neither exists).
- **Host MCM is authoritative for WPO rolls** — rolls happen on the host for host items.
- **ITEM_STATE se apply is additive**, not replace: a host-side key delete does not propagate there. Parts
  are never deleted while an item lives. (The m_data rider is the exception: its complete set deletes.)

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Ground items have no look seam: a world-dropped parts-bearing weapon is rolled by nobody; agreed fix (let the peer's gate accept world-parented items) held until a death-drop mod is in use | yes: the peer gate is `parent == AC_ID` only | — | guide known gaps |
| Unsolicited push into a box a peer already has open carries no table for a newly arrived item | likely still true (mint only in `xrr_send_container_ready`); not traced through the item-fact path | — | guide known gaps, `†`-worded |
| ~8 `ItemState mask=0x200 -> refused` at join (mints for corpse contents the peer has not built) | not re-checked | accepted, benign | guide §Logs "warning signs" (it already says refused lines in the first seconds are expected) |
| "The host's container, companion and NPC-ruck branches do not check `xrr_verb_applying()`" | moot: `xrr_verb_applying` is set only inside the peer's `xrr_move_item` (`sync/xrr_possession.h`), never on the host | — | drop |
| Gates never run: 1 (same numbers both sides), 3 (take preserves the table), peer outfit re-roll → host MUTATE, 5 (workshop repair), 7 (solo) | — | not run | ask user |

## 5. Contradictions

- **ID12 drain routing.** Doc §2 table / §4: host drain drops live-NPC-held and world-parented items; "trader
  stock re-rolls don't propagate". Code: `host_voices_item` includes `xrr_npc_ruck_item` (trader stock and a
  live NPC's carried loot) and `xrr_companion_held_item`; ground items go out through
  `xrr_item_rides_world_channel`. Settled by code; the "trader re-rolls don't propagate" non-goal is closed.
- **ID13 delivery channel.** Doc §3 change 1: mint from the solicited `xrr_send_container_snapshot`; the
  "delivery correction" fixes `xrr_reconcile_set`'s kept arms. Code: neither function exists; the mint runs in
  `xrr_send_container_ready`, and items reach the peer as item facts (`world_sync_objects.md`). Settled by
  code; the correction is history.
- **ID14 status.** Doc header: implemented, "kept-item delivery fix not yet verified"; doc §6: "merged and
  verified over four GAMMA runs". README: implemented †. The delivery fix it names is superseded (ID13).
  Settled by code; † question → user.

## 6. In-game test status

- README row: `implemented †`.
- Doc §6: verified over four GAMMA runs (CTD gone, loot condition randomised, no drift over 14 transfers and 6
  takes); listed gates never run.
- Memory: none records a parts run separately.
- Question for the user: drop the `†` on the strength of the four GAMMA runs, keeping the never-run gates as
  open items? Has a host workshop repair / peer outfit re-roll been checked since?

## 7. Drop list

- Status header, the impl-prompt pointer, related-doc links (two are deleted or HISTORY), §1 defect labels
  (D-CTD, D1–D3), the two "Correction" blocks (history), the §3 change list with line numbers, §5 gates.

## 8. Code findings

(a) Wrong code comments: none found. (`xrr_patch_workshop.script`'s "Engine-called on the host serving a
peer's LOOK" matches `xrr_mint_parts_on_look`.)

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` §Parts links this design (goes with the delete).
