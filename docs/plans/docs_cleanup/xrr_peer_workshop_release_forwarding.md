# Ledger: docs/designs/peer-authority/xrr_peer_workshop_release_forwarding.md

Package A (routed here by the scope doc), but the mechanism's home is **`guides/item_sync.md`
"Container-held writes: the chain window"** (package I), which already describes the as-built
window. See verdict.

Paths: `WS` = `xrRazom/gamedata/scripts/xrr_patch_workshop.script`; `CORE` =
`xrRazom/gamedata/scripts/xrr_core.script`; `ER` = `src/xrGame/xrRazom/sync/xrr_entity_release.cpp`;
`NM` = `src/xrGame/xrRazom/net/xrr_net_manager.{h,cpp}`.

## 1. Verdict

**SUPERSEDED / ABSORBED → `guides/item_sync.md` (chain window), not FOLD → peer_world_actions.**
The design's rev-3 shape (two Lua flags, `with_create_bypass` + `with_release_forwarding`,
`_G.xrr_set_release_forwarding`, four class-method overrides collapsing to `_orig` calls) was
built (d98c84117) and then replaced twice:
- 8e6caea53 ("A peer's writes to container-held items reach the host", proto 102): one C++ flag,
  `XrrNetManager::m_peer_chain_window`, replaces the client-create bypass static **and** `xrr_core`'s
  release-forwarding local; the same flag also arms container-mutate forwarding.
- d90208ada ("Workshop gates hang on the button click, not on the class method"): no class method is
  overridden any more; `gate_button` re-registers each dialog's button callback after
  `InitCallBacks`, so mods that wrap the methods later (Craft From Stashes `zzzzzz_*`) still run inside
  the window. Upgrade, field repair and the artefact melter joined.

`item_sync.md` already has steps 1–4 of this. The writer should (a) add the few facts below that it
lacks — in coordination with package I, which owns `item_sync.md` — and (b) give
`peer_world_actions.md` a one-line pointer ("Workshop, cooking and repair dialogs: the chain window,
item_sync.md"). Delete the design. Nothing unbuilt.

## 2. Facts to fold

### As built (all anchored)
- `WS` `run_peer_chain(fn, self)`: `XrrNet():SetPeerChainWindow(true)`, `pcall(fn, self)`,
  `SetPeerChainWindow(false)`, `printe` on error ("an error must not leave the window open for the
  session"). **[item_sync: has "pcall" only via lua_api.md; one clause]**
- `WS` `gate_button(cls, control, method)`: wraps `cls.InitCallBacks`; after the original it calls
  `self:AddCallback(control, ui_events.BUTTON_CLICKED, fn, self)`; on click `XrrIsHost()` → plain
  `self[method](self)`, else `run_peer_chain(self[method], self)`. `self[method]` resolves at click
  time, so later wraps run. **[in item_sync step 1]**
- The re-registration works because `CUIDialogWndEx::AddCallback` replaces an existing callback for
  the same control + event (`ui/UIScriptWnd.cpp`). **[missing; engine fact — `engine/ui-dxml-fonts.md`
  candidate (package E) or one clause in item_sync]**
- Dialogs gated (`WS` `on_game_start`): `ui_workshop.UIWorkshopCraft` `button_craft` → `Craft`,
  `UIWorkshopRepair` `button_repair` → `Repair`, `UIWorkshopUpgrade` `button_upgrade` → `Upgrade`,
  `item_cooking.UICook` `btn_cook` → `OnCook`, `item_repair.UIRepair` `btn_repair` → `OnRepair`,
  and `grok_artefacts_melter.UIRepair` `btn_repair` → `OnRepair` when installed. Applied once
  (`_applied`). **[in item_sync, by name only]**
- Solo/host: `XrrIsHost()` is true with no session, so the click runs the plain method. **[missing]**
- Window state: `XrrNetManager::set_peer_chain_window` / `peer_chain_window` (`NM` header comment
  "Open while a peer runs a dialog chain the host authored no answer for"), cleared in
  `reset_session_flags` (`NM`). **[teardown reset missing]**
- What the window opens, three consumers:
  1. Create gate: `xrr_client_alife_create_blocked` returns false while the window is open
     (`mirror/xrr_mirror_registry.cpp`; gate described at `alife_simulator_script.cpp`
     `xrr_gated_create`). **[in item_sync]**
  2. Release forwarding: `_G.alife_release` (`CORE`) — on a peer, for a `xrr_is_host_owned` id, if
     the window is open and the entity is **not a creature and not a squad**,
     `XrrAlife():RequestEntityDespawn(id)` and return true; otherwise log "alife_release refused"
     (silent for creatures) and return false. The creature/squad exclusion is **[missing]** (the host
     refuses creatures and squads run `remove_squad`, so neither forwards).
  3. Container mutate: `xrr_peer_container_mutate_parent` (`net/xrr_item_intent_send.cpp`) only inside
     the window and not while a verb applies; parts resync keeps `in_window` per entry
     (`xrr_enqueue_parts_resync`). **[in item_sync]**
- Ownership rule the forwarding keys on: `host_owns` (`ER`): parent 0 → peer's own; any other parent
  → host's; parentless → host's only if static world seed, a world row, a host creature, a host
  squad, or a player dummy. Exposed as `xrr_is_host_owned` (`xrr_is_host_owned_entity`). **[already in `world_sync_overview.md` "The host decides what is the
  host's"; link, don't repeat]**
- The C++ release gate (`xrr_peer_release_blocked[_se]`, `ER`) sits behind the Lua wrapper and gates
  only the luabind thunks (`alife():release`, `destroy_object`, `xrr_release_entity`,
  `xrr_force_destroy_object`); a forwarded release never reaches it. **[missing; one clause]**
- Host end: `RequestEntityDespawn` → `xrr_world_request_entity_despawn` (no-op on host) →
  `DESPAWN_REQUEST` → `handle_despawn_request` → Lua `OnEntityDespawnRequest` (`xrr_net_server.script`):
  `XrrIsHosted()` only; refuses 0/65535, a missing entity, a creature, a player avatar; beds clear
  their sleep spot and `item_tent` tables; else `alife_release(se)`. **[guide has the bed half; the
  refusal list is missing]**

### Decisions worth keeping
- **Scoped, never global.** The default refusal of a host-owned release on a peer is load-bearing
  (corpse loot, hideout furniture, mod sweeps); only a dialog click opens the window.
- **Run the mod chain, don't re-implement it.** The old peer branches re-implemented vanilla (two
  sources of truth; lost `Keep Crafting Window Opened`; hand-copied `local` constants). The peer now
  runs the identical chain; only the window differs.
- **Gate the click, not the method.** `on_game_start` captures in file order, so a `zzzzzz_*` mod
  binding after us wrapped our gate and ran outside it (Craft From Stashes releases its stash
  ingredients in its own body). The button callback is resolved on `self` at click time.
- **No new wire slot.** `DESPAWN_REQUEST` and `OnEntityDespawnRequest` already existed.

## 3. Open items and where each goes

| Item | State | Goes to |
|---|---|---|
| Re-entrancy: flags are process-wide bools; nested use restores early; "consider a depth counter" | still one bool (`m_peer_chain_window`), set true/false by `run_peer_chain`; a nested `run_peer_chain` would close the window on the inner return | item_sync known gaps (one line) or drop: nesting needs a click inside a click |
| Asynchrony: a forwarded release is not gone synchronously; a mod re-reading after release sees it | unchanged by design | item_sync known gaps |
| Scope width: every host-owned non-creature release inside the click forwards | unchanged | item_sync decisions (the accepted trade) |
| Trust: `OnEntityDespawnRequest` releases any non-creature, non-avatar id a peer names | unchanged; widened by the window | item_sync known gaps / code_issues (D-WR1) |
| "Does any GAMMA workshop mod release an entity it does not own, relying on the refusal?" | unknown | memory open item or drop |
| G1, G4, G6 not run; G2 F9-after-craft not re-run | no record | in-game status questions |

## 4. Contradictions (index in `contradictions_A.md`)

- **WR1.** Design §4: forwarding flag is Lua-only (`_release_forwarding` in `xrr_core.script` +
  `_G.xrr_set_release_forwarding`). Code: no such symbol; `alife_release` reads
  `XrrNet():PeerChainWindow()`, a C++ manager flag (8e6caea53). Settled; fold the code.
- **WR2.** Design §2/§4: create side via `xrr_set_client_alife_create_bypass` +
  `with_create_bypass`. Code: no such function; the same window flag lifts the create gate
  (`xrr_client_alife_create_blocked`). Settled.
- **WR3.** Design §1/§4/§5: four class-method overrides (`Craft`, `Repair`, `OnCook`, `OnRepair`)
  collapse to `_orig` calls inside the window. Code: no method override; button callbacks re-bound
  for six dialogs incl. Upgrade and the melter (d90208ada). Settled.
- **WR4.** Design §8: "Re-entrancy … `with_create_bypass` has this today; consider a depth counter".
  Code: still a bool, now one flag instead of two. Risk unchanged in kind. Settled (open item).
- **WR5.** Design §3 cites `host_owns` with three lines (parent 0 / parent set / "per-channel tests").
  Code: same first two lines; the parentless branch is now static seed, world row, host creature, host
  squad, player dummy (`ER`). Settled.
- **WR6 (other package's doc).** `gamma/SUPPORT_STATUS.md` "Class-level open items" #3 and the
  `143- Keep Crafting Window Opened` row: "`xrr_patch_workshop` captures its originals at file
  scope". Code: it captures no original at all; `gate_button` wraps `InitCallBacks`. Stale → package G.
  `gamma/INVESTIGATION_RESULTS.md` row 143 (REVIEW, "who-wraps-whom") is moot for the same reason.

## 5. Suspected code defects

- **D-WR1 (low).** `OnEntityDespawnRequest` accepts any non-creature, non-avatar id from any peer at
  any time, not only inside a click; the peer-chain window is a peer-local flag, so the host cannot
  tell a windowed forward from any other request. Trust surface, not a bug today.

## 6. Wrong code comments

None found. (`WS` header and comments, the `alife_release` window comment in `CORE`, the
`alife_simulator_script.cpp` gate comment and the `NM` accessor comment match the code.)

## 7. In-game status claims to confirm

From the design's status line and §7 (2-machine GAMMA, 2026-08-15, before the two rewrites):
1. G2 ✅ peer craft with a container-owned ingredient; G3 ✅ peer craft from a container; G5 ✅ host
   craft unchanged. These ran on the **pre-d90208ada** shape — re-run since the click gate?
2. G1 ⬜ peer craft: window stays open (Keep Crafting Window Opened)?
3. G4 ⬜ low-condition-first selection on the peer (`craft_use_low_cond`)?
4. G6 ⬜ solo: all flows vanilla?
5. G2 tail: F9 after a peer craft — consumed ingredients stay gone?
6. Upgrade, field repair (`item_repair.UIRepair:OnRepair`) and the artefact melter through the
   window — any in-game record? (Added in d90208ada.)
