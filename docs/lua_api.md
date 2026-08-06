# xrRazom Lua API

Everything Lua-callable that xrRazom exports, as registered in
`src/xrGame/xrRazom/net/xrr_net_script.cpp` (`XrrNetManager::script_register`).

Five global accessor functions return five singleton objects:

| Accessor | Lua class | Domain |
| --- | --- | --- |
| `XrrNet()` | `XrrNetType` | session, connection, config, global toggles |
| `XrrPlayers()` | `XrrPlayersType` | peer avatars, party list, peer→peer actions |
| `XrrMirrors()` | `XrrMirrorsType` | mirror-NPC membership tests |
| `XrrAlife()` | `XrrAlifeType` | entity lifecycle, tasks, quests, stats, PDA |
| `XrrWorld()` | `XrrWorldType` | world-state sync RPCs |

Plus five free functions registered in the global namespace (bottom of this doc).

**The accessors never return nil**, in single-player too — they are registered
at script-engine export time and the manager is lazily constructed on first
call. What *is* session-dependent is behaviour: nearly every `Send*` /
`Broadcast*` / `Report*` method self-gates and silently no-ops when there is
no session, or when called from the wrong side (host-only sends no-op on a
peer and vice versa).

You will still see `if XrrNet and XrrNet() then` in xrRazom's own scripts.
That guards the *global* being absent — i.e. the scripts running under a stock
exe without xrRazom compiled in. Copy the idiom if your mod must also work
without xrRazom; the inner `XrrNet()` check is belt-and-braces.

## Conventions used throughout

- **netid** — a peer's Steam64 identity. Always passed and returned as a
  **decimal string**, never a number: `lua_Number` is a double and truncates
  a real Steam64 (~57 bits) at the 53-bit mantissa boundary, silently
  corrupting the low bits. Any parameter named `netid` below is a string.
- **local id** — an engine object id (`obj:id()`), `u16`.
- **host id / server id** — an alife server-object id (`se_obj.id`).
  Since the shared-id-space work, a mirrored NPC/item wears the *same* id on
  every machine, so "host id" and "local id" usually coincide; the exceptions
  are called out per method.
- **conn** — a raw `HSteamNetConnection` handle (`u32`) identifying one peer's
  connection. Handed to Lua by inbound host-side handlers (e.g.
  `OnQuestAccept`) and passed straight back to the matching `*Response` /
  `Send*` call. Not interchangeable with a netid.
- **blob** — an opaque serialized string produced and consumed by matching
  Lua code on both sides. `blob_len` must be the byte length (blobs may
  contain embedded zeros — do not rely on `#blob`).
- "**Host**" = the machine that started the session. "**Peer**" = a client.
  Host is also a player; it is not a dedicated server.

Convenience predicates defined in `xrr_core.script` (not in this file, but
what most patch scripts actually call):

```lua
XrrIsConnected()  -- peer-only: this machine is a connected client
XrrIsHosted()     -- this machine is hosting (host-with-peers gate)
XrrIsHost()       -- host, or solo
XrrIsClient()     -- not XrrIsHost()
```

---

## `XrrNet()` — session / connection

### Session state

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `IsHost()` | — | `bool` | True on the hosting process. Also true solo. |
| `IsListening()` | — | `bool` | Host socket is open — i.e. a session is actually up. |
| `IsConnected()` | — | `bool` | Peer-side: client connection is established. |
| `IsJoinComplete()` | — | `bool` | Peer join finished Phase A. Short-circuits to `true` on host / solo. |
| `IsSteamMode()` | — | `bool` | Steam SDK transport came up (overlay/friends P2P available), as opposed to standalone GNS/LAN. |
| `GetMySNETID()` | — | `string` | This machine's own netid (decimal string). |
| `GetNickName()` | — | `string` | Local player name. |
| `SetNickName(name)` | `string` | — | Menu-time only. Mid-session use `RequestNameChange`. |
| `RequestNameChange(name)` | `string` | — | Mid-session rename. Host validates + applies locally; peer sends a request. Result arrives as the `OnNameChanged` / `OnNameRejected` Lua callbacks. Use this instead of `SetNickName` while a session is live — raw `SetNickName` orphans the host-side `peer_db` entry, which is keyed on the nickname. |
| `PendingJoinFaction()` | — | `string` | Faction the host assigned this peer at join; `""` if none pending. |
| `HostEcoTier()` | — | `number` (u8) | Economy tier the host announced in `SHOW_START`. |

### Starting / ending a session

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `SetHostAutoConfig(enabled, want_steam, port)` | `bool, bool, number` (u16) | — | The **current** way to host. Mirrors the MCM options into C++; the engine tick fires the actual host-start once the level is ready. `want_steam` is intent — falls back to LAN when Steam isn't running. |
| `StartHost(virtual_port)` | `number` (u16, default 0) | — | Direct Steam-P2P host start. Superseded by `SetHostAutoConfig`. |
| `StartHostLAN(port)` | `number` (u16, default 27015) | — | Direct LAN host start. Superseded by `SetHostAutoConfig`. |
| `StartHostAuto(port, want_steam)` | `number, bool` | `number` (mode) | Immediate version of what `SetHostAutoConfig` schedules. Superseded. |
| `Connect(input)` | `string` | — | Join. `input` is either a Steam64 id or `"IP:PORT"` / `"IP/port=PORT"`. May throw — the menu wraps it in `pcall`. Check `IsConnected()` afterwards; a connect in flight raises the `ConsumeShowConnecting` edge. |
| `EndSession()` | — | — | Tear the session down. |
| `Update()` | — | — | Drives one manager tick. **Only for menu contexts** where the normal in-game update loop isn't running (`ui_main_menu`, the peer-faction dialog). Do not call from gameplay code. |
| `SetGameLoaded(loaded)` | `bool` | — | Tell the manager the level is live. Drives the deferred auto-host and the join gate. |
| `ConsumePendingAutoRejoin()` | — | `bool` | Read-and-clear edge: a rejoin was requested. |
| `ConsumeShowConnecting()` | — | `bool` | Read-and-clear edge: raise the "Connecting…" dialog. |
| `SetPendingError(msg)` | `string` | — | Post an error for the menu watchdog to display. |
| `PendingError()` | — | `string` | Current pending error (`""` if none). May be a string-table token — translate it. |
| `ClearPendingError()` | — | — | |

### Settings pushed from MCM

All of these are one-way pushes from Lua into a C++-cached value. They are
read on the main thread at the point of use, which is why they must be
pushed from Lua rather than read out of Lua by C++.

| Method | Args | Notes |
| --- | --- | --- |
| `SetMaxPlayers(n)` | `number` | |
| `SetFriendFire(enabled)` | `bool` | |
| `SetDrawPlayerMarks(marks, names)` | `bool, bool` | Minimap player marks. |
| `SetShowNames(on)` | `bool` | Nameplate rendering. |
| `SetShowNetHealth(on)` | `bool` | Hides the on-screen connection-health warning only; stall detection and log dumps stay active. |
| `SetTagDuration(sec)` | `number` | Ping-tag lifetime in seconds; `0` = until replaced. |
| `SetChatSound(on)` | `bool` | Inbound-chat notification sound. |
| `SetNewsBroadcast(enabled)` | `bool` | Whether local news items are broadcast to the party. |
| `SetTeleportRadius(m)` | `number` (float) | Radius around a teleporting player within which others are dragged along. |
| `ResyncDifficulty()` | — | Re-push game difficulty to peers. |

### Teleport

| Method | Args | Notes |
| --- | --- | --- |
| `SendTeleportAll(dx, dy, dz, heading, ox, oy, oz, gvid)` | 7×`float`, `int` | Host: teleport everyone. `dest` = `(dx,dy,dz)`, `origin` = `(ox,oy,oz)` (used with `SetTeleportRadius` to pick who comes along), `gvid` = destination game-vertex id. **Pass `heading >= 9.0e9` to mean "no look direction"** — the sentinel keeps the luabind arity at the proven 9. |
| `SendTeleportRequest(...)` | same | Peer: ask the host to run the same teleport. |

The local actor is never moved by these calls directly — it moves when the
`OnTeleportApply` callback fires.

### Cross-machine text (i18n)

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `PackI18nText(text)` | `string` | `string` | Host-side: decompile a *just-composed* string into locale-portable parts and hex-encode it with an `XRRI18N1:` marker. Call immediately after vanilla composed the string, while the translation journal is still fresh. |
| `UnpackI18nText(blob)` | `string` | `string` | Peer-side: rebuild in the local locale. **Anything without the marker passes through unchanged**, so it is safe to run over plain strings. |

Use this for any Lua-owned channel that ships composed player-facing text
(e.g. the task-offer preview table inside the quest-list blob), otherwise a
Russian peer reads the host's English.

### Cross-machine event reporting

These are "I did X locally, replicate it" one-shots. None of them need a
reflexive guard on the caller side — the inbound apply path calls the saved
vanilla original, never the wrapper that calls these.

| Method | Args | Notes |
| --- | --- | --- |
| `SendAchievementEarned(name)` | `string` | Call from `actor_on_achievement_earned` after vanilla applied its own rewards. |
| `IsApplyingRemoteAchievement()` | — → `bool` | True inside the remote-apply scope. Guard your own achievement hooks with this to avoid re-broadcasting. |
| `IsApplyingRemoteInfo()` | — → `bool` | True while a *synced* info portion is being applied to the local actor. Lets `actor_on_info_callback` distinguish an info this client originated (local dialog/action) from one received over the wire — used to attribute restrictor-given quest items to the player who actually triggered them. |
| `SendRouteOpened(map1, map2)` | `string, string` | Route discovery — call after the route was applied locally. |
| `SendEncyclopediaUnlocked(section)` | `string` | Call after the vanilla `unlock_note`/`unlock_article` original returned true. |
| `SetLocalStatsBlob(blob)` | `string` | Publish this machine's serialized stats for the party. |
| `SetLocalConditionBlob(blob)` | `string` | Publish this machine's serialized actor-condition state. |

### Extension hooks

| Method | Args | Notes |
| --- | --- | --- |
| `BlockInfoPortion(name)` | `string` | **Mod extension point.** Adds `name` to the info-portion send filter, so giving/disabling it locally is *not* replicated to other players. Use for infos that are per-player state masquerading as world state (personal UI flags, per-actor gates). xrRazom's own blocked names live in a built-in table in `xrr_info_filter.cpp` — this API exists for mods to extend that list. |
| `SetClientCreateGate(armed)` | `bool` | Peer-side alife-spawn gate. While armed, `alife():create(...)` from Lua is blocked on peers (peer-minted ids collide with the host's id space). Arm it around code you know must not spawn locally. |
| `SetClientCreateBypass(allow)` | `bool` | Temporarily permits creation while the gate is armed. Pair the two; leaving bypass on defeats the gate. |

---

## `XrrPlayers()` — peer avatars & party

### Identity / party list

Party-list indices are **1-based**, `1 .. GetPeerCount()`. On a peer the list
includes the host's avatar; on the host it is guests only. Index order is not
stable across rebuilds (the backing set is unordered) — treat it as valid
only for the duration of one UI build, and key persistent state on netid.

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `GetPeerCount()` | — | `number` | Number of peer avatars currently registered. |
| `GetPeerNetidAt(idx)` | `number` | `string` | Netid at index; `""` if out of range. |
| `GetPeerLocalIdAt(idx)` | `number` | `number` | The peer's client id; `0` if unresolved. |
| `GetPeerNicknameAt(idx)` | `number` | `string` | Read from the live avatar entity, so it works symmetrically on host and peer (a `peer_db` lookup would return empty on peers). |
| `GetPeerHealthAt(idx)` | `number` | `number` | 0.0–1.0; `0` if dead or unresolved. |
| `GetPeerOutfitAt(idx)` | `number` | `string` | Equipped outfit section; `""` when unknown (fall back to the faction portrait). |
| `GetPeerFactionAt(idx)` | `number` | `string` | Bare community for the faction marker. Host reads its authoritative `peer_db`; peers read the disguise-mirror community, keyed by netid so it survives the avatar going offline during a level transition. |
| `IsPeerHostAt(idx)` | `number` | `bool` | This entry is the session host (leader-star marker). Always `false` on the host itself. |
| `IsPeerWoundedAt(idx)` | `number` | `bool` | "Needs rescue" marker. |
| `GetPeerFaction(nickname)` | `string` | `string` | Host-only: true faction from `peer_db`, keyed by nickname. `""` off the host. |
| `HasPeerData(nickname)` | `string` | `bool` | Host-only: a `peer_db` record exists for this nickname. |
| `GetPeerLocalIdByConn(conn)` | `number` | `number` | Host-side: resolve an inbound handler's `conn` to the acting peer's avatar id. `0` if unresolved. Use this in host-side dialog-delegation handlers so relation changes aim at the *acting* peer rather than the host actor. |
| `PlayerDummyPeerNetid(host_id)` | `number` | `string` | Avatar entity id → owning peer's netid. |
| `IsPlayerDummy(local_id)` | `number` | `bool` | Is this object a peer avatar? **Pass `obj:id()`** — this is a local id, not a host id. |
| `AnyPeerBeyond(radius)` | `number` (float) | `bool` | Any peer avatar farther than `radius` from the local actor. Used to gate actions that require the party to be together. |

### Peer vars — persistent per-peer key→value store

Small mod-specific state that must survive a peer's rejoin and the host's
save/load. On a connected **peer**, `SetPeerVar` writes a local mirror and
reports to the host, which persists the pair in `peer_db` (sidecar v11, per
nickname) and hands every stored var back at the next proxy spawn — so the
value is already readable when the rejoined peer's Lua polls it. Values are
opaque strings; each consumer owns its key and payload format (first user:
`"arena_deposit"`, the arena gear-box deposit record as a CSV of item ids).
There is no change callback — poll `GetPeerVar` where the value is consumed.
On the **host**, `Set/GetPeerVar` (own vars) is a session-local scratch only
(the host's own persistent state belongs in the actor pstor, which rides the
savegame) — but the `…Of(nickname, …)` pair below is the host-side seam over
every peer's persisted store, for mod logic that must read or stamp per-peer
state from the host. Limits: key ≤ 64 chars, value ≤ 4096, 32 vars per peer.

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `SetPeerVar(key, value)` | `string, string` | — | Own vars. Empty `value` deletes the var. Oversized writes are refused with a log line. |
| `GetPeerVar(key)` | `string` | `string` | Own vars, local mirror; `""` when unset. |
| `SetPeerVarOf(nickname, key, value)` | `3×string` | `bool` | **Host-only** modder seam over ANY peer's stored vars, keyed by nickname like `GetPeerFaction`. Persists in the sidecar; a write to a *connected* peer is pushed to its mirror immediately, a disconnected one receives it at its next spawn. Last writer wins (the owning peer's own `SetPeerVar` and this seam share one store — pick distinct keys per consumer). `false` on bad args / unknown nickname / var cap. |
| `GetPeerVarOf(nickname, key)` | `2×string` | `string` | **Host-only** read of any peer's stored var; `""` when unset, off-host, or unknown nickname. |

Related: the **actor pstor is synced host→peer** (JOIN_ACTOR_PSTOR + live
refresh), so a peer's `load_var(db.actor, …)` reads a copy of the HOST's
value — never use it for per-machine state on a peer; that's what peer vars
are for. Host-side per-machine pstor keys should use the **`xrr_local_`**
prefix, which the pstor sync strips (machine-local namespace, e.g.
`xrr_local_arena_deposit`).

### Avatar lifecycle (internal)

| Method | Args | Notes |
| --- | --- | --- |
| `SpawnPeerProxy(netid, nickname, visual, faction, weapon_section, active_slot, x, y, z, lvid, gvid)` | `string, string, string, string, string, number(u8), 3×float, number, number` | Host-side spawn of a peer's avatar. Driven by the join flow — you should not need this. |
| `ReleasePeerProxy(netid)` | `string` | Teardown counterpart. Driven from C++ on disconnect. |
| `EmitJoinSyncTo(netid)` | `string` | Host: re-send the Phase-A join snapshot bundle to one peer. |
| `SendLoadLevel(netid, level, lvid, gvid, x, y, z, faction)` | `string, string, 2×number, 3×float, string` | Host: send a returning peer into a level. Overrides the position from the peer's saved `peer_db` position when it is on the same level and resolves to a valid vertex. |
| `SendShowStart(netid, level, lvid, gvid, x, y, z, game_mode_flags, eco_tier)` | `string, string, 2×number, 3×float, 2×number(u8)` | Host: send a *new* peer its start location + session rules. |
| `SendCharacterSelect(faction, money, items_str)` | `string, number, string` | Peer → host: submit the new-game menu's faction + loadout. `items_str` is `"section:count,section:count,…"`, already ammo-expanded by the menu. Host builds the authoritative record and replies with `LOAD_LEVEL`. |

### Peer → peer actions

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `SendGiveItem(target_netid, item_id)` | `string, number` | — | Hand one item to another player. |
| `SendMoneyTransfer(target_netid, amount)` | `string, number` | `number` | Clamps to the local actor's balance, deducts and sends in one step. Returns the amount **actually** sent — `0` means refused (broke, bad target, no session). Pre-clamp to `db.actor:money()` in Lua so the value fits `u32`. |
| `SendChat(text)` | `string` | — | Co-op text chat. C++ owns the echo, transmission and overlay — there is no inbound Lua callback to write. |
| `SetChatInputOpen(open)` | `bool` | — | Tell C++ the chat input box is focused (suppresses game input binds). |

### Save / transition coordination

| Method | Args | Notes |
| --- | --- | --- |
| `SendPeerQuicksaveRequest()` | — | Peer asks the host to quicksave (saves are host-authoritative). |
| `SendPeerLoadLastSaveRequest()` | — | Peer asks the host to load its last save. |
| `SendTransitionPending()` | — | Call at the moment a level change is *accepted* (the `_G.ChangeLevel` wrap). Host → all peers; peer → host, which relays to the others and fades itself. |
| `ForceSendInventorySnapshot()` | — | Push a full inventory snapshot immediately instead of waiting for the next delta. |
| `ResyncItemParts(item_id)` | `number` | Call right after `item_parts.set_parts_con`. The neighbouring condition write is *not* a reliable trigger: swapping one part of five can leave the averaged condition unchanged, which falls below the condition channel's rate cap, and the parts table then never reaches the host. |

### Peer posture queries (for NPC-reaction logic)

Host NPCs evaluating greet / "lower your weapon" reactions against a peer
avatar need the *peer's* synced posture, not the host actor's.

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `IsProxySafemode(local_id)` | `number` | `bool` | Weapon lowered (the B key). |
| `IsProxyWeaponStrapped(local_id)` | `number` | `bool` | Weapon slung on the back. Needed because the avatar keeps the strapped weapon as its active item, so `active_item()` alone reports "weapon in hand". |

### Wounded / rescue

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `IsLocalWounded()` | — | `bool` | Local player is in the downed state. |
| `RescueKeyDown()` | — | `bool` | Rescue key currently held (poll from a key callback). |
| `RescueKeyUp()` | — | — | Notify release. |

### Disguise

The suspicion evaluator itself is C++ and host-authoritative. Lua's job is to
report the peer's inputs, push the tuning read out of MCM / `plugins\disguise.ltx`,
and read the resulting meter for the vanilla bar.

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `ReportDisguise(community, is_disguised)` | `string, bool` | — | Peer: the `gameplay_disguise` community changed. Relayed to the host, which re-applies it to this peer's avatar. No-op on host / off a session. |
| `ReportFactionChange(community)` | `string` | — | Peer: **permanent** true-faction change (host persists it). Peer-only. |
| `ReportDisguiseInput(item_factor, spike)` | `number, number` (u8) | — | Peer → host suspicion inputs. |
| `DisguiseSuspicion()` | — | `number` | Peer: the host-computed suspicion meter for this player's avatar. |
| `SetDisguiseCfg(break_point, usual_mem, enemy_mem, memory_multi)` | 4×`float` | — | Arms the C++ evaluator. Push on the first host tick and on any option change. |
| `SetDisguiseFactors(dist_en, dist_f, stay_en, stay_f, speed_en, speed_f)` | `bool,float,bool,float,bool,float` | — | Per-factor enable + weight. |
| `SetDisguiseAwareness(a0, a1, a2, a3, a4, a5)` | 6×`float` | — | Awareness curve. |
| `BroadcastMyDisguise(community)` | `string` | — | Host: publish its own disguise community so peers' local copy of the host shows the disguise faction. Cosmetic, multi-peer only. |

### Warfare

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `NearestPlayerInRangeXZ(x, z, max_dist)` | 3×`float` | `string` | Host-only. Nearest player within `max_dist` (horizontal XZ) of `(x,z)`: `""` = none, `"host"` = the host actor, otherwise a decimal netid. Lets a peer standing on an unowned base trigger and sustain a capture the same way the host actor does. |
| `SendWarfareTip(netid, smart_name)` | `string, string` | — | Host → one peer: capture-progress tip. |

### Animations

| Method | Args | Notes |
| --- | --- | --- |
| `SendPeerAnim(motion, duration, sound)` | `string, float, string` | Broadcast a torso animation played by the local player. |
| `SendPeerAnimItem(motion, duration, sound, item)` | `string, float, string, string` | Same, with an item section shown in hands. |
| `SendPeerAnimLoopItem(motion, duration, sound, item)` | `string, float, string, string` | Looping variant. |

---

## `XrrMirrors()` — mirror NPCs

A **mirror** is a peer-side clone of an NPC that lives online on the host.
Since mirrors wear the host's id, the old id-translation methods had nothing
left to translate; what callers actually need is membership.

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `IsMirror(id)` | `number` | `bool` | Is this local id one of the host's clones? |
| `IsMirrorOrCorpse(id)` | `number` | `bool` | Same, but a mirror that has died still counts. |

Mirrors have their AI severed in C++ (`xrr_is_mirror_npc` cuts `UpdateCL` and
`shedule_Update`). Do not attach scheme logic to them.

> **Removed:** `ClientId`, `ClientIdIncludingDead`, `HostId`. If you have a mod
> calling these, replace an `x = XrrMirrors():ClientId(host_id)` translation
> with `host_id` itself, and a `~= 0` / `~= 65535` presence test with
> `IsMirror(id)` or `XrrAlife():GetLocalItemIDByHostID(id)`.

---

## `XrrAlife()` — entities, tasks, quests, stats

### Entity lifecycle & id resolution

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `RequestEntityDespawn(se_id)` | `number` (u16) | — | Ask the host to release a server entity. Peers must never call `alife():release()` on an online object directly. |
| `GetLocalItemIDByHostID(host_id)` | `number` | `number` (u16) | Ids are shared now, so this is really a **presence** test: returns `host_id` when this machine has the object (online or in alife), and `65535` when it does not. Callers branch on that. |
| `StashHostId(local_id)` | `number` | `number` | Peer-side: a deployed stash anchor (sleeping bag / tent bed) → its host server id, so a pack-up despawn can be forwarded. Returns `0` when the id isn't a tracked stash anchor. Stash anchors are the last class a peer still mints locally, so identity does not cover them. |
| `SquadAnchor(host_id)` | `number` | `number` (u16) | Peer-side: squad srv id (or its commander's srv id) → a local anchor to hang a task marker on — the commander's mirror, or an on-demand invisible beacon. `65535` when not a registry squad. Also stamps a task-reference time so the beacon stays alive while a task rides it. |
| `HostIdIsSquad(host_id)` | `number` | `bool` | Host-side: is this srv id a tracked squad (or its commander)? Gates the task-drift re-broadcast. |
| `PinShadow(se_id)` | `number` (u16) | — | Marks a peer-local shadow anchor (map-spot-only entity) as never-online and never-saved. Done in C++ because the Lua `can_switch_online` binding is missing on several server-class hierarchies — calling it directly throws and aborts the whole task handler. |

### Tasks

| Method | Args | Notes |
| --- | --- | --- |
| `SendGetTask(task, giver_id, stage, target_id)` | `string, number, number(u16), number` | Announce a task pickup to the party. |
| `SendForcedTaskState(task_id, state)` | `string, number(u8)` | Force a task's state across the party. Observed values: `1` = failed, `2` = completed, `3` = cancelled by actor. |
| `SendTaskEnemySpot(task_id, show, squad_srv_id)` | `string, bool, number` | Host: the assault-task "Unknown enemy" red spot. Send on the edge, then keep alive with a ~5 s repeat while shown. |
| `SetPeerDialogActive(on)` | `bool` | Arm alongside a temporary NPC dialog entry so the vanilla task generators' `db.actor:is_talking()` guard agrees with the peer-dialog shim it guards. |

### Quest delegation (peer talks to an NPC that lives on the host)

The flow is: peer asks for the giver's quest list → host composes it and
answers → peer accepts one → host runs the vanilla accept and pushes the
reward.

| Method | Args | Notes |
| --- | --- | --- |
| `SendQuestListRequest(npc_host_id)` | `number` | Peer → host. |
| `SendQuestListResponse(conn, npc_host_id, blob)` | `number, number, string` | Host → the requesting peer. Length is taken from the C string, so the blob must not contain embedded zeros. Pack any player-facing text inside it with `XrrNet():PackI18nText`. |
| `SendQuestAccept(task_id, npc_host_id)` | `string, number` | Peer → host. |
| `SendQuestAcceptFetch(task_id, npc_host_id, fetch_sec, fetch_count)` | `string, number, string, number` | Same, but carries the peer's randomly-chosen fetch item so the host adopts it instead of re-rolling — both journals then agree on the item. |
| `SendQuestSkip(npc_host_id)` | `number` | Peer declined. |
| `SendQuestReward(task_id, money, items_blob, gw_blob)` | `string, number(s32), string, string` | Host → party: money, items, goodwill changes. |
| `SendFactionSet(conn, community)` | `number, string` | Host commands **one** peer (by the `conn` from its accept) to change its true faction locally. Used by the DRX cf-task redirect so the host's own actor stays unchanged. Host-only. |

### Party-wide fetch items

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `PartyItemCount(section)` | `string` | `number` | **Host-only** (returns `0` elsewhere). Σ of all connected peers' holdings of `section`, read straight from the host's peer inventory mirror — quest items included. **Unit matches vanilla:** *uses* for a multi-use section, *instances* otherwise. Counting instances under-reports every `[medical]` section (medkits, bandages, stimpacks all carry `max_uses = 2`). |
| `ConsumePartyItems(section, count)` | `string, number(u16)` | — | Host: distribute a turn-in's remaining consume across the party after the host removed its own share. Removes by entity id, so each removal reaches its owner unambiguously. |
| `ArmQuestConsume()` | — | — | Host: open the quest-consume window immediately before running a task's `on_complete` effects. Needed because most quest families remove their item by id from inside vanilla Lua — xrRazom never sees the id, only the moment. Self-closing; there is deliberately no `close()`. |

### Stats & ranking

| Method | Args | Notes |
| --- | --- | --- |
| `SendStatIncrement(netid, key, count, rank, rep)` | `string, string, number(u8), number(s16), number(s16)` | Credit a statistic to one specific player (e.g. route a mutant kill to whoever actually killed it). |
| `SendStatIncrementAll(key, count, rank, rep)` | `string, number(u8), 2×number(s16)` | Party-wide variant. |
| `SendRankingRequest(actor_rank)` | `number` | Peer → host. |
| `SendRankingResponse(conn, blob, blob_len)` | `number, string, number` | Host → one peer. |

### PDA

| Method | Args | Notes |
| --- | --- | --- |
| `SendPdaInfo(blob, blob_len)` | `string, number` | Push a serialized PDA-info payload. |
| `SendPdaStashReveal(box_id, spot_type, hint)` | `number, string, string` | Reveal a stash on the party's maps. |
| `SendRfBind(blob, blob_len)` | `string, number` | Radio-frequency bindings. |

---

## `XrrWorld()` — world state

### Interactables & doors

| Method | Args | Notes |
| --- | --- | --- |
| `SendInteract(obj_id, type, state)` | `number(u16), number(u8), bool` | Toggle a shared interactable. `type`: `0` = campfire, `2` = button. |
| `SendDoorState(obj_id, section)` | `number(u16), string` | Door open/closed state. |

### Weather, time, anomalies

| Method | Args | Notes |
| --- | --- | --- |
| `SendTimeChanged()` | — | Re-push game time. |
| `SendWeatherChanged(changed)` | `bool` | Re-push weather state. |
| `SendEmissionPsy(is_psy, active, y, mo, d, h, mi, s)` | `bool, bool, 6×number` | Emission / psi-storm state plus the timestamp it started. |
| `SendAnomalyZonesSync()` | — | Broadcast the full anomaly-zone set. |
| `SendArtifactPathsSync()` | — | Broadcast artifact spawn paths. |
| `SendPulseAnomaly(level, x, y, z)` | `string, 3×float` | One-shot anomaly pulse. |
| `SpawnDynAnomaly(section, x, y, z, lvid, gvid, host_id)` | `string, 3×float, 3×number` | **Peer-side**, returns the local id (`0` on failure). Spawns a dynamic anomaly *at the host's id* — Lua has no requested-id spawn path of its own (`alife():xrr_create_direct`'s 5th argument is the parent, not an id). A failed adopt falls back to a fresh mint that carries no identity. The spawned zone is marked never-saved: it's a mirror, and the join bundle re-delivers the whole set on every world entry. |

### HUD & effectors

| Method | Args | Notes |
| --- | --- | --- |
| `SendHudTimer(action, timer_id, string_id, type, value_ms)` | `number(u8), string, string, number(u8), number` | Shared countdown widget. `action`: `0` = remove, `1` = add/update. |
| `SendWorldEffector(kind, name, id, loop, param)` | `number(u8), string, number(u16), number(u8), float` | Post-process / camera / sound / particle effects. `kind`: `0` stop-cam, `1` cam, `2` add pp, `3` remove pp, `4` add complex, `5` remove complex, `6` sound, `7` particle, `8` set pp factor. `loop` is `0`/`1`. The C++ relay is kind-agnostic — it forwards the tuple to the `OnWorldEffector` Lua handler, which owns the meaning. Peers apply relayed effectors in a separate id space so they cannot collide with peer-local handles. |

### Containers (boxes / corpses)

Peer-side container edits are **request/echo with no local prediction** — the
host's authoritative result states the outcome as fact.

| Method | Args | Notes |
| --- | --- | --- |
| `RequestContainerContents(id, kind)` | `number(u16), number(u8)` | Peer → host on open. `kind`: `0` = box, `1` = corpse. Self-gates (session active, not host) and debounces on the synced-container TTL. Needed because Anomaly's inventory UI opens boxes straight from the use callback, never through the engine path where the C++ request hook lives. |
| `BroadcastContainerContents(id, kind)` | `number(u16), number(u8)` | Host → party: push authoritative contents. Same `kind` mapping. |
| `SendContainerDetach(cont_id, wpn_id, typ)` | `number, number, number(u8)` | Peer → host: detach an addon from a weapon inside a container. `typ`: `0` scope, `1` silencer, `2` grenade launcher. |
| `SendContainerUnload(cont_id, wpn_id)` | `number, number` | Peer → host: unload a weapon inside a container. |
| `SendContainerDisassemble(cont_id, item_id, tool_section)` | `number, number, string` | Peer → host: disassemble inside a container. The peer's local half is tool wear + statistic + animation only; the parts arrive via the host's facts. |
| `IsItemIntentPending(local_id)` | `number` | `bool` — an item action routed to the host has no answer yet. Veto the click on `true`; there is no container analogue of the ground-item feel-deny, so this is it. |

### Stashes

| Method | Args | Notes |
| --- | --- | --- |
| `SendPeerStashDeploy(section, x, y, z, lvid, gvid, hint, spot_type, item_section)` | `string, 3×float, number, number(u16), 3×string` | Peer deployed a stash / sleeping bag / tent. |
| `SendPeerStashCleaned(host_id)` | `number` | Peer emptied a treasure stash — removes the map spot party-wide. |

### Mines

| Method | Args | Notes |
| --- | --- | --- |
| `SendPeerMinePlant(section, mode, delay, x, y, z, lvid, gvid)` | `string, 2×number(u8), 3×float, number, number(u16)` | Peer → host: plant request. |
| `SendMineSync(server_id, exp_time, mode)` | `number, float, number(u8)` | Host → party: per-mine metadata. |
| `SendMineSyncTo(netid, server_id, exp_time, mode)` | `string, number, float, number(u8)` | Same, to one peer (join catch-up). |
| `MarkPlantedExplosive(id)` | `number` | Host: tag a just-planted mine so its `_blow` entity syncs through the world-item channel. **Call before the mine goes online.** Level-static explosives stay excluded. |

### Sleep

| Method | Args | Notes |
| --- | --- | --- |
| `SendSleepRequest(hours)` | `number(u8)` | Peer → host. Gated on the party being within ~5 m. |
| `BroadcastSleepBegin(hours)` | `number(u8)` | Host → party: the time skip is happening now. |

### Mutant corpse loot

Host-authoritative virtual loot — a mutant corpse has no real inventory.

| Method | Args | Returns | Notes |
| --- | --- | --- | --- |
| `SendMutantLootRequest(local_corpse_id)` | `number` | `bool` | Peer: ask to loot. `false` = refused / not applicable. |
| `SendMutantLootClose(local_corpse_id, more_loot)` | `number, bool` | — | Peer: finished; report whether anything is left. |
| `SendMutantLootedEdge(host_corpse_id, looted)` | `number, bool` | — | Host → party: the corpse's looted flag flipped. |

---

## Global free functions

Registered in the Lua global namespace, not on an accessor object.

| Function | Args | Returns | Notes |
| --- | --- | --- | --- |
| `xrr_release_entity(id)` | `number` (u16) | — | The correct way to remove an entity. Picks the safe teardown per case: server-side release when there is a CSE, `GE_DESTROY` when the object is online, orphan destroy when there is no CSE. **Never call `alife():release()` on an online object** — use this. |
| `xrr_force_destroy_object(id)` | `number` (u16) | — | Low-level `GE_DESTROY` on a local object. Prefer `xrr_release_entity`; this is the orphan fallback it delegates to. |
| `xrr_set_news_sound(sound)` | `string` | — | Override the sound played for the next news item. |
| `xrr_pending_npc_lock_host_id()` | — | `number` | Host id of the NPC currently held by a pending interaction lock (`0` if none). Used to route a dialog/trade action to the right NPC when several peers reach for one at once. |
| `xrr_spawn_actor_item(section)` | `string` | `bool` | Spawn a section directly into the local actor's inventory. Returns success. |

---

## Writing a mod against this API

- **Never** pass a netid through `tonumber`. Keep it a string end to end.
- Gate every call: `if XrrIsHosted() then …` for host-authoritative sends,
  `if XrrIsConnected() then …` for peer requests. Solo play must be
  byte-identical to vanilla.
- Patch vanilla scripts from your own `xrr_patch_*`-style file via
  `module.ClassName = …`. Never edit `deps/` (reference-only, never deployed).
- Cross-script globals: write `_G.MyName = value`, read as `MyName`. Never
  `setfenv` an xrRazom module.
- If your callback's only real work is to call back into C++
  (`XrrNet()` / `XrrPlayers()` / engine methods), that is a DLL→Lua→DLL
  round-trip — the logic belongs in C++, not in the callback.
- Any player-facing string that crosses the wire should be wrapped in
  `PackI18nText` / `UnpackI18nText`, or peers on another locale read the
  sender's language.
