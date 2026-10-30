# Ledger: docs/designs/peer-authority/xrr_anim_prop_items.md

Package I, target `docs/guides/item_sync.md`. Secondary: `engine/actor-avatar-npc.md` §Torch already holds the
mirror torch; `engine/alife-objects-ids.md` §Saving already says `anim_item` is not a transient test.
`PS` = `src/xrGame/xrRazom/sync/xrr_possession.cpp`.

## 1. Verdict

**FOLD → `guides/item_sync.md`** (confirmed). Steps A, B and C are built: the `anim_item` guard is gone
(`xrr_section_is_anim_prop` does not exist), replaced by the cform + transient rules; "attached" is an item field
(`INV_F_ATTACHED`); the avatar's torch is its real item in `TORCH_SLOT`; the `0xFE`/`0xFD` script-anim sentinels,
`ensure_torch`, `m_torches`, `xrr_is_mirror_torch_item` and PeerDb's `torch_section` are gone (grep finds none in
`src/xrGame`). The guide has only the snapshot row for `attached`. Missing: which items the item channels carry at
all (the untracked / withheld rules — no guide states them), how the host voices an attach, the early-state merge,
and the avatar-torch path. A new short subsection "Which items ride the channels" under §What an item carries is
the natural home; the torch half goes to `player_sync.md` (avatar) and is only pointed at from here.

## 2. Facts to fold

### Which items the channels carry
- **Untracked** = `transient || !has_cform` (`xrr_section_is_untracked`, `PS`, cached per section via
  `section_traits`). Transient = vanilla's `release_on_first_update = true` (only `device_pda` and FDDA's
  `items_anm_dummy` across vanilla and GAMMA); no cform = no `cform` line (only `items_anm_dummy` and vanilla
  `device_flare`). Every peer → host seam (drop, take, voice, container mutate, avatar promotion) and PeerDb
  store / add / load refuse an untracked section, so a take and its drop always agree (`xrr_possession.h`
  comment). **[missing]**.
- **Withheld from peers** (`xrr_item_withheld_from_peers(section, parent)`, `sync/xrr_item_facts_host.cpp`): a
  transient item anywhere, a cform-less item only on the ground (AI vision null-derefs its `CFORM()` in
  `Feel::Vision::o_new`). One rule for spawn and state, so they never disagree. **[missing]** (world_sync_objects.md
  mentions "withheld sections" in the suppression ledger only).
- Everything else rides the normal channels, `anim_item` props included (guitar, harmonica, cigarette, radio,
  `guitar_b`, …): a peer can carry and keep them, and an NPC's prop is an ordinary item fact. Bolts pass both rules
  (`cform = skeleton`) and need no exemption. **[missing]**.
- `anim_item` survives only as a draw test: `avatar_can_hold` (`player/xrr_player_sync.cpp`) — a PDA never, a
  missile always (bolts are `anim_item` too), a non-weapon never, a weapon unless `anim_item` (Wearable Devices'
  `wd_emptyhands`, class `WP_BINOC`, stays undrawn; real binoculars `wpn_binoc_inv` are not `anim_item`). Cached as
  `xrr_section_is_anim_item`. **[missing]** (player_sync.md may already own the avatar hand slot — check there).

### Attached is a property of the item
- **Host:** `CScriptGameObject::enable_attachable_item` (`script_game_object_inventory_owner.cpp`) calls
  `xrr_on_npc_item_attach(owner, item)` (`sync/xrr_alife_send.cpp`) for a stalker owner in a host session:
  `xrr_broadcast_item_state(item_id, INV_F_ATTACHED)`. Every caller of the seam lands there: `state_mgr` props
  (`a=` / `d=`), `sr_light`'s head torch, `xr_effects` detectors. Trace with `g_xrr_trace_prop_sync` (`[prop] HOST
  state npc=… ATTACHED|DETACHED`). **[missing]**.
- **Wire:** `INV_F_ATTACHED` = `0x1000`, one `u8` (`net/xrr_net_rpc.h`; codec in `xrr_read_inv_fields` /
  `xrr_write_inv_fields`, `PS`). Host → peer only; `PeerInventoryItem::attached` is field-mask form only, never
  persisted (`player/xrr_peer_data.h`). Kept out of `xrr_inv_fields_diff`. **[in-guide: snapshot table]** ("peer
  mirrors only"); host-only direction, not persisted, not diffed **[missing]**.
- **Snapshot:** `XrrItemSnapshot::attached` is filled from the owner's attached list, so NPC snapshots (rows,
  join, respawns) carry the state; a mirror joining mid-song shows the prop. **[missing]**.
- **Peer apply:** `xrr_apply_mirror_item_attached` (`sync/xrr_item_snapshot.cpp`, from `apply_to`): peer session
  only; the parent must be a live npc mirror (`xrr_is_npc_mirror` + `xrr_peer_world_live`), not an avatar (its
  attachments follow its slots); compares `owner->attached(itm)`, not `enabled()`; then `attach` / `enable`.
  **[in-engine: actor-avatar-npc.md §Torch]** for the torch; the general rule **[missing]**.
- **Early state:** an `ITEM_STATE` with `INV_F_ATTACHED` for an item whose client object is not up yet queues a
  row flag (`xrr_queue_client_flags(id, XRR_ROW_ATTACHED, …)`, `xrr_handle_item_state`,
  `sync/xrr_item_facts_peer.cpp`); a detach clears one a row queued. Separately, `xrr_apply_item_state` (`PS`)
  merges every state fact into the item's queued `xrr_defer_item_props` entries
  (`xrr_merge_pending_item_props`, `sync/xrr_container_sync.cpp`), so a queued snapshot cannot undo a later fact.
  **[missing]**.
- **Teardown:** every server-driven destroy rejects children before the parent (`DropItem` → `OnItemDrop` →
  `CAttachmentOwner::detach`); the orphan branch of `xrr_destroy_client_object` (`sync/xrr_entity_release.cpp`)
  detaches the owner's attached items before `setDestroy`. A prop left attached at death is released by vanilla
  `death_manager` and reaches the peer as `ITEM_REMOVE`. **[missing]** (one line; check the orphan branch in phase 2).

### The avatar's torch (→ player_sync.md)
- `PLAYER_EQUIPPED` carries the `TORCH_SLOT` item id (`slot_item_id(actor, TORCH_SLOT)`,
  `player/xrr_player_sync.cpp`) and the lights byte (`XRR_LIGHT_HEAD_TORCH`). The avatar seats that real item in
  its torch slot and lights it (`CXrrPeerAvatar`, `m_xrr_want_torch_id` / `reconcile_worn_slot(TORCH_SLOT, …)`,
  `player/xrr_peer_avatar.cpp`). **[missing]** here; check `player_sync.md`.
- **Restore:** PeerDb keeps the lights byte; once the gear restore has slotted the torch, the peer calls Lua
  `xrr_restore_head_torch` (`player/xrr_pending_restore.cpp` → `xrr_callbacks.script`), which runs
  `item_device.toggle_torch()` as the torch key does — `item_device` reads the slot only at the first update,
  before the restore fills it, and its binder switches off any torch that is not `torch_active`. Night vision is
  not restored (GAMMA's Beef's NVG `nv_state` is in no save; the host loses it too). **[missing]**.

## 3. Decisions worth keeping

- **Props are real items, no cosmetic copy.** The cosmetic `script_attachment` duplicated the host's real item (an
  unattached vodka in the ruck, a drawn one in the hand) and rendered props the host refuses (`can_attach` fails for
  GAMMA's `beer`). The commit that introduced it blamed a `net_Destroy` assert on "the reject pass detaches slot
  items only"; the code detaches any attached item.
- **`anim_item` was the wrong key.** Vanilla means "NPC-only, never on corpses"; the hazards were "no cform" (a
  grounded crash) and "transient" (a phantom in PeerDb). Using it dropped legit loot (guitar, harmonica, radio)
  from a peer's inventory.
- **Attach state is not persisted**, as in vanilla (`CAttachableItem::reload` calls `enable(false)`).
- Rejected: folding facts into a joiner's parked NPC inventory set ("a consistency layer on a stale copy"); the fix
  was ordering — register-before-online (`world_sync_creatures.md`).
- The peer avatar's own animation prop (`xrr_patch_guitar_anim` → `ensure_prop`) keeps the cosmetic path, and so do
  the avatar's detector-slot devices.

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| A mirror reconciled offline and then onlined shows no prop until the next edge (the CSE holds no attached state) | doc names `respawn_cse_items`; not re-checked against rows (`XRR_ROW_ATTACHED` may cover it) | — | re-check in phase 2; guide known gaps if still true |
| Joiner parks an NPC's inventory set, applies it after facts it predates (a released bread came back attached) | doc says the fix is register-before-online (built, PR 91) | — | W2's ledger; drop here if closed |
| The avatar's detector-slot devices (detector, hand flashlight, glowstick) stay cosmetic beside the real item; whether vanilla renders a `CCustomDevice` world model in a third-person hand is unchecked | — | — | player_sync.md known gaps |
| Night vision not restored after a host save load | by design (no save keeps it) | — | player_sync.md known gaps |
| Wearable Devices: a restored `wd_emptyhands` beside a freshly granted one | not checked (WD disabled in the GAMMA profile) | — | guide known gaps, `†` |

## 5. Contradictions

- **ID17 mirror torch teardown pointer.** Doc step B.6: `apply_npc_torch` / `put_out_npc_torch` "keep only the light
  switch" — code agrees (`mirror/xrr_mirror_torch.cpp`). No contradiction; noted because ID7 (lease ledger) records
  the older torch design as superseded by this one.
- **ID18 early-state fix.** Doc step B.5 describes the merge as the fix for "the rest of the X10 class at once".
  Code: `xrr_merge_pending_item_props` exists and is called from `xrr_apply_item_state`. Memory
  (`project-x10-pending-item-props-expiry.md`, MEMORY.md index) says X10 is "root-caused, nothing implemented".
  The two are different halves (merge vs the expiry when the item never comes online); flag for the package that
  owns X10 (not I's memory scope). Open: whoever owns that note confirms.

## 6. In-game test status

- README row: `implemented` (no †).
- Doc: steps A, B, C tested in-game (GAMMA); torch light restore tested on vanilla and GAMMA.
- Memory: none for this design beyond the X10 note (ID18).
- Questions for the user: none blocking; optionally, has the Wearable Devices empty-hands case been seen (WD is off
  in the GAMMA profile)?

## 7. Drop list

- Status paragraph narrative, §1 prop tables (keep only the two "transient" sections and the two cform-less ones),
  §2 old-state description and the D1–D3 labels, the step-A/B/C "Interim" paragraphs, "Checks before writing", the
  commit refs (`1b307c851`, `9d016c29b`), every line-number anchor, §4 gates.

## 8. Code findings

(a) Wrong code comments: none found (`xrr_alife_send.cpp`'s "Every enable_attachable_item caller lands here", the
`xrr_mirror_torch.cpp` "The light only" comment, and `avatar_can_hold`'s comment match the code).

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/designs/peer-authority/xrr_live_npc_item_facts.md` (package W1) still mentions a "`device_torch`-only
  `anim_item` exemption (`xrr_item_withheld_from_peers` …)" — that exemption is gone; `xrr_item_withheld_from_peers`
  is transient-or-grounded-cformless. W1's ledger should not fold it.
