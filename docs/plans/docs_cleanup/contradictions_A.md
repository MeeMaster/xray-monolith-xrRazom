# Contradictions: package A (peer world actions)

Doc-says / code-does pairs found in phase 1. Detail and anchors in the named ledger. All settled by
the code; nothing reached the guide from the doc side.

| ID | Doc says | Code does | Ledger |
|---|---|---|---|
| UI1 | Guide "Picking up": any fixture with a linked box is picked up only when empty, host re-checks | Only the workbench's `workshop_stashes` box is checked (`xrr_patch_hideout_furniture` `peer_pickup`, `host_pickup`); stove and harvester are not | `xrr_peer_use_intent_seam.md` |
| UI2 | Design: `request()` dedupes every double-click | Only requests with `resolve` (`xrr_use_intent.request` `inflight`) | same |
| UI3 | Design: backpack poll and `peer_with_stash` migrate onto the helper | `peer_with_stash` gone; backpack poll still hand-rolled (`xrr_patch_client`) | same |
| UI4 | Design: workbench resolves through a bridge key over `se_object` | Resolves from the `workshop_stashes` WORLD_MDATA mirror (`mdata_box_resolver`) | same |
| UI5 | Design: the slot costs a proto bump | Rows carry no wire value; the table fingerprint covers the set (`xrr_msg_table.h`) | same |
| MU1 | Design: relay when `mirrors().is_mirror(id)` | `xrr_is_npc_mirror(target)` class rule (`sync/xrr_npc_use.cpp`) | `xrr_peer_monster_use_seam.md` |
| MU2 | Design: binder skip keyed on `xrr_is_mirror_npc` | `!xrr_is_remote_authored(this)` (`GameObject.cpp` `shedule_Update`); a dead mirror's binder ticks | same |
| MU3 | Status: "design only, nothing implemented" | Built (`PEER_NPC_USE`, `xrr_relay_mirror_npc_use`, `xrr_handle_peer_npc_use`) | same |
| MU4 | Design §4: mod 52's `af_ball` use wrappers are live in GAMMA | The winning Reinvention copy comments them out | same |
| WR1 | Design: Lua-only `_release_forwarding` + `_G.xrr_set_release_forwarding` | No such symbol; `alife_release` reads `XrrNet():PeerChainWindow()` (C++ `m_peer_chain_window`) | `xrr_peer_workshop_release_forwarding.md` |
| WR2 | Design: create side via `xrr_set_client_alife_create_bypass` | The same window flag lifts `xrr_client_alife_create_blocked` | same |
| WR3 | Design: four class-method overrides collapse to `_orig` | No method override; `gate_button` re-binds six dialogs' buttons after `InitCallBacks` | same |
| WR4 | Design: re-entrancy, two bools | Still a bool, now one flag | same |
| WR5 | Design: `host_owns` parentless branch = "per-channel tests" | Static seed, world row, host creature, host squad, player dummy (`sync/xrr_entity_release.cpp`) | same |
| WR6 | `gamma/SUPPORT_STATUS.md`: `xrr_patch_workshop` captures originals at file scope | Captures none (package G's doc) | same |
| MEM1 | Memory (PBA note): `level.object_by_id` truncates the u32 obj_id | The peer's `SendUseIntent` binding takes a u16; luabind wraps 65536 → 0 on the peer | `memory_A_notes.md` |
| G1 | = UI1 (the guide's own claim) | | `guide_check_A.md` |
