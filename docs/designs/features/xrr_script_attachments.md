# Script attachments: item state and the World relay

How mods built on the engine's `ScriptAttachment` (weapon rails, sights, lasers, worn gear) reach other
players. Status is in [the designs table](../README.md). Nothing here is built; every claim is read from
code or from a mod's scripts, †.

The engine facts, the upstream changes and the mod this is measured against are in
[09_2026.11.27.md](../../mt/upstream/09_2026.11.27.md#scripted-weapon-attachments-prs-714-719-724-740-741-817).

## Decision

Two layers, both general, each with one writer:

1. **Item state.** What is installed on an item travels in the item's own Lua data, and a mod rebuilds its
   attachments from it on every machine. First, because an installed attachment is an item: state that does
   not travel is a lost or a duplicated item. No new message.
2. **The World relay.** What an owner's scripts draw on the third-person model is copied to the other
   machines, with no mod patch. Wanted under the working assumption (user, 2026-12-01) that World
   attachments become widely used; one mod read so far makes them. Built after the 2026.11.27 merge, which
   reshapes attachment rendering and updating.

The relay does not replace the state: it moves no items and changes nothing a gun does. The state does not
replace the relay: it needs the mod to rebuild for a remote holder, which most will not do.

"World" is the engine's type name (`script_attachment_type`): drawn on an object's third-person model,
for anyone looking. `Hud` and `CamAttached` are drawn for the local player only.

## Layer 1: item state

| Part | Change |
| --- | --- |
| Deletes | An item's se data apply merges (`xrr_read_item_se_data`), so a detached attachment stays recorded on the other machines and can be detached again. Decided as S3, replace on apply, in [xrr_script_authority_gates.md](../architecture/xrr_script_authority_gates.md); not built. Its site table has no row for a peer's `MUTATE` the host forwards to the other peers: re-read it there first |
| Apply notification | One Lua callback per applied item, `(id, key)`, for the se data half; the m_data half has `declare`'s `apply` hook. A mod rebuilds meshes and re-applies its engine setters there (shoot sound, silencer section, magazine size) |
| Voice | The m_data poll covers the local actor's inventory. A host change to an NPC's or a ground item's declared entry needs `MarkSeObjectDirty` |
| Scope identity | The scope's section beside `scope_index`: a mod may reorder a gun's `scopes_sect` per machine |
| Engine setters | `SetAmmoMagSize` and `SetAmmoType(string)` through the ammo fact hook; container `DETACH_ADDON` compares the state's section |

Declared keys stay declared: discovering id-keyed `m_data` tables would also share per-player tables.

**A mod patch still owes** its `declare` list, its ownership tests (`IsStalker` is false for an avatar), any
random roll made host-only, and HUD children kept off guns the local player does not hold.

## Layer 2: the World relay

- **Author.** The machine that owns the object under the existing item and creature rules: a player for
  its own body and items, the host for the rest. Stage 1 is players: body, held gun, a gun they drop.
  Stage 2 is the host's NPCs and ground items.
- **Stored apart.** A relayed tree is not in `m_script_attachments`, so Lua never sees, replaces or
  removes it. An object that has one draws it instead of the World attachments its own Lua made on this
  machine. Hooks, all no-ops without a relayed tree: `CGameObject::RenderAttachments`,
  `CGameObject::UpdateCL`, the visbox callbacks, `CUI3dStatic::DrawAttachmentIcon`'s caller.
- **Capture.** In C++. `CGameObject::add_attachment` and `remove_child` register an owner; a registered
  owner others can see is hashed at about 4 Hz and sent on change. No Lua per frame.
- **Wire.** One new message: object id, section fingerprint, then the nodes: model, parent bone by name,
  position, rotation, origin, scale, hidden bones, texture overrides, motion name, light, and sampled
  bone-callback poses at a lower rate. The level and body ids are shared, except the local actor's, which
  maps to its avatar by netid.
- **Receiver.** Kept by id and applied when the object exists, so it survives an offline switch; sent to a
  joiner; cleared when the id is released and when the receiver becomes the author. A dropped gun keeps its
  last tree until its new author states one.
- **Limits.** Node, depth and byte caps. `models_Exists` before `model_Create`, which is fatal on a missing
  file; the config fingerprint does not cover meshes.

Not carried: HUD and camera children (their skeleton is not the world model's, so there is no generic
conversion), lasers and lights that are HUD children, script UI, userdata, physics and collision, and
level-parented attachments.

## Open

- Whether an item's data is present when `weapon_on_net_spawn` fires during a join. Assume not: rebuild in
  the apply notification.
- Motion phase has no getter; a relayed motion starts when it arrives.
- Whether the visbox callbacks, which walk the owner's map, can run on the bones worker while the main
  thread edits it. The relayed tree needs the answer before it adds a second map.
- Opt-out for a mod whose state rebuild already draws a remote gun.

## Order and gates

1. S3, its scripted test, and a case that detaches an attachment on a peer and on the host.
2. The rest of layer 1. Host + 2 peers: install, detach, drop, pick up, rejoin, on each machine.
3. The 2026.11.27 merge.
4. Relay stage 1, then stage 2. By eye with three players; bytes per second on a gun with a full rail set.
