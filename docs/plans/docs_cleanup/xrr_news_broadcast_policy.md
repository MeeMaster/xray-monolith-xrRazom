# Ledger: docs/designs/features/xrr_news_broadcast_policy.md

Package Q, target `docs/guides/quest_task_sync.md` section "PDA news". `RW` =
`src/xrGame/xrRazom/net/xrr_rpc_world.cpp`, `NS` = `src/xrGame/xrRazom/net/xrr_net_script.cpp`,
`PC` = `xrRazom/gamedata/scripts/xrr_patch_common.script`.

## 1. Verdict

**FOLD → `guides/quest_task_sync.md` (PDA news).** Built and user-reported working (status line). The
guide's "PDA news" section has the rule in one paragraph but none of the mechanism (stack walk, timer
inheritance, sound pairing, `has_active_peers` gate) and none of the declared origins; it defers
everything to the design. One design claim is built differently (N1: the restrictor share scope).
§6 UNSURE items and watches become known gaps; §7 is done. No unbuilt design remains.

**†:** none on the section (user reported it working); the two watch items stay as known gaps.

## 2. Facts to fold

### The rule
- ALREADY IN GUIDE: host news is local unless raised in a share scope (`xrr_with_news_broadcast`) or with
  a declared origin on the Lua stack (`xrr_share_news_from`); a suppress scope
  (`xrr_without_news_broadcast`) forces local; `send_task` runs under a suppress scope; the host's
  `check_task` runs in a share scope (`xrr_patch_quests.script:874`, `:1705`).
- ADD: the engine seam: every `give_game_news` reaches `_give_news`, which after vanilla's
  `AddGameNews` calls `xrr_queue_game_news` (`script_game_object_inventory_owner.cpp:141-143`).
  `xrr_queue_game_news` (`RW:188-202`) returns unless `hosting_peers()` (host **and**
  `has_active_peers()`, `RW:177-181`) and `news_is_shared()`. Precedence in `news_is_shared`
  (`RW:170-175`): suppress depth → local; share depth → shared; else `origin_on_stack()`. Both scopes
  are depth counters, not bools (`RW:100-108`), because a scope wraps arbitrary Lua that can re-enter.
  Peers never broadcast.
- ADD: a queued line is decompiled for i18n at queue time (`XrrNewsI18n::decompile`) and flushed once
  per tick by `xrr_tick_pending_news` (`RW:72-85`, called from `xrr_net_manager.cpp:768`) as
  `GAME_NEWS` (`net/xrr_msg_table.h:162`, "rebuilt in the peer's locale"), received by
  `xrr_receive_game_news` (`RW:204-230`). Messages table: ADD a `GAME_NEWS` row (host → all).
- ADD (sound pairing): `xr_sound.set_sound_play(AC_ID, …)` calls `xrr_set_news_sound`
  (`PC:106-115`), which keeps the sound only when the caller's context is shared (`RW:38-42`); the flush
  attaches it to the first line of the tick (`RW:78-83`). So a local line's sound never pairs with a
  shared line, whichever order vanilla calls them in.
- ADD (stack walk): `origin_on_stack` (`RW:158-168`) walks `lua_getstack`/`lua_getinfo("S")` on the
  script engine's main state; `frame_is_origin` (`RW:139-156`) matches a declared function by
  `(source, linedefined)` or a declared script by the chunk name's basename without extension,
  case-insensitive. A coroutine's frames are not on the main stack → its lines stay local (fails safe).
- ADD (declaration): `xrr_share_news_from(name | fn)` (`NS:1159-1180`): a string declares a script; a
  Lua function is captured with `lua_getinfo(">S")` (C functions refused, logged
  `shared origin refused`). Origins are cleared at script registration, i.e. per VM rebuild
  (`xrr_news_origins_clear`, `NS:1405`).
- ADD (scope bindings): `xrr_with_news_broadcast` / `xrr_without_news_broadcast` are raw
  `lua_CFunction`s that forward varargs and multret, run `fn` under `lua_pcall` with a traceback
  upvalue, and re-raise *after* the scope object is destroyed (`NS:1122-1157`) — a Lua error is a
  foreign SEH exception under `/EH-` that would skip the destructor and pin the scope.
- ADD (timers inherit the share scope): `patch_time_events_inherit_news_share` (`PC:134-145`,
  installed `PC:950`) replaces `_G.CreateTimeEvent`; when `xrr_news_share_scope_open()`
  (`RW:183-186`: share depth, no suppress depth, hosting peers) it stores `xrr_with_news_broadcast` as
  the callback and the real one as its first argument — no closure. Declared origins do not propagate
  to timers.
- ADD (limits of a function declaration): misses a line from a `CreateTimeEvent` closure created
  inside it and from a `return funnel(...)` tail call (LuaJIT elides the frame); a whole-script
  declaration survives both.
- ADD (rule): declare the origin, never a funnel (`dynamic_news_helper.send_tip`,
  `news_manager.send_treasure` sit under personal and world lines alike).

### Declared shared origins (as in the tree)
- ADD table/list for the guide:
  - Scripts (`declare_shared_news_origins`, `PC:117-132`): `dynamic_news_manager`, `xr_remark`,
    `mob_remark`, `sim_offline_combat`, `tasks_defense`, `z_barrier_defense_emission_fix`,
    `tasks_guide`.
  - Functions (`PC:126-131`): `sound_theme.npc_sound.play` (actor/object sound themes stay local),
    `dialogs_mlr.show_goodwill_change_message` (follows the shared goodwill write),
    `dialogs_agr_u.send_news_agr_u_bandit_boss_on_going` (if the module exists).
  - RF packages (`xrr_patch_rf_packages.script:156-164`, host only): `tb_radio_thing`,
    `failsafepackagespawn`, `checkrelationchange`, `remindaboutpackage` — the peer NOPs all four
    (`:105-116`).
  - Share scopes: replicated restrictor condlist picks (`patch_pick_news`,
    `xrr_patch_restrictor_logic.script:678-690`, see N1); the host's `check_task`
    (`xrr_patch_quests.script:874`); xrRazom's own `deferred_tip` join/leave tips
    (`xrr_net_server.script:16`), the stash-cleaned `send_treasure` (`xrr_net_server.script:287`), the
    NTA party trigger tips (`xrr_patch_nta.script:180`, `:191`).
  - Why each is host-only: DNM is silenced on the peer, incl. `GossipTaskDRX` and `RadioInHeli`
    (`xrr_patch_client.script:547-558`); `tasks_defense` / `tasks_guide` first-update NOP'd on the
    peer (`xrr_patch_client.script:389-397`).
- ADD (suppress funnels): `send_task` (`xrr_patch_quests.script:1705`) and `relocate_money` /
  `relocate_item` (`patch_relocate_news_local_only`, `PC:147-161`) are always local, because a
  declared origin (e.g. `tasks_defense`) calls `give_task` / rewards and every machine pops those from
  synced state.
- ADD: `xrr_net_server` uses scopes, not a whole-script declaration (grep: no
  `xrr_share_news_from("xrr_net_server")`). The reason — its box-open and disassembly handlers run under
  the identity swap and must stay local — is design rationale, not re-checked.

## 3. Decisions worth keeping

- **Local by default, share by origin** (not opt-out per site): on a 577-mod pack every mod's personal
  tip polluted every peer and every system both machines run doubled. The broadcast follows authority.
- **Fails safe per line**: a misclassified line costs the peer that line, never pollution — which only
  holds because each whole host-only class is declared up front; an undeclared class loses all its
  lines.
- **The news `type` byte cannot classify** (`news_manager.send_tip`, `dynamic_news_helper.send_tip`
  and DNM all pass 0).
- **Scope where xrRazom computes authority, stack walk only for third-party origins** whose entry
  points cannot be wrapped (registered callbacks hold the function value).
- **Restrictor scope is not a `bind_restrictor` declaration**: scheme-internal calls run on every
  machine and would double.
- **A mod effect registered via `register_effect` that raises news must run under the suppress scope on
  the host**, or the host's broadcast and the peer's replay double it.
- Cost: host with peers only, once per line, C API only, no Lua allocation.
- (Audit numbers, optional one line: 291 call sites, 174 LOCAL / 25 DUP / 51 SHARED / 40 UNSURE.)

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| UNSURE, default local: `game_relations.send_news` (ceasefire), `xr_eat_medkit.broadcast`, `sound_theme` actor/object sounds, `tasks_mystery_of_the_swamps` | yes: not declared anywhere (grep), so local | — | guide known gaps (PDA news) |
| Watch: a `+info` inside a replicated restrictor's condlist reaches the peer by info sync and the peer's own `actor_on_info` listener may raise the same line → double | no suppress funnel around the peer's info callback found | not observed recorded | guide known gaps |
| Watch: NTA `install_defense` runs `orig` on a non-hosting machine (`xrr_patch_nta.script:167`), so a peer-tripped stage-0 tip may double | yes | — | guide known gaps |
| Coroutine-raised host lines stay local | by design (`RW:158`) | — | guide (mechanism) |
| `xr_remark.script:134` calls `news_manager.send_tip_nosound`, absent in base (vanilla bug) | not re-checked | — | drop or `engine/vanilla-game-logic.md` (writer's choice) |
| §8 gates: which ran individually not recorded (user reported "working") | — | partial | ask user once; else memory |
| `tasks_guide`: taking the escort job from a peer is not supported (only the offer reaches peers) | not re-checked here | — | guide known gaps |

§7 "Found in passing": the Encyclopedia Messages Restored patch exists
(`xrr_patch_encyclopedia_messages_restored.script`); the `SUPPORT_STATUS.md` "own news feed" line is
gone (grep); `lua_api.md` already documents the helper set (`docs/guides/lua_api.md:838-844`). Nothing
left to do.

## 5. Contradictions (also in `contradictions_Q.md`)

- **N1 restrictor share scope.** Design §4: the host runs the pick under `xrr_with_news_broadcast` "when
  `relayed_restrictor(npc)` holds (flag set by the pick wrap, `xrr_patch_quest_story_effects.script:189`)".
  Code: `patch_pick_news` keys on `hosting_peers() and storage_of(npc).xrr_local == false`, and its
  comment says `relayed_restrictor()` *cannot* hold there because this wrap sits outside the one that
  sets `xrr_in_condlist_effects` (`xrr_patch_restrictor_logic.script:678-690`). Built differently;
  fold the code.
- **N2 "new `has_active_peers()` gate".** Design §3 says the gate is new and was `is_session_active`.
  Code: `hosting_peers()` = host and `has_active_peers()` (`RW:177-181`). Consistent; drop the history.
- **N3 stale line refs.** `xrr_net_server.script:305` (stash cleaned) is now `:287`;
  `xrr_patch_client.script:479` (DNM silence) is now `:547-558`; `:363` (tasks_defense) now `:389-393`.
  Rot only; guide uses function names.
- **N4 guide link.** Guide PDA news ends "The model, the declared origins and the audit are in
  xrr_news_broadcast_policy.md"; the doc is deleted — the guide must carry the model and the origins
  list itself.

## Code comments

- None wrong found. (`script_game_object_inventory_owner.cpp:141-142` "self-gating" is accurate.)

## Suspected defects

- None confirmed. Low: `patch_time_events_inherit_news_share` replaces `_G.CreateTimeEvent`
  unconditionally; a mod that captured `CreateTimeEvent` before `xrr_patch_common` installs keeps the
  original and its timers will not inherit the scope (fail-safe: lines go local). Not checked against
  GAMMA load order.

## In-game questions for the user

1. Of the §8 gates, which were run individually — in particular 7 (arena round tips once) and 9 (Living
   Fire narration once, one fail tip per machine)?
2. Has a doubled line from a restrictor's `+info` (watch 5) or an NTA stage-0 tip (watch 6) ever been
   seen on a peer?

## 6. Drop list

- Status line; §1 problem statement in its opt-out form (keep one Decisions line).
- §2 audit tables and the "agent verdicts / corrections" paragraph; raw batch files reference.
- §3 "Deleted:" list of the four per-site wraps (history; grep confirms none remain as such).
- §3 "Unchanged: payload, no proto bump".
- §5 "what the flip fixes" (history; the doubles it lists are now just "local by default").
- §7 (done) and the "Docs to update" list (done).
- §8 as a plan (ask once; unrun → memory).
- All line numbers (rot).
