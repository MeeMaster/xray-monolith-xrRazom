# Script events — a mod-facing message channel between players

**Status:** implemented, shipped in v1.4. In-game, only the host-to-one-peer path (G1's shape)
has run, on base Anomaly: the warfare capture tip reached the peer. The peer-originated legs,
`xrr:save_refused`, and G4–G7 have not run. G6's "solo → false" holds only on a client that is
not hosting: a host with no peers returns true. Line references taken against `develop` @
b44315ffe.
Deviations from
this text: the host re-checks the §2.1 caps on the relay leg before restamping; and §5's
"`PEER_SCREEN_MSG` stays" was narrowed on request — its two Lua-authored kinds (warfare
capture tip, save refused) became the events `xrr:warfare_capture_tip` and
`xrr:save_refused`, the `SendPeerScreenMsg` binding is gone, and the slot keeps only kind 2,
sent from C++. No force-load is needed: `axr_main.on_game_start` touches every script
namespace, which auto-loads `xrr_script_event` on every machine.
**Origin:** "can `SendPeerScreenMsg` be made more extendable for modders?"
**Classification:** general gap, fixed in xrRazom proper. One new wire slot.

## 1. The gap

What a mod can already do across machines:

| Channel | Direction | What it is for |
| --- | --- | --- |
| `xrr_use_intent` (`WORLD_USE_INTENT`) | peer → host | Ask the host to change the world; the answer arrives as replicated state |
| Peer vars | peer ↔ host store | Small persistent per-player state, polled |
| m_data manifest / per-item mdata / pstor | replicated | State that must survive a rejoin |
| MCM authority | host → peers | Settings |

Nothing lets a mod make **another player's machine do something local**: show a message,
play a sound, open a prompt, run the receiver's own actor half. xrRazom meets each such
case with a typed slot of its own (`PEER_SCREEN_MSG`, `WORLD_HUD_TIMER`,
`WORLD_EFFECTOR`). That works for xrRazom, but a mod cannot add a slot.

`SendPeerScreenMsg` is the nearest thing, and cannot be made the extension point:

- The writer is host-only (`src/xrGame/xrRazom/net/xrr_rpc_world.cpp:611`) and sends to one
  netid. Peers cannot send, and nothing broadcasts.
- The payload is `u8 kind` + one string. The kinds are a closed `if` chain in
  `_G.OnPeerScreenMsg` (`xrRazom/gamedata/scripts/xrr_net_client.script:1116`). A mod's kind 3
  means overriding that function, and two mods collide in the `u8` space.
- The receiver can only call `actor_menu.set_msg`.

Making the kinds registrable would fix only the `if` chain.

## 2. Design

### 2.1 Wire

One row in `net/xrr_msg_table.h`, section *Map / PDA / notifications*, after
`PEER_SCREEN_MSG`:

```
XRR_MSG( SCRIPT_EVENT,            0, "SCRIPT_EVT"    )  // any↔any: a named mod event for one player or all; the host stamps the sender
```

| Field | Type | Meaning |
| --- | --- | --- |
| `scope` | `u8` | `0` every other player, `1` the host, `2` one peer |
| `target` | `u64` | Scope 2: the recipient's netid. `0` otherwise. Always written — one shape |
| `sender` | `u64` | `0` = the host. A peer writes `0`; the host overwrites it (§2.2) |
| `name` | `str` | ≤ 64 bytes, namespaced `"mymod:event"` |
| `args` | `str` | ≤ 4096 bytes, opaque to xrRazom |

The caps match peer vars (`docs/guides/lua_api.md:301`). An oversized send is **refused, never
truncated**: a truncated serialized payload hands the receiver garbage. `w_str`'s `u16`
prefix would allow 65 535 bytes, but an event that large is state, and state belongs in §1's
carriers.

No `XRR_PROTOCOL_VERSION` bump: a new row changes the table fingerprint, and HELLO rejects a
mismatched install on that alone.

### 2.2 Routing

**Send** — `bool xrr_script_event_send(XrrNetManager*, u8 scope, u64 target, pcstr name, pcstr args)`:

- No active session → `false`, silent. Mod code can call it unconditionally and run its local
  path on `false`.
- Empty name or a cap exceeded → `false`, one log line.
- **Scope 0** → `route_any_to_any(SCRIPT_EVENT, buf, k_HSteamNetConnection_Invalid)`
  (`net/xrr_net_manager.cpp:1170`) — the lane `PLAYER_CHAT`, `ACHIEVEMENT_EARNED`,
  `ENCYCLOPEDIA_UNLOCKED`, `ROUTE_OPENED`, `PULSE_ANOMALY` and `TRANSITION_PENDING` already
  ride: on a peer it is `send_to_host_reliable`; on the host it is `send_rpc_all_except`,
  which filters on `is_ready`. A peer writes `sender = 0`.
- **Scope 1** → peer: `send_to_host_reliable`. Host: `false` + log, because a machine never
  sends to itself.
- **Scope 2** → peer: `send_to_host_reliable`. Host: the one new routing — `send_rpc_to_conn`
  (`:1145`) on the target's connection if it is connected and `is_ready`, else `false` + log.
  `send_rpc_to` is not used because it has no readiness filter (`:1127`).

**Host receives from a peer connection:**

- `sender = get_player_manager()->netid_by_conn(conn)`; `0` (unknown connection) → drop +
  log. The payload's own `sender` is never read. Chat has the same shape and discards the
  field too (`sync/xrr_chat.cpp:100`, "identity is the nick string"), but chat's identity is
  then a peer-authored nick; here the host stamps the sender, so a peer cannot forge a
  host-authored event — exactly the ones peers trust.
- **Every relayed leg is re-serialized with the stamped sender.** The raw packet is never
  forwarded, which is why `relay_raw_reliable_except` (`:1211`, deliberately includes joining
  peers) is not used.
- Scope 0 → dispatch locally, then `route_any_to_any(SCRIPT_EVENT, restamped, conn)` — the
  `handle_earned` pattern (`sync/xrr_achievement_sync.cpp:61`): apply, then fan out with the
  originator excluded.
- Scope 1 → dispatch locally.
- Scope 2 → `target == sender` → drop + log. Otherwise the restamped packet goes to the target
  by the same targeted send as above if it is ready, else drop + log.

**Peer receives** (always from the host) → dispatch locally.

The sender never receives its own event; the mod runs its own local half itself.

**Ready peers only**, on every leg. A joining peer has no world to run a handler in, and an
event is not state (§3). Scope 0 inherits that from `route_any_to_any`'s default; the scope 2
send checks `is_ready` itself.

**Dispatch** pushes `name`, `args`, and the sender as `"host"` or a decimal netid
(`xrr_lua_push_u64_str`), then calls `xrr_lua_call_safe(L, "OnScriptEvent", 3)`. `"host"`
matches the string `NearestPlayerInRangeXZ` already returns for the host
(`docs/guides/lua_api.md:414`).

### 2.3 Placement

- **C++:** the writer, `handle_script_event`, and the dispatch case go in `xrr_rpc_world.cpp`,
  declared in `xrr_rpc_world.h`, beside the use-intent writer and handler. That keeps the two
  mod-facing channels together, with no new file and no new dispatch group.
  `xrr_script_event*` collides with nothing in the tree, the bridge included.
- **Binding:** `XrrPlayers():SendScriptEvent(target, name, args) → bool`, where `target` is
  `""` (everyone), `"host"`, or a netid string parsed with `xrr_str_to_u64`. The binding maps
  that to `scope` + `target`. It sits on `XrrPlayers()` beside `SendChat`, `SendPeerScreenMsg`
  and `SendMoneyTransfer` — the accessor every player-to-player send already lives on —
  not on `XrrNet()`, which is session / connection / config.

### 2.4 Lua surface: `xrr_script_event.script`

It has the same shape as `xrr_use_intent`'s registry, which modders already know:

```lua
-- handler(args, sender): sender is "host" or a decimal netid string
xrr_script_event.register("mymod:tip", function(args, sender) ... end)

-- target: nil / "" = every other player, "host", or a netid string.
-- true when handed to the network; false solo, or when refused (logged).
xrr_script_event.send("mymod:tip", target, args)
```

About 30 lines:

- `register` warns on overwrite.
- `dispatch` logs one line and drops an unknown name. The receiving machine may lack the mod:
  HELLO's fingerprint covers configs, not scripts.
- `send` wraps the binding.
- `_G.OnScriptEvent = dispatch`.

The handler is mod code, so this is not a DLL → Lua → DLL loop.

What `SendPeerScreenMsg` gives xrRazom, a mod can now do for itself:

```lua
-- every machine, on_game_start
xrr_script_event.register("mymod:tip", function(args, sender)
    actor_menu.set_msg(1, XrrNet():UnpackI18nText(args), 4)
end)

-- host, once the mod decides that peer `netid` should see it
xrr_script_event.send("mymod:tip", netid, XrrNet():PackI18nText(text))
```

## 3. Contract

This section becomes the modding-guide text.

- **An event is not state.** It is:
  - not persisted;
  - not replayed to a player who joins later;
  - not delivered to a player who is joining (§2.2);
  - not delivered to a player whose level change discards the queue behind it
    (`xrr_msg_queue_drop_preceding`, `net/xrr_rpc_join.cpp:740`, `:807`);
  - not delivered to its sender.

  Anything that must still hold after a rejoin goes in peer vars, the m_data manifest,
  per-item mdata, or pstor.
- **Not a request channel.** A peer asking the host to change the world is `xrr_use_intent`.
  **Not a reply channel for verbs either:** use-intent's load-bearing principle is that
  answers come back as replicated state (`docs/designs/peer-authority/xrr_peer_use_intent_seam.md`, "The
  response path stays channel-less"). An event answering a verb would add a second source of
  truth next to the state the verb changed.
- **What it is for:** what happens on the receiving machine and nowhere else — a message, a
  sound, a prompt, a HUD cue, or the receiver's own actor half.
- **Validate.** Anything whose sender is not `"host"` was written by a peer's mod code. Host
  handlers parse, range-check, and log-and-drop, the same as use-intent handlers.
- **Timing.** Reliable and ordered per connection. Dispatched on the receiver's main tick once
  its world is live (`dispatch_pending` runs under `game_live`,
  `net/xrr_net_manager.cpp:549-559`). Peer → peer goes through the host.
- **Don't spam.** There is no rate limit in C++. An event every frame backs up the reliable
  connection that everything else rides on. RPC stats count it under `SCRIPT_EVT`.

## 4. Alternatives rejected

1. **Registrable kinds on `PEER_SCREEN_MSG`.** `u8` collisions, host → one peer only, one
   argument, display only (§1).
2. **Run `WORLD_USE_INTENT` both ways.** Its handler refuses to run on a peer ("intent reached
   a peer — dropped", `xrr_rpc_world.cpp:220`), its Lua dispatch is host-gated
   (`xrr_use_intent.script:30`), and `obj_id`/`state` mean nothing for an event. The use-intent
   seam doc's §1 records `INTERACT` carrying requests and state events in one message, which
   had to be unwound.
3. **One script callback `xrr_on_script_event(name, args, sender)`.** Every listener runs for
   every event and filters on the name itself, an unknown name gets no loud drop, and it
   diverges from the registry shape modders learned from use-intent.
4. **A script callback per event name.** Each name needs `AddScriptCallback` first, and
   `axr_main` prints an error and a callstack from `callback_set` / `make_callback` for an
   unknown name (`gamedata/scripts/axr_main.script:256-292`). An event for a mod the receiver
   lacks would print a callstack instead of one line.
5. **Trusting the payload's sender.** See §2.2.
6. **Forwarding the raw packet** (`relay_raw_reliable_except`). Includes joining peers, and the
   sender stamp needs a re-serialize anyway. `route_any_to_any` on the restamped buffer is the
   same fan-out with the readiness filter.

## 5. Non-goals

- **`PEER_SCREEN_MSG` stays.** Its three kinds are xrRazom's own. Kind 2 is sent from C++
  (`net/xrr_net_level_change.cpp:1002`) and would have to string-encode into a Lua payload
  under a mod namespace. Migrating saves one slot and a three-branch function; revisit once
  the channel has users.
- `WORLD_HUD_TIMER` and `WORLD_EFFECTOR` are not migrated; they are typed and applied in C++.
- No acks, request/response, chunking, persistence, or rate limiting.

## 6. Change list

| File | Change |
| --- | --- |
| `src/xrGame/xrRazom/net/xrr_msg_table.h` | One row |
| `src/xrGame/xrRazom/net/xrr_rpc_world.h/.cpp` | `xrr_script_event_send`, `handle_script_event`, dispatch case |
| `src/xrGame/xrRazom/net/xrr_net_script.cpp` | `SendScriptEvent` on `XrrPlayersType` |
| `xrRazom/gamedata/scripts/xrr_script_event.script` | New module |
| `docs/guides/lua_api.md` | Row under `XrrPlayers()` → *Peer → peer actions*; a pointer from `XrrNet()` → *Extension hooks* |
| `docs/guides/modding_guide.md` | New section after §6: the Lua surface, §3's contract, and a use-intent-vs-event table |

About 50 lines of C++ and 30 of Lua.

## 7. Gates

Host + 1 peer unless marked. The test mod registers `xrr_test:ping` on every machine, and its
handler logs `(args, sender)`.

| # | Action | Pass |
| --- | --- | --- |
| G1 | Host `send("xrr_test:ping", peer_netid, "a")` | Peer logs `("a", "host")`; host logs nothing |
| G2 | Peer `send("xrr_test:ping", nil, "b")` | Host logs `("b", <peer netid>)`; peer logs nothing |
| G3 | Peer `send("xrr_test:ping", "host", "c")` | Host logs it (with peer2: peer2 does not) |
| G4 | Send an unregistered name | Receiver prints one drop line, no callstack |
| G5 | `args` of 4097 bytes | `send` returns `false` + log; RPC stats show no `SCRIPT_EVT` out |
| G6 | Solo `send` | Returns `false`, no log |
| G7 *(peer2)* | Peer1 → peer2's netid | Peer2 logs peer1's netid as sender; host logs nothing |
| G8 | Send to a peer mid level transition | Nothing dispatches into the new world half-applied; the event is either delivered live or counted in the aggregate watermark-drop total (`dispatch_pending` counts, it does not log per message) |
| G9 *(code read)* | Host receive path | The payload `sender` is never read before the overwrite, and both relayed legs (scope 0 fan-out, scope 2 forward) send the restamped buffer, never the inbound raw packet |

## 8. Review decisions (2026-09-13)

1. **Scope 1 (host)** kept. The host is a player too, and §3's contract, not the wire, is what
   separates requests from events.
2. **Ready-only on the targeted leg**: yes, matching `route_any_to_any`'s default on scope 0.
3. **Caps** of 64 / 4096 bytes: kept.
4. **Placement** in `xrr_rpc_world.cpp`: kept.
5. **Routing rides `route_any_to_any`** for scope 0 (both the send and the host fan-out); only
   the scope 2 targeted send is new code.
6. **Binding on `XrrPlayers()`**, not `XrrNet()`.
