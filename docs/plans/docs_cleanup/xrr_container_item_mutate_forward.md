# Ledger: docs/designs/peer-authority/xrr_container_item_mutate_forward.md

Package I, target `docs/guides/item_sync.md` ("Container-held writes: the chain window"). `IS` =
`src/xrGame/xrRazom/net/xrr_item_intent_send.cpp`; `CI` = `src/xrGame/xrRazom/sync/xrr_container_intent.cpp`;
`NT` = `src/xrGame/xrRazom/net/xrr_rpc_npc_trade.cpp`; `WS` = `xrRazom/gamedata/scripts/xrr_patch_workshop.script`.

## 1. Verdict

**ABSORBED → `guides/item_sync.md`** (proposed FOLD). Both halves are built as the doc's §10 describes
(A: the `CONTAINER_MUTATE` report; B: `InitCallBacks` button gating; plus the `INV_F_SE_DATA` /
`in_window` extension of §7). The guide's "Container-held writes: the chain window" already carries
the mechanism and is correct against the code; what it lacks is the *why* of the window (the binder
restore), the condition rate cap, the sender-side refusals and the host direction pointer. The host
direction itself is in `world_sync_objects.md` (item facts, `host_voices_item`), so it gets a pointer,
not a copy.

## 2. Facts to fold

### The window
- One C++ flag, `XrrNetManager::m_peer_chain_window` (`set_peer_chain_window` / `peer_chain_window`,
  `net/xrr_net_manager.h`), Lua `XrrNet():SetPeerChainWindow` / `PeerChainWindow`
  (`net/xrr_net_script.cpp`); reset at session end (`xrr_net_manager.cpp`, `m_peer_chain_window = false`).
  Three consumers: the create gate (`xrr_client_alife_create_blocked`, `mirror/xrr_mirror_registry.cpp`),
  `_G.alife_release` (`xrr_core.script`; non-creature, non-squad host-owned release →
  `XrrAlife():RequestEntityDespawn`), and the field arm (`xrr_peer_container_mutate_parent`, `IS`).
  **[in-guide: Container-held writes]**.
- `run_peer_chain` (`WS`) opens the window around a `pcall` of the method, so an error cannot leave it
  open for the session. **[missing]** (one clause).
- **Why the arm is window-scoped:** outside a click, the peer's own `bind_item` restores its cached
  `item_condition` / `item_uses` onto box children coming online; forwarding those would undo the
  host's writes (the reported bug in reverse). A peer write from a time event or a scheme is therefore
  not forwarded; the next open corrects the peer. Anchor: the comment on
  `xrr_peer_container_mutate_parent` (`IS`). **[missing]** — belongs in the guide (decision or rule).

### Peer seam (`IS`)
- `xrr_on_remaining_uses_changed` and `xrr_on_item_condition_set`: when the item is not the peer's own
  (`xrr_own_item_to_voice` null), `xrr_peer_container_mutate_parent` admits it only if the window is
  open, `xrr_verb_applying()` is false, the parent is a box or a dead `CEntityAlive`
  (`xrr_container_held_item` → `xrr_container_kind`, `sync/xrr_item_facts.cpp`; a dead avatar answers
  Corpse) and the section is not untracked (`xrr_section_is_untracked`). **[in-guide]** only as "a write
  to a container-held item is forwarded"; the admission rules **[missing]**.
- Condition writes keep the per-item 1 % change cap (`s_item_condition_sent`, section-fingerprinted)
  on the container arm too. **[missing]**.
- Parts: `xrr_enqueue_parts_resync` records `in_window` at enqueue (the 100 ms defer outlives the
  click); `xrr_tick_pending_parts_resync` sends a container-held item's `INV_F_SE_DATA` through
  `CONTAINER_MUTATE` when it was set. **[in-guide: Container-held writes]** ("keeps that fact
  (`in_window`)").
- The local write stays; the host forward excludes the sender, so nothing comes back. **[missing]**
  (one clause).

### Wire
- `ITEM_INTENT` op `XRR_INTENT_CONTAINER_MUTATE` (`net/xrr_net_rpc.h`), routed in `dispatch_one`
  (`net/xrr_net_rpc.cpp`) to `xrr_handle_container_intent` (`NT`). Payload: `u8 kind, u32 cont_id,
  u16 item_id, u16 mask, fields` (`xrr_write_inv_fields` over `from_item`, with the Lua blob only when
  the mask names `INV_F_SE_DATA`). Sender `xrr_send_container_mutate` (`CI`), via `send_up_or_fanout`,
  no inflight mark; it refuses (log `container_mutate: id=… is not a container`) a non-container parent
  and skips an item that is gone or `getDestroy()`. **[in-guide]** for op + sender; wire shape is
  `xrr_sync_reference.md`'s concern; sender refusals **[missing]** (log line only).

### Host handler (`xrr_handle_container_intent`, `NT`)
- Host only. Refuses with `![xrRazom] container_mutate: refused item=… cont=… mask=…` when the mask
  carries a bit outside `REMAINING_USES | CONDITION | SE_DATA`, the CSE's `ID_Parent` is not `cont_id`,
  or the holder (`xrr_classify_holder`) is neither a container nor a dead avatar. **[in-guide]**
  (three fields, box/corpse/dead avatar); the log line **[missing]** from "Logs and debugging".
- Uses write with no live object → `… offline on host — uses write dropped`. **[in-guide]** (both the
  rule and the log line).
- Applies with `xrr_apply_item_state` (`sync/xrr_possession.cpp`), re-reads the item (live
  `from_item` or `xrr_item_snapshot_of_se`), keeps the received blob for `SE_DATA`, and
  `xrr_forward_item_state(…, sender)`. PeerDb untouched (not a peer inventory). **[in-guide]**; "PeerDb
  untouched" **[missing]** (one clause).

### Host's own writes
- The host's writes on a box or corpse item reach peers as `ITEM_STATE` through `host_voices_item`
  (`IS`), so the two directions meet on one channel. For a container-held item the host voices
  condition on every write (not only `discrete`), under the same 1 % cap. **[missing]** in item_sync —
  pointer to `world_sync_objects.md` "Item facts", which describes `host_voices_item` but says condition
  is voiced "when `discrete`" (see §9).

### Workshop gating (`WS`)
- `gate_button(cls, control, method)` wraps `InitCallBacks` and re-registers the button's
  `BUTTON_CLICKED` callback after the original (the engine keeps one callback per control/event);
  `self[method]` resolves at click time. Host: pass-through call; peer: `run_peer_chain`. Five classes
  (`UIWorkshopCraft/Repair/Upgrade`, `item_cooking.UICook`, `item_repair.UIRepair`) plus
  `grok_artefacts_melter.UIRepair` when that module exists; `_applied` guards re-entry.
  **[in-guide: Container-held writes]**.
- `xrr_evaluate_parts_for_capture` lives in the same file and is called from C++
  (`xrr_mint_parts_on_look` path, `sync/xrr_item_se_data.cpp`). Not part of this mechanism; the parts
  section already names the C++ side.

## 3. Decisions worth keeping

- **A report, not a request.** Addressed like `DETACH_ADDON` / `UNLOAD` (container kind + id) but meant
  like `MUTATE`: the peer already ran the body; the host applies and fans out. Not `XRR_INTENT_MUTATE`,
  which resolves against the sender's avatar and would trigger `REQUEST_INVENTORY` drift recovery.
- **The seam, not a Lua `utils_item.discharge` override**: cooking, part refunds and field repair write
  `set_remaining_uses` / `set_condition` directly; one C++ arm catches all of them with no per-mod list.
- **Window-scoped, not any write** (the binder-restore reason, §2).
- **Gate at the button callback, not the class method**: a `zzzzzz_*` mod binding in `on_game_start`
  after us would otherwise run outside the window (the reason the guide gives in one line).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Partial-ammo remainder `alife_create_item(section, stash_obj)` inside the window spawns a peer-local entity in a host-owned box that nothing announces (doc §7: "a loss, not a dupe") | not settled: the create gate is open in the window (`xrr_client_alife_create_blocked`); no peer-side announcement of a box-parented create found by grep. Needs a reader of the creation-row path on the peer | never tested | ask / `item_sync.md` known gaps if confirmed |
| Host voicing volume when a large stash comes online (first condition write per item passes the 1 % cap) — doc §8 risk, gate G7 | yes, no mitigation in `xrr_on_item_condition_set` | not measured | known gaps (low) or drop |
| `remaining_uses == 0` cannot be stated by `apply_to` | yes | — | already **[in-guide: Known gaps]** |
| Gates G1–G9 | — | none recorded as run; `SE_DATA`/`in_window` fix "not run in-game" | ask user (§6) |

## 5. Contradictions (prefix VB)

- **VB1 sender location.** Doc §4/§6: `xrr_send_container_mutate` in `sync/xrr_container_sync.{h,cpp}`.
  Code: `sync/xrr_container_intent.{h,cpp}` (the container-sync split). Guide right. Settled by code.
- **VB2 allowed mask.** Doc §4 wire/host: `REMAINING_USES | CONDITION` only. Code: also `SE_DATA` (doc
  §7/§10 note the extension). Guide right. Settled.
- **VB3 host widening.** Doc §4: host arm = `own || xrr_container_held_item`. Code: `host_voices_item`
  also covers companion-held and NPC-ruck items; condition is voiced for container-held items on any
  write, for the others only when `discrete`. Settled by code (wider).
- **VB4 peer exclusion.** Doc §4: the arm repeats the "anim-prop section test". Code: the untracked
  section test (`xrr_section_is_untracked`). Settled (renamed/generalised).
- **VB5 stale comments.** Doc §8: two comments describe an "unsolicited loot broadcast"
  (`xrr_container_sync.cpp`, `xrr_item_se_data.h`). Grep: no "unsolicited" left in `src/xrGame`.
  Settled (fixed).

## 6. In-game test status

- README row: `implemented †` (no ⚠).
- Doc status: "implemented 2026-09-13 (proto 102) … no gate in §9 run yet"; §10: one GAMMA session
  checked part refunds (condition) and host → peer, found the parts gap; the `SE_DATA` fix "has not been
  run in-game".
- v1.4 release notes claim Craft From Stashes crafting/repair/upgrade/melter "respect the co-op
  workbench rules again" (`docs/release/v1.4/release_notes_v1.4.md`) — a release claim, not a run.
- No memory note records a run.
- **Questions for the user:** has a peer crafted/cooked/repaired with a stash toolkit (charge gone on
  the host after a re-open, G1/G2), and has a stash weapon's part swap reached the host (the `SE_DATA`
  path)? If not, the guide's "Container-held writes" section carries `†`.

## 7. Drop list

- Status header, proto 102, line-number links, §1 symptom narrative, §2 root-cause walk (the old
  filters), §6 file list, §9 gate list (after the user answers), the "who hits it" GAMMA inventory
  (mod-specific; the general rule is in the guide), the WPO "part swap never spends a charge" note
  (mod fact, not sync).

## 8. Code findings

(a) Wrong code comments: none found (`xrr_peer_container_mutate_parent`, `xrr_container_held_item`,
the `NT` branch comments and `alife_simulator_script.cpp`'s gate comment match the code).

(b) Suspected defects: none new. The §4 partial-ammo item is unverified, not a finding.

## 9. Stale claims in other docs

- `docs/guides/world_sync_objects.md` "Item facts" (W1): "condition when `discrete` (per-shot wear is
  not sent)" — true for companion/NPC-ruck items; a box or corpse item's condition is voiced on every
  write (`xrr_on_item_condition_set`, the `!xrr_container_held_item(item_id) && !(discrete && …)` test).
- `docs/gamma/SUPPORT_STATUS.md` item 3 (G): "`xrr_patch_workshop` captures its originals at file
  scope … Candidate code fix: move the capture into `apply()`" → the patch no longer captures methods;
  it wraps `InitCallBacks` inside `on_game_start` and resolves the method at click time.
- `docs/gamma/INVESTIGATION_RESULTS.md` rows for Craft From Stashes, Serious Workshop optimization,
  Keep Crafting Window Opened, Oleh's sounds (G): "wraps the exact functions xrr_patch_workshop wraps
  (chain order)" → no chain-order collision any more; the click callback is re-registered after
  `InitCallBacks`.
- `docs/designs/peer-authority/xrr_peer_item_fact_authority.md` "Review round of PR 70" (W1): "a dead
  peer avatar refused as a `CONTAINER_MUTATE` container" reads as if a dead avatar is refused; the code
  accepts it (`dead_avatar` branch in `NT`). Wording only.
- `docs/gamma/HOOK_SURFACE.md` workshop row: agrees with the code.
