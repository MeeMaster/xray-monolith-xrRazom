# A — xrRazom configuration: MCM → engine Settings

Status: **first in-game run 2026-08-11 found two defects; one fixed in Lua, one needs a
clean rebuild.** rev 3, uncommitted. Gates G1–G9 still open — see §10 rev 3 before the
next run.
Frame, taxonomy and invariants: [xrr_host_authored_settings.md](xrr_host_authored_settings.md).
This workstream is **independent of C** — see umbrella Q1, resolved. It ships on the four
reasons in §2, not as a prerequisite for anything.

## 1. Goal

xrRazom's 16 configuration values stop being MCM options and become **engine console
variables**, owned by C++ and edited through the vanilla Options menu at
*Options → xrRazom*, a top-level page carrying three sub-pages (Player / Hosting /
Session rules). Persistence moves from `axr_options.ltx [mcm]` to `user.ltx`, which the
engine restores at startup before any Lua runs. `xrr_mcm.script` is **deleted** — MCM
stops knowing about us entirely, and nothing in xrRazom reads `ui_mcm` any more. The whole
`MCM → Lua globals → XrrNet() setter` chain (`_mcm()`, `RestoreSettings()`, the eleven
`Set*` bindings, `_G.ChatEnabled`/`SyncTeleport`/`AllowPeerSaveLoad`/…) is deleted with it:
each value has exactly one home, in C++, and the readers read it there.

The Options page is inserted through the same `init_opt_base` wrap the modded-exes options
use — `ui_options.script` is not forked, not copied, and not touched.

## 2. Motivation

Stated by the user, 2026-08-11. These four are the requirements this design answers; a
proposal that satisfies fewer of them is the wrong proposal.

1. **Hard dependency on MCM.** xrRazom is a co-op layer with its own engine build; it must
   not need a third-party mod installed to be configurable.
2. **Discoverability.** In GAMMA our page sits among ~100 other mods' pages. Players lose
   it. (`init_opt_base` sorts the tree alphabetically with only `mcm` pinned first —
   `ui_mcm.script:254-258` — so there is no placement to fight for.)
3. **Our tree is not purely local configuration.** It carries session rules alongside
   personal preferences and host-machine settings (§3), and MCM's flat single page can't
   express that. The Options tree has real page/group nesting (three levels) and the
   builder API for it.
4. **Architectural inversion.** MCM exists so that mods *without* engine code can have a
   settings page. We have the engine. Routing our own configuration out to Lua and back was
   early-dev convenience; today it is a detour — see §4's engine-owned option, which is the
   direct expression of this reason.

**Not a reason** (do not let it creep back in): enabling C. C's overlay would cover our
options whether or not they live in MCM — umbrella Q1.

## 3. What moves — the option inventory

Classification per umbrella §3, decided by **where the value is actually consumed**, not by
what it sounds like. Three of the doc's original guesses were wrong; those rows carry the
evidence.

| MCM id | type / def | Consumed at | Class | Console variable |
| --- | --- | --- | --- | --- |
| `player_name` | input, `"Player"` | `XrrNetManager::m_nickname` → HELLO, peer_db key | identity | `xrr_player_name` (CCC_String, 64) |
| `host_session` | check, false | `set_host_auto_config` → `XrrNetManager::update` | host-only | `xrr_host_session` |
| `host_steam` | check, true | same | host-only | `xrr_host_steam` |
| `host_lan_port` | input 1024–65535, 27015 | same | host-only | `xrr_host_lan_port` (CCC_Integer 1024..65535) |
| `max_players` | track 1–4, 3 | **host accept path only**, `xrr_net_handshake.cpp:452` | **host-only** (was: session rule) | `xrr_max_players` (CCC_Integer 1..4) |
| `friendly_fire` | check, false | `xrr_friendly_fire()` on **each receiving machine**, `xrr_rpc_npc_hit.cpp:220,399,456` | session rule — the one that truly diverges | `xrr_friendly_fire` |
| `allow_peer_save_load` | check, true | `check_peer_save_load_allowed`, gated on `mgr->is_host()` first (`xrr_net_rpc.cpp:466`) | session rule, host-evaluated → peer copy inert | `xrr_allow_peer_save_load` |
| `sync_teleport` | check, true | initiator's gate, `xrr_patch_teleport.script:44` | session rule (initiator-authored) | `xrr_sync_teleport` |
| `teleport_radius` | track 0–200, 30 | **carried on the wire**; receivers use the sender's value (`xrr_net_manager_send.cpp:2443,2461`) | session rule (initiator-authored) | `xrr_teleport_radius` (CCC_Integer 0..200) |
| `tag_duration` | track 5–300, 60 | **carried on the wire** (`xrr_tag_sync.cpp:90,204,229`) — the placer's duration governs every machine | **session rule** (was: "local pref?") | `xrr_tag_duration` (CCC_Integer 5..300) |
| `show_marks` | check, true | `set_draw_player_marks` | local pref | `xrr_show_marks` |
| `show_name` | check, true | `set_draw_player_marks` / `xrr_nameplates_set_show` | local pref | `xrr_show_names` |
| `show_players_hp` | check, true | `xrr_peer_hud.script:193` (2 Hz) | local pref | `xrr_show_players_hp` |
| `show_net_health` | check, true | `xrr::nethealth::set_show` | local pref | `xrr_show_net_health` |
| `chat_enable` | check, true | `xrr_chat.script:25` (chat-key press) | local pref | `xrr_chat_enable` |
| `chat_sound` | check, true | `xrr_chat_set_sound` | local pref | `xrr_chat_sound` |

`banner` / `line_*` are presentation only and do not survive: the Options tree draws its own
slide per page and `type = "line"` is available where a separator is still wanted.

Class totals: 1 identity, 4 host-only, 5 session rules, 6 local preferences.

**Why the three reclassifications matter.** They are what §4.1's page split and §7's lock
key on:

- `max_players` is read in exactly one place, the host's HELLO accept. A peer's copy has no
  effect at all — it is host-only in the same sense the listen port is, not a rule the peer
  should see contradicted.
- `tag_duration` and `teleport_radius` travel **inside the message** the initiator sends.
  There is no divergence *within* one event — every machine honours the placer's number —
  but the effective value is whoever acted last, which is exactly the authority question C
  answers. They belong with the session rules, not with the HUD toggles.
- `friendly_fire` is the only value evaluated independently on each machine with no wire
  carriage: host FF off + peer FF on today means the peer takes PvP damage the host never
  dealt. It is the strongest single case for C.

### 3.1 The other surfaces that write these same keys

- **Peer join screen** — [xrr_ui_peer_faction.script:47](../../../xrRazom/gamedata/scripts/xrr_ui_peer_faction.script:47)
  renders `show_marks`, `show_name`, `show_players_hp` and `friendly_fire` and persists them
  on Start (`SaveCoopOptions`, `:560`), because the peer's join is a fresh new game and the
  comment records the reason: *"so the fresh VM reads them on boot"*.
  **After A that reason is gone** — the values live in C++ and survive the level load, so
  the screen just executes the console command per toggle and lets the engine keep it.
  `friendly_fire` **is removed from this screen**: it is a session rule, and a peer
  authoring it there is precisely the conflict C exists to remove. It stays reachable in
  Options → xrRazom → Session (and becomes locked there once C lands). The three local
  prefs stay.
- **Peer HUD** — [xrr_peer_hud.script:193](../../../xrRazom/gamedata/scripts/xrr_peer_hud.script:193)
  polls at `REFRESH_MS = 500`; `ui_mcm.get(…)` (plus its `ui_mcm == nil` fallback) becomes
  `get_console_cmd(1, "xrr_show_players_hp")`, which is a `xr_map` lookup — cheaper than
  what it replaces and with no nil-guard to write.

## 4. Target shape in the Options tree

### 4.0 The engine-owned option — RESOLVED: all 16 (motivation 4)

The vanilla Options tree binds an entry to a **console command** with `cmd = "…"`:
`On_Accept` runs `exec_console_cmd(cmd .. " " .. value)` and `cfg_save`, and the value
persists in `user.ltx`. The five questions this doc opened are answered below; the verdict
is that **every one of the 16 becomes a console variable** — no split store, no mixed mode.

**The path already exists in-tree.** xrRazom registers five console commands today, all
debug, in `src/xrGame/console_commands.cpp:2610-2625`. Variable classes live in
`src/xrEngine/xr_ioc_cmd.h`.

**Q1 — which options are genuinely C++-side reads?**
Twelve of sixteen already terminate in C++ state; Lua only pushes them there
(`xrr_net_script.cpp:1150-1172` → `XrrNetManager::set_*`, `xrr_nameplates_set_show`,
`xrr::nethealth::set_show`, `xrr_tags_set_duration`, `xrr_chat_set_sound`). A thirteenth,
`allow_peer_save_load`, is read **from C++** with `lua_getglobal(L, "AllowPeerSaveLoad")`
(`xrr_net_rpc.cpp:470`) — a DLL→Lua round trip that only exists because the value lives in
Lua. That leaves three read solely in Lua: `chat_enable` (chat-key press),
`sync_teleport` (teleport event), `show_players_hp` (2 Hz HUD tick). All three read the
console at the point of use; none is hot enough to cache, and no `RestoreSettings` re-read
is needed because the variable *is* the storage. **No measurement or caching layer.**

**Q2 — does `CCC_String` round-trip a name with spaces through `user.ltx`? Yes.**
Traced end to end:

- Save: `IConsole_Command::Save` writes `"%s %s\r\n"` — `xrr_player_name Bandit Boss`,
  unquoted (`xr_ioc_cmd.h:67`).
- Load: `CCC_LoadCFG::Execute` reads raw lines with `IReader::r_string` and hands each to
  `Console->Execute` (`xr_ioc_cmd.cpp:318-328`) — no ini parser involved, so the
  `CInifile` space-stripping that forced the quoting workaround never runs.
- Parse: `ExecuteCommand` runs `text_editor::remove_spaces` then `split_cmd`
  (`XR_IOConsole.cpp:597-619`). `remove_spaces` collapses **runs** of spaces to one and
  trims both edges (`line_edit_control.cpp:809-840`); `split_cmd` splits at the *first*
  space only, so every internal single space reaches the handler.
- Apply: `CCC_String::Execute` does `strncpy_s(value, size, args, size-1)` with
  `bLowerCaseArgs = FALSE` — verbatim, case preserved (`xr_ioc_cmd.h:639-652`).

Live evidence in the test install: `user.ltx:586` holds `snd_device Default Device` and
restores it every launch. Behavioural delta vs today: `"a  b"` becomes `"a b"` and edge
spaces are trimmed — the current MCM writer already trims edges
(`xrr_mcm.script:25`), so only double spaces change. Acceptable; the `'"' .. name .. '"'`
workaround and all four unquoting readers are deleted, not ported.

**Q3 — are console variables available at the cold-start menu? Yes, earlier than that.**
`Engine.External.Initialize()` (`x_ray.cpp:1201`) loads xrGame.dll, whose
`DLL_PROCESS_ATTACH` runs `CCC_RegisterCommands()` (`xrGame.cpp:56`). `Startup()` then calls
`execUserScript()` (`x_ray.cpp:593`) → `cfg_load user.ltx`. Both complete before the device
is created, before the main menu, and before the Lua VM touches anything. The constraint
that shaped the four current player-name readers (§5) simply disappears.

**Q4 — host-authored values must not reach a peer's `user.ltx`.** They must not, and the
rule A hands to C is explicit: **C's overlay never calls `exec_console_cmd`.** The console
variable holds *this machine's own* authored value and is written only by this machine's
UI; the session-effective value is a separate C++ field consulted through an accessor
(`xrr_session_friendly_fire()` etc.) that returns the host overlay while a session is
active and the console variable otherwise. This is the vanilla-MP shape (server rules vs
client cvars) and it satisfies umbrella invariant 4 by construction, because there is
nothing to un-write. A cvar write **is** a persist: `cfg_save` runs on every options Apply
and again on clean exit (`destroyConsole` → `Console->Execute("cfg_save")`,
`x_ray.cpp:303`).

**Q5 — bool encoding: `CCC_Mask` over one `Flags32`.**
`options_builder.check` emits `cmd = args.cmd or args.id`, and `On_Accept` sends the literal
string `"on"` / `"off"` unless `bool_to_num` is set (`ui_options.script:2369-2375`).
`CCC_Integer::Execute` runs `atoi("on") == 0`, so an integer-backed check silently reads as
*false* on every enable. `CCC_Mask::Execute` accepts `on`/`off`/`1`/`0`, and
`CConsole::GetBool` handles it — which is exactly why every vanilla check is a `CCC_Mask`
over `psActorFlags` (`console_commands.cpp:2525, 3108, 3217`). So: **one `Flags32
g_xrr_flags` with nine named bits**, plus four `CCC_Integer` and one `CCC_String`.

**Single store — `cmd` + `curr`, no `def`.** `On_Accept` also writes into
`axr_options.ltx` for any option without a `curr` functor (`:2337-2341`), which would leave
a second, inert copy of every value. Declaring `curr = {get_console_cmd, <val>, "<cmd>"}`
suppresses that write, and omitting `def` keeps `GetDefaultValue` from seeding the key
either (`:2127`). Result: our options touch `axr_options.ltx` **not at all**; `user.ltx` is
the only store, and the compiled initialiser of each variable is the only default. (The
`curr` functor duplicates what `GetCurrentValue` already does for `cmd` options at
`:2150-2162`; its purpose here is the write suppression, and that is worth a one-line
comment at the declaration.)

**What this deletes.** `xrr_mcm.script` (whole file); the `_mcm()` block and
`RestoreSettings()` in [xrr_core.script:92-181](../../../xrRazom/gamedata/scripts/xrr_core.script:92)
including all fourteen `_G` settings globals; the `SetMaxPlayers` / `SetFriendFire` /
`SetDrawPlayerMarks` / `SetShowNames` / `SetShowNetHealth` / `SetTagDuration` /
`SetChatSound` / `SetTeleportRadius` / `SetHostAutoConfig` / `SetNickName` luabind
bindings and their Lua call sites; `write_mcm_player_name` in `xrr_net_client.script`;
the `lua_getglobal("AllowPeerSaveLoad")` round trip; the 33 `ui_mcm_xrrazom_*` strings in
three locales; and the `on_option_change` registration of `RestoreSettings`
(`xrr_callbacks.script:419`).

**Where the C++ lives.** `src/xrGame/xrRazom/core/xrr_settings.h/.cpp` — the `Flags32`, the
four ints, the `string64` name, and the accessors the subsystems read. Registration goes in
the existing xrRazom block of `console_commands.cpp`, next to `xrr_rpc_stats`. Subsystems
read the variable directly (vanilla's `psActorFlags` model); the `set_*` setters and the
per-module statics they fed (`s_duration_sec` in `xrr_tag_sync.cpp`, the nameplate/nethealth
flags) collapse into it. `XrrNetManager::m_nickname` initialises from `xrr_player_name` and
the mid-session rename writes the variable back (§5) instead of asking Lua to.

### 4.1 Tree placement and structure

**One top-level page, three sub-pages — one per authority class.** The class boundary is
the lock boundary (§7), so it has to be the *page* boundary, not a `line` inside one page:

```
xrrazom                          -- ui_mm_menu_xrrazom
├── xrr_player     player_name · show_marks · show_names · show_players_hp
│                  show_net_health · tag_duration · chat_enable · chat_sound
├── xrr_hosting    host_session · host_steam · host_lan_port · max_players
└── xrr_session    friendly_fire · allow_peer_save_load · sync_teleport
                   teleport_radius
```

**One deliberate divergence between class and page: `tag_duration`** (user, 2026-08-11).
§3 classifies it a session rule and that stays true — it is wire-carried, so the placer's
number governs every machine. But to a player it reads as *"how long my ping lasts"*, and
it is placed by whoever presses the key, so it sits on Player. Since the page is the lock
boundary, **the consequence is that a connected peer keeps authoring it** while
`teleport_radius` — mechanically the identical case — gets locked. C inherits that: if the
overlay ever needs to cover `tag_duration`, the lock will have to key on the option, not
just the page.

Identity sits with the local preferences because both stay editable on a peer (the name is
peer-owned, host-*validated*); hosting and session rules are the two pages a peer must not
author. Two of the three available nesting levels are used —
`UIOptions:Reset` clears exactly three tree columns and the XML defines `main:tree_1..3`, so
level 4 does not exist; keep the third in reserve.

**Insert at the end, never in the middle.** `init_opt_coder` addresses vanilla subtrees by
hardcoded index (`options[5].gr[3]…` for warfare, `options[2].gr[3]` for radio playlists,
`ui_options.script:679-701`). `table.insert(ui_options.options, PAGE)` appends, which is
what modded-exes does and what keeps those indices valid. Our page lands 7th of 8 — after
vanilla's `other`, before `modded_exes` — in a list of eight entries rather than MCM's
hundred (motivation 2).

**Do not call `init_opt_coder`.** Nothing in the render path needs it: `Reset` →
`Register_Tree` → `Callback_Tree` → `Reset_opt` walk `options` by id, and `On_Accept` looks
options up with `GetOption(id)`, which also walks by id (`:2195`). `opt_index` / `opt_val`
are consumed only by `get_opt_table`, i.e. by `ui_options.get(id)`'s missing-key fallback —
and we never call `ui_options.get` (§5). Skipping the call also avoids re-running a
function that is **not idempotent**: each invocation appends another full set of
`playlist_name_*` rows to the radio group. modded-exes already triggers that second run;
we will not add a third.

**Which layer ships it: `xrRazom/gamedata/scripts/`,** the co-op mod — not the repo-root
companion `gamedata/`, which is the modded-exes layer and ships to installs that have no
co-op mod. Confirmed.

**The hook, and the one trap in it.** `on_xml_read` is *not* a generic callback: `dxml_core`
auto-dispatches it only for files matching `modxml_*.script` at the `$game_scripts$` root
(`dxml_core.script:166-185`), and `ui_options_modded_exes` runs solely because it is named
in a hardcoded `force_load` table at `:188-199`. **A file called `ui_options_xrrazom.script`
would never be called.** So the file is
`xrRazom/gamedata/scripts/modxml_xrr_options.script`, picked up by the glob with no edit to
`dxml_core`:

```lua
function on_xml_read()
    -- Vanilla exe / xrRazom dll absent → no commands to bind; ship no page.
    if not get_console_cmd(0, "xrr_player_name") then return end
    local base = ui_options.init_opt_base          -- module-local: bare globals land in
    ui_options.init_opt_base = function()          -- this module's env, not _G
        base()
        table.insert(ui_options.options, PAGE)
    end
end
```

Ordering is benign in both directions: `modxml_*` scripts are dispatched (sorted) before the
`force_load` list, so modded-exes wraps *our* wrapper and its own
`ui_options.init_opt_base()` call at the end of its `on_xml_read` builds the complete tree.
If the companion layer is absent the tree is built lazily instead, still with our page. The
`get_console_cmd` guard is the established idiom (`options_builder.get_item_if_exists`) and
makes the page self-removing on a build without our DLL.

**Builder API: use the control constructors, hand-write the page heads.**
`options_builder.check/track/input` do useful work (`cmd = args.cmd or args.id`, and `track`
pulls `min`/`max` from `get_variable_bounds`, so a `CCC_Integer`'s range is declared once in
C++). But `page()` force-prefixes the slide id with `slide_modded_exes_` and defaults its
text key to `ui_mm_<id>_modded_exes` (`options_builder.script:24-27, 329-337`) — the wrong
namespace for us. Write the three page heads and their slides literally;
`options_builder.import_into(this)` for the rest.

**String keys.** Captions come from `ui_mm_<path with / → _>` and hover descriptions from
`ui_mm_<same>_desc`. Note that `hint` overrides the *caption* key only — `UIOptions:Update`
builds the desc key from the path regardless (`:1254`) — so **do not use `hint`**; a
split naming scheme is worse than a long consistent one. Keys are therefore
`ui_mm_xrrazom_xrr_session_friendly_fire` (+`_desc`), plus `ui_mm_menu_xrrazom`,
`ui_mm_menu_xrr_player`, `ui_mm_menu_xrr_hosting`, `ui_mm_menu_xrr_session`. The `xrr_`
prefix on the sub-page ids is deliberate: `ui_mm_menu_*` is keyed on the bare node id and
would otherwise collide with another mod's `hosting`/`session` page in a 577-mod stack.
All strings go in the existing additive `configs/text/{eng,rus,ukr}/ui_xrrazom.xml` —
three locales, no dxml, no locale gate (umbrella invariant 6).

**Storage decision, per option: console variable + `user.ltx`, for all sixteen** (§4.0).
`axr_options.ltx` is not used by us at all after A. Recorded reason, once, because it is the
same for every row: the value already lives in C++, the C++ is the only consumer that
matters, and a second store is a second source of truth.

> Correction to umbrella §4.2/§4.3: `axr_options.ltx` is **not** in `appdata\`. `ini_file_ex`
> resolves it under `$game_config$` — `gamedata\configs\axr_options.ltx`
> (`_g.script:1598`), verified in the test install. `user.ltx` *is* in `appdata\`.

## 5. Migration of existing values

Every current install has values under `axr_options.ltx` section `mcm`, key `xrrazom/*` —
in the test install, 25 keys, of which nine (`clear_inv`, `drop_inv`, `host_enabled`,
`host_lan`, `p2p_peer_chat`, `resurrect_allow`, `resurrect_timeout`, `sections_check`,
`show_stats`) are dead leftovers of removed options that MCM never prunes.

**One-shot copy, in Lua, keyed on a marker.** `modxml_xrr_options.script`, before it
installs the wrapper:

1. If `axr_main.config:r_value("xrrazom", "settings_migrated", 1, false)` is true, stop.
2. For each of the **16 live ids only**, read `[mcm] xrrazom/<id>` with the right type;
   skip a missing key (the compiled default already holds). Strip the surrounding quotes
   from the name. `exec_console_cmd("<cmd> " .. value)` — `"on"`/`"off"` for the flags.
3. `exec_console_cmd("cfg_save")`, then write `[xrrazom] settings_migrated = true` and
   `axr_main.config:save()`.

The old `[mcm] xrrazom/*` keys are **left in place**, not deleted: with `xrr_mcm.script`
gone nothing reads or rewrites them, they cost a few hundred bytes, and they are the
rollback path if a player reverts the build. The marker lives in section `xrrazom`, which
[ui_main_menu.script:24](../../xrRazom/gamedata/scripts/ui_main_menu.script:24) already owns
for `last_ip`. Delete the migration file after two releases; note the removal date in §10
when it is written.

Lua is the right place despite the heavy-logic-in-C++ rule: it is one-shot startup glue over
an LTX that only `axr_main.config` reaches cheaply, and it is designed to be deleted.
Timing is not tight — it runs at dxml gather, long before anything can host, join, chat or
teleport.

**Reset-to-defaults was rejected**: `player_name` and the hosting triple are values players
have deliberately set, and silently resetting them means every existing install starts a
session as "Player".

### The four player-name readers

All four disappear rather than move, because the reason each exists is that `ui_mcm.get`
asserts at the cold-start menu (`assert(not gathering, …)`, `ui_mcm.script:705`) — and the
console variable is live before the menu exists (§4.0 Q3):

| Site | Today | After A |
| --- | --- | --- |
| [xrr_core.script:32](../../../xrRazom/gamedata/scripts/xrr_core.script:32) `_G.xrr_mcm_player_name` + the `SetNickName` at `:41` | raw `[mcm]` read, unquote, truncate | **deleted** — `m_nickname` initialises from `xrr_player_name` in C++ |
| [ui_main_menu.script:14](../../xrRazom/gamedata/scripts/ui_main_menu.script:14) duplicate + the per-frame `SetNickName` at `:245` and the connect-path one at `:362` | re-read the store every menu frame so HELLO carries the latest name | **deleted** — HELLO reads the variable at send time |
| `xrr_ui_peer_faction.script:20` duplicate (display only, `:192`) | raw `[mcm]` read | `XrrNet():GetNickName()` — display of a value C++ owns |
| [xrr_net_client.script:161](../../../xrRazom/gamedata/scripts/xrr_net_client.script:161) `write_mcm_player_name` on host-accepted rename | Lua writes the quoted store back so a later HELLO carries the accepted name | **deleted** — the rename apply already calls `SetNickName` in C++; it writes `xrr_player_name` and calls `cfg_save` there, removing a DLL→Lua→store round trip (CLAUDE.md's forbidden shape) |

`XRR_PLAYER_NAME_MAX = 24` moves into the `CCC_String` declaration as its buffer size, so
the cap is enforced where the value is stored instead of in three copies of a `:sub()`.

**The quoting workaround does not survive and must not be re-created.** It is a property of
`CInifile`'s writer, which `user.ltx` never goes through (§4.0 Q2). Keep the regression in
mind (§8) — a name with a space is the first thing to test.

**`ui_options`' store, for the record:** `ui_options.get` has no `gathering` assert and
builds the tree on demand (`:1101-1104`), so it *is* pre-game safe, unlike `ui_mcm.get` —
but its missing-key fallback needs `opt_index`/`opt_val` from `init_opt_coder`, which we
deliberately do not run (§4.1). We call neither.

## 6. Keybinds

**Move them, as part of A.** `chat_enable`'s comment points at *"Options → Controls →
xrRazom Co-op"*, which today exists because
[ui_keybinding.xml](../../xrRazom/gamedata/configs/ui/ui_keybinding.xml) is a 111-line
whole-file copy of vanilla whose only delta is a 4-line `kb_grp_xrrazom` group. That is B's
problem class, but the fix here is small, self-contained, and B does not need to exist
first: the exact pattern is already in the tree at
[modxml_inject_keybinds.script](../../../gamedata/scripts/modxml_inject_keybinds.script), which
injects a `<command>` into `ui\ui_keybinding.xml` via `on_xml_read`.

The usual DXML locale trap does **not** apply: `dxml_core` filters `text\...` files to
eng/rus only, but `ui\ui_keybinding.xml` is not a text file, and our captions
(`kb_grp_xrrazom`, `kb_xrr_tag`, `kb_xrr_chat`) already live in the additive
`ui_xrrazom.xml` string table in all three locales — verified. So the injection carries no
strings and loses no locale.

Ship it in the same `modxml_xrr_options.script` (one file, one `on_xml_read`, two
injections) and delete `xrRazom/gamedata/configs/ui/ui_keybinding.xml`. This is A's whole
UI-surface debt to B, discharged.

## 7. Interaction with C

**One module, two bindings — and the two "candidates" in the skeleton were not
alternatives.** One is a *policy* question (hide the panel and print a reason vs keep it and
grey it), the other a *mechanism*. Decide both here and let C consume them:

- **Policy: keep the panel, grey the controls, inject a note.** Umbrella invariant 5 requires
  a locked control to be *visible and explained*; vanilla's `precondition` + `output` path
  replaces the whole panel with a string (`ui_options.script:1302-1309`), which hides what
  the host chose. `xrr_patch_difficulty`'s approach satisfies the invariant; vanilla's does
  not. Use vanilla's only for the *host-only* page on a peer (`xrr_hosting`), where there is
  no host value to display and the controls are simply meaningless.
- **Mechanism: the `Reset_opt` wrap, extracted from `xrr_patch_difficulty` into
  `xrr_ui_option_lock.script`** — inject a `desc` row, strip `presets`, run `Enable(false)`
  over the control registries after the original render, restore the shared tree afterwards
  ([xrr_patch_difficulty.script:99-127](../../../xrRazom/gamedata/scripts/xrr_patch_difficulty.script:99)).
  Disabled controls never populate `opt_temp`, so Apply and Default are no-ops for free.

> ⚠ **Corrected 2026-08-12 by C's first GAMMA run — the registry claim below is wrong.**
> MCM *declares* and *empties* all six registries, but only ever **writes** `_Cap`, `_Hint`
> and `_Track` (`ui_mcm.script:1121, 1124, 1702`): `Register_Check` builds
> `local ctrl = xml:InitCheck(...)`, wires a callback closure over it and stores it nowhere,
> and lists/inputs/radios do the same. The wrap therefore greys only trackbars on the MCM
> tree. True of the declarations, false of the contents. `ui_options.UIOptions` is unaffected
> — it really does populate all six, which is why A's own bindings verified clean. Detail and
> the decision to ship without a fix: [xrr_mcm_host_authority.md](xrr_mcm_host_authority.md) §6.

**It genuinely is one implementation.** `ui_mcm.UI_MCM` has the same `_Cap/_Check/_List/
_Input/_Track/_Radio` registries, emptied at the top of its own `Reset_opt`
(`ui_mcm.script:946, 978-984`) — the same shape the wrap depends on. So the module exposes
one `install(ui_module, class_name, should_lock_fn, note_key)` and is bound twice: once to
`ui_options.UIOptions` (A's `xrr_session` page + the existing difficulty groups) and once to
`ui_mcm.UI_MCM` (C's third-party subtrees). The difficulty patch's comment — *"ui_options
only — ui_mcm lacks these groups"* — is about those two difficulty groups not existing in
MCM, not about the technique.

**A ships the module and uses it for `xrr_session`.** Even before C exists, a connected peer
should not be editing `friendly_fire`. Until C's overlay lands the lock reflects only
"a session is active"; C adds the authored-value display on top.

## 8. Risks

- **Name with a space.** The quoting workaround is deleted; the round trip now depends on
  `remove_spaces` + `split_cmd` + `CCC_String`. Traced (§4.0 Q2) but untested in-game — gate
  G4. Double spaces *will* collapse; that is the accepted delta.
- **`On_Accept` never fires `on_option_change` pre-game** (`:2406`, `if level.present()`) —
  and neither does MCM's (`ui_mcm.script:2393`). The skeleton listed "confirm it fires in
  both menus and pre-game" as a risk; it does not, in either, which is exactly why
  `ui_main_menu` re-reads the name every frame today. Under A nothing needs the callback:
  `On_Accept` executes the console command directly, so the value is live the instant Apply
  is pressed, at the menu or in game. The `RestoreSettings` registration is deleted, not
  ported.
- **`init_opt_base` wrap ordering.** Ours installs first (glob) and modded-exes wraps it
  (force_load). Both use module-local upvalues, so the `ui_options_base` name in
  `ui_options_modded_exes` cannot be clobbered — but do not name ours `ui_options_base`
  either. GAMMA's effective `ui_options.script` is **G.A.M.M.A. UI's** copy (the other five
  copies in the modlist are disabled; verified against `profiles/G.A.M.M.A/modlist.txt`), and
  it leaves `init_opt_base`, `init_opt_coder`, `get`, `Reset_opt` and `On_Accept` unchanged —
  the seam holds there.
- **GAMMA UI diverges in `Callback_Input`**: it numeric-coerces on `v.val == 1` where vanilla
  uses `v.val == 2` (`:1804` vs `:1693`). Sidestepped by declaring `host_lan_port` as
  `val = 0` and letting `CCC_Integer(1024, 65535)` reject out-of-range input — validation in
  one place, identical on both files.
- **A vanilla exe with our gamedata** would bind options to commands that do not exist
  (every read `false`, every Apply an "Unknown command" log line). The
  `get_console_cmd(0, "xrr_player_name")` guard in `on_xml_read` removes the page entirely
  in that case.
- **`user.ltx` is rewritten wholesale by `cfg_save`**, including on clean exit. Any future
  code that writes an xrRazom console variable is therefore writing to disk — the constraint
  behind §4.0 Q4, and the reason C's overlay must not use `exec_console_cmd`.
- **`dph_mcm_save_storage`** (umbrella §4.4) stops being able to reach our settings at all
  once they leave the `mcm` section — one hazard removed from C's surface, not added to it.

## 9. Gates

Two-machine GAMMA run unless stated. Each gate names the observable, not just the action.

- **G1 — fresh install.** Delete `user.ltx`; launch. Options → xrRazom shows three pages with
  the compiled defaults (`Player`, host off, Steam on, 27015, FF off, 3 players…). No
  `xrrazom/*` key appears in `axr_options.ltx [options]`. `dump_cvar` at startup lists all
  16 `xrr_*` variables.
- **G2 — upgrade.** Install carrying the current `[mcm] xrrazom/*` block (incl. the nine dead
  keys and a quoted name): after first launch the 16 live values match what MCM held, the
  name is unquoted, `[xrrazom] settings_migrated = true` exists, the nine dead keys are
  untouched, and a second launch does not re-run the copy.
- **G3 — MCM absent.** Remove the MCM mod entirely: the game boots, the xrRazom page is
  present and functional, no `ui_mcm` reference is hit (grep the log for MCM asserts).
- **G4 — name with spaces.** Set `Bandit Boss` in Options → Apply → Quit → relaunch: the edit
  box shows `Bandit Boss`, `user.ltx` holds `xrr_player_name Bandit Boss`, and the peer list
  on the other machine shows it after a join.
- **G5 — host auto-start.** Set host on / Steam off / port 27017 at the **cold-start menu**,
  Apply, start a game: the listen socket comes up on 27017 without a relaunch (proves the
  value reaches `set_host_auto_config`'s replacement without `RestoreSettings`).
- **G6 — mid-session rename.** Host-accepted rename: `xrr_player_name` in `user.ltx` reflects
  the accepted (sanitised) name after exit, and a rejoin carries it in HELLO.
- **G7 — peer lock.** Peer joins, opens Options → xrRazom → Session: controls greyed, note
  shown, Apply is a no-op (nothing in `user.ltx` changes; diff before/after). Hosting page
  shows its "not applicable" panel. Player page stays fully editable.
- **G8 — invariant 4.** Byte-compare the peer's `user.ltx` before and after a full session
  incl. a save/load. Only unrelated engine cvars may differ; no `xrr_*` line may.
- **G9 — solo unchanged.** No session: every option editable, every value applied, and the
  keybind group still appears under Options → Controls after the whole-file
  `ui_keybinding.xml` is deleted (§6).

## 10. Status log

- **2026-08-11** — skeleton created. Inventory in §3 taken from `xrr_mcm.script` and
  `xrr_core.script`.
- **2026-08-11** — §2 motivation filled from the user's four reasons; umbrella Q1 resolved
  (A is independent of C). §4.0 added: the engine-owned console-variable direction, which
  is motivation 4 made concrete.
- **2026-08-11 — designed, rev 1.** §4.0 resolved in favour of the console route for **all
  16** options, with all five open questions answered against engine source
  (`CCC_String` round-trip traced through `Save`/`CCC_LoadCFG`/`remove_spaces`/`split_cmd`;
  cold-start ordering confirmed via `xrGame` `DLL_PROCESS_ATTACH` → `execUserScript`; bools
  must be `CCC_Mask`, not `CCC_Integer`, because `On_Accept` sends `"on"`/`"off"`).
  §3 reclassified three rows against their consumers: `max_players` → host-only,
  `tag_duration` and `teleport_radius` → session rules (both wire-carried, initiator-
  authored); `friendly_fire` identified as the only locally-evaluated divergence.
  §4.1 fixed the hook trap — `on_xml_read` is auto-dispatched only for `modxml_*.script`,
  so the file is `modxml_xrr_options.script`; page appended (never inserted) and
  `init_opt_coder` deliberately not re-run. §5 chose a one-shot marked migration and
  deleted all four player-name readers rather than porting them. §6 moves the keybind group
  to dxml injection inside A. §7 settled the lock as one extracted module with two
  bindings, after confirming `ui_mcm.UI_MCM` carries the same control registries.
  Corrected the umbrella's store path: `axr_options.ltx` is under `gamedata\configs\`,
  not `appdata\`.
- **2026-08-11 — implemented, rev 2.** New `core/xrr_settings.h/.cpp`; 16 commands
  registered in `console_commands.cpp`; `xrr_mcm.script` and the whole-file
  `configs/ui/ui_keybinding.xml` deleted; new `modxml_xrr_options.script` and
  `xrr_ui_option_lock.script`; the `_mcm`/`RestoreSettings`/globals chain, the nine
  `Set*` bindings and all four player-name readers gone; 34 string ids renamed in
  three locales; `build_gamma.ps1`'s peer nickname retargeted at `appdata\user.ltx`.
  No `XrrMsgType`, no proto bump (still 76), no Lua wire handler.

  **Where the implementation departed from rev 1, and why.**

  1. **Eleven flag bits, not nine.** §4.0 Q5's count was wrong: 16 = 1 string + 4
     ints + **11** bools (`host_session`, `host_steam`, `friendly_fire`,
     `allow_peer_save_load`, `sync_teleport`, `show_marks`, `show_names`,
     `show_players_hp`, `show_net_health`, `chat_enable`, `chat_sound`).
  2. **`CCC_String` size is 64, not `XRR_PLAYER_NAME_MAX = 24`** (§5). The rename
     sanitizer already caps at 63 and `m_nickname_hello` is `[64]`; a 24-byte buffer
     would silently truncate names the rename path accepts — the two-caps problem
     re-created in a new place. One cap, 63 chars, in three agreeing places.
  3. **`options_builder.check` cannot be used.** It force-sets `def = args.def or
     false` (`options_builder.script:46`), and *any* `def` lets the **Default**
     button write a second copy into `axr_options.ltx`: `OnButton_Default` →
     `Reset_opt(..., {def=true})` → `GetValue`'s `flags.def` branch calls
     `GetDefaultValue` **directly**, bypassing the `curr` functor that suppresses
     that write everywhere else. A three-line local `chk` constructor instead;
     `input` and `track` are the builder's (the latter still pulls min/max off the
     variable, so ranges are declared once, in C++). Consequence worth knowing:
     with no `def`, **Default is inert on our pages** — it re-reads the live value.
  4. **`xrr_settings.h` is `#include`d by `xrr_engine_bridge.h`** rather than having
     its externs duplicated there. `console_commands.cpp` still names exactly one
     xrRazom header, and the flag enum has one definition instead of two.
  5. **Change detection lives in the console subclasses**, not the appliers:
     `CCC_XrrMask` / `CCC_XrrPlayerName` compare before/after and only then call the
     applier. `CCC_Mask::Execute` sets the bit unconditionally, so without this every
     Apply and every `user.ltx` replay would re-log `friendly_fire = …` — the
     equality guards inside the deleted `set_friendly_fire` /
     `set_draw_player_marks` were doing that job.
  6. **A gap rev 1 did not cover: the cached flags have their own defaults, and one
     disagreed.** `s_show_names` in `xrr_nameplates.cpp` initialises to **false**
     while `xrr_show_names` defaults to **on** — with `RestoreSettings` gone and no
     `user.ltx` line to replay, a fresh install would have booted with nameplates
     off. Fixed with `xrr_settings_apply_all()` from the `XrrNetManager` constructor
     (nameplates / net-health / chat sound), plus `m_show_marks` seeded there
     directly: the map-spot setter is edge-driven and compares against it, and the
     singleton does not exist yet during `execUserScript`'s replay.
  7. **One `on_xml_read` callback, not two.** §6 is right that the captions already
     ship in all three locales, so the keybind injection carries no strings and
     needs exactly one file match (`ui\ui_keybinding.xml`).
  8. **`show_name` became `show_names` end to end** — cvar, option id, string id and
     the `check_`/`cap_` element pair in `ui_mm_xrr_peer_faction.xml` — so the peer
     screen derives its command from the key with one expression.
  9. Two texts that had become false were rewritten in all three locales:
     `ui_xrr_name_mcm_hint` → **`ui_xrr_name_options_hint`** ("Change in MCM" named a
     screen that no longer exists), and the `player_name` description, which promised
     that an empty value falls back to `"Player"` — `Callback_Input` refuses empty
     text, so it cannot.
  10. The migration skips `cfg_save` and the log line when it moved **0** values but
      still writes the marker; otherwise every fresh install wrote `user.ltx` and
      logged "migrated 0 values".
  11. `docs/guides/lua_api.md` and `CLAUDE.md`'s Lua-anchor list documented the nine deleted
      `Set*` bindings and `xrr_mcm.script`; both updated.

  **Built and deployed** (user, 2026-08-11 03:18): `build.ps1` default (DX11-AVX) →
  `AnomalyDX11AVX.exe` 03:18:32, later than the newest touched source (03:05:20), so
  the binary carries every C++ change. This is the first evidence that the new TU
  **links** — `check-cpp.ps1` only parses, so the `xrRazom.vcxproj` /
  `.vcxproj.filters` entries for `core\xrr_settings.cpp` and the `Console->Execute`
  reference from a `core/` TU were unproven until now. Deploy verified by hash: all
  54 scripts and every config byte-identical to the repo in **both** `Anomaly
  xrRazom` and `Anomaly xrRazom Peer`; `xrr_mcm.script` pruned from both.

  **Verified by execution before the build** (in-game gates G1–G9 remain open):
  `check-cpp.ps1` clean
  over all 8 changed TUs; `luajit` parse over all 54 deployed scripts; all three
  locale files parse as XML and every one of the 38 string ids the tree will request
  is present in each; and a stubbed harness ran `modxml_xrr_options.on_xml_read` end
  to end — upgrade path migrates 15 of 16 (the absent key falls through to the
  compiled default), leaves the dead `[mcm]` keys alone, sets the marker once and
  does not re-migrate; fresh install touches the console 0 times; the page appends
  last with `sh=nil` on the top node; every option carries `cmd` + `curr` and **no**
  `def` (asserted); every caption key matches the renamed locale ids; `On_Accept`
  emits `on`/`off` for all 11 checks and in-range integers; the lock predicate is
  true only for `xrrazom/xrr_session` on a connected peer. A name with a double
  space collapses to one, as §8 predicted.

  **Three environment items to settle before the 2026-08-12 test run.** Measured
  2026-08-11 03:31, after the build:

  1. **RESOLVED 2026-08-11 03:40 — the stale `gamedata\configs\ui\ui_keybinding.xml`
     is deleted** from `D:\Games\Anomaly xrRazom`, `…\Anomaly xrRazom Peer`,
     `D:\GAMMA\mods\xrRazom Co-op\` and `D:\Games\Anomaly GAMMA Peer`. All four were
     byte-identical (sha256 `8823d573…`, 5273 B) to the repo's HEAD version, checked
     before deleting — no other mod's file was touched. `build.ps1` copies configs
     with `-Force` and never prunes (`build.ps1:291-295`), and a `git rm` cannot reach
     an install, so this had to be manual. It mattered because the copy *already
     contains* `kb_grp_xrrazom`: the keybind half of G9 would have passed without the
     injection ever running. Still present in `…\Anomaly xrRazom Peer - Copy` (peer 2,
     not a deploy target). `xrr_mcm.script` needed no manual step — the script prune
     removed it from both deployed installs.

     **What deleting it turned up, and it is not small.** Five *enabled* GAMMA mods
     ship their own `ui_keybinding.xml`, and `xrRazom Co-op` sits at modlist line 2 —
     highest priority of the six. In priority order the losers were
     `G.A.M.M.A. Unjam Reload on the same key` (153), `G.A.M.M.A. Keybinds fixes`
     (305), `G.A.M.M.A. Close Quarter Combat` (356), `G.A.M.M.A. UI` (370) and
     `127- Toggle Scope - Ishmaeel` (682). Our 111-line copy existed to append two
     `<command>` lines and was **silently discarding all five mods' keybinds** in
     every GAMMA session to date. The dxml injection composes instead: the group is
     appended to whichever file wins (now Unjam Reload's), so GAMMA gains those binds
     back. Consequence for the gate — **G9's keybind check should show *more* binds
     than before, not just ours**; "our group is present" is necessary but no longer
     sufficient. Recorded as B's motivating evidence in
     [xrr_main_menu_patch_not_replace.md](xrr_main_menu_patch_not_replace.md) §2/§8,
     which had this file down as "vanilla only".
  2. **Peer 2 (`D:\Games\Anomaly xrRazom Peer - Copy`) was not deployed** — exe
     2026-08-03 15:06, still carries `xrr_mcm.script`, no `modxml_xrr_options.script`.
     It is not a `build.ps1` target (CLAUDE.md). Any three-machine run reads as a
     protocol/behaviour result while actually measuring a stale build.
  3. **The GAMMA environment was not rebuilt** — `D:\Anomaly` and
     `D:\Games\Anomaly GAMMA Peer` are on the 2026-08-10 21:11 exe with no
     `modxml_xrr_options.script`. G3 (MCM absent) and any GAMMA-stack gate need
     `build_gamma.ps1` first. Note that a full flatten wipes the peer root, so it
     prunes the stale `ui_keybinding.xml` there for free; `-SkipFlatten` does not.

- **2026-08-11 — first in-game run, two defects. rev 3.**

  **D1 — the migration's `cfg_save` wiped every other setting. FIXED.**
  Symptom: first launch on the upgraded install came up with video/sound/controls at
  defaults, while the 16 xrRazom values migrated correctly. Cause, from the host log:
  `dxml_core`'s gather (`[Modded Exes] gathering modxml_xrr_options.script`, log line
  245) runs from **script-engine init, which precedes `Startup()`'s `execUserScript()`**
  (`Executing config-script "user.ltx"`, log line 291). So `cfg_save` at gather wrote
  `user.ltx` from a console where every variable except the ones just migrated still
  held its compiled default — and the engine then loaded that flattened file. §5's
  "timing is not tight — it runs at dxml gather, long before anything can host, join,
  chat or teleport" was true about hosting and wrong about persistence; **the ordering
  that matters for a settings migration is against `execUserScript`, not against
  gameplay.**

  Fix: split the migration. The console writes stay at gather — they must, so
  `XrrNetManager`'s constructor sees the migrated nickname, and they are safe because
  `user.ltx` carries no `xrr_*` lines on the launch that migrates, so the later load
  cannot clobber them. `cfg_save` **and the marker** move to a `main_menu_on_init`
  callback, which is well past `execUserScript`. Verified by harness: 0 console writes
  beyond the 16 values and no `axr_options` write at gather; `cfg_save` + marker exactly
  once at the menu; a second menu open is a no-op.

  Not recoverable: the settings lost on that first launch are gone (no `user.ltx`
  backup exists) and must be re-set by hand on both installs. The marker is already
  `true`, so the fixed migration will not re-run — correct, since the `xrr_*` values in
  `user.ltx` are right.

  **D2 — host + peer crash on peer join: a stale incremental build, not a logic bug.
  NEEDS A CLEAN REBUILD.**
  Both processes took an access violation inside `XrrNetManager::player_dummy_client_id`
  from unrelated call paths (host: `GetPeerLocalIdAt` ← `xrr_patch_meet` /
  `xrr_peer_hud`; peer: `handle_player_state`), preceded on the host by a long run of
  caught luabind errors in the same accessor from the moment the peer joined. The callee,
  `XrrPlayerDummyRegistry::client_id`, is a `find` plus an end-check — it cannot fault
  unless `&m_dummies` is wrong.

  Cause: this change removes 7 members from `XrrNetManager` that sit **before**
  `m_dummies`, so the class layout moved. `build.ps1:179` invokes plain incremental
  MSBuild (no `/t:Rebuild`), and **21 of 87 xrRazom `.obj` files were never recompiled**
  (dated 07-28 … 08-10); 11 of those include `xrr_net_manager.h` directly
  (`xrr_nameplates`, `xrr_wounded`, `xrr_relation_sync`, `xrr_trade_sync`,
  `xrr_squad_sync`, `xrr_route_sync`, `xrr_telekinesis_sync`, `xrr_tag_render`,
  `xrr_chat_render`, `xrr_sound_send`, `xrr_player_dummy_registry`). They carry the old
  offsets, and because the accessor is an inline COMDAT the linker can fold a stale body
  in for freshly-compiled callers too — which is why a rebuilt TU crashed as well.

  **Standing rule this establishes: any change to `XrrNetManager`'s member layout
  invalidates all 87 xrRazom TUs, and `build.ps1`'s incremental MSBuild does not
  reliably notice.** Delete `_build/intermediate/<config>/xrRazom` (or build `/t:Rebuild`)
  before testing such a change, and check that no `.obj` predates the header:

  ```
  find _build/intermediate/Release-AVX/xrRazom -name "*.obj" \
       ! -newermt "$(date -r src/xrGame/xrRazom/net/xrr_net_manager.h '+%Y-%m-%d %H:%M:%S')" | wc -l
  ```

  Worth considering separately: a staleness guard in `build.ps1` so this cannot recur
  silently. Not done — it is a change to the build script, outside this workstream.
