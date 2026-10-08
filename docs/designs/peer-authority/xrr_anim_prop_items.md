# Animation props are ordinary items

Status: **implemented.** Steps A, B and C tested in-game (GAMMA). Open: the
known gaps at the end of step B. A peer's head-torch light now survives a host
save load: PeerDb keeps PLAYER_EQUIPPED's lights byte, and once the restore has
slotted the torch the peer calls `item_device.toggle_torch()`, as the torch key
does. `item_device` owns the light (its binder switches off any torch that is not
`torch_active`) and reads the slot only at the first update, before the restore
fills it. Night vision is not restored: under GAMMA it is
Beef's NVG `item_device.nv_state`, which no save keeps, so the host loses it too.
Tested in-game on vanilla Anomaly and GAMMA.

Scope: the items vanilla `state_mgr_animation` puts in a stalker's hand (guitar,
harmonica, cigarette, bread, vodka, radio, …), the other host callers of the same
`enable_attachable_item` seam, and the `anim_item` guard that currently decides
which items the item channels carry. The peer avatar's own prop
(`xrr_patch_guitar_anim` → `ensure_prop` at `xrr_peer_avatar.cpp:868`) is out of
scope and keeps the cosmetic path.

## 1. What vanilla does

`state_mgr_animation.script:process_special_action` works on a **real inventory
item**:

- `a=<sec>`: the NPC already holds one → `enable_attachable_item(true)`;
  otherwise `alife_create_item(sec, npc)` and attach it 1 s later
  (`delayed_attach` time event).
- `d=<sec>`: `enable_attachable_item(false)`, then `alife_release_id` — even when
  the NPC owned the item before the animation.

Attach and detach are `CAttachableItem::enable`, which places the item's own
visual on `attach_bone_name` with `attach_position_offset` /
`attach_angle_offset`. `CAttachmentOwner::can_attach` honours the owner's
`attachable_items` list (`attachment_owner.cpp:150`), so a section missing from
it is never shown.

Detach on teardown is **not** `OnH_A_Independent`: `H_SetParent` clears `Parent`
before calling it (`xr_object.cpp:469-471`), so its `enable(false)` takes the
no-parent early return (`attachable_item.cpp:87-91`). The real detach is
`CInventory::DropItem` → `OnItemDrop` → `CAttachmentOwner::detach`
(`Inventory.cpp:316`, `InventoryOwner.cpp:522`), reached because every
server-driven destroy rejects children before the parent:
`Perform_destroy` (`xrServer_sls_clear.cpp:29-41`; SLS_Clear, `remove_online`,
quickload) and `Process_event_destroy` (`xrServer_process_event_destroy.cpp:94-98`).

Other host callers of the same seam: `sr_light.script` (the NPC head torch,
attach at `:165`, detach at `:81-173`) and `xr_effects.script:4970/4981`
(detectors, via an `f=` action).

Prop sections used by the vanilla tables, plus GAMMA's `372- Guitar Position Fix`
(`state_mgr_animation_list_animpoint.script` override):

| `anim_item = true` | plain goods (`anim_item` unset) |
| --- | --- |
| `guitar_a`, `harmonica_a`, `sigaret_for_nps`, `stick_bred`, `stick_kolbasa`, `stick_kolbasa_bred`, `pda_for_nps`, `anomaly_scaner`, `medkit_script`, `hand_radio`, `anim_binoc`, `anim_knife` (the last two inherit `hand_radio`); GAMMA: `guitar_b` (II_ATTCH, also player-usable via `itms_manager.use_guitar`) | `bread`, `kolbasa`, `vodka`, `energy_drink`, `detector_advanced`; GAMMA: `beer`, `mineral_water` (in no `attachable_items` list, so the host shows nothing) |

Every one of them has `cform = skeleton` (`medkit_script` through `booster`).

## 2. What we do today, and the three defects

**Host → peer, the prop:** the `enable_attachable_item` seam calls
`xrr_on_npc_prop_attach`, which sends `ALIFE_NPC_SCRIPT_ANIM` with sentinel flags
`0xFE` / `0xFD` and the section in the name field, for every caller of the seam.
The peer's `MirrorRegistry::ensure_prop` builds a `script_attachment` from the
section's `visual` (`xrr_mirror_prop.cpp`) and filters no section.

**The `anim_item` guard:** `xrr_section_is_anim_prop` (`xrr_possession.cpp`) is
true for any section with `anim_item = true` except bolts. It is applied at:

- host → peer: the ITEM_SPAWN broadcast (`xrr_item_facts_host.cpp:227`, NPC head
  torch exempt), the owner spawn (`:249`), ITEM_STATE (`:348`), the join world
  bundle (`xrr_item_join.cpp:42`);
- peer → host: the drop / take / voice / container-mutate seams
  (`xrr_item_intent_send.cpp:203, 284, 336, 358`), avatar promotion
  (`xrr_possession.cpp:1347`), PeerDb store / add / load
  (`xrr_peer_db.cpp:175, 188, 549`), `avatar_can_hold` (`xrr_player_sync.cpp:119`).

Container snapshots (`xrr_send_container_snapshot`) are **not** filtered.

### D1. The peer mints a second object for an item the host already has

For the plain-goods props the fact channel already carries the host's
`alife_create_item` / `alife_release_id` as ITEM_SPAWN / ITEM_REMOVE into the
mirror. The `0xFE` edge then adds a cosmetic copy of the same item in the hand. A
vodka-drinking mirror holds an unattached real vodka in its ruck and a
`script_attachment` vodka in its hand: two sources of truth for one item.

The cosmetic also diverges from the host: GAMMA's `beer` / `mineral_water` props
fail `can_attach` on the host and show nothing there, but the cosmetic renders
them on the mirror. The seam has no torch filter either, so `sr_light`'s head-torch
attach reaches `ensure_prop` as `device_torch` beside the real torch fact; whether
a cosmetic torch actually shows in-game is unverified.

The cosmetic exists because of `1b307c851`: real items bone-attached on a mirror
tripped the `net_Destroy` assert, attributed to "the reject pass detaches slot
items only". The code contradicts that premise — `DropItem` → `OnItemDrop`
detaches any attached item, mirror branch included (`ai_stalker_fire.cpp:500-503`).
The same commit also replaced the hand-rolled per-child `GE_DESTROY` teardown with
a single parent `GE_DESTROY`, the likelier fix of the assert.

### D2. The `anim_item` guard is broader than the hazard it was added for

It was added in `9d016c29b` for FDDA's `items_anm_dummy` (kolbasa visual), which
lives in the actor for one eat cycle. Two hazards:

- **No cform.** `items_anm_dummy : identity_immunities` has no `cform` line, so
  `CObject::net_Spawn` builds no collision model (`xr_object.cpp:270-277`).
  Grounded, it null-derefs `CFORM()` in `Feel::Vision::o_new` → host crash. It is
  the only prop section without a cform.
- **Transient.** Consumed by the script that created it; a session ending inside
  the window leaves a phantom in PeerDb that every later join restores.

`anim_item` is not the property behind either. Vanilla's meaning is "don't spawn
on corpses, NPC-only" (`defines.ltx:118-119`), and it also covers legit loot.
Effects, from the code:

- **Peer's own inventory loses legit items.** A `guitar_a`, `guitar_b`,
  `harmonica_a`, `hand_radio`, `sigaret_for_nps`, or an unequipped `device_torch`
  held by a peer is never reported (take, drop, mutate) and never kept by PeerDb —
  gone at the next save load, transition or rejoin. A dropped one exists only on
  that peer. (Player binoculars are `wpn_binoc_inv`, `anim_item = false`:
  unaffected.)
- **NPC holders: snapshot and fact disagree.** Snapshots carry the item; the live
  spawn and state facts do not; the REMOVE does. A fresh guitar is missing on the
  peer until the next snapshot, and condition drifts.

### D3. The prop is a one-shot edge

`note_script_anim` skips the `0xFE` / `0xFD` sentinels (`xrr_mirror_spawn.cpp:116`)
and the online bulk carries no prop, so a peer joining, or a mirror spawning, while
the host NPC holds a prop shows the looped animation with an empty hand. An edge
landing before the mirror exists is lost.

The mirror never runs `process_special_action` itself: `xrr_patch_client.script:569-570`
turns `set_state` / `update_anim` into no-ops, its only callers. The peer never
creates or releases a prop locally.

## 3. Plan

Three commits, in this order. Step A is a gap fix on its own; step B depends on the
teardown check; step C applies the same model to the player avatar's torch.

### Step A — replace the `anim_item` guard with the two real rules

Retire `xrr_section_is_anim_prop`. In its place, both cached per `pSettings`
instance as today:

1. **`xrr_section_has_cform(section)`** — `pSettings->line_exist(section, "cform")`.
2. **`xrr_section_is_transient(section)`** — `release_on_first_update = true`,
   vanilla's own marker ("prevent possible stucky animation items on player";
   `itms_manager.script:218` releases such items from the actor on load). Set only
   on vanilla `device_pda` and FDDA's `items_anm_dummy`, across vanilla and GAMMA.

Where they apply:

- **Every peer → host seam** (drop, take, voice, container mutate, avatar
  promotion) and **PeerDb** store / add / load: refuse
  `transient || !has_cform`. One key on every seam, so a take and its drop always
  agree.
- **Host → peer ITEM_SPAWN / ITEM_STATE / join bundles:** refuse a transient
  item anywhere (the host's own FDDA dummy must not churn through every peer's
  copy of the host avatar; a grounded `device_pda` stays filtered, as today), and
  a cform-less item in the world. One predicate,
  `xrr_item_withheld_from_peers(section, parent)`, at every site, so spawn and
  state never disagree. The join's per-player ITEM_SPAWN
  (`send_player_item_facts`) applies it too. On the host, the voice gate leaves
  the filtering to ITEM_STATE's own target check.
- **Avatar registry torch:** the creation drain skips `xrr_is_mirror_torch_item`.
  The old guard hid the host's cosmetic avatar torch (`ensure_torch` →
  `Process_spawn` → creation hook); without the skip it would reach the owner and
  every peer as a real item. Goes away with step C.
- **Everything else rides the normal channels.** Live-NPC ITEM_SPAWN and
  ITEM_STATE lose their filter; `is_npc_head_torch` and the bolt exemption go
  away as special cases.
- **`avatar_can_hold`:** the `anim_item` check moves to the `CWeapon` arm only.
  Missiles (bolts, `anim_item = true`) stay drawable; `wd_emptyhands` (Wearable
  Devices, `class = WP_BINOC`, visual `wpn_hands.ogf`) stays undrawable. Real
  binoculars are `wpn_binoc_inv` (`anim_item = false`, sold by every trader, kept
  so by every GAMMA `m_binoc.ltx` override) and stay drawable; its parent
  `wpn_binoc` is `anim_item = true` but marked unused in vanilla.

Checks before writing:

- Every GAMMA override of the prop sections, and every mod section with no
  `cform` line (scan the MO2 root).
- `wd_emptyhands` now rides take / drop and PeerDb. Wearable Devices cleans up
  its own duplicates (`wd_hands_empty.script:17-66`); confirm a restored copy
  does not survive beside a freshly granted one.
- `[bolt]` (`m_bolt.ltx`) has `cform = skeleton` and no
  `release_on_first_update`, so it passes both rules with its exemption removed.
  It is the known regression of this guard: test survival **and** the avatar
  drawing it.
- `device_pda` carries `anim_item = true` (`items_anim.ltx:169`) and is already
  filtered today; behaviour unchanged. `device_pda_1/2/3` resolve
  `release_on_first_update = false`: the DLTX merge lets the later parent win
  (`xr_ini.cpp:1103-1148`), and `[device_pda_1]:device_pda,tch_device` takes
  `tch_device`'s `false`.
- The torch's `capture_equipped` `torch=` field becomes redundant once
  `device_torch` rides PeerDb; leave it for now (step C removes it).
- No wire change, no proto bump.

Scan result (G.A.M.M.A profile, engine DLTX merge, disabled mods re-run): only
`device_pda` and `items_anm_dummy` are transient; every prop section has a cform
except `items_anm_dummy`. One other cform-less item exists, vanilla
`device_flare`: spawner-blacklisted and in no trade or loot list, so refusing it
costs nothing. Wearable Devices is disabled in that profile; its gate needs it
enabled.

**Interim, between A and B:** `guitar_a`, `harmonica_a` and the other
`anim_item` props now also ride ITEM_SPAWN into the mirror while the `0xFE`
cosmetic still exists, so D1's double object widens to every prop. The real item
sits unattached in the ruck; testers between the two commits may report it.

**Interim, until C:** the peer's real `device_torch` now reaches its avatar
(take → promotion on the host, ITEM_SPAWN to the other peers), beside the
registry's cosmetic torch. `CActor::can_attach` refuses a second attached torch
of the same section (`Actor.cpp:2889`), so only one attaches; expect a wrong or
misplaced light at worst.

### Step B — "attached" is a property of the item

1. **Host:** the `enable_attachable_item` seam sends `ITEM_STATE` with a new
   `INV_F_ATTACHED` bit (`u8`, read before `SE_DATA`) for the item, instead of the
   `0xFE` / `0xFD` edge. Host → peer only. Rename `xrr_on_npc_prop_attach` to
   match.
2. **Snapshot:** `XrrItemSnapshot` gains `attached`, filled by `from_item` from
   the owner's attached list, so NPC snapshots (join sweep, seeds, respawns) carry
   the state. This fixes D3 with no separate prop cache. Not persisted, as in
   vanilla (`CAttachableItem::reload` calls `enable(false)`).
3. **Scope:** `attached` is applied only on a peer, to an item whose parent passes
   `xrr_is_mirror_npc` but not `xrr_is_player_dummy` (an avatar is a mirror too;
   its attachments follow its slots, step C), and is kept out of
   `xrr_inv_fields_diff`. The snapshot and
   codec are shared with peer → host messages (ITEM_INTENT, container intent,
   trade); without this every torch toggle on a peer's own actor would become a
   MUTATE that fights PLAYER_EQUIPPED on the avatar.
4. **Peer apply:** `enable()` on the mirror's own item once it is online; check
   `owner->attached(item)` rather than `enabled()`, which latches if `enable(true)`
   ever ran with no parent (`attachable_item.cpp:87-93`).
5. **Early state:** `xrr_apply_item_state` returns `true` whenever the CSE exists
   (`xrr_possession.cpp:1768-1785`) and only refreshes the CSE, which cannot hold
   `attached`; meanwhile the spawn queued `xrr_defer_item_props` with an
   unattached snapshot that drains later. Fix: when the client object is not
   online, merge the client-only fields into the matching `s_pending_props` entry,
   as is done for parked spawns. This covers `attached` and the rest of the X10
   class at once.
6. **NPC torch:** ITEM_STATE owns the attach of every attachable item, torch
   included. `apply_npc_torch` / `put_out_npc_torch` (`xrr_mirror_torch.cpp:117-143`)
   keep only the light switch.
7. **Delete** the sentinel arm in `xrr_mirror_apply.cpp`, the sentinel skip in
   `note_script_anim`, and the mirror use of `ensure_prop` / `m_props`; update the
   sentinel comments at `xrr_msg_table.h:131`, `xrr_engine_bridge.h:650` and
   `xrr_mirror_spawn.cpp:115`. The avatar's use of `ensure_prop` stays.
8. **Offsets** become vanilla's `attach_*` and `attachable_items`, identical to
   the host. The `xrr_hand_offset_*` tuning in `mod_system_xrr_attachments.ltx` is
   avatar-only and unaffected.

Wire → **proto bump** (read the current value at `xrr_net_handshake.cpp`). What changes:

- the shared `InvFieldMask` codec (`xrr_write_inv_fields` / `xrr_read_inv_fields`),
  so ITEM_INTENT MUTATE and CONTAINER_MUTATE as well as ITEM_STATE;
  `PeerInventoryItem` gains the field for decoding, though peer → host never sets
  it and PeerDb never persists it;
- `XrrItemSnapshot::write` / `read`, so CONTAINER_SNAPSHOT and every other
  message that embeds a snapshot. Writer / reader symmetry comes with the shared
  codec.

Known gap, not fixed here: `respawn_cse_items` reconciles an offline mirror on
its CSE, which has no attached state, so a mirror reconciled offline and then
onlined shows no prop until the next edge. No separate cache for it.

Known gap, not fixed here: a joining peer parks an NPC's inventory set until the
mirror exists and applies it seconds later, after item facts it predates. A prop
the host already detached and released comes back attached and stays (seen in-game:
a bread); an item created after the capture is released as surplus. Folding facts
into the parked set was tried and rejected as a consistency layer on a stale copy;
the fix is ordering — the peer registers the mirror's CSE when it hears of it, so
the set and the facts land on it in stream order:
`designs/ids/xrr_mirror_register_before_online.md`.

Checks before writing:

- **Teardown.** With a prop attached, every mirror teardown path must reach
  `DropItem` → `OnItemDrop` before the parent's `net_Destroy`:
  `MirrorRegistry::remove_client` (still releases children one by one,
  `xrr_mirror_registry.cpp:110-137`), `xrr_offline_mirror` (`xrr_rpc_alife.cpp:70`),
  corpse reconcile, `respawn_cse_items` surplus release, cross-level `net_Stop`,
  mirror death. The orphan branch of `xrr_destroy_client_object`
  (`xrr_entity_release.cpp:250-268`) skips the child rejects for any child, not
  just props; fix it there if it is reachable. The cosmetic is not kept for it.
- The peer-side ITEM_REMOVE of an attached item (`d=` detaches then releases on
  the host; the detach state and the remove can land in either order) must leave
  nothing in `m_attached_objects`.

Check result: every path rejects children before the parent, except the orphan
branch, which is reachable (adopt-over-released, the `xrr_release_entity`
fallthrough, Lua force-destroy); it now detaches the owner's attached items
before `setDestroy`. In `remove_client` and corpse teardown the detach runs
through the non-mirror arm of `CAI_Stalker::OnItemDrop`, not the mirror arm. A
prop left attached at death is released by vanilla `death_manager` (anim items)
and reaches the peer as ITEM_REMOVE.

### Step C — the avatar's torch is its real item

The avatar is the NPC case: it holds real items, and the mirror NPC already lights
its own real torch (`apply_npc_torch`). The registry's cosmetic avatar torch
(`ensure_torch`, spawned from PLAYER_EQUIPPED's constant `"device_torch"`,
`xrr_player_sync.cpp:745, 843`) existed only because the peer's real torch never
reached the avatar; after step A it does, and the cosmetic is a second copy.

Only the attach trigger differs. An NPC's comes from `sr_light`'s
`enable_attachable_item` (step B's `INV_F_ATTACHED`); a player's is the slot:
`CTorch::OnMoveToSlot` attaches the torch to its owner (`Torch.cpp:75-82`).
ITEM_STATE leaves SLOT / PLACE to the equip channel, so nothing tells the other
machines which item sits in the avatar's `TORCH_SLOT`.

1. **PLAYER_EQUIPPED** carries the `TORCH_SLOT` item id instead of the section,
   as it already does for weapon, outfit and helmet.
2. **`apply_equipped`** seats that real item in the avatar's `TORCH_SLOT` (vanilla
   attaches it) and switches the light from the existing `XRR_LIGHT_HEAD_TORCH`
   bit, as `apply_npc_torch` does for NPCs.
3. **Delete** `ensure_torch`, `m_torches`, the pending torch switches,
   `release_torch`, `xrr_is_mirror_torch_item` and its two engine guards
   (`alife_simulator_script.cpp:301`, `script_game_object_inventory_owner.cpp:1393`),
   step A's creation-drain skip, the join's `device_torch` skip in
   `send_player_item_facts`, and PeerDb's write-only `torch_section`.
4. Teardown needs nothing new: `CTorch::net_Destroy` already detaches before the
   parent is destroyed.

Wire → **proto bump**. PeerDb's sidecar format bumps too (the dropped
`torch_section`; older files skip it on read).

Checked in-game: every torch section shares one world model, so the real item
looks as the constant section did.

Not in scope: the avatar's detector-slot devices (detector, hand flashlight,
glowstick) are still a cosmetic `script_attachment` beside the real item. Whether
vanilla renders a `CCustomDevice` / `CFlashlight` world model in a third-person
owner's hand is unchecked.

## 4. Test gates

Host + 1 peer.

- Campfire with a guitarist and a smoker; peer joins mid-song → guitar and
  cigarette in hand on arrival (D3).
- A stalker drinking vodka → one vodka on the peer mirror, in the hand, gone
  after `d=` (D1). Under GAMMA, a beer / mineral-water stalker shows nothing in
  hand, as on the host.
- A lit NPC head torch at night: one torch on the mirror, attached and lit, out
  when the NPC dies. Also walk away until the NPC goes offline and back: the
  torch returns attached, not lit at a stale spot.
- Peer loots a `harmonica_a`, a `guitar_b` and a `hand_radio` from a corpse, saves
  on the host, reloads → all still in the peer's inventory (D2).
- Peer eats with FDDA enabled; quit mid-animation; rejoin → no `items_anm_dummy`
  in the peer's inventory, no host crash. Host eats with FDDA → no ITEM_SPAWN for
  the dummy in the peer log.
- Peer's bolts and its Wearable Devices empty hands survive a save load, with no
  duplicate empty hands; the avatar draws a bolt and never the empty hands.
- Mirror teardown with a prop in hand: walk out of the bubble, change level, quit
  → no `net_Destroy` assert.
- Step C: peer and host each toggle their head torch at night → one torch on each
  avatar copy, on every machine, lit and out with the toggle; it survives a save
  load and a rejoin, with no second torch in the inventory, still in the torch
  slot. With a lit torch on an avatar: change level, quit → no `net_Destroy` assert.
