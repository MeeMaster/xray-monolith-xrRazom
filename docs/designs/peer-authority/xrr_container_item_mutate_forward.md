# Peer writes to container-held items, and where the workshop gates hang

Status: design rev 2; implemented 2026-09-13 (proto 102), check-cpp + luajit
clean, uncommitted, no gate in §9 run yet. One deviation from §4: the host
refuses a uses write for an item with no live object (box offline host-side),
since remaining uses are not on the CSE and a silent apply would drop the
charge. Two changes,
independently testable: **A** is C++ and fixes the reported bug; **B** is Lua
and moves the workshop gate window to a place mod load order cannot reach. Both
hang off one window flag (§4, "The window").

Context: [xrr_peer_workshop_release_forwarding](xrr_peer_workshop_release_forwarding.md)
(the release window this doc re-anchors), `766566ca1` / `083152c92` (the earlier
peer craft implementations). The dupe reported alongside this symptom was traced
in a parallel session and is not covered here.

## 1. Symptom

GAMMA, host + peer, Craft From Stashes enabled. The peer crafts at a workbench
with a toolkit that lives in a stash. The tool loses a charge on the peer's
screen, then has it back the next time the stash is read. The host never saw
the charge go.

## 2. Root cause

**The write is dropped at the seam, not lost on the wire.** Vanilla
`utils_item.discharge` calls `set_remaining_uses`, which reaches
`xrr_on_remaining_uses_changed` ([script_game_object3.cpp:2020](../../../src/xrGame/script_game_object3.cpp:2020)).
That bridge admits only items the local actor holds, through
`xrr_own_item_to_voice` ([xrr_item_intent_send.cpp:391](../../../src/xrGame/xrRazom/net/xrr_item_intent_send.cpp:391)).
A box-held item returns null and the write ends there. `set_condition` has the
same filter ([xrr_item_intent_send.cpp:705](../../../src/xrGame/xrRazom/net/xrr_item_intent_send.cpp:705)).
Only ADDON_STATE has a container-held arm, and only on the host
(`xrr_host_container_held_item`, [xrr_item_intent_send.cpp:407](../../../src/xrGame/xrRazom/net/xrr_item_intent_send.cpp:407)).

The last charge behaves differently: `discharge` then calls `alife_release`,
which the workshop window forwards. So a tool on its last use disappears
correctly and a tool with two or more never loses one. That is the reported
shape exactly.

The host has the mirror problem. Its own workbench use of a box-held tool is not
voiced either; peers see it on their next LOOK. Container-held field state is
snapshot-only in both directions today.

**Who hits it** (enabled GAMMA chain, read 2026-09-13). Craft From Stashes feeds
every consumer box-held items: workshop Craft discharge (`craft_item_remain`),
workshop Repair toolkits, Upgrade kits, cook fuel and partial ingredients
(`obj:set_remaining_uses(uses - amt)`), field repair kits and materials, the
artefact melter, the armor-part refund (`part:set_condition(temp / 100)`), and
field repair of a weapon that itself sits in a stash (`obj_1:set_condition`).

**Second cause, separate: the gate window depends on chain position.**
[xrr_patch_workshop.script:38](../../../xrRazom/gamedata/scripts/xrr_patch_workshop.script:38)
captures the chain in `on_game_start`. axr_main runs `on_game_start` in file
order ([axr_main.script:317](../../../gamedata/scripts/axr_main.script:317)), so a
`zzzzzz_*` mod that also binds there wraps *us* and runs outside both gates.
Two enabled links do:

- `zzzzzz_craft_use_low_cond_nearby_stashes` releases degradable stash
  ingredients itself before calling into our wrapper.
- `zzzzzz_ui_workshop_nearby_stashes` wraps Repair; its armor branch never
  calls through, so its part releases, refund writes and toolkit discharges all
  run outside the window.

Three entry points were never gated at all and now consume stash items: field
repair `item_repair.UIRepair:OnRepair` (the design doc's "never reaches alife"
claim predates Craft From Stashes), `grok_artefacts_melter.UIRepair:OnRepair`,
and `UIWorkshopUpgrade:Upgrade`.

## 3. Classification

Both are general gaps, not mod patches:

- **A.** "A peer writes a field on a container-held item" has no path to the
  host. One seam arm covers every dialog-driven write that discharges, sets
  uses or sets condition on a stash item, now and later. Dialog-driven, not
  any write: the arm is scoped to the window B opens (§4), because the peer's
  own binder writes on box children too and those are cache, not truth.
- **B.** "A mod binds later than us" defeats a method-captured window. Anchoring
  the gate where the click is delivered removes the dependence on load order for
  every dialog at once.

## 4. Design A: forward container-held field writes (C++)

### The window

The peer's own `bind_item` ticks `item_condition[id]` / `item_uses[id]` for
every online degradable item, box children included, and restores them with
`set_condition` / `set_remaining_uses` on the first update after every spawn
(`bind_item.script:158-173`, base archive). On the peer those tables are a
cache of host state. Remaining
uses are not on the CSE, so a box child that goes offline on the peer while the
host discharges it comes back at max uses and is then restored to the peer's
stale count. Today that restore is peer-local and the next LOOK corrects it. An
unscoped arm would forward it, the host would apply it and fan it out, and the
host's charge would come back: the reported bug in reverse.

So the peer arm is open only inside the window the workshop chain runs in. The
two Lua gates `run_peer_chain` opens today (`SetClientCreateBypass`, the
Lua-local `_release_forwarding`) collapse into **one C++ flag**,
`XrrNetManager::set_peer_chain_window(bool)`, exposed as
`XrrNet():SetPeerChainWindow(on)`; `_G.alife_release` reads it back through
`XrrNet():PeerChainWindow()` where it read `_release_forwarding`, and the client
create bypass reads the same flag. One window, three consumers (create,
release, the field arm below). Writes from time events outside a click stay
unforwarded, which is the same width B already accepts.

### Peer seam

In `xrr_on_remaining_uses_changed` and `xrr_on_item_condition_set`, when
`xrr_own_item_to_voice` returns null on a **peer** and the window is open, try
a second gate:

```cpp
// Side-agnostic rename of xrr_host_container_held_item: a live CInventoryItem
// whose H_Parent is a CInventoryBox or a dead CEntityAlive. Live NPCs and
// avatars stay excluded.
static CInventoryItem* xrr_container_held_item(u16 item_id);
```

The new arm repeats the two exclusions `xrr_own_item_to_voice` applies
(`xrr_verb_applying()` and the anim-prop section test). Condition keeps the
existing per-item 1 % rate cap (`s_item_condition_sent`). Then:

```cpp
xrr_send_container_mutate(parent_id, item_id, INV_F_REMAINING_USES);   // or INV_F_CONDITION
```

The local write stays as it is: the peer already applied it, the host's forward
excludes the sender, so nothing comes back.

### Wire

New `ITEM_INTENT` op in [xrr_net_rpc.h:115](../../../src/xrGame/xrRazom/net/xrr_net_rpc.h:115),
`XRR_INTENT_CONTAINER_MUTATE = 13`, routed to `xrr_handle_container_intent` in
the `dispatch_one` switch beside DETACH_ADDON / UNLOAD / DISASSEMBLE. Payload
after the op byte, same head as its siblings:

```
u8  kind        classify_container(parent): Box or Corpse only; Npc refused at the sender
u32 cont_id
u16 item_id
u16 mask        INV_F_REMAINING_USES | INV_F_CONDITION only
... fields      xrr_write_inv_fields(w, mask, XrrItemSnapshot::from_item(itm))
```

Sender `xrr_send_container_mutate(u16 cont_id, u16 item_id, u16 mask)` lives in
`xrr_container_sync.cpp` beside `xrr_send_container_detach_addon`
([xrr_container_sync.cpp:1397](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:1397)),
declared in its header, sends via `send_up_or_fanout`. No inflight mark: a
mutate expects no answer.

This is a new op value in an existing message's payload, so
`XRR_PROTOCOL_VERSION` in `xrr_net_handshake.cpp` is bumped. Read it there.

### Host handler

In `xrr_handle_container_intent` ([xrr_rpc_npc_trade.cpp:119](../../../src/xrGame/xrRazom/net/xrr_rpc_npc_trade.cpp:119)),
a fourth branch before the TAKE/PUT block:

1. Host only. Read `item_id`, `mask`, `xrr_read_inv_fields(rd, mask, diff)`.
2. Refuse loudly (one `Msg`) if `mask` carries anything outside the two allowed
   bits, or if the CSE's `ID_Parent` is not `cont_id`, or if that parent is a
   live entity (`xrr_container_held_item` shape on the CSE: box, or dead
   entity). The host actor's own items fall out of the next step.
3. `xrr_apply_item_state(item_id, mask, diff)`
   ([xrr_possession.cpp:1758](../../../src/xrGame/xrRazom/sync/xrr_possession.cpp:1758)).
   It already does the class guard, the live-or-CSE snapshot, the merge and
   `xrr_apply_item_refresh`, and refuses the local actor's own items, which on
   the host is exactly the "not a container" case. No second apply body.
4. `xrr_forward_item_state(item_id, mask, snap, sender)` so every other peer's
   copy follows (`snap` re-read from the item after the apply). PeerDb is
   untouched: this is not the peer's inventory.

### Host's own writes

Widen the host branches of the same two bridges the way the ADDON seams already
are ([xrr_item_intent_send.cpp:522](../../../src/xrGame/xrRazom/net/xrr_item_intent_send.cpp:522)):

```cpp
if (xrr_own_item_to_voice(id) || xrr_container_held_item(id))
    xrr_broadcast_item_state(id, INV_F_...);
```

That makes the host's workbench use reach peers without a re-LOOK, and is the
same fact the peer-originated forward emits, so the two directions converge on
one channel.

### Peer apply and echo safety

`xrr_handle_item_state` → `xrr_apply_item_state`
([xrr_possession.cpp:1758](../../../src/xrGame/xrRazom/sync/xrr_possession.cpp:1758))
already applies to box-held items (it refuses only the local actor's own) and
refreshes an open container panel. `apply_to` writes through
`CInventoryItem::SetCondition` and `CEatableItem::SetRemainingUses`; the bridges
sit on `ChangeCondition`, `CEatableItem::UseBy` and the two script setters
(verified: the only `xrr_on_*` calls in `inventory_item.cpp` and
`eatable_item.cpp` are at lines 155 and 178). A received fact therefore does not
re-enter the seam. No new guard is needed.

### Why this shape

- Not a Lua `utils_item.discharge` override: cook, the part refund and field
  repair write `set_remaining_uses` / `set_condition` directly. The seam catches
  those and `discharge` alike, with no Lua and no per-mod list.
- Not `XRR_INTENT_MUTATE`: it resolves the id against the sender's avatar
  inventory, and an unknown id triggers `REQUEST_INVENTORY` drift recovery
  ([xrr_rpc_player_sync.cpp:829](../../../src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp:829)).
- Precedent: addressed like DETACH_ADDON / UNLOAD / DISASSEMBLE (container kind
  + id, container handler), but **meant like MUTATE**: the peer has already run
  the body, this is a report of a write it made, and the host applies and fans
  out. The siblings are requests the host runs vanilla for; this one is not.

## 5. Design B: anchor the gates at the button callback (Lua)

Every action reaches its body one way: the dialog registers the method with
`AddCallback` at construction (`button_craft` / `button_repair` /
`button_upgrade` in `ui_workshop`, `btn_cook` in `item_cooking`, `btn_repair` in
`item_repair` and `grok_artefacts_melter`). Nothing in the enabled chain calls
`self:Craft()` and friends directly (grep, 2026-09-13). The engine **replaces** a
callback registered for the same control and event
([UIScriptWnd.cpp:52](../../../src/xrGame/ui/UIScriptWnd.cpp:52)).

So `xrr_patch_workshop` stops overriding the four class methods and instead
wraps each dialog's `InitCallBacks`:

```lua
local function gate_button(cls, init_name, control, method)
    local orig_init = cls[init_name]
    cls[init_name] = function(self, ...)
        orig_init(self, ...)
        self:AddCallback(control, ui_events.BUTTON_CLICKED, function(self)
            if XrrIsHost() then return self[method](self) end
            run_peer_chain(self[method], self)
        end, self)
    end
end
```

`self[method]` is resolved at **click** time, so the wrapper runs whatever chain
exists then, including links bound after us. Dialogs are constructed at use,
after every `on_game_start`. No enabled mod overrides any of these
`InitCallBacks` (grep); one that did and called through would still land inside.

Coverage this adds beyond today: Upgrade (releases a last-use kit), field repair
and the melter (release stash materials), and the two `zzzzzz_*` links that
currently run outside. The 0.1 s `UpdateUi` time events and the melter's
re-scan release nothing in this chain, so a click-scoped window is still the
right width; a mod that released from a time event would escape any window, and
that is A's territory, not B's.

`run_peer_chain` opens and closes the one window flag from §4 instead of the
two gates it toggles today.

Melter is GAMMA-only: bind it only when `grok_artefacts_melter` exists.
`xrr_evaluate_parts_for_capture` stays as is.

## 6. What changes

- `src/xrGame/xrRazom/net/xrr_net_rpc.h`: `XRR_INTENT_CONTAINER_MUTATE`.
- `src/xrGame/xrRazom/net/xrr_net_rpc.cpp`: route the op to the container handler.
- `src/xrGame/xrRazom/net/xrr_net_manager.{h,cpp}` + `xrr_net_script.cpp`: the
  peer-chain window flag, replacing the client create bypass flag; Lua
  `SetPeerChainWindow` / `PeerChainWindow`.
- `xrRazom/gamedata/scripts/xrr_core.script`: `_G.alife_release` reads the
  window; `_release_forwarding` and `xrr_set_release_forwarding` go.
- `src/xrGame/xrRazom/net/xrr_item_intent_send.cpp`: `xrr_container_held_item`
  (renamed, side-agnostic), the window-scoped peer arm in both bridges, the
  host widening.
- `src/xrGame/xrRazom/sync/xrr_container_sync.{h,cpp}`: `xrr_send_container_mutate`.
- `src/xrGame/xrRazom/net/xrr_rpc_npc_trade.cpp`: the handler branch.
- `src/xrGame/xrRazom/net/xrr_net_handshake.cpp`: proto bump.
- `xrRazom/gamedata/scripts/xrr_patch_workshop.script`: B.
- `docs/gamma/HOOK_SURFACE.md:86`: the patch's hook list, after B lands.

## 7. Non-goals and follow-ups

- **Partial ammo merge into the workbench stash.** The winning Craft body does
  `alife_create_item(section, stash_obj)` for the remainder. On the peer that
  reaches `xrr_create_direct` under the bypass and spawns a local entity in a
  host-owned box that nothing announces; the next reconcile releases it as
  surplus. A loss, not a dupe. Separate change; the mod already creates into the
  actor when there is no workbench stash, which is the cheap correct behaviour.
- ~~**SE_DATA for box-held items.**~~ Wrong as written: Craft From Stashes lists
  stash weapons in workshop Repair, and Weapon Parts Overhaul's part swap writes
  the parts table on them (GAMMA-verified 2026-09-13: host→peer parts facts
  arrived, peer→host never sent). Folded into A: the parts resync entry records
  whether the window was open at the write (the 100 ms defer outlives the
  click), and the tick reports a box/corpse item through CONTAINER_MUTATE with
  `INV_F_SE_DATA`; the host forwards the blob as received. Wire shape unchanged.
- **The stale claim** in the release-forwarding doc §6 that field repair never
  reaches alife.

## 8. Risks

- **Host voicing volume.** Widening the host arm means every host-side condition
  write on a box child is a candidate fact, including the first-update restore
  that `bind_item` / `item_device` run on every degradable item coming online.
  The 1 % cap suppresses repeats but not the first write per item. Measure
  `ITEM_STATE` in RPC-stats when a large stash comes online (G7); if it is
  noisy, voice only when the value differs from the CSE's, which the restore
  does not.
- **Trust surface.** A peer can now set two fields on any box or corpse item.
  Bounded to those fields and those parents; live NPCs and avatars refuse.
- **Corpse loot timing.** Corpse contents reach a peer only on its LOOK
  (`xrr_ensure_corpse_loot`, then a deferred solicited send); nothing fires at
  death. The host's death_manager condition writes therefore land in the same
  frame as that send. An `ITEM_STATE` for an item the peer does not have yet is
  merged into its parked spawn or refused with one log line. Existing behaviour
  for ADDON; no new failure mode. (Two source comments still describe an
  "unsolicited loot broadcast": `xrr_container_sync.cpp:1937`,
  `xrr_item_se_data.h:65`. Stale; fix in passing.)
- **Outside the window.** A peer-side write on a box child from a time event or
  a scheme is not forwarded. That is deliberate (see §4, the binder restore);
  the next LOOK still corrects the peer.
- **B and the host.** The host branch is a pass-through, so solo and host play
  run the unmodified chain, same as today. A dialog constructed before our
  `on_game_start` would keep the ungated callback; `ui_workshop.GUI` is created
  at first use, after it.

## 9. Verification gates

Host + one peer, GAMMA, same build on both (check exe timestamps first).

- **G1** peer crafts with a stash toolkit of 2+ uses: host shows the charge gone;
  re-LOOK on the peer keeps it gone. The reported bug.
- **G2** peer cooks with stash fuel and a partial stash ingredient: both
  depleted on the host.
- **G3** peer field-repairs with a stash material: material gone on the host
  (B), repaired weapon's condition on the host if the weapon came from a stash (A).
- **G4** peer upgrades with a stash kit at its last use: kit gone on the host (B).
- **G5** peer crafts a stash artefact recipe: the stash artefact is gone on the
  host, no `alife_release refused` in the peer log (B, the `zzzzzz_*` link).
- **G6** host crafts with a stash toolkit: the peer's open stash panel updates
  without a re-LOOK (A, host arm).
- **G7** a large stash comes online on the host: `ITEM_STATE` count in
  RPC-stats stays proportionate (risk 1).
- **G8** solo: all six dialogs byte-identical to vanilla by reading (host branch
  is a pass-through; no session, no seam send).
- **G9** the window holds: peer LOOKs a stash holding a 3-use toolkit, walks
  out of switch range, host discharges it to 2, peer walks back and LOOKs. Host
  still shows 2 and the peer log carries no `CONTAINER_MUTATE` send outside a
  click (the binder restore did not forward).

## 10. Open

- No §9 gate is recorded as run. One GAMMA session checked part refunds (condition) and
  host → peer; it found peer → host parts on a stash weapon dropped (the §7 non-goal was
  wrong), fixed by carrying `INV_F_SE_DATA` on `CONTAINER_MUTATE` with an `in_window` flag
  captured at enqueue. That fix has not been run in-game.
- Review findings deliberately not fixed: a dead peer avatar counts as a corpse container
  (consistent with the other container arms); `remaining_uses == 0` cannot be stated by
  `XrrItemSnapshot::apply_to`; solo dialogs get the callback re-registered (a pass-through,
  accepted by §8).
- The wrapped dialog set is five classes plus `grok_artefacts_melter.UIRepair` when that mod is
  installed, not six unconditionally as §5 and G8 assume.
- Not a sync bug: a workbench part swap never spends a toolkit charge in GAMMA, because Weapon
  Parts Overhaul comments that out.
