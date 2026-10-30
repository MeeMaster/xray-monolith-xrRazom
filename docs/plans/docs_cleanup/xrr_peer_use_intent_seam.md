# Ledger: docs/designs/peer-authority/xrr_peer_use_intent_seam.md

Package A, target `docs/guides/peer_world_actions.md` (section "Use-intent verbs" + a new
Decisions section). The mod-author API half already lives in `guides/modding_guide.md` §6
(package M's file; nothing here needs it changed).

Paths: `UI` = `xrRazom/gamedata/scripts/xrr_use_intent.script`; `RW` =
`src/xrGame/xrRazom/net/xrr_rpc_world.cpp`; `HF` = `xrr_patch_hideout_furniture.script`; `HFE` =
`xrr_patch_hf_expansion.script`; `HFG` = `xrr_patch_hf_gadgets.script`; `PC` =
`xrr_patch_client.script`; `NS` = `xrr_net_server.script`. Mod sources: GAMMA MO2 `mods\` (root from
`build.local.ps1`: `D:\GAMMA`).

## 1. Verdict

**FOLD → `guides/peer_world_actions.md`** (confirmed). Every mechanism in the design is in the tree;
the guide already carries most of it. What remains is decisions and policy the guide lacks (§3),
plus a handful of as-built facts (§2). Nothing unbuilt remains as a *design*: the §10 opens are test
status, small code gaps and one never-done cleanup (backpack poll), which go to known gaps / memory.
Not TRIM.

## 2. Facts to fold

### The envelope (guide: "Use-intent verbs")
- Wire `str verb, u32 obj_id, u8 state, str args`, peer→host reliable (`xrr_world_send_use_intent`,
  `RW`; `send_to_host_reliable`). **[in guide]**
- The Lua binding takes `u16 obj_id` (`lua_world_send_use_intent`, `net/xrr_net_script.cpp`), so the
  `u32` on the wire never carries more than 16 bits; luabind casts the Lua number with
  `static_cast<unsigned short>` (`src/3rd party/luabind/detail/policy.hpp`), so 65536 sends 0.
  **[missing]** — needed for the MEM1 correction (see `memory_A_notes.md`).
- Host `handle_use_intent` (`RW`): drops on a non-host with `intent reached a peer — dropped`;
  resolves the sender from the **connection** (`get_player_manager()->netid_by_conn(sender)`), pushes
  it as a decimal string (`xrr_lua_push_u64_str`), calls `OnWorldUseIntent` = `dispatch` (`UI`,
  last line). Sender identity is therefore not a payload field and cannot be claimed by the peer.
  **[guide has the dispatch; "from the connection, not the payload" is missing]**
- `dispatch` (`UI`): `XrrIsHost()` gate (true in solo too), unknown verb → `printe` "unknown verb …
  dropped"; does **not** check the fixture is online (comment: "Whether the fixture must be online is
  each handler's concern"). **[presence half missing — see §3 D4]**
- `register` overwrites with a log line ("re-registered (overwrite)"). **[missing; one clause]**
- `request` (`UI`): resolve first, `on_ready` synchronously if it already resolves (host/solo
  fall-through); key `verb..":"..obj_id`; `inflight` no-op only when `resolve` is given; boolean
  `state` → 0/1; poll via `CreateTimeEvent("xrr_use_intent", act_id, poll_s)` +
  `ResetTimeEvent`, defaults 12000 ms / 0.5 s; give-up `printe` "never resolved — giving up".
  **[in guide + modding_guide §6]**
- `requester_avatar(sender_netid)` (`UI`): `XrrPlayers():PeerAvatarId` → `level.object_by_id`, nil
  without a live avatar. Users: `xrr_patch_wpo`, `xrr_patch_mags_redux`, `xrr_patch_pba`,
  `xrr_patch_companions`. **[in modding_guide §6.5; guide missing — optional]**
- `host_bridge` (`UI`): `XrrIsHosted()` only, skips an unchanged value. **[in modding_guide]**
- Resolvers: `linked_box_resolver(key, mirror_fn)` (se_object bridge key) and
  `mdata_box_resolver(table_key)` (WORLD_MDATA mirror), both through `box_resolver` (`IsInvbox`
  check). `open_box_when_online` polls 0.1 s, gives up after 10 s default. **[in guide]**

### Response path
- No verb has a reply message. Results land in replicated state: creation rows, item facts,
  se_object bridge keys, `TouchWorldMData`, map spots, `SendGiftSection` for pickups. **[in guide
  "In short"]** The principle "never a new response message" as a *rule* is **[missing]** → §3 D1.

### INTERACT and PEER_STASH_DEPLOY stay what they are
- `INTERACT` is a symmetric state event, relayed by `send_up_or_fanout`; `handle_interact` (`RW`)
  knows only type 2 (button → `OnPlayerSwitchButton`) and the else branch (→ `OnPlayerInteracted`,
  campfire typea 0). No hideout-furniture branch exists in `OnPlayerInteracted`
  (`xrr_net_client.script`). **[missing]**
- `PEER_STASH_DEPLOY` (`net/xrr_msg_table.h` row comment "backpack/tent/sleepbag; the host mints +
  marks") serves vanilla flows only: backpack `UICreateStash:OnAccept`, Quick Release, sleeping bag
  stub, tent, and `itms_manager.use_place` with the `__no_spot` sentinel (`PC`; host
  `OnPeerStashDeploy`, `NS`). Furniture placement rides `hf:place`. **[guide covers only beds; the
  backpack, Quick Release and `use_place` deploys are missing — see guide_check_A G6]**

### Hideout Furniture specifics not yet in the guide
- `host_pickup` (`HF`) refuses when the workbench's linked stash is **offline host-side** (it needs the
  live box to test emptiness), clears `workshop_stashes[obj_id]`, releases the box, then
  `TouchWorldMData("workshop_stashes")` ("Both ids may now recycle"). Condition for the gift: live
  binder `wrapper.fuel` first, then `hf_data.condition`, then 1. **[guide has teardown; offline
  refusal + condition order missing]**
- Empty-first is enforced only for the **workbench** box: `peer_pickup` resolves through
  `workshop_stashes` only, and `host_pickup` checks only `workshop_stashes`. Stove and harvester
  fixtures are picked up without a box check. **[guide says "a fixture with a linked box" — wrong,
  see contradiction UI1]**
- `hf:stove_stash` and `hf:harvester_stash` host handlers refuse when the fixture is offline
  host-side (`level.object_by_id`, `HFE` `host_stove_stash`, `HFG` `host_harvester_stash`), with no
  fallback. **[missing; it is the presence contract's binder-level case without a fallback]**
- `UICookStove:UseCook` is wrapped on the peer: it runs vanilla only once the link resolves, else a
  "still syncing" message (`HFE` `peer_use_cook`); `start_dialog` warms the link (`peer_warm_stash`).
  **[missing]**
- Showcase display map also refreshes from a 5 s `display_pump` (radius 30 m) on the peer
  (`HFG` `on_game_start`). **[guide mentions only the net_spawn refresh; add the 5 s fallback]**
- hf radio verbs `hf:radio_power` / `hf:radio_volume` / `hf:radio_channel` (`xrr_patch_hf_radio`)
  are in the guide's table, not in the design. **[in guide]**

## 3. Decisions worth keeping (guide has no Decisions section today)

- **D1 Authority split.** The requester runs the actor half, the host runs only the world half, and
  the answer is replicated state or an existing targeted channel (the gift), never a new response
  message. Host handlers are therefore never the mod's function verbatim when it mixes halves
  (`toggle_light` would degrade the host's matches; `wrapper:pickup()` would mint into the host's
  actor). **Why:** one authority per half; the gate already lets a peer create into its own actor.
- **D2 Pickup is single-authority.** The host reads the authoritative condition, runs the release
  and gifts the item; the peer never mints on "entity gone". Rejected alternative (rev 2): peer mints
  when the fixture disappears — "gone" cannot attribute *why*, so two-peer and host-vs-peer races
  dupe, and a timeout then late release loses the item.
- **D3 Failure policy per verb class** (code-consistent as checked):
  | Class | On host miss / timeout / crash | Policy |
  |---|---|---|
  | Fire-and-forget toggles (`hf:lamp_toggle`) | actor half spent, no echo | accepted skew; self-heals on the next hf_data flush |
  | Stash materialization (`hf:*_stash`) | poll gives up loudly | retryable: click again |
  | Pickup (`hf:pickup`, `gs:pickup`, `xrr:stash_pickup`, `anomstash:pickup`) | host decides both halves | never loss-favouring |
  | Deploy / placement (`hf:place`) | source item held until the fixture resolves (`on_ready` releases it) | dupe-favouring; loud give-up with the item intact |
  Accepted limit, all classes: a host save rollback restores world state while PeerDb keeps peer
  inventory, so a pickup before the rollback dupes and a placement loses the fixture but keeps the
  item. Not solvable inside this seam. (Backpack deploys are release-first, loss-favouring, kept
  because `inv_backpack` creation does not fail in practice.)
- **D4 Presence contract.** The dispatcher never requires the fixture online. Each handler is
  se-level (works on the server entity / `se_save_var` / mdata: `hf:lamp_toggle`, `hf:pickup`'s
  release) or binder-level (`hf:lamp_refuel` writes `wrapper.fuel`, falls back to
  `hf_data.condition = 1.0` when the binder is absent). Matters because a fixture on a level the host
  is not on is offline host-side while online on the peer. As built, `hf:stove_stash`,
  `hf:harvester_stash`, `xrr:stash_pickup` and a linked-box `hf:pickup` are binder-level **without**
  a fallback: they refuse (retryable) when the host does not hold the object online.
- **D5 Hook at the mod's consequence function, per mod.** Not at `ui_on_interaction` (the entry:
  it opens a local, peer-safe dialog), not a generic `bind_hf_base:use_callback` wrap (nothing generic
  to do, HF-only), not the `hf_obj_manager` choke point (peer binders write `condition` through it
  every frame, so a forward-all hook would spam verbs from simulation noise). For placement, wrap
  `create_object`: `hf_on_furniture_spawn` fires inside `create_object` after the gated create, so it
  never runs on a peer. Cost accepted: per-button wraps pin the mod release (`HF` header "Pinned to
  the current mod release").
- **D6 Names on the wire, no central table.** A verb is born when a script registers it; a dynamic
  id cannot ride a fixed-shape message. Rejected: locally derived bytes (silent mis-route when the
  two machines register different sets, which a script-only addon does without moving the config
  fingerprint) and a host-synced name→byte table (join state whose only job is compressing a
  string). Verbs are user clicks, so the string costs nothing. A patch-set difference surfaces as the
  host's loud "unknown verb" drop.
- **D7 INTERACT stays symmetric state events only; PEER_STASH_DEPLOY stays vanilla-only.** Requests
  and state events are different messages; an asymmetric request on INTERACT was fanned out to peers
  that could only no-op it. Placement and showcase mount are verbs with `args`, so the deploy
  message never generalizes. Migrating the vanilla stash deploy itself onto a verb is a
  no-pressure cleanup, not a plan.
- **D8 Trap: a container take and a use-intent sent in the same Lua call arrive out of order.**
  A peer's takes are frame-coalesced (`xrr_tick_intent_takes`, `sync/xrr_container_intent.cpp`,
  flushed from `XrrNetManager::update`, `net/xrr_net_manager.cpp`); `request()` sends inline on the
  same reliable lane, so the host sees the verb first. Send the intent a frame later.
  `xrr_patch_autolooter.script` `request_delete_when_settled` is the example (the delete waits for the
  next poll after the loot pass). Belongs in the guide (or modding_guide §6.5 — package M decides).

## 4. Open items and where each goes

| Item (design §10 / found) | State in the tree | Goes to |
|---|---|---|
| `hf:lamp_refuel` untested; offline-lamp fallback never ran | code present (`HF` `host_lamp_refuel`) | in-game status question; † on the lamps paragraph if unconfirmed |
| Piano / radio dialog pickups wrapped, untested | wrapped (`HF` `on_game_start`) | status question |
| Stove + harvester stash verbs no recorded test | present | status question |
| `gs:throw` with `state == 0` (drop) untested | present (`xrr_patch_glowstick` `host_throw`) | status question |
| Backpack quick-release poll never migrated | still hand-rolled: `actor_on_item_use` handler, `CreateTimeEvent("xrr_qr_backpack", …, 0.25)`, 60 attempts ≈ 15 s, `iterate_nearest` 2 m (`PC`) | guide known gaps (one line) or drop as a non-plan (D7) |
| `xrr:stash_pickup` refusal hard-coded English | **still**: `"Empty the stash before packing it up."` (`PC`, `actor_on_stash_remove`). Same class: `"Empty the workbench stash before packing it up."` (`HF` `peer_pickup`), `"The stove's storage is still syncing — try again."` (`HFE` `peer_use_cook`). `"I don't have any fuel for this."` (`HF` `peer_refuel`) is the mod's own English, kept verbatim | `code_issues_to_revalidate.md` (locale) + `coop_ui.md` known gaps cross-ref (package U, done — writer adds one line or the governing session does) |
| `UICookStove:Pickup` unwrapped | **still** unwrapped (no `Pickup` in `HFE`); its button is commented out in the mod (`ui_stove_furniture.script` `InitCallbacks`, `--self:AddCallback("btn_pickup", …)`) | guide: one line under Linked stashes |
| `stove_stashes` not torn down on pickup | true: `host_pickup` handles only `workshop_stashes` | see defect D-A2 below |
| Showcase `+0.15` lift on pinned items | not located in the xrRazom tree (no grep hit for `0.15` in `HFG`) | drop, or memory if the user wants it kept |
| Harvester: peer can't open its stash / peer pickup hands artefacts to the host | the open is closed by `hf:harvester_stash`; the pickup half is **not** closed (D-A1) | status question + code_issues |
| §2 hazard: harvester production `alife_create` on a peer | the current Gadgets copy guards it (`pcall(function() alife_create_item(pick, stash_obj) end)`, `bind_artifact_harvester.script`; display create nil-checked) | drop |
| §7 step 3: verify container-take coverage of the stove's bulk `transfer_item` before the stove patch | no record of the check; the stove cook moves the whole box to the actor and back on `GUI_on_hide` (`ui_stove_furniture.script` `GiveStashToActor` / `return_items`) | status question; else guide known gap |

## 5. Contradictions (index in `contradictions_A.md`)

- **UI1.** Guide "Picking up": "A fixture with a linked box is picked up only when the box is empty,
  and the host checks again." Code: only the workbench's `workshop_stashes` box is checked
  (`HF` `peer_pickup` → `peer_resolve` = `mdata_box_resolver("workshop_stashes")`; `host_pickup`
  reads only `workshop_stashes`). **Settled by code**: the guide narrows to the workbench.
- **UI2.** Design §5/§6: `request()` dedupes double-clicks for every request. Code: only requests with
  `resolve` (`UI` `request`). Guide already says so. Settled; nothing to fold.
- **UI3.** Design §1/§6: the backpack poll and D5's `peer_with_stash` migrate onto the helper. Code:
  `peer_with_stash` is gone (`HF` uses `request` + `mdata_box_resolver`); the backpack poll was not
  migrated (`PC`). Settled; open item above.
- **UI4.** Design §2: workbench resolve via a bridge key/`peer_resolve` over `se_object`. Code: the
  workbench resolves from the `workshop_stashes` WORLD_MDATA mirror (`mdata_box_resolver`), with
  `TouchWorldMData` after host writes (`HF` `host_get_stash`). Settled (guide right).
- **UI5.** Design §5 "proto bump" for the slot. Code: the slot is a table row with no wire value; the
  table fingerprint covers the message set (`net/xrr_msg_table.h` header). History; not folded.

## 6. Suspected code defects (for `code_issues_to_revalidate.md`)

- **D-A1 (medium-high).** A peer's `hf:pickup` of a non-empty artifact harvester hands the box
  contents to the **host** player. `host_pickup` (`HF`) checks only `workshop_stashes`, then
  `alife_release_id(obj_id)`; the harvester binder's `net_destroy` runs
  `cleanup_harvester_stash(obj_id, true)`, which transfers every item to `db.actor` before releasing
  the box (`bind_artifact_harvester.script` `artifact_harvester_wrapper:net_destroy`,
  `cleanup_harvester_stash`). Read, not run. Same shape for the stove only partly: no hand-over, but
  the box is left alive with a dangling `stove_stashes` entry (the mod's own `Pickup` would have
  emptied it; that button is dead). Fix direction: empty-first for every linked-box fixture, not just
  the workbench.
- **D-A2 (medium).** A peer's stove pickup orphans the stove's box host-side (box stays,
  `m_data.stove_stashes[stove]` stays). §10 calls this "matching the host's own vanilla path" — but the
  host's vanilla pickup is also the generic hf pickup (the stove dialog's own `Pickup` is unreachable),
  so both orphan it. Low gameplay cost; contents become unreachable.
- **D-A3 (low).** `dispatch` (`UI`) applies no id bound: an `obj_id` of 0 (or a Lua number ≥ 65536,
  which the u16 binding wraps to 0) names the **host's** actor on the host. Handlers validate
  individually (`xrr_patch_pba` `creature()` refuses `AC_ID` and ≥ 65535). Any bound must keep 65535
  passable: `xrr_patch_companions` uses `ALL = 65535` as a sentinel.
- **D-A4 (low).** `handle_despawn_request` (`RW`) does not check `rd.good()` nor `is_host`; the Lua
  `OnEntityDespawnRequest` gates on `XrrIsHosted()` and refuses 0/65535, so harmless today.

## 7. Wrong code comments

None found in the use-intent files. (`UI` header and comments match the code.)

## 8. In-game status claims to confirm

From design §10 ("User-verified on two machines"):
1. Confirmed per §10: lamp toggle (wire ~13 ms round trip), lamp pickup with the gift, crate pack-up
   after emptying, `hf:place`, workbench pickup, showcase mount. **Still true on the current build?**
2. `hf:lamp_refuel` (incl. the offline-lamp fallback) — ever run?
3. Piano and radio dialog pickups — ever run?
4. `hf:stove_stash` and `hf:harvester_stash` — ever run? (incl. stove cook from the box)
5. `gs:throw` with state 0 (dropping a glowstick from the inventory) — ever run?
6. Harvester: can a peer open its stash; does a peer pickup of a stocked harvester give the artefacts
   to the host (D-A1)?
7. `hf:radio_*`, showcase unmount, `anomstash:*`, `campfire:place` — not in the design's list; any
   in-game record?
