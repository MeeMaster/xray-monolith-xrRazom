# Guide check M — `docs/guides/lua_api.md`

Checked against: `src/xrGame/xrRazom/net/xrr_net_script.cpp` (`xrr_script_register` and the
`lua_*` wrappers it binds), the C++ each wrapper forwards to, `map_marks.cpp`,
`map_manager_script.cpp`, `ActorCondition_script.cpp`, `alife_simulator_script.cpp`,
`console_commands.cpp`, and the Lua modules the doc names. Read-only; no code changed.

## 1. Inventory diff

### Accessors and free functions

Seven `def("Xrr…")` accessors in `xrr_script_register` — matches "Seven global accessor
functions". Free functions: 7 luabind `def` (`xrr_force_destroy_object`, `xrr_release_entity`,
`xrr_release_direct`, `xrr_is_host_owned`, `xrr_set_news_sound`,
`xrr_pending_npc_lock_host_id`, `xrr_spawn_actor_item`) + 4 raw (`register_news_scope` ×2:
`xrr_without_news_broadcast`, `xrr_with_news_broadcast`; `lua_register`:
`xrr_share_news_from`, `xrr_news_share_scope_open`) = **11** — matches "eleven free functions"
and the doc's 11 rows. No other xrRazom global free functions are registered elsewhere
(grepped `lua_register`/`lua_setglobal`/`def("` under `src/xrGame/xrRazom`); the three plain
globals `XrrSessionActive`/`XrrHosting`/`XrrPeerCount` are set by `lua_setglobal` in
`xrr_net_manager.cpp` — documented under Conventions.

### Per class (registered vs documented)

| Class | Registered | Documented | Stale rows | Undocumented |
| --- | --- | --- | --- | --- |
| `XrrNetType` | 24 | 24 | 0 | 0 |
| `XrrMcmType` | 9 | 9 | 0 | 0 |
| `XrrPlayersType` | 65 | 63 | 0 | 2 |
| `XrrMirrorsType` | 3 | 0 | 0 | 3 |
| `XrrAlifeType` | 30 | 28 | 0 | 2 |
| `XrrPdaType` | 14 | 14 | 0 | 0 |
| `XrrWorldType` | 31 | 31 | 0 | 0 |

**Stale (documented, not registered): none.**

**Registered, undocumented:**

- `XrrPlayers():PeerNickByNetid(netid)` → `string` — host: the connected peer's nickname
  (PeerDb key) for a netid, `""` when unknown; needs no live avatar
  (`lua_players_peer_nick_by_netid` → `XrrPlayerManager::peer_nickname`). Only caller
  `xrr_patch_companions.script`. **Mod-facing-ish** (pairs with `GetPeerFaction` /
  `GetPeerVarOf`, which take a nickname — a mod holding only a netid has no other way to reach
  them). Suggest a row under Identity.
- `XrrPlayers():PeerNickByConn(conn)` → `string` — same, from an inbound handler's `conn`
  (`peer_nickname_by_conn`). Same caller. Mod-facing-ish (host dialog handlers get `conn`).
- `XrrMirrors():CompanionCount()` → `number` — rebuilds the roster snapshot of companions
  whose mirror is live (`XrrNpcInfoSync::companion_count`, clears and refills `s_roster`).
- `XrrMirrors():CompanionIdAt(index)` → `number` (u16) — **0-based** index into the snapshot
  the last `CompanionCount()` took; `65535` out of range (`companion_id_at`).
- `XrrMirrors():CompanionKnownCount()` → `number` — every companion the peer knows of, live or
  not (`companion_known_count`).
  The doc's `XrrMirrors()` section has **no method table at all** although the class registers
  three methods and the top table calls its domain "the companion roster". Caller:
  `xrr_patch_companions.script`; described in `npc_mirror_sync.md`. Semi-internal; at minimum
  the section should list them (note the 0-based index — the party list is 1-based).
- `XrrAlife():PeerRecordHolds(item_id, section)` → `bool` — host-only: some PeerDb record
  (connected or not) holds this item id with this section (`lua_alife_peer_record_holds`).
  Caller `xrr_patch_nta.script`. Internal to a mod patch; list if wanted.
- `XrrAlife():GatherPartyItems(section, count)` → `number` (u16) — host-only: transfer up to
  `count` units of `section` from connected peers into the host actor, returns units moved
  (`xrr_gather_party_section` in `xrr_possession.cpp`). Caller `xrr_patch_quests.script`,
  described in `quest_task_sync.md`. Sibling of `ConsumePartyItems` in "Party-wide fetch
  items" — mod-facing; should be a row there.

### Argument / return mismatches (doc vs `.def` signature)

Checked every row's arg count/order/type against the wrapper signature. All counts and orders
match. Type notes:

- `SendTeleportAll` / `SendTeleportRequest`: doc "7×`float`, `int`" — matches
  (`dx,dy,dz,heading,ox,oy,oz` floats + `int gvid`, truncated to u16).
- `DisguiseSuspicion()` returns `u32` (`xrr_peer_disguise_suspicion`) — doc "`number`" fine;
  it is an integer, not a 0–1 float — worth saying if the meter's range matters.
- `GetPeerCount`, `GetPeerLocalIdAt`, `GetPeerLocalIdByConn`, `MyColor`: u32 — fine.
- `PeerAvatarId` returns `int`, `-1` when absent — matches.
- No real mismatch found.

### Option count ("21 player-facing options")

Counted the `CMD3/CMD4` lines in the block `console_commands.cpp` heads "the player-facing
settings, edited through Options → xrRazom": `xrr_player_name, host_session, host_steam,
host_lan_port, max_players, skip_mod_check, friendly_fire, allow_peer_save_load,
sync_teleport, teleport_radius, gather_radius, party_fast_travel, rescue, rescue_medkit,
tag_duration, show_marks, show_names, show_players_hp, show_net_health, chat_enable,
chat_sound` = **21** (15 `XrrSettingsFlag` bits + 6 non-flag vars in `xrr_settings.h`). Then
grepped every quoted `xrr_*` console name in `modxml_xrr_options.script`: **20** — every one
except **`xrr_skip_mod_check`**, which no script, XML or options page references (console
only). So "21 … Options → xrRazom edits them" is off by one.

## 2. Semantics (Notes column)

Mod-facing rows first. Unlisted rows were checked and match.

| Row | Current wording | Code | Corrected wording |
| --- | --- | --- | --- |
| `XrrNet():Connect(input)` | "`input` is either a Steam64 id or `"IP:PORT"` / `"IP/port=PORT"`." | `XrrNetManager::connect` acts only when `input` contains a `.`: rewrites `/port=` to `:`, appends `:27015` when no port, calls `join_host_lan`. A Steam64 id does nothing ("SteamID joins come through the overlay into join_host"). The only caller is the direct-IP box (`xrr_menu.script` `OnMsgYes`, `mbox_mode == 4`, defaults `""` to `127.0.0.1`), so this is a doc error, not a defect. | "`input` is `"IP:PORT"` or `"IP/port=PORT"` (port defaults to 27015). Direct IP only — a Steam join arrives through the Steam overlay, not this call; any input without a `.` is ignored." |
| `XrrNet():SetGameLoaded(loaded)` | "Drives the deferred auto-host and the join gate." | Auto-host is `maybe_host_auto_start`, called every `tick` and gated on `g_pGameLevel->bReady && Actor()`, **not** on `m_game_loaded`. `set_game_loaded` re-asserts the Lua session globals, dispatches the peer's held join messages, and gates the per-tick join steps (`game_live`). | "Tell the manager the level is live (`true`, from `actor_on_first_update` in `xrr_callbacks`) or gone (`false`). Opens the peer's held join messages and the per-tick join steps; re-asserts `XrrSessionActive`/`XrrHosting`/`XrrPeerCount`. Auto-host does not wait on it." |
| `XrrMcm():OverlayTag(path)` | "`-1` when `path` is not host-authored right now … use it to grey your own UI." | `XrrMcmSync::overlay_tag` is a bare map lookup. On the host and solo the same map holds that machine's own authored values (as the doc says three paragraphs later), so it returns ≥ 0 there too. | Append: "Only meaningful on a connected peer — on the host the map holds its own authored values and this answers ≥ 0 for them; gate the greying on `XrrIsConnected()`." |
| `XrrPlayers():SetPeerVar` / limits paragraph | "Limits: key ≤ 64 chars, value ≤ 4096 bytes, 32 vars per peer." / "Oversized writes are refused with a log line." | `lua_players_set_peer_var` enforces key/value size; the **32-var cap is enforced only on the host** (`xrr_handle_peer_var`, `SetPeerVarOf`). The peer's local store (`xrr_local_peer_var_store`) has no cap, so a 33rd var reads back on the peer this session and is lost at rejoin; the refusal line is in the host's log. | "…32 vars per peer, enforced by the host: a peer's 33rd var still reads back locally until its next rejoin, and the drop is logged on the host." |
| `XrrPlayers():SendScriptEvent` | (no limits stated) | `xrr_script_event_send` refuses empty name, name > 64 B, args > 4096 B with a log line, and returns `false` off-session. | Append: "`false` off-session, for an empty name, a name over 64 bytes or args over 4096 bytes." |
| `XrrPlayers():GetPeerFaction` | "Host-only … `""` off the host." | No host gate; reads `peer_db()`, which is empty on a peer. Same observable result. | OK — no change needed. |
| `XrrPlayers():DisguiseSuspicion()` | "`number`" | returns `u32` from `xrr_peer_disguise_suspicion`. | Optional: say it is an integer meter. |
| `XrrPlayers():NearestPlayerInRangeXZ` | "Nearest player within `max_dist`" | Host actor considered even when dead; avatars without an alive check (`lua_players_nearest_in_range_xz`). The other three "players" queries use `visit_alive_players`. | Optional: "living or not" — or treat as a code defect (below). |
| `xrr_release_entity` | "server-side release when there is a server object (CSE), `GE_DESTROY` when the object is online, orphan destroy when there is none." | `xrr_release_entity`: online alife object (not a squad) → `GE_DESTROY`; any other alife object → `alife():release`; no alife object but a server entity → `GE_DESTROY`; nothing → orphan destroy. | "An online alife object gets `GE_DESTROY`, an offline one (or a squad) the alife release, a non-alife server entity `GE_DESTROY`, and an id with no server entity the orphan destroy." |
| `XrrAlife():SetItemCondition` | "Peers that already have the item receive the change" | `host_bake_item` broadcasts (`xrr_broadcast_item_state`) only when the item is online on the host (`itm`). Offline: entity only. | Fine as is (a peer holds only online items); no change. |
| `xrr_squad_pda_shows` row | see §3 | | see §3 |

Verified as stated (anchor): `IsHost` (`m_is_host`, set in `enter_session`); `WillHost`
(`will_host`/`host_session_intended`); `JoinSettling`; `MyColor` (`xrr_player_color`,
`xrr_player_palette_index` → `XRR_PALETTE_NONE` → `palette_color` 0); `IsPeerHostAt`;
`HasPeerData` (`has_character`); `AnyPlayerInside`/`AllPlayersInside` (`hosting_in_level`,
`alive > 0`); `NearestPlayerDistSqr` (`flt_max`); `SendMoneyTransfer` (clamp, 0 on refusal);
`DeclareHitScale`/`RelayedHitScale` (`MAX_HIT_SCALES = 4`, `*=`, `1.f`); `RescueEnabled` /
`RescueNeedsMedkit` (`session_rule`); `ReportDisguise`/`ReportFactionChange` (peer-only);
`BroadcastMyDisguise` (host-only); `SendPeerGesture` (rejects `edge > Exit`);
`GetLocalItemIDByHostID` (`u16(-1)`); `StashHostId`; `SquadAnchor` (peer, `u16(-1)`);
`HostIdIsSquad` (host-only); `CreateShadow`; `PartyItemCount` (host, uses/instances);
`SendInteract` (`handle_interact`: 2 → `OnPlayerSwitchButton`, else `OnPlayerInteracted`);
`SendLogicSection` (`handle_logic_section` refuses a restrictor at the host);
`SendRestrictorEffect` (`XRR_EVERY_PEER`, host-only); `RequestContainerContents`
(`xrr_request_container_open` self-gates; `xrr_is_container_synced` debounce);
`TouchWorldMData` (host + `has_active_peers`, manifest check, `REPORT_PERIOD_MS = 5000`);
`SendSleepRequest`/`BroadcastSleepBegin` (`rpc_sleep_request`/`rpc_sleep_begin` side gates);
`SendMutantLootRequest` (`false` on host/off-session/non-creature); `RegisterMapSpot` (unknown
family logged; npc `PENDING_ROLE_TTL_MS = 30000` in `xrr_pda_role.cpp`); MCM `AuthorityFlush`
(`is_host && is_session_active`); `xrr_spawn_actor_item` (`-1`); `xrr_is_host_owned`
(`xrr_is_host_owned_entity`, false off a peer session); `SetClientCreateGate` (armed in
`xrr_patch_client.apply`); `SetPeerChainWindow` — all three effects found
(`xrr_client_alife_create_blocked`, `alife_release` in `xrr_core.script` — which forwards
only non-creature, non-squad ids, `xrr_peer_container_mutate_parent`).

## 3. Settled (scope §6)

### 3a. "Related: the actor pstor" paragraph (Peer vars)

Code:
- Families anchored in `sync/xrr_pstor_essentials.cpp` `is_essential`: `TASK_KEY_SUFFIXES`,
  `ends_with(…, "_target_id")`, `ESSENTIAL_LITERALS` (six), `ESSENTIAL_FAMILIES`
  (`drx_sl_*`, `drx_df_*_relations`).
- The capture source `xrr_get_actor_pstor` (`xrr_core.script`) returns
  `db.storage[actor].pstor` (or the save's `pstor_all`) unfiltered — no prefix filter in Lua
  either.
- **Peer → host:** `snapshot_capturable` / `report` (`sync/xrr_peer_pstor.cpp`,
  `REPORT_PERIOD_MS = 5000`) captures every key `XrrPstorEssentials::is_essential` rejects,
  *whole*, and the peer's own fields of live task-id tables. **No `xrr_local_` test anywhere in
  that path** — an `xrr_local_` actor key on a peer is captured and sent as `DELTA` like any own
  key, stored in the host's PeerDb, and restored at rejoin (`RESTORE`).
- **Host → peer:** an allowlist (`is_essential`: task ids + `_fetch`/`_fetch_count`,
  `*_target_id`, six literals, `drx_sl_*`, `drx_df_*_relations`), so a host's `xrr_local_` key
  never travels — but neither does any other non-allowlisted host key; the prefix adds nothing.
- **Where the prefix acts:** `pstor_strip_key` (`sync/xrr_pstor_serialize.cpp`) is called only
  from `write_npc_pstor_blob` (`net/xrr_rpc_npc_trade.cpp`) — the host **NPC** pstor carried in
  an NPC-lock grant. Not the actor pstor.
- **Disk:** PeerDb reaches disk only in `<save>.xrr_peers`, written by `XrrPeerDb::save` from
  `xrr_on_alife_save` at a host save (`session_lifecycle.md`, "PeerDb reaches disk only in the
  sidecar"). "Saved … every few seconds" conflates the 5 s report into PeerDb with saving.

Package S's account is correct. Exact corrected paragraph:

> Related: the **actor pstor** (`save_var(db.actor, …)`) **is split by ownership**. Host-owned
> keys — task ids and their `_fetch` / `_fetch_count` keys, anything ending in `_target_id`, six
> story literals and the `drx_sl_*` / `drx_df_*_relations` families — come from the host, at
> join and with each task update. **Every other key is per-player**: a peer's own values stand,
> reach the host's PeerDb every 5 s (and at session end and level load), are written to disk
> with the host's next save (the `<save>.xrr_peers` sidecar), and come back at rejoin — so plain
> per-player pstor state needs no peer var. There is no machine-local prefix for the actor
> pstor: a peer's `xrr_local_*` key travels to the host's PeerDb like any other own key, and a
> host's key stays on the host because only the host-owned families above ever go host → peer.

(The same wrong claim is in `modding_guide.md` §5.4 "Machine-local pstor keys" — "Keys in that
namespace never cross the wire in either direction" — and in a code comment, see Wrong code
comments. §5.4 either needs the same rewrite or the code needs an `xrr_local_` skip in
`snapshot_capturable`; that is a design call, listed under suspected defects.)

### 3b. `xrr_squad_pda_shows` row (Extension hooks)

Code: caller `render()` in `sync/xrr_squad_sync.cpp` (`PDA_RULE_FN`, `lua_pda_rule_present`,
`lua_pda_rule_shows`), run from `XrrSquadSync::update` on a **peer** only (the host branch
returns before it), at most every `RENDER_INTERVAL_MS = 500`, only when the registry `s_reg` is
non-empty.
- Asked only for a squad that is **non-warfare**, has a valid gvid, carries no role marker
  (`role_spot_on_srv`) and is **on the peer's level**; cached per `fac_id` for that pass
  (`pda_verdict[256]`), so at most once per faction per pass, and not at all for factions with
  no such squad.
- Arg: one string, `faction_id_to_name(e.fac_id)` — the squad's community.
- Error: `xrr_lua_pcall` logs `[xrRazom] xrr_squad_pda_shows: <err>` (every pass, no rate
  limit) and returns `false` → that faction hidden for the pass. Matches the doc.
- When the global exists it **replaces the PDA-tier rule outright** — the `tier >= 2` branch is
  the `else` — so it is also asked with no PDA equipped.
- **Monsters:** `classify_squad` (host side) drops any squad without a `CSE_ALifeTraderAbstract`
  member with a community, and drops `"monster"` and `"zombied"` explicitly. Monster squads
  never reach `s_reg`, so `"monster"` is never passed. Package W2 is right.

Corrected Notes cell:

> **Mod extension point** (a Lua global *you define*; the engine calls it). A peer draws
> non-warfare squad markers from the host's squad registry, by vanilla's
> `sim_squad_scripted:show()` PDA rule (PDA 2.0: own faction, PDA 3.1: not enemy). A mod that
> replaces that rule defines this global to answer for every PDA instead — it then decides
> alone, with or without a PDA. Every 500 ms the peer asks it once per faction that has a
> squad on the peer's level; `faction` is the squad's community name. Monster and zombied
> squads never reach the registry, so it is never asked about them. An error hides that
> faction for the pass. `xrr_patch_milspec_pda.script` defines it.

## 4. Non-accessor sections

### Changes since 1.3

Every **Removed** name is absent from every `.def` in `src` and from every script
(`SetNewsBroadcast`, `SetClientCreateBypass`, `SendPeerScreenMsg`, `SendDoorState`,
`SendHudTimer`, `MarkPlantedExplosive`, `IsJoinComplete`, `RequestNameChange`,
`ReleasePeerProxy`); each replacement exists (`SetPeerChainWindow`, `xrr_create_direct`,
`xrr_script_event.send`, `SendLogicSection`, `JoinSettling`, `xrr_player_name` console var,
the news-scope globals). Every **Moved** name is registered on the new class and absent from
the old one (`XrrNetType` / `XrrAlifeType` hold none of them; `McmOverlay*`/`McmAuthority*` gone).
`SendQuestReward` binds three args (`lua_alife_send_quest_reward`); `gw_blob` appears nowhere.

One wording fix: "`dump_sends` logs the keys each send carries" — `dump_sends` is a boolean
flag in `xrr_peer_mdata.script`, read by C++ (`xrr_peer_mdata.cpp`, `s_sends`). →
"set `xrr_peer_mdata.dump_sends = true` to log every send". (`dump_keys`: gone, confirmed.)

### Conventions

- `XrrIsConnected` (`IsConnected`), `XrrIsHosted` (`IsListening`), `XrrIsHost`,
  `XrrIsClient` (`not XrrIsHost()`), `XrrWillHost` (`WillHost`) are `_G` assignments in
  `xrr_core.script` — match. `XrrAnyPlayerWithin`, `XrrIsPlayerId`, `XrrAvatarAwareCall`,
  `XrrPlayerIdentityCall` are `_G` assignments in `xrr_patch_common.script` — match.
- `XrrSessionActive` / `XrrHosting` / `XrrPeerCount`: set by `lua_setglobal` in
  `xrr_net_manager.cpp` (`sync_lua_session_flags`). Correct.
- "A mirrored NPC/item wears the *same* id on every machine, so "host id" and "local id" usually
  coincide": correct; `GetPeerLocalIdAt` returning a *client id* is the one place the doc's
  own split matters, and the row says so.

### `map_marks` / `sticky_pointers`

`map_marks`: 10 `def`s in `map_marks.cpp` (`add, change, remove, select, selected,
takes_arrow, get, list, palette, icons`) = the doc's 10 rows. `sticky_pointers.list`:
`def("list", &script_sticky_list)` in `map_manager_script.cpp`. Return-value claims not
re-derived beyond names (out of the xrRazom accessor scope).

### Additions to engine classes

- `ApplyItemEffects`: `ActorCondition_script.cpp` `.def`; `CActorCondition::ApplyItemEffects`
  requires `eat_health, eat_power, eat_satiety, eat_radiation, wounds_heal_perc` (+
  `boost_time` when any booster line exists), returns `ApplyInfluence`'s result — matches.
- `xrr_create_direct`: four overloads, the same four as `create` — matches.
- The create gate row is **incomplete**. `alife_simulator_script.cpp` also gates or reroutes:
  - `create_on_level` (both overloads: `xrr_gated_spawn_on_level[2]`) — gated with **no**
    actor-parent exemption. Missing from the row.
  - `create(spawn_id)` (`xrr_gated_create`) — always gated (no parent arg). Row implies the
    exemption applies to every `create`.
  - `release` (`xrr_gated_release`, ownership gate `xrr_peer_release_blocked_se`) — refuses a
    host-owned object on a peer. Mentioned under `xrr_release_entity` but not here, where a mod
    author looks for "changed engine methods".
  - `teleport_object` (`xrr_gated_teleport` → `xrr_alife_teleport_routed`) — replicated
    world-fixture move.
  Suggested rows:
  > `alife():create` / `create_ammo` / `create_on_level` / `register` | unchanged | unchanged |
  > On a connected peer, return `nil` unless the call names the local actor as parent
  > (`create(section, pos, lv, gv, 0)`, `create_ammo(…, 0, …)`, `register` of an actor-parented
  > object) or a peer-chain window is open. `create(spawn_id)` and `create_on_level` have no
  > parent and are always refused there.
  >
  > `alife():release` | unchanged | unchanged | On a connected peer, a host-owned object is
  > refused with a log line — see `xrr_release_entity`.
- Other engine-class behaviour changes a mod can hit, not listed (decide whether they belong):
  `SetHealth`/`ChangeHealth` refused on mirrors (`xrr_health_writable`,
  `script_game_object.cpp` — the `XrrMirrors()` section says this in prose); ammo writes on a
  host-owned box refused (`xrr_script_ammo_write_refused`, `script_game_object3.cpp`);
  `level.change_game_time` / `set_time_factor` blocked on a peer (`level_script.cpp`); trader
  restock host-only (`script_game_object3.cpp`). New UI method
  `CUIMMShniaga:SetButtonDisabled` (`UIWindow_script.cpp`, xrRazom menu) — internal.

### Script callbacks

All xrRazom-defined callbacks (`AddScriptCallback` in xrRazom scripts): `xrr_on_peer_item_take`,
`xrr_on_peer_item_drop`, `xrr_on_peer_new_character` (`xrr_net_server.script`),
`xrr_on_time_advanced` (`xrr_patch_weather.script`, `OnTimeAdvanced`), `xrr_on_actor_revived`
(`xrr_wounded.script`), `avatar_on_footstep/jump/land/attach_vehicle/detach_vehicle`
(`xrr_callbacks.script`). Ten, all in the table, args match each `SendScriptCallback`.
`on_map_mark_right_click` / `on_map_mark_menu_clicked`: `callbacks_gameobject.script` (repo-root
`gamedata`), args match. No xrRazom-raised custom callback is missing. C++ raises none directly
(the `xrr_lua_call_safe("xrr_on_…")` calls are plain Lua globals, not callbacks), and no
xrRazom script uses `make_callback` for an `xrr_`/`avatar_` name (grep: zero hits).

"The accessors never return nil … lazily constructed": `lua_XrrNet` → `M()` →
`XrrNetManager::instance()`, which `new`s on first call; the six facades are file statics —
correct.

Not in the table, possibly worth a line: xrRazom re-raises **vanilla** callbacks on a peer for
host-driven events — `actor_on_sleep` (`xrr_patch_weather.script`), `actor_on_interaction`
("anomalies", "pulse") (`xrr_patch_anomalies.script`), `npc_on_fighting_actor` and
`npc_on_death_callback` (`xrr_patch_common.script`). A mod counting on "fires only for local
events" would want to know.

## 5. Cross-links

Checked every relative link with a GitHub-slug script (headings → lowercase, strip punctuation
except `-`/`_`, spaces → `-`). All seven `modding_guide.md#…` targets exist (§4, §4.6, §4.7,
§4.8, §4.9, §5.6, §7) and every in-page `#…` anchor resolves. No broken links.

## Wrong code comments

- `xrr_patch_milspec_pda.script`, `on_game_start`: "the registry folds them into "monster"" —
  false; `classify_squad` drops monster and zombied squads, nothing is folded. The
  `faction ~= "monster"` test is dead. (high)
- `xrr_patch_common.script`, the `xr_effects.bar_arena_teleport` wrap: "The host's copy is
  xrr_local_ pstor, which never crosses the wire." True only because host → peer is an
  allowlist; the prefix is not what keeps it home. Harmless but propagates the myth. (medium)
- `alife_simulator_script.cpp`, header of the `xrr_gated_*` block: "every Lua-facing
  alife():create / create_ammo / register is refused" — omits `create_on_level`, which is
  gated too. (low)

## Suspected code defects

- **`xrr_local_` prefix not honoured for the actor pstor** — `snapshot_capturable`
  (`sync/xrr_peer_pstor.cpp`) never calls `pstor_strip_key`; two guides promise machine-local
  keys. Either the docs or the code is wrong; if mods rely on §5.4 for per-machine scratch
  (debug flags, local ids), those keys now persist into PeerDb and come back at rejoin. Confidence
  high that behaviour ≠ docs; which side to fix is a design call.
- **Peer-side PeerVar has no count cap** — `lua_players_set_peer_var` writes
  `xrr_local_peer_var_store` unconditionally; the host drops the 33rd var, the peer keeps
  reading it until rejoin (silent divergence). High confidence, low impact.
- **`XrrNetManager::connect(nullptr)`** — `strchr(input, '.')` on a Lua `nil` (luabind passes
  NULL) crashes. The only caller never passes nil (`OnMsgYes` defaults to `127.0.0.1`). Low.
- Edge: an `xrr_local_*` key that ends in `_target_id` is essential (`is_essential` tests the
  suffix first) and would go host → peer. Theoretical.
- **`NearestPlayerInRangeXZ` counts dead players** — no alive check on the host actor or
  avatars, unlike `visit_alive_players` used by the sibling queries; a dead player standing on a
  base can still "sustain a capture". Medium confidence (vanilla warfare may not care).
- **`xrr_squad_pda_shows` error spam** — a throwing rule logs every 500 ms with no rate limit
  (`lua_pda_rule_shows`). Low.
