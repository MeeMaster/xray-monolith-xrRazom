# Review A: docs/guides/peer_world_actions.md (phase 4)

Independent review of the working-tree rewrite against the code, the three deleted designs
(`git show HEAD:docs/designs/peer-authority/…`) and the package-A ledgers. Code paths are relative to
the repo root. Lua = `xrRazom/gamedata/scripts/`.

Counts: **1 error, 1 loss, 11 precision, 3 style.**

## Findings

### R1 (error): "only when the mod function it serves exists" is false for two patches

> Registered verbs, by patch. A patch registers a verb only when the mod function it serves exists.

Code: `xrr_patch_gso.script` registers `gso:corpse_stash` at file scope, before any mod check; the
handler later no-ops when `orig_npc_on_use` is nil. `xrr_patch_wpo.script` registers
`wpo:fieldstrip` and `wpo:replace_part` at file scope as well, with no mod check. Every other patch
does gate its registration: `on_game_start`/`install` presence checks in HF, HFE, HFG, glowstick,
aysd, mags, pba and the rest.

Why it matters: Decisions that stand says "a patch-set difference shows up as the host's 'unknown
verb' line". For gso and wpo the host never prints that line. The verb is registered, and it either
does nothing without logging (gso) or runs against vanilla `item_parts` (wpo).

Fix: "Most patches register a verb only when the mod function it serves exists. `xrr_patch_gso` and
`xrr_patch_wpo` register at file scope, so a host without those mods does not log 'unknown verb' for
them." Alternatively, move both registrations behind the mod check, which is a code change outside
this package.

### R2 (precision): Quick Release order is reversed

> releases the backpack item first, sends the deploy, then polls every 0.25 s, 60 times

Code (`xrr_patch_client.script`, the `actor_on_item_use` handler for `itm_actor_backpack`):
`SendPeerStashDeploy(...)` runs first, then `alife_release_id(b_id)`, then the poll. "Release-first"
means the release happens before the host confirms anything. It does not mean the release comes
before the send.

Fix: "sends the deploy and releases the backpack item without waiting for the box, then polls every
0.25 s, about 60 times (≈15 s), …"

### R3 (precision): `xrr_is_remote_authored` also holds for avatars

> skips `CScriptBinder::shedule_Update` for `xrr_is_remote_authored`, and that predicate holds only
> for a live mirror.

Code (`src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp` `xrr_is_remote_authored`): it returns true
for `CLSID_XRR_PEER_AVATAR`, or for `xrr_is_npc_mirror(o) && xrr_peer_world_live(...)`. The second
term means alive and not inside a host-driven `Die()`.

Fix: "…and among mirrors that predicate holds only for a live one (it also holds for every avatar)."

### R4 (precision): `PEER_NPC_USE` trusts the netid in the payload

The guide stresses that `WORLD_USE_INTENT` takes the sender from the connection "so a peer cannot
speak for another player". It does not say that `PEER_NPC_USE` works the other way:
`xrr_handle_peer_npc_use` (`src/xrGame/xrRazom/sync/xrr_npc_use.cpp`) reads `u64 sender` from the
payload and resolves the avatar with `dummies().host_id(sender)`, as `PEER_NPC_HIT` does. A reader
who has just read step 2 of the use-intent flow may assume the same guarantee holds here.

Fix (step 2 of `PEER_NPC_USE`): "…resolves the avatar from the payload's netid (not the connection,
as `PEER_NPC_HIT` does), re-checks…"

### R5 (precision): "Pickups … never loses the item" overstates

> | Pickups (…) | the host decides both halves | never loses the item |

The ledger (D3) and the design say "never loss-favouring". The host releases the object and then
calls `SendGiftSection`. If the requester disconnects between the two, the item is still lost. The
row's real claim is that no timeout or race path is designed to lose it.

Fix: "never loss-favouring: no timeout or race loses the item".

### R6 (precision): "The host reads the real condition" does not hold for `xrr:stash_pickup`

> **A pickup has one authority.** The host reads the real condition, releases the object and gifts the
> item;

Code: `host_stash_pickup` (`xrr_net_server.script`) gifts `item_section` with a fixed condition of
`1`. `host_pickup` (HF) and `gs:pickup` do read a real value. The fixed `1` is harmless for a
backpack item, but the sentence states it for every pickup.

Fix: "The host reads the condition (where the item has one), releases the object and gifts the item;"

### R7 (precision): the glowstick gate sentence is ambiguous (text from before the rewrite)

> (gated on the mod's MCM module, provided by `unlocalizer_xrr_glowstick.ltx`)

As written, the `.ltx` seems to provide the MCM module. Code (`xrr_patch_glowstick.script`
`on_game_start`) has two gates. One is `zz_glowstick_mcm.spawn_glowstick`, the mod itself. The other
is `mod_glowsticks()`, its file-local `glowsticks` table, which
`configs/unlocalizers/unlocalizer_xrr_glowstick.ltx` makes module-visible. If that table is missing,
the patch logs "unlocalizer missing" and disables itself.

Fix: "(gated on the mod's `zz_glowstick_mcm` module and on its `glowsticks` table, which
`unlocalizer_xrr_glowstick.ltx` makes module-visible)"

### R8 (precision): "Each patch pins the mod release … in its header"

Code: `xrr_patch_hideout_furniture.script` carries "Pinned to the current mod release" as a comment
above its locals. That comment is not in the header. `xrr_patch_hf_gadgets.script` says "re-check on
a Gadgets update" in its header. `xrr_patch_hf_expansion.script`, `xrr_patch_hf_radio.script` and
`xrr_patch_glowstick.script` have no pin.

Fix: "A patch that copies a mod body notes in a comment that its wraps must be re-checked on a mod
update." Or drop the sentence.

### R9 (precision): "Handlers check ids themselves" overstates

> Handlers check ids themselves (`xrr_patch_pba` `creature` refuses 0 and 65535).

Most handlers rely on `alife_object`/`level.object_by_id` returning nil. Only pba's `creature()`
refuses id 0 explicitly (`id ~= AC_ID and id < 65535`). Under a wrapped id of 0, a handler that calls
`level.object_by_id(0)` gets the host's actor.

Fix: "A handler must check ids itself; `xrr_patch_pba` `creature` refuses 0 (`AC_ID`) and anything ≥
65535."

### R10 (precision): the harvester gap leaves out the offline-box case

> For the harvester, the mod's `net_destroy` cleanup moves the box contents to `db.actor`, the host
> player

Code (`D:\GAMMA\mods\470- Gadgets for Hideout Furniture - DoktorDauerfeuer\gamedata\scripts\bind_artifact_harvester.script`
`cleanup_harvester_stash`): the contents are transferred only when `get_object_by_id(stash_id)`
resolves. After that it always calls `alife_release_id(stash_id)`. If the box is offline on the host,
it is released with its contents, and they are lost.

Fix: "…moves the box contents to `db.actor`, the host player, or, when the box is offline host-side,
releases it with its contents (`cleanup_harvester_stash`)…"

### R11 (precision): the tip-text mechanism contradicts the binding

> There is no prompt in vanilla either: the same line sets the tip text and then clears it.

Code: `self.object:set_tip_text(self.object:set_tip_text(...))`. `SetTipText` returns void, so the
outer call receives `nil`. luabind's `const char*` matcher accepts only `LUA_TSTRING`
(`src/3rd party/luabind/detail/policy.hpp`, the `by_const_pointer<char>`/`<const char>` `match`
lines). As read, the outer call fails to match; it does not clear the text. The in-game fact (no
prompt) is the user's to confirm. The mechanism given for it is not established by the code.

Fix: "There is no prompt in vanilla either (its tip line wraps `set_tip_text` in itself). Don't add
one." Or keep only "There is no prompt in vanilla either. Don't add one."

### R12 (precision): the workbench does not open its box through `open_box_when_online`

> The peer opens the box with `xrr_use_intent.open_box_when_online`, which gives up after 10 s.

That is true for `AccessStash` (workbench), the stove and the harvester. The workbench's main flow
(`peer_use_workshop`, `UseWorkshop`) instead schedules the mod's own
`ui_furniture_workshop.OpenWorkshop` 0.1 s later. Separately, the request poll gives up after
12 s by default.

Fix: "The peer opens the box with `xrr_use_intent.open_box_when_online` (gives up after 10 s); the
workbench's own workshop UI opens through the mod's `OpenWorkshop`, 0.1 s after the link resolves."

### R13 (precision): the "across levels" gap leaves out the workbench pickup

> The stove and harvester stash verbs and `xrr:stash_pickup` likewise cannot serve a fixture the host
> does not hold online.

The presence bullet in Decisions that stand also lists "a workbench pickup" (`host_pickup` refuses
when the linked box is offline on the host).

Fix: "The stove and harvester stash verbs, `xrr:stash_pickup` and a workbench pickup likewise …"

### R14 (loss): "one patch file owns both halves" was dropped

Use-intent design §4 ends: "Per-mod wrapping keeps the host side one-patch-per-mod too: the same
patch file owns both halves." It is the reason the hook-placement decision does not produce shared
host-side code. "Hook the mod's consequence function, per mod" keeps the hook rule and drops this
consequence. The cost is low because CLAUDE.md's one-patch-per-mod rule covers most of it.

Fix (append to that bullet): "The same patch file owns both halves of its verbs."

### R15 (style): "Four traps sit outside it" — trap 1 is inside it

`modding_guide.md` §6.2 already says "compare `state ~= 0`, never truthiness (0 is truthy in Lua!)".

Fix: "Three traps sit outside it, plus one it already states:" or simply "Four traps:".

### R16 (style): "Neither mod" in Linked stashes has no clear referent

> **The host handler runs the mod's own create function.** Neither mod separates creating the box
> from opening it…

The paragraph comes right after a three-row table (workbench, stove, harvester), so "neither"
implies two mods while three rows are listed. The workbench handler (`host_workshop_stash` →
`GetStash`) creates without opening and has nothing to cancel.

Fix: "…The stove and harvester mods do not separate creating the box from opening it…"

### R17 (style): the `xrr_comp` rationale is weak

> (the one verb without a namespace; renaming it would change the wire)

Every verb's name is on the wire, so this does not set `xrr_comp` apart. What a rename would actually
break is mixed-version sessions, because verb strings are not covered by the msg-table fingerprint.

Fix: "(the one verb without a namespace; a rename would break mixed-version sessions, since verb
names are outside the handshake fingerprint)", or drop the parenthesis.

## Decision and open-item coverage (deleted designs)

- **Use-intent §3–§9:** hook placement (§4/F13/F14), names on the wire (§5/§9), INTERACT and
  PEER_STASH_DEPLOY (§5/§9), presence (§5/F4), the failure-policy table (§3/F2/F3/F5/F14), save
  rollback (F6) and the take/verb ordering trap are all present. The per-mod both-halves point is
  missing (R14).
- **Use-intent §10 open items:** each is a Known gap, or the ledger routes it to a status question,
  `code_issues_to_revalidate.md` or a drop. The backpack poll, hard-coded English,
  `UICookStove:Pickup`, the `stove_stashes` orphan and the harvester pickup are all in the guide. The
  showcase `+0.15` lift was dropped per the ledger.
- **Monster-use §4–§5:** the actor-site hook, the relay conditions, `CGameObject::use` over
  `CScriptGameObject::Use`, the eHit gap and all three rejected alternatives are present. Mod 52's
  `db.actor` af_ball degradations are omitted. That matches the ledger's "fold only the corrected
  statement", since they apply to mod 52 standalone only.
- **Workshop release forwarding:** routed to `guides/item_sync.md` (the chain window); the intro
  links there. No item was dropped.

## Links

All resolve: `item_sync.md#container-held-writes-the-chain-window`, `#gifts`,
`#stash-reads-the-world-m_data-mirror`, `#mutant-loot`; `../engine/networking.md#the-world-clock`;
`world_sync_objects.md#classes-with-their-own-rules`; `../gamma/mods/perk_based_artefacts.md`;
`../gamma/mods/immersive_sleep.md`; `modding_guide.md` §6 (heading "6. Changing the world from a
peer"); and every in-page anchor in Contents and in the body (`#decisions-that-stand`,
`#known-gaps`, `#placed-stashes`, `#beds`).

## Confirmed correct

- `handle_use_intent` (`src/xrGame/xrRazom/net/xrr_rpc_world.cpp`) takes the netid from
  `netid_by_conn(sender)` and pushes it with `xrr_lua_push_u64_str`. A peer drops the message with a
  log line. The writer uses `send_to_host_reliable`, wire `str, u32, u8, str`.
- `lua_world_send_use_intent` (`src/xrGame/xrRazom/net/xrr_net_script.cpp`) takes `u16 obj_id` and
  is bound as `SendUseIntent`. luabind converts with `static_cast<unsigned short>(lua_tonumber)`
  (`policy.hpp`), so 65536 becomes 0 in practice on MSVC.
- `xrr_use_intent.register` overwrites with a `printf` log line. `dispatch` checks host and logs an
  unknown verb with `printe`. `inflight` applies only when `resolve` is set.
  `open_box_when_online` defaults to 10 s.
- `host_pickup`: an unresolved netid is refused first. Then the object, `is_world_obj` and
  `item_section` are checked. Condition comes from the binder's fuel, then `hf_data`, then 1. A
  workbench is refused when its box is offline or non-empty. The stash is then released with
  `TouchWorldMData`, the fixture is released, and the gift is sent. `peer_pickup` checks the
  workbench box only.
- `hf:place`: the codec (`key=Tvalue`, b/n/s), euler conversion on the peer, a 3 m
  `iterate_nearest` with known-id exclusion, release in `on_ready`, and `hf_on_furniture_place` not
  fired. Lamp toggle and refuel match the guide.
- `host_stove_stash` and `host_harvester_stash` refuse an offline fixture and use `RemoveTimeEvent`.
  The harvester handler calls `harvester_save_state(m_data)` first. The harvester resolver has no
  `mirror_fn`. `peer_warm_stash` is wired in `start_dialog`; `peer_use_cook` shows the "still syncing"
  message. `UICookStove:Pickup`'s button is commented out in the mod.
- `display_pump` runs every 5 s over a 30 m radius. The net_spawn resweep covers weapons within 5 m.
  `respawn_weapon_displays` is inert on a peer. `obj_id` is the item. `xrr_item_is_fixed` tests
  `isFixed()` on every element.
- `use_place` uses the `__no_spot` sentinel, which `OnPeerStashDeploy` handles with no spot and no
  bookkeeping. The `xrr:stash_pickup` peer and host halves (player-created, online, empty, spots
  removed, release, gift) match. So do the sleeping-bag stub 65535 with its spot-wrap, the tent
  override, `patch_sleepbag_packup`, `OnEntityDespawnRequest` and `is_bed_section`.
- `PEER_NPC_USE`: the `CActor::ActorUse` relay, the conditions in `xrr_relay_mirror_npc_use`
  (peer, session active, `xrr_is_npc_mirror`, `g_Alive`, `cast_base_monster`), the host refusing
  id 0, the re-check, and `target->use(proxy)`. `GameObject.cpp` `shedule_Update` gates on
  `xrr_is_remote_authored`. `CScriptGameObject::Use` has the `StartCarBody` tail
  (`script_game_object.cpp`, bound in `script_game_object_script2.cpp`).
- Vanilla `bind_monster.script` `use_kick`: power 1, wound, impulse 1000, draftsman `who`,
  registered for `tushkano_s`/`rat_s` while alive. The repo-root `gamedata/` override does not touch
  that part. The GAMMA Reinvention copy has the `use_kick`/`update` wrappers inside `--[[ ]]`.
- `PEER_NPC_HIT_ECHO` has one sender (`xrr_rpc_npc_hit.cpp`, in `xrr_handle_peer_npc_hit`).
  `xrr_patch_companions` uses `ALL = 65535`. The autolooter's `request_delete_when_settled` waits one
  poll after `handle_loot`. `xrr_tick_intent_takes` is called from `XrrNetManager::update`, and both
  carriers use `send_to_host_reliable` on a peer.
- `SLEEP_RADIUS = 4.0` (`xrr_patch_weather.script`). The verb table matches every
  `xrr_use_intent.register` in the tree.
