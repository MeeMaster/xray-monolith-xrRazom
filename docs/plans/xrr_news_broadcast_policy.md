# PDA news broadcast: share by origin, local by default

**Status:** design + GAMMA audit, 2026-09-27. Not implemented. Class: general gap.

## 1. Problem

Every `give_game_news` on the host is queued for all peers
(`script_game_object_inventory_owner.cpp:139` → `xrr_queue_game_news`,
`xrr_rpc_world.cpp:93`). The only exit is an opt-out scope,
`xrr_without_news_broadcast`, applied by hand at six sites; two more sites opt out by
other means (`send_tip = NOOP` in `xrr_patch_wpo`, `without_dialog_sham` in
`xrr_patch_quests`). Peers never broadcast.

Opt-out is the wrong default for a 577-mod pack: every mod that tips the host about
its own inventory, hotkeys, crafting or stats pollutes every peer, and every system
both machines run (task functors, info-gated scans, surge warnings) doubles the line.
Each fix is one more per-site wrap.

The `type` byte cannot tell them apart: `news_manager.send_tip`,
`dynamic_news_helper.send_tip` and DNM all pass 0.

## 2. Audit (GAMMA profile, winning copy of each script)

348 raw grep hits across 111 files (58 mods + base + modded-exes gamedata); 291 real
call sites after removing funnel definitions, comments and dead code. One question
per site: *does the peer's own copy fire this line for its own player?*

| Verdict | Sites | Meaning | Broadcast today is |
| --- | --- | --- | --- |
| LOCAL | 174 | the host player's own action/state | pollution |
| DUP | 25 | the peer fires the same line itself | a doubled line |
| SHARED | 51 | a host-only system; the peer can't produce it | correct |
| UNSURE | 40 | see §6 | — |

(Agent verdicts, with two corrections from xrRazom's own patches: `tasks_defense` 8
DUP → SHARED and the bar arena 16 UNSURE → SHARED, per §4.)

Raw per-site tables (session scratch, not committed): `batch1..5_result.md`.

The SHARED set is small and has one shape: **the line originates in logic that runs
on the host only.** NPC schemes (mirror gate), DNM (silenced on the peer by
`xrr_patch_client.script:650`), and mod systems xrRazom already switches off in an
`apply_peer` (`tasks_defense`, RF packages). The broadcast should follow authority,
not be subtracted from everything.

## 3. Model

> Host news stays on the host. A line is broadcast only when some Lua frame on the
> stack that raised it belongs to a declared **shared origin** — unless a funnel rule
> says each machine shows its own.

Precedence, checked in `xrr_queue_game_news` after `has_active_peers()`:

1. **Suppress scope** (existing `XrrNewsBroadcastSuppress` depth) → local. Kept for
   the two *funnel* rules, which hold regardless of origin: `send_task`
   (`xrr_patch_quests.script:1552`) and `relocate_item`/`relocate_money`
   (`xrr_patch_common.script:118`). A declared origin like `tasks_defense` calls
   `give_task`/rewards; without these, its task and reward pops would double.
2. **Share scope** (new, same counter shape) → broadcast. For xrRazom's own lines:
   `xrr_with_news_broadcast(fn, ...)`, the inverse of the existing helper.
3. **Declared origin on the stack** → broadcast.
4. Otherwise local.

- **Mechanism:** walk the script engine's Lua stack (`lua_getstack` /
  `lua_getinfo("S")`, as `script_storage.cpp:611` already does). Scripts load with
  chunk name `@<path>` (`script_storage.cpp:1007`), so `source` yields the script
  name. A frame matches a declared script, or a declared function by
  `(source, linedefined)`.
- **Declarations:** `xrr_share_news_from("dynamic_news_manager")` (whole script) or
  `xrr_share_news_from(xr_effects.bar_arena_after_fight)` (one function, identity
  captured via `lua_getinfo(">S")`). Made in the host/common install path of the
  patch file that makes the system host-owned — the walk runs on the host. The set
  is cleared per game start (the VM rebuilds).
- **Two stack constraints.** A function declaration misses news raised from a
  `CreateTimeEvent` closure created inside it (the closure, not the function, is on
  the stack) and from a `return funnel(...)` tail call (LuaJIT elides the frame). A
  whole-script declaration survives both; xrRazom's own timer-deferred lines use the
  share scope. None of the functions in §4 tail-calls its funnel (checked).
- **Declare the origin, never a funnel.** `dynamic_news_manager_patch_dmg.script`
  (425) owns `dynamic_news_helper.send_tip` and `descriptive_stash_coordinates.script`
  (295) owns `news_manager.send_treasure`; both sit on the stack of personal and world
  lines alike.
- **Fails safe:** a coroutine origin shows an empty main-state stack → local. A
  misclassification costs one missed line on the peer, never pollution.
- **Cost:** host with peers only, once per news line, C API only — no Lua allocation.
- **Deleted:** the four per-site `xrr_without_news_broadcast` wraps guarding lines
  that are local under the new default — `send_tip_local` (`xrr_net_client.script:10`),
  `money_tip` (`xrr_patch_inventory.script:73`), `xrr_achievement_sync.script:57`,
  `xrr_patch_pda.script:614`. The WPO `send_tip` swap stays: it is about the identity
  swap, not the broadcast.
- **Unchanged:** the `GAME_NEWS` payload, the i18n decompile, the sound pairing. No
  proto bump.

## 4. Initial shared origins

| Origin | Why host-only | Sites |
| --- | --- | --- |
| `dynamic_news_manager` (script) | peer silenced, `xrr_patch_client.script:650` — **extend that list** with `GossipTaskDRX` (reached from DNM's own `actor_on_update`, `:108`), `GossipTaskRepeatTimeout` and `RadioInHeli`, which the peer runs today | 8 direct; also covers `axr_trade_manager` / `aaaa_script_fixes_mp` trade jobs, `xr_gather_items`, `xrs_kill_wounded` (they call DNM methods) |
| `xr_remark`, `mob_remark`, `sim_offline_combat` (scripts) | NPC scheme / offline sim | 3 |
| `sound_theme.npc_sound:play` (function; `actor_sound`/`object_sound` stay local) | NPC scheme voice lines; `closecaption` radio rides under it | 2 + captions |
| `tasks_defense`, `z_barrier_defense_emission_fix` (scripts) | peer seeds empty state and NOPs `actor_on_first_update`, `xrr_patch_client.script:534` | 11 |
| `xr_effects.bar_arena_*` (functions) | arena driver restrictor parked on the peer, `xrr_patch_client.script:281` | 16 |
| `dialogs_agr_u.send_news_agr_u_bandit_boss_on_going` (function) | NPC-to-NPC radio over `db.OnlineStalkers` | 2 |
| RF packages `remindaboutpackage` (function; a time-event callback itself, so on the stack) | peer NOPs it and relies on the broadcast, `xrr_patch_rf_packages.script:115` | — |
| xrRazom, share scope: `deferred_tip` join/leave tips (`xrr_net_server.script:16`), `xrr_on_stash_cleaned`'s `send_treasure` (`:304`), `xrr_patch_nta` party trigger (`:179`, `:190`) | host-only handlers whose text is meant for the party | — |

`xrr_net_server` gets scopes, not a whole-file declaration: its box-open and
disassembly handlers run under the identity swap and must stay local.

## 5. What the flip fixes without further work

- **Pollution:** all 174 LOCAL sites (inventory, repair, crafting, hotkeys, stat
  tips, personal dialog rewards).
- **Doubles:** `operacia_monolith` and New Tasks (`tasks_skyfall`,
  `tasks_hold_the_ground`, `tasks_the_living_fire`) info-gated scans and task-functor
  narration that bypass `send_task`; `game_statistics` achievement tip (re-delivered by
  `xrr_achievement_sync`); `txr_routes` route-opened message (peer re-fires via
  `OnRouteOpened`). (Emission and psi-storm warnings are not PDA news; the one
  surge tip, "surge while asleep" at `end_surge`, is per-machine and stays local.)
- **xrRazom's own:** `xrr_wounded.on_peer_wounded/recovered` — every machine already
  gets its own notify; the host's copy today reaches the downed peer as a tip about
  itself.

## 6. Open (UNSURE) — decide or test

1. **Restrictor story radio** (`xr_effects` LTTZ/Saharov lines: `gen_stitch_message`,
   `yanov_invitation*`, `pripyat_*_message*`, `dialogs_lostzone` ISG hooks — ~30
   sites). Today restrictors run on both machines, so each player gets the line when
   *their* actor trips the zone, unless the host's synced info closes the peer's gate
   first. Local-by-default is right *for today*. `xrr_host_authoritative_restrictors.md`
   makes restrictor effects host-only and lists news as "already broadcast" (§5) —
   when that lands, declare `bind_restrictor` a shared origin; every restrictor
   effect's news then follows it with no per-site work. **Sequencing constraint
   between the two plans.**
2. `game_relations.send_news` (ceasefire on task `on_complete`) — are faction
   relations one world state here? If yes, shared.
3. `xr_eat_medkit.broadcast` — NPC action scheme; likely shared like `xr_remark`.
4. `sound_theme` actor/object sounds (`:495`, `:701`), `tasks_guide` escort squad
   death, `tasks_mystery_of_the_swamps` — trigger authority unclear.
5. Generic wrappers (`_g_patches.print_tip`, `utils_catspaw_common.dotip`,
   `dph_debug_log`) — verdict belongs to their callers; the stack walk handles them.

## 7. Found in passing — separate fixes

- **176 Encyclopedia Messages Restored:** replaces `unlock_note` / `unlock_article`
  with direct `give_game_news`, so `xrr_patch_encyclopedia`'s mute (which patches
  `actor_menu.set_notification`) never applies. Peer-local, unaffected by this plan: a
  joining peer gets one popup per unlocked entry from `OnEncyclopediaBulk`. Patched
  separately: `xrr_patch_encyclopedia_messages_restored.script`.
- `xr_remark.script:134` calls `news_manager.send_tip_nosound`, which does not exist
  in base — vanilla bug, not ours.

Docs to update with the implementation: `docs/lua_api.md:659` (the helper pair);
`docs/gamma/SUPPORT_STATUS.md:411` (116 Dialogues Expanded — "each player reads their
own news feed" is wrong: DNM is host-only); `xrr_host_authoritative_restrictors.md`
§5 news row → point at §6.1 here.

## 8. In-game gates (host + 1 peer, GAMMA)

1. Host repairs / crafts / uses a hotkey tip → nothing on the peer.
2. DNM chatter and an NPC kill report → on the peer, once.
3. Host completes an achievement → the peer sees it once (from `xrr_achievement_sync`).
4. Host takes a task with a reward from a `tasks_defense` mission → the peer sees no
   "New mission" / reward pop for the host's task.
5. Peer joins / leaves → host and a second peer see the join tips.
6. Peer goes down → no "X is down" on the downed peer itself.
7. Bar arena fight → the peer gets the round tips.
