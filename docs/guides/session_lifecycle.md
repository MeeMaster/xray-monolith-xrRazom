# Session lifecycle: connect, join, transitions and saves

This guide describes a co-op session from the peer's connect to the host's quit. It gives the model
and the traps; the engine underneath is in `docs/engine/`.

Companions, linked instead of repeated:
- [world_sync_overview.md](world_sync_overview.md): what the join sends about the world (the cut, the
  join bulk, creature edges, reach).
- [networking.md](../engine/networking.md): threads, the dispatch pumps, join-flow messages, the
  actor-state hold, the `LOAD_LEVEL` drop, the world clock.
- [alife-objects-ids.md](../engine/alife-objects-ids.md): the id generator, the lease, reservations
  across a rebuild, saving and `flCanSave`.
- [lua-script-env.md](../engine/lua-script-env.md): the Lua VM's lifetime, the `_G` export rule,
  `level.present()` during a boot.

Where files live:
- `core/`, `net/`, `sync/`, `player/` and `mirror/` are under `src/xrGame/xrRazom/`. Other bare engine
  files are in `src/xrGame/`.
- A bare `*.script` is in `xrRazom/gamedata/scripts/`.

## Contents

- [Roles](#roles) — host, peer, and the session predicates.
- [Connect: the HELLO checks](#connect-the-hello-checks) — what the host checks, in order, before a
  peer may join.
- [Join](#join) — known player or new character, the one ordered stream, the boot hold.
- [Ids in a session](#ids-in-a-session) — the lease and the stable gear ids.
- [Moving the party](#moving-the-party) — `LOAD_LEVEL` and its three branches, who may start a
  transition, the host's save load.
- [Saves](#saves) — the host owns them; what a peer has instead.
- [Host-authored rules](#host-authored-rules) — xrRazom's settings, the MCM overlay, difficulty, the clock.
- [Actor pstor and m_data](#actor-pstor-and-m_data) — which script-storage keys are the host's and which
  are the player's.
- [C++ and Lua](#c-and-lua) — who may call whom, by phase.
- [Cross-module invariants](#cross-module-invariants)
- [Log lines that prove it](#log-lines-that-prove-it)
- [Known gaps](#known-gaps)

## Roles

**The host runs the only authoritative simulation.** It is a listen server: its own a-life, its own
actor, and one `CXrrPeerAvatar` per connected peer. A peer runs a full single-player a-life of its
own, filled with the host's world ([world_sync_overview.md](world_sync_overview.md#the-model)). On a
peer every `CCustomMonster` and `CAI_Crow` is the host's, and its AI is cut in C++.

**Host loss ends the session.** There is no host migration. When the host quits or drops, each peer
gets `SESSION_RESET` or a lost connection, and `OnSessionLost` (`xrr_net_client.script`) returns it to
the menu. A peer cannot continue alone, because it has no save of its own (see [Saves](#saves)).

**Session predicates differ by side.** On `XrrNetManager` (`net/xrr_net_manager.h`):
- `is_session_active()` is true on a host, and on a peer while it is connected.
- `has_active_peers()` is true when there is someone to sync with.

In Lua, `XrrIsHosted()` is the host's predicate (true even with no peers yet) and `XrrIsConnected()` is
the peer's; neither is true in solo play. `XrrIsHosted()` is false through `on_game_start` on the
host's first world entry ([lua-script-env.md](../engine/lua-script-env.md#engine-lifecycle-points-seen-from-lua)).

## Connect: the HELLO checks

1. **Peer:** the GNS connection comes up. The link's poll thread sends `HELLO` (protocol version,
   message-table fingerprint, config fingerprint and per-file manifest, task-ltx crc, world
   fingerprint, the persisted LAN id, nickname, mod version).
2. **Host:** `xrr_on_hello_received` (`net/xrr_net_handshake.cpp`) handles it inline, at the pull, and
   runs the checks below in order. A failed check closes the connection with a reason string, which
   the peer's menu shows through `PendingError()`.
3. **Host:** on success it sends the MCM snapshot (`XrrMcmSync::send_snapshot`, see
   [the MCM overlay](#the-mcm-overlay)), then calls Lua `OnPlayerConnected`.

| Check | Reason string | Why |
|---|---|---|
| First byte = `XRR_PROTOCOL_VERSION` | `ui_xrr_version_mismatch` | The rest of `HELLO` is the other build's wire format, so nothing else is read first |
| Message-table fingerprint (`xrr_msg_table_fingerprint`) | `ui_xrr_version_mismatch` | The slots are numbered by row order in `net/xrr_msg_table.h`; a different table numbers them differently |
| Config fingerprint (`xrr_local_config_fingerprint`) | `ui_xrr_mods_mismatch` | A different mod set behaves differently. Waived by the host's `xrr_skip_mod_check`, which logs the session as unsupported |
| Task-ltx crc (`XrrPstorEssentials::sections_crc`) | `ui_xrr_mods_mismatch` | The task ltx is read outside `pSettings`, and it decides which pstor keys are the host's |
| World fingerprint (`xrr_local_spawn_fingerprint`): the all.spawn header, spawn overlays and level packs, `game.ltx`'s level rows | `ui_xrr_world_mismatch` | The peer builds its world from the host's rows at the host's ids; a different spawn graph cannot hold them |
| LAN id ≠ the host's own | `ui_xrr_duplicate_identity` | A cloned install copies `appdata\xrrazom_lan_id.bin`; accepted, it would hang on the connecting screen |
| LAN id not already connected | none: the `HELLO` is ignored, the connection stays | A repeated `HELLO` from a known peer is not a new player |
| Peer count < `xrr_max_players` | `ui_xrr_session_full` | `xrr_max_players` does not count the host |
| Nickname not taken, and not the host's | `ui_xrr_nickname_taken` | PeerDb keys a player's record by nickname |

**The config fingerprint is a CRC over the merged `pSettings`,** minus the per-install
`[string_table]` section, plus the load-time script rewrites. It is computed once, after engine init.

**A config mismatch names the files.** On a mismatch the host logs a diff and sends its manifest back
as `HELLO_MODS_DIFF`, lingering so the message flushes before the close. The peer handles that message
inline too and logs the same diff. The manifest comes from the ini loader's own record of each file it
opened (`CInifile::record_loaded_file`, `src/xrCore/Xr_ini.cpp`):
- On the wire, each entry is the config-relative lowercase path and the byte crc32 with `0x0D` dropped.
- `localization.ltx` is left out, since the display language is per install.
- When a side prints a diff line, it adds its own size, loaded path and the archive the file came from.
  A `DIFFERS` line shows both crcs.

The archive answers the usual objection ("I hashed that file and it is identical"): the player may
have hashed an MO2 folder copy the engine never loads. Design:
[xrr_config_manifest_exact.md](../designs/architecture/xrr_config_manifest_exact.md).

**The world check reads the all.spawn header raw.** `CALifeSpawnHeader::load` asserts on a version mismatch,
which is the very case being checked. If either side cannot read all.spawn, the check is skipped
and logged, not failed.

## Join

### Known player or new character

**Host: `OnPlayerConnected` (`xrr_net_server.script`) routes by PeerDb.** It asks
`XrrPlayers():HasPeerData(nick)`:
- **Known nickname:** `SendLoadLevel`, with the faction PeerDb holds. The destination is the player's
  saved position if it is on this level, else the host actor's (`lua_players_send_load_level`,
  `net/xrr_net_script.cpp`). The peer gets its stored character back.
- **New nickname:** `SendShowStart` with the game-mode flags (story mode, warfare) and the host's
  economy difficulty tier.

**Peer: `SHOW_START` opens the faction screen.** `handle_show_start` (`net/xrr_rpc_join.cpp`) keeps the
destination in C++ (`pending_join()`), writes the game-mode flags into `axr_main.config`, and opens the
faction screen ([C++ and Lua](#c-and-lua) explains how it reaches the menu). When the player confirms,
the screen sends `XrrPlayers():SendCharacterSelect(faction, money, items)` (`xrr_ui_peer_faction.script`).

**Host: `PEER_CHARACTER_SELECT` builds the character.** `handle_peer_character_select`
(`net/xrr_rpc_join.cpp`) writes the authoritative `PeerPlayerData` into PeerDb:
- faction (default `stalker`), money, `has_character = true`;
- every chosen item in the ruck, condition 1.0, unslotted;
- a firearm's magazine full: `ammo_elapsed = ammo_mag_size`;
- item keys from `0x10000` up. They sit above every u16 id, so the bundle serve mints a real id for
  each instead of colliding with one.

It then answers with the same `LOAD_LEVEL` a known player gets. So after character select there is one
join path.

**The peer never runs vanilla single-player setup.** `xrr_patch_client` stubs the new-game equipment
step. The host grants the starter items a mod adds there to the avatar (`fire_peer_new_character`,
`net/xrr_rpc_join.cpp`). The community comes from `xrr_callbacks.on_game_load` through
`XrrNet():PendingJoinFaction()`.

**A peer still on the faction screen is outside the world.** A host transition sends it no
`LOAD_LEVEL`, and a host save load keeps it connected (see [the host's save load](#the-hosts-save-load)).
Its character select is built against whatever world the host has when it arrives.

### One ordered stream

The host's `LOAD_LEVEL` sender, `xrr_level_send_load_level` → `xrr_level_send_world_create`
(`net/xrr_net_send_level.cpp`), writes one reliable stream to the peer. The order is the contract:

1. `LOAD_LEVEL`: the destination only (level, vertices, position, yaw) and the load kind.
2. The world cut (`WORLD_ROWS`), on boots that need one
   ([when a cut is made](world_sync_overview.md#a-join-end-to-end)). From here the peer is
   world-subscribed.
3. `WORLD_CREATE`: the first id lease, the host clock and time factor, faction, health, the peer's
   m_data blob, and its gear bundle from PeerDb (money, inventory, equipped sections, active slot,
   quickslots, lights).
4. The actor snapshot (`xrr_send_actor_snapshot`, `sync/xrr_join_sync.cpp`): info portions, NPC infos,
   the host's essential actor pstor, the peer's own pstor from PeerDb, then `PEER_PSTOR` `SNAPSHOT_END`.
   Stream order is precedence. The host's essentials overwrite those keys in the pstor the peer
   already has. The peer's own keys follow; they are a disjoint set.

Health is sent as stored, 0 included. 0 marks death, so a dead peer does not come back alive by
rejoining.

**Peer: the boot waits on the loading screen, never at the menu.** `handle_load_level` starts the boot.
The boot pulls the cut itself before `net_start1`, then holds in `CLevel::xrr_net_start_hold` until
`WORLD_CREATE` and the snapshot land ([the loading-screen pump](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps)).
A wait in the menu would crash: `CMainMenu::OnFrame` ticks `update()` before its `g_pGameLevel` guard.
An abort of the hold after the connect frees only the server half. Never call `net_Stop()` before the
client has connected: `remove_objects` reaches `GameID()` through the still-null client game.

**Peer: gear and m_data land at world creation, not at world ready.** `xrr_inject_peer_gear`
(`net/xrr_net_level_change.cpp`) applies them in the world step, before the inventory spawns, because
`actor_item_to_slot` fires for every slotted item as it spawns
([lua-script-env.md](../engine/lua-script-env.md#engine-lifecycle-points-seen-from-lua)). An empty set of
quickslots is skipped: a fresh character ships all-empty slots, which would wipe `actor.ltx`'s F1–F4
defaults (`xrr_rpc_join.cpp`).

**Peer: actor-scoped state waits for the first update.** The snapshot's messages are held until the
actor binder's first update and replayed then
([the actor-state hold](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps)). So actor
state rides the snapshot. The join bulk follows `CLIENT_READY`, too late for the first update.

**Peer → host: `CLIENT_READY`, then the join bulk.** `handle_client_ready` re-takes the peer's
recorded gear ids, grants a lease only if the peer has none (`WORLD_CREATE` normally carried it), and
runs `XrrPlayerManager::sync_join_all` (`player/xrr_player_manager.cpp`). Its two phases, the creature
bulk and `JOIN_BULK_COMPLETE` are in [a join, end to end](world_sync_overview.md#a-join-end-to-end).

## Ids in a session

The id model (one host generator, the claim, the lease, the wire sentinels) is in
[alife-objects-ids.md](../engine/alife-objects-ids.md#ids) and
[the claim](world_sync_objects.md#the-claim). What the session adds:

**The lease rides the join.** The first lease (`LEASE_INITIAL`, `core/xrr_id_space.h`) is in
`WORLD_CREATE`. Refills go `ID_LEASE_REFILL` → `ID_LEASE_GRANT`; the host reads the requester from the
connection, because a netid in a payload is only a claim.

**A peer's gear keeps its ids across rejoin, save load and transition.** PeerDb is the only record of
them. While the host's world lives, the host keeps those ids reserved in its generator, even while the
peer is away (`xrr_reserve_gear_ids_at_disconnect`, `sync/xrr_possession.cpp`), and re-takes them after
its own load (`xrr_reserve_gear_ids_after_load`). The bundle serves an item at its recorded id, and
re-keys it only when something else really owns that number.

**A first-select item has no id yet.** Its key is synthetic (from `0x10000`), and the serve mints the
real id.

## Moving the party

### `LOAD_LEVEL` and its three branches

Every host-directed move is a `LOAD_LEVEL`. Its role byte, `XrrLoadKind` (`net/xrr_net_rpc.h`), is
`XRR_LOAD_TRANSITION` or `XRR_LOAD_SAVE_LOAD_DETACH`. `handle_load_level` (`net/xrr_rpc_join.cpp`)
decides on `is_game_loaded()`, never `level.present()`, which is already true inside a boot:

| Peer is | Branch | What happens |
|---|---|---|
| Not in game yet | plain boot | `StartGame` from the menu; the stream above builds the world |
| In game, other level, `TRANSITION` | **cross-level reload** | A local vanilla `ChangeLevel` (`lua_change_level`): the engine's autosave and reload. No cut, no gear bundle; the peer keeps its own pstor. `WORLD_CREATE` and the snapshot still follow |
| In game, same level, or any `DETACH` | **fresh rejoin** | Engine `disconnect` only; `xrr_menu.script` `ConsumePendingAutoRejoin` → `StartGame`. The GNS link survives: no `end_session`, no new `HELLO`. A new-game boot, the world from the cut, gear rebuilt from PeerDb |

Why a same-level move is never a ChangeLevel is in
[gates around a transition](../engine/networking.md#gates-around-a-transition). A save load rebuilds
even across levels because a ChangeLevel keeps every id the peer ever minted, and those collide with
the gear ids of the host's freshly loaded world.

**In every peer boot the actor is placed before the level is set up.** `xrr_relocate_join_actor`
(`net/xrr_net_level_change.cpp`, called from `CALifeGraphRegistry::update`) seeds the actor onto the
`pending_join()` vertex before `setup_current_level`.

**Each branch drops the messages that preceded it** ([the `LOAD_LEVEL`
drop](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps)). A DETACH also drops the
held actor-state messages: they belong to the discarded timeline.

**A refused ChangeLevel rolls back.** If `lua_change_level` does not issue the change, the handler
clears the pending join and the await flags. Left armed, they would make the next changer contact
transition the peer alone, with `CLIENT_READY` suppressed.

**A fresh boot resets `game_statistics`' rank and reputation baselines to 0.** The first kill after a
rejoin would then pop "rank improved". `OnPeerProgressRestore` (`xrr_net_client.script`) re-baselines
with `check_for_rank_change(true)` and `check_for_reputation_change(true)`, after
`create_relations_tables()`.

**Persistence follows the branch.** Outside a cross-level reload, the peer's state comes from the host's
PeerDb, never from a peer save. A cross-level reload is the one path where the peer's autosave carries
state, so every peer-side spawn must be `flCanSave = FALSE`, or it comes back from that autosave and
duplicates the host's re-send ([saving](../engine/alife-objects-ids.md#saving)).

### Who starts a transition

**The host's own transition moves everyone.** `on_host_level_change` sends each peer with a character
a `LOAD_LEVEL`, with a landing spot beside the host
([gates around a transition](../engine/networking.md#gates-around-a-transition) has the order). It
records the peer's `last_level` and `last_pos` first, because `change_level()`'s autosave runs before
the peer reports from the new level. A cross-level move sends no cut, no gear and no m_data; health
still rides `WORLD_CREATE`.

**A peer's level changer asks the host.** A changer contact on the peer goes out as
`PEER_LEVEL_REQUEST`; it is dropped while the peer's own load-screen hold is up. The host
(`xrr_level_handle_peer_request`) injects `M_CHANGE_LEVEL` and runs its own transition, which moves the
whole party as above.

**Nothing moves while a peer is still loading.** The host's own transition and its save load are
refused until every peer is live ([gates around a transition](../engine/networking.md#gates-around-a-transition)).
A peer's `PEER_LEVEL_REQUEST` is refused the same way (`xrr_level_any_peer_in_flight`), and the
requester gets a screen message naming the peer it waits for.

### Routes

**A peer must know the host's opened routes, or its own UI refuses them.** "Unknown path"
(`st_route_unknown`) comes from vanilla `ui_sr_teleport`, which checks
`alife_storage_manager.get_state().opened_routes`, `txr_routes.scan_route(name)` or the `routes_<name>`
pstor var. That check runs locally on the peer, before any request reaches the host. So the routes
replicate (`sync/xrr_route_sync.*`, `xrr_patch_routes.script`):
- `JOIN_ROUTES` in Phase B carries the `opened_routes` flag and the discovered pairs;
- `ROUTE_OPENED` relays each newly opened pair any to any; `xrr_patch_routes` wraps
  `txr_routes.open_route` to send it.

Two details:
- A route's PDA spot is added by `se_restrictor:on_register` at the peer's game load, before the flag
  arrives. So a bulk with `opened_routes` set also opens every connected route locally; the topology is
  static on both machines.
- The apply path calls the saved original `open_route`, never the wrapper, so an applied route never
  re-announces.

### The host's save load

`xrr_on_host_save_load` → `xrr_level_on_host_save_load` (`net/xrr_net_level_change.cpp`) runs on
every host load:
1. It arms the host menu block (`xrr_arm_host_menu_block`). See below.
2. It reads PeerDb from the save's sidecar.
3. For each peer: a peer in the sidecar gets a `DETACH` `LOAD_LEVEL`, at its saved position if that was
   on the loaded level, else at the host's. A peer not in the sidecar gets `SESSION_RESET`, unless it
   is still on the faction screen, which is kept.
4. It clears every peer's ready and world flags: each gets a fresh cut once the save is loaded.
5. After the host's own a-life load, `xrr_level_flush_save_load_notify` sends each peer's
   `WORLD_CREATE`. It waits until then because the bundle's ids must come from the loaded world's
   generator.

With no peers connected it still reloads PeerDb from the sidecar. Otherwise the next joiner would be
routed by the discarded world's records.

**The host menu stays shut during the load.** `CMainMenu::Activate(true)` returns while
`xrr_host_menu_blocked()` holds (`MainMenu.cpp`): from the arm until `game_loaded`, at most 30 s.
A menu opened mid-load is built on the Lua VM the load replaces, and rides into the loaded game with
freed state. Two openers reach that window: a dead host pressing Space, and the game-over tutorial's
on-stop, which runs `main_menu on`. Vanilla never meets them, because in single player the menu
pauses the game; co-op does not pause. Do not null-check the dialog in `MainMenu.cpp`: that hides the
crash and keeps the frozen state. The test: in a session, let the host die, then load while
"game over" shows. Expect a clean load and a working `disconnect`.

## Saves

**The host owns saves.** A peer makes no saves of its own:
- F5, F9 and "Load Last Save" on a peer go to the host as `PEER_QUICKSAVE_REQUEST` (from
  `CCC_ALifeSave`, `console_commands.cpp`) and `PEER_LOAD_LAST_SAVE_REQUEST`.
- The host accepts them only when its `xrr_allow_peer_save_load` is on and its cooldown has passed
  (`check_peer_save_load_allowed`, `net/xrr_net_rpc.cpp`).
- After a save, `HOST_GAME_SAVED` shows the native "Game saved" message on every peer.

**A peer's autosave is a transport artifact.** The engine writes one at each cross-level ChangeLevel,
and the next reload reads it. No supported flow loads a peer save standalone, so do not design peer
state around one: "a peer save loaded in single player would misbehave" is no reason to change code.

**Per-player state lives in the host's PeerDb.** `XrrPeerDb` (`player/xrr_peer_db.*`) holds each
player's record: faction, money, position, vitals, inventory with ids, equipment, quickslots,
relations, PDA statistics, pstor and m_data keys. The host writes it beside each save as a versioned
`.xrr_peers` sidecar. Engine-local actor state that has no PeerDb field survives a cross-level reload,
never a disconnect.

**Avatars never enter a save.** `CSE_ALifeCreatureActor::can_save()` defers to `flCanSave` instead of
vanilla's hard `true` (engine edit, `src/xrServerEntities/xrServer_Objects_ALife_Monsters.h`), so the
host's save holds no peer avatar; PeerDb is the player's record.

## Host-authored rules

### xrRazom's own settings

**xrRazom's options are engine console variables.** `core/xrr_settings.h` owns them, and
`console_commands.cpp` registers them. They persist in `user.ltx`, which `execUserScript` replays
before the device, the menu or the Lua VM exist. The Options → xrRazom pages
(`modxml_xrr_options.script`) read them with `get_console_cmd` and write them with
`exec_console_cmd` + `cfg_save`. Rules:
- A bool option must be a mask command (`CCC_XrrMask` over `g_xrr_flags`). The options UI sends the
  literal `"on"` / `"off"`, and an integer command would `atoi` that to 0.
- Anything that persists is ordered against `execUserScript`, not against gameplay. A `cfg_save` before
  `user.ltx` loads writes every other console variable at its compiled default, and wipes the player's
  video, sound and control settings.
- A setting that governs the session is read where the host decides: `xrr_allow_peer_save_load`,
  `xrr_max_players` and `xrr_skip_mod_check` are checked on the host, against the host's value.

Rationale: [xrr_host_authored_settings.md](../designs/session/xrr_host_authored_settings.md) (the
taxonomy) and [xrr_settings_migration_from_mcm.md](../designs/session/xrr_settings_migration_from_mcm.md).

### The MCM overlay

**The host authors the MCM values of the mods it declares.** The config fingerprint does not cover MCM
state, and with hundreds of mods any two machines can disagree invisibly. So:
1. **Host:** `xrr_mcm_authority.script` declares prefixes `"host"` or `"local"`, by longest prefix on
   whole path components (`declare("drx_da", "host")`, then `declare("drx_da/debug_mode", "local")`).
   An undeclared key stays local. Keybinds and options that run a console command are never authored.
2. **Host → peer:** `MCM_AUTHORITY` (`sync/xrr_mcm_sync.*`): a snapshot right after `HELLO` is
   accepted, then deltas and removes. It is a join-flow message, so the snapshot dispatches at the
   menu, before the join's Lua VM exists.
3. **Peer:** the overlay map lives in C++. `modxml_xrr_mcm_authority.script` wraps the
   `axr_main.config` instance's `r_value` / `w_value` at dxml gather, above the per-instance read cache.
   A read of an authored key answers with the host's value; a write to one is dropped. So mods that
   read their settings at module load already see the host's values.

Traps:
- The overlay never calls `exec_console_cmd`. `cfg_save` runs on every options Apply and at clean exit,
  so a written value would persist into the peer's own `user.ltx`.
- Deltas go out with `send_rpc_all_incl_joining`: the ready filter would drop exactly the mid-join peer
  they are for. The peer fires mod callbacks for a delta only once its world is loaded.
- A momentary trigger that a mod resets with `ui_mcm.set` must be `"local"`. Authored, the reset dies at
  the peer's write gate and the trigger fires forever (`drx_da/delete_dynamic_anomalies`).
- The host's setters compare before marking dirty. `on_game_start` re-collects the whole authored set
  on every level load, and the compare keeps unchanged values off the wire.

Design: [xrr_mcm_host_authority.md](../designs/session/xrr_mcm_host_authority.md).

### The read-only lock

**A peer sees host-owned panels with the host's values, locked.** `xrr_ui_option_lock.script` wraps
`Reset_opt` for both `ui_options.UIOptions` and `ui_mcm.UI_MCM`:
1. it injects a notice entry at the top of the panel;
2. it strips the panel's presets for that render, since a preset click fills `opt_temp` for the whole
   panel;
3. it disables every control in the panel's registries (`_Track`, `_Check`, `_List`, `_Input`,
   `_Radio`). A disabled control never fills `opt_temp`, so Apply and Default do nothing.

MCM's `Register_Check` keeps no handle on its checkbox and never fills `_Check`, so the lock captures
each checkbox from the `Register` call it makes.

### Difficulty

**Gameplay and economy difficulty are session rules.** `xrr_patch_difficulty.script`:
- the host re-pushes its factors on any change (debounced to one send), and `JOIN_DIFFICULTY` carries
  them in Phase B;
- on a peer the setters drop local writes, and `OnJoinDifficulty` (`xrr_net_client.script`) applies the
  host's values through `set_game_factor_from_host` / `set_eco_factor_from_host`, the bypass;
- the peer's difficulty panels use the lock above.

Every options-menu edit goes through `game_difficulties`' two setters, except the trader-condition
slider, which is why the patch also marks dirty in `on_option_change`. `ui_mm_faction_select` writes
`state.diff_game` / `diff_eco` directly, so a new game's own init bypasses the gate.

### The world clock

**The world clock is host-owned.** On a peer, `xrr_time_advance_blocked` (`net/xrr_time_authority.cpp`)
refuses every local `change_game_time`. An action that legitimately costs time arms the next jump first
(`XrrWorld():ArmTimeForward`): the blocked jump is then forwarded to the host as
`TIME_ADVANCE_REQUEST`, and the host's `TIME_SYNC` brings it back to everyone. Fast travel works this
way (`xrr_patch_fasttravel.script`): a group action that needs a gathered party, with the time cost
charged once, on the host. The clock rules underneath are in
[the world clock](../engine/networking.md#the-world-clock).

## Actor pstor and m_data

The actor's pstor (`save_var(db.actor, …)`) and m_data are two script-storage channels. Each key is
either the host's or the player's.

**Host → peer is an allowlist** (`sync/xrr_pstor_essentials.*`). The host's value replicates only for:
- task-id keys and their `_fetch` / `_fetch_count` derivatives, which merge field by field instead of
  overwriting;
- keys ending in `_target_id`;
- audited story literals;
- the `drx_sl_*` (storyline cursor) and `drx_df_*_relations` (faction matrix) families.

The allowlist must answer the same on both machines; its one input is the task ltx, which `HELLO`
checks.

**Every other pstor key is the player's.** A peer's own values stand. The peer reports changed keys
every 5 s (`sync/xrr_peer_pstor.cpp`), and flushes on a clean leave and at a transition start. The host
keeps them in PeerDb (`PEER_PSTOR`, with key, value, count and total caps) and restores them in the
actor snapshot.

**m_data keys are the player's only if the manifest lists them.** `xrr_peer_mdata.script`'s `manifest`
names the top-level m_data keys that belong to the peer. PeerDb keeps them per key, `WORLD_CREATE`
carries them as one blob, and `save_state` / `load_state` fire around them at session boundaries. A
key absent from the manifest stays empty on the peer every session. Never list a key that another channel replicates
live: the blob applies last and would overwrite it.

**The `xrr_local_` prefix does nothing for the actor pstor.** A host key outside the allowlist never
goes down, whatever its name, and a peer's own `xrr_local_` key goes into PeerDb like any other (the
capture in `sync/xrr_peer_pstor.cpp` has no prefix filter). The prefix only filters the NPC pstor
snapshot that rides `NPC_LOCK_RESULT` (`pstor_strip_key`, `sync/xrr_pstor_serialize.cpp`).

**Trap: a mod baseline outside the manifest fabricates a delta.** A mod that keeps a `last_seen_X`
baseline in m_data, while xrRazom restores X through its own channel, sees X jump from 0 on every join.
Example: community goodwill restored through `RELATION_SYNC` against a 0 `tb_relations` baseline reads
as +250, "reputation earned", and spawns a reward package. `tb_relations` is deliberately not in the
manifest; do not "fix" it by persisting it.

Nested Lua tables cross the wire through `pstor_write_value` / `pstor_read_value`
(`sync/xrr_pstor_serialize.*`), depth-capped. Reuse it rather than writing a new table encoder. Design:
[xrr_actor_pstor_ownership.md](../designs/session/xrr_actor_pstor_ownership.md).
`docs/gamma/PEER_PERSISTENCE.md` predates this model; only its per-mod classifications still hold.

## C++ and Lua

What C++ may call depends on which Lua VM exists. The export rule (a C++-called function must be
`_G.<name>`) is in [lua-script-env.md](../engine/lua-script-env.md#modules-namespaces-and-globals).

| Phase | Lua VM | How C++ reaches Lua |
|---|---|---|
| Main menu | the menu VM; `xrr_net_client.script` may not be loaded | Mostly not at all: `xrr_menu.script`'s `Update` polls `ConsumeShowConnecting`, `PendingError`, `ConsumePendingAutoRejoin`. Two exceptions walk `xrr_menu.INSTANCE` directly: `SHOW_START` calls its `ShowFactionUI` (`try_show_faction_ui`), and a pre-game `LOAD_LEVEL` calls its `StartGame` (`try_start_game`) |
| Loading screen | none yet, then the join's new VM | Not at all. The cut await is pure C++; the boot hold's handlers keep state in C++ and gate any Lua call on `is_game_loaded()` |
| In game | the game VM | `xrr_lua_call_safe(L, "OnFoo", n)` on a `_G` export of `xrr_net_client.script` (peer) or `xrr_net_server.script` (host) |

**State that must survive the VM restart lives in C++.** The join destination is `pending_join()` on
`XrrNetManager`, not a Lua global; the MCM overlay map and PeerDb are C++ too.

**A DLL → Lua → DLL round trip is a loop.** If a Lua handler's only work is to call back into C++, the
logic belongs in C++.

## Cross-module invariants

Each of these is easy to break from a module that does not own it:
- **One ordered reliable stream.** Join order, the cut before `WORLD_CREATE`, and the snapshot
  precedence all rely on send order being apply order
  ([world_sync_overview.md](world_sync_overview.md#rules-every-path-follows)).
- **Join-flow or wait.** A message without `jf=1` in `net/xrr_msg_table.h` waits silently until the
  world is live ([networking.md](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps)).
- **Actor state rides the snapshot, never the join bulk.** The bulk follows `CLIENT_READY`, too late
  for the peer's first update.
- **The dispatch gate is `_G.GameLoaded` ↔ `XrrNet():SetGameLoaded(true)`,** flipped in `xrr_callbacks`'
  `actor_on_first_update` after the actor binder's first update.
- **Info-portion deltas relay any to any.** Engine hooks in `inventory_owner_info.cpp` send them; the
  host re-relays to everyone but the originator (`route_any_to_any`). A remote one applies inside
  `InfoPortionApplyScope` (`net/xrr_rpc_join.cpp`), so it does not echo. Names that
  `xrr::infofilter::is_local` matches (fed by `BlockInfoPortion`) never leave the machine.
- **Host ids, always.** No id translation exists anywhere; a refused claim leaves an object absent.
- **Never end the session from a handler;** request it
  ([networking.md](../engine/networking.md#the-inbound-queue-and-the-dispatch-pumps)).

## Log lines that prove it

Every line contains `[xrRazom]`; warnings start `![xrRazom]` or `! [xrRazom]`. `…` stands for fields
left out.

| Line | Machine | Proves |
|---|---|---|
| `HELLO accepted: peer_id=… nick=…` / `HELLO rejected: …` | host | The handshake verdict and which check failed |
| `cfg-diff: DIFFERS …` | both | The files behind a config mismatch |
| `mcm authority: snapshot N keys → peer …` | host | The overlay went out before `OnPlayerConnected` |
| `PEER_CHARACTER_SELECT: nick=… faction=… money=… items=N -> LOAD_LEVEL` | host | A new character was built |
| `Sent WORLD_CREATE + actor snapshot to peer …` | host | The stream's tail left; when a bundle rode it, the next line lists the equipment |
| `LOAD_LEVEL \| target=… kind=…` | peer | The move arrived, and its kind |
| `LOAD_LEVEL \| same-level reload — disconnect + fresh rejoin` (or `save load (cross-level)`) | peer | The fresh-rejoin branch ran |
| `LOAD_LEVEL \| cross-level transition — load-screen hold armed` | peer | The ChangeLevel branch ran |
| `LOAD_LEVEL \| ChangeLevel not issued — transition gates rolled back` | peer | A refused ChangeLevel |
| `on_host_save_load: detach LOAD_LEVEL sent to '…'` / `SESSION_RESET (no data) sent to '…'` | host | How each peer was treated at a host load |
| `… blocked — waiting for '…' to finish loading` | host | The loading-peer barrier held |
| `[possess] gear ids re-taken at disconnect` / `after load` | host | Gear ids stayed reserved |
| `[idspace] lease grant: id N already taken locally — dropped` | peer | A lease id collided; about the lease |
| `[idspace] gear restore: id=… sec=… taken locally — minting identity-less` | peer | The one caller still allowed to mint without the host's id |

The last two lines are easy to confuse; check which one a count counts.

An empty `armor=` in the host's equipment capture is not a strip bug when the player keeps the armour
in the ruck: `Take` auto-slots an item, and the restore's un-slot step undoes that on purpose.

## Known gaps

- **Character select is a first cut.** Items all go to the ruck (no armour or weapon auto-equip),
  condition is 1.0 where vanilla's new-game equipment rolls 75–85 %, `profile_name` is not set, and
  warfare still rides `SHOW_START`'s config write.
- **A peer that submits its character seconds before a host save load is kicked.** It has
  `has_character` set but is in no sidecar yet.
- **The boot hold's open cases** (its abort path, a snapshot into a world that then ChangeLevels,
  `load_state` without harvest, the unrun gates) are in
  [xrr_actor_state_before_first_update.md §7](../designs/session/xrr_actor_state_before_first_update.md#7-residuals-and-follow-ups).
- **A locked difficulty check or list control still toggles visually on a peer.** Nothing persists:
  its functor goes through the gated setters. Accepted.
- **`register_player_dummy` is not idempotent** on rejoin or respawn.
- **A peer's `sr_teleport` cross-level route may not be caught as a group level change.** Vanilla
  `ui_sr_teleport` moves the actor with `set_actor_position`, which does not reliably reach the
  `change_level` interception that sends `PEER_LEVEL_REQUEST`. Unverified: `xrr_patch_common` now
  sends a transition-pending notice at the Yes click for map-edge routes, which may cover it.
- **Bare `open_route(...)` calls inside `txr_routes` may bypass the route wrapper** (the guide-purchase
  `open_route_and_money_*` paths). External callers and the `opened_routes` flag are covered.
- **Immersive Travel (`ka_travel.script`) is not wrapped.** It teleports by dialog with a cross-level
  `ChangeLevel`, outside the fast-travel patch.
- **The writer that stomps a queued `NET_Packet`'s count was never found.** `NET_Event::import` drops
  such a packet and logs it ([networking.md](../engine/networking.md#containers-packets-and-init-traps));
  that line is the hook if it recurs.
- **The config diff's own gaps** (comment-only differences, the unrun gates) are in
  [xrr_config_manifest_exact.md](../designs/architecture/xrr_config_manifest_exact.md#not-covered).
