# Host-authoritative physics-object logic

**Status:** proposed. The restrictor half of host-authoritative logic is built; how it works is in
[world_sync_objects.md](../../guides/world_sync_objects.md#restrictors-and-doors). This doc is what is
left.

## Problem

`ph_door`, `ph_idle` and `ph_button` `xr_logic` still runs on both machines, each against its own
`db.actor`. Only a door's section is replicated, and any machine writes it from `use_callback`
(`xrr_patch_activatables.script` → `LOGIC_SECTION`). A switch condition a peer evaluates on its own can
latch a different section or fire a condlist effect the host never ran. `xrr_patch_logic_section.script`
classifies only doors and restrictors.

While this runs on both machines, a peer's `create_squad` self-latch info is kept off the wire
(`_G.xrr_suppress_condlist_info_sync`, set in the `xr_effects.create_squad` wrap in
`xrr_patch_quest_story_effects.script`, read in `net/xrr_rpc_join.cpp`); it can go once this is built.

## Proposal

The restrictor model, applied to physics objects:
- **Peer gate.** A peer never evaluates a replicated physics object's switch: it takes the host's
  section (as `determine_section` / `try_switch` / `switch_to_section` do for restrictors in
  `xrr_patch_restrictor_logic.script`) and keeps running the active scheme's `update` for presentation.
- **Writer.** The host writes `LOGIC_SECTION` for every `ph_*` switch, not only doors'; a peer's door use
  becomes a request the host applies.
- **Effects.** Condlist effects such an object fires go through the same `deliver` / audience routing.

## Before widening the writer: the Noah oscillator

`zat_b18_noah.ltx` (NPC logic, already host-only) gives `zat_b18_reset_memory` on
`on_actor_dist_ge_nvis = 100`, and `zat_b18_noah_door.ltx` clears it on `on_info`. While every player is
100 m or more away, the host flips it every frame; info sync ships each edge to the peers, and a
replicated door section would ship every flip too. Fix it at the source first: a local filter for that one
info, or an edge-coalescing send for infos that flip within one tick.
