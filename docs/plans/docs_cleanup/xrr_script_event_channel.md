# Ledger: docs/designs/architecture/xrr_script_event_channel.md

Package M, targets `docs/guides/modding_guide.md` §7 ("Telling another player's machine to do
something: `xrr_script_event`") and `docs/guides/lua_api.md` (rows `SendScriptEvent` under *Peer → peer
actions*, `xrr_script_event.register` under *Extension hooks*, the `xrr:save_refused` note under *Save /
transition coordination*, the `SendPeerScreenMsg` row in the 1.3 *Removed* table, the closing note of
*Script callbacks*). Anchors: `RW` = `src/xrGame/xrRazom/net/xrr_rpc_world.cpp`, `NS` =
`net/xrr_net_script.cpp`, `NM` = `net/xrr_net_manager.cpp`, `SE` =
`xrRazom/gamedata/scripts/xrr_script_event.script`.

## 1. Verdict

**ABSORBED → `guides/modding_guide.md` §7 + `guides/lua_api.md`** (proposed FOLD refuted: both guides
already describe the channel and its contract; §3 of the source was written to become the guide text and
did). What the fold still owes is small: the host's sender stamp (the reason `"host"` is trustworthy), the
exact return-value table (two guide statements are imprecise, §2.3), register-overwrite, and a short
decisions paragraph. No line of the mechanism contradicts the code; the source's body is stale in three
places its own status line already corrects (§5).

## 2. Facts to fold

### 2.1 Already in the guides (correct)

- Wire slot `SCRIPT_EVENT`, log name `SCRIPT_EVT`, join-flow flag 0, section *Map / PDA /
  notifications* after `PEER_SCREEN_MSG` (`net/xrr_msg_table.h`). Not in guides by name; not needed.
- Lua surface `register(name, handler)`, `send(name, target, args)`, handler `(args, sender)` with
  `sender` = `"host"` or a decimal netid string (`SE` `register` / `send`; `RW`
  `dispatch_script_event` pushes `"host"` for sender 0, else `xrr_lua_push_u64_str`). **[modding §7,
  lua_api Extension hooks]**
- Binding `XrrPlayers():SendScriptEvent(target, name, args) → bool`, target `""` = every other player,
  `"host"`, or a netid string (`NS` `lua_players_send_script_event`, `.def("SendScriptEvent")`). Note the
  argument order differs from `xrr_script_event.send(name, target, args)`; both guides state each
  correctly. **[lua_api Peer → peer actions]**
- `true` = handed to the network, not delivered. **[modding §7, lua_api]**
- Caps 64 / 4096 bytes, refused never truncated, refusal logged (`RW` `XRR_EVT_NAME_MAX`,
  `XRR_EVT_ARGS_MAX`, `xrr_script_event_send` "refused: name=%u args=%u bytes"). **[modding §7]**
- The sender never receives its own event (`RW` `handle_script_event` scope 0 fans out with
  `route_any_to_any(..., sender_conn)`, which excludes the originator; scope 2 self-address dropped).
  **[modding §7]**
- Not delivered to a joining peer: host scope 0 = `route_any_to_any` default `include_joining=false` →
  `send_rpc_all_except` → `ready_conns(..., XrrReach::Ready)` (`NM`); scope 2 = `send_to_ready_peer`
  checks `is_ready` (`RW`). **[modding §7]**
- Not delivered across a level change that discards the queue: `xrr_msg_queue_drop_preceding`
  (`net/xrr_net_rpc.cpp`; called from `net/xrr_rpc_join.cpp`), `SCRIPT_EVENT` is not in
  `is_world_family`, so both watermarks drop it; `XrrRpcDispatcher::dispatch_pending` logs one aggregate
  "inbound queue: dropped %u messages" line. **[modding §7]**
- Dispatched on the main tick once the world is live: `XrrNetManager::update` calls
  `m_rpc.dispatch_pending(L)` only under `game_live = m_game_loaded && g_pGameLevel` (`NM`). **[modding
  §7 "Timing"]**
- Peer → peer goes through the host (`RW` `xrr_script_event_send` scope 0/2 on a peer =
  `send_to_host_reliable`). **[modding §7]**
- Unknown name: one drop line, no callstack (`SE` `dispatch`, `printe("![xrRazom][evt] unknown event
  '%s' from %s — dropped")`; `printe` is `printf` plus an optional HUD static, `_g.script`). **[modding §7]**
- Not state, not a request channel, not a reply channel for verbs; validate non-host senders; no rate
  limit. **[modding §7]**
- `SendPeerScreenMsg` binding removed (no `.def` in `NS`); replacement is `xrr_script_event.send`.
  **[lua_api Removed]**
- Save refusal arrives as `xrr:save_refused` (`xrr_net_server.script` `OnPeerQuicksaveRequest` sends to
  `requester_netid`; handler in `xrr_net_client.script` shows `st_xrr_save_refused_by_host` only when
  `sender == "host"`). **[lua_api Save / transition]**
- Cross-machine events are not script callbacks. **[lua_api Script callbacks]**

### 2.2 Missing from the guides

- **The host stamps the sender** from the connection (`RW` `handle_script_event`: `from =
  netid_by_conn(sender_conn)`; unknown connection → "dropped: unknown sender connection"). The payload's
  sender field is read but used only on a peer (where the host wrote it). Consequence for modders: a
  `"host"` sender cannot be forged by a peer, which is why the guide's "validate anything whose sender is
  not `host`" is sufficient. → modding §7, one sentence beside "Validate".
- **Every relayed leg is re-serialized** with the stamped sender; the inbound packet is never forwarded
  (`RW` `handle_script_event`, `XrrWriter w` before the scope switch). → decisions paragraph (§3), not the
  contract.
- **The host re-checks the caps on the relay** and drops ("dropped: peer %llu sent name=%u args=%u
  bytes") — a modified peer's oversized event is not relayed (`RW` `handle_script_event`). → modding §7,
  half a sentence, optional.
- **Empty name is refused** too (`RW` `xrr_script_event_send`, `name_len == 0`). → modding §7 refusal list.
- **Exact return values** (`RW` `xrr_script_event_send`, `send_to_ready_peer`; `NS`
  `lua_players_send_script_event`; `XrrNetManager::is_session_active` = `m_is_host ||
  m_link.is_peer_connected()`):

  | Caller | Target | Result |
  | --- | --- | --- |
  | no session (solo, not hosting) | any | `false`, no log |
  | any | target string parsing to netid 0 | `false` + "target '%s' is not a netid" |
  | any | empty / >64 name, >4096 args | `false` + "refused: name=… args=…" |
  | host | `""` | `true`, **even with no peers or none ready** (`route_any_to_any` is a no-op) |
  | host | `"host"` | `false` + "host cannot send to itself" |
  | host | netid not connected or not ready | `false` + "peer %llu is not connected or not ready" |
  | peer | `""`, `"host"`, any netid | `true`; an unknown, unready or self netid is dropped **on the host**, logged only in the host's log |

  → modding §7 (replace "false solo or when refused … a bad target") and the lua_api row.
- **Scope 2 to oneself** (a peer addressing its own netid) is dropped by the host ("addressed itself").
  Covered by the table above.
- **`register` replaces**: one handler per name; a second `register` overwrites and logs "event '%s'
  re-registered (overwrite)" (`SE` `register`). Two mods cannot share a name — the namespacing advice is
  load-bearing. → modding §7, one sentence.
- **No load step needed**: `axr_main.on_game_start` touches every `*.script` namespace
  (`_G[file_name]`), which auto-loads `xrr_script_event` on every machine (repo-root
  `gamedata/scripts/axr_main.script` `on_game_start`); `_G.OnScriptEvent = dispatch` is the engine's
  entry (`SE`), so a mod must not overwrite `OnScriptEvent`. → modding §7, one sentence (optional).
- **Handler errors** are caught: `xrr_lua_call_safe` (`core/xrr_lua_call.h`) runs `OnScriptEvent` under
  `lua_pcall` and logs "Lua error in OnScriptEvent: …"; on the host, the scope 0 fan-out still happens
  after a failing local handler (`RW` `handle_script_event` ignores the dispatch result). Optional.
- **RPC stats** count it as `SCRIPT_EVT` (`net/xrr_msg_table.h`). Optional; useful beside "Don't spam".
- **Shipped users** (examples for modders): `xrr:warfare_capture_tip` (host → the triggering peer,
  `xrr_patch_warfare.script` `announce_capture`; the wire carries the raw smart name, composed in the
  receiver's locale) and `xrr:save_refused` (above). `docs/guides/coop_ui.md` already names the warfare
  one. Optional pointer from §7.

### 2.3 Wrong in the guides

- **modding §7, "returns … `false` solo"**: true only for a machine that is not hosting. A host with no
  peers (or none ready) gets `true` for `target = nil/""`. Fix with the table in §2.2. (Confidence high.)
- **modding §7, "It refuses … a bad target, and logs the refusal for you"**: the sender refuses only a
  target string that is not a netid, `"host"` on the host, and (on the host only) a netid that is not a
  connected, ready peer. On a peer every parseable netid returns `true`; the drop is logged on the host.
  (Confidence high.)
- **modding §7, "refuses a name over 64 bytes"**: also an empty name. Minor.

## 3. Decisions worth keeping

Neither guide has a decisions section; suggested home: a 4–6 line "Why it is shaped this way" paragraph
closing modding §7 (alternative: `guides/peer_world_actions.md` "Decisions that stand", where
use-intent's live). Keep:

- **Host-stamped sender, never the payload's** (§4.5, §2.2): a peer cannot forge a host-authored event,
  the ones peers trust. Chat, by contrast, discards the field and trusts a peer-authored nick
  (`sync/xrr_chat.cpp` `rd.r_u64(); // sender_netid — identity is the nick string`).
- **Re-serialize, never relay the raw packet** (§4.6): `relay_raw_reliable_except` reaches joining peers
  (`XrrReach::Connected` default), and the stamp needs a rewrite anyway.
- **A named registry, not callbacks** (§4.3, §4.4): an `axr_main` callback per name prints an error and
  callstack for a name the receiver lacks; one shared callback has no loud unknown-name drop. The registry
  matches `xrr_use_intent`'s shape.
- **Not registrable `PEER_SCREEN_MSG` kinds, not use-intent both ways** (§4.1, §4.2): `u8` kinds collide
  and are host → one peer display-only; use-intent is host-gated and its `obj_id`/`state` mean nothing for
  an event (`RW` `handle_use_intent` "intent reached a peer — dropped").
- **`PEER_SCREEN_MSG` kept for kind 2 only** (status line, narrowed §5): sent from C++
  (`net/xrr_net_level_change.cpp`, `xrr_world_send_peer_screen_msg(…, 2, waiting_nick)`); string-encoding
  it into a mod-namespaced Lua payload was not worth it.
- **Scope 1 (host) kept** (§8.1): the host is a player; the contract, not the wire, separates requests
  from events.

Drop: §8.3 caps (fact, in guide), §8.4 placement, §8.6 binding home, the "no proto bump" note (general
rule in CLAUDE.md), §6 change list, line numbers.

## 4. Open items

| Item | Code confirms? | In-game status (source) | Home |
| --- | --- | --- | --- |
| Peer-originated legs (G2 peer → all, G3 peer → host) | built (`RW`) | **not run** | † candidate on modding §7 "Peer → peer always goes through the host" or a test note; ask user |
| G7 peer1 → peer2 (sender restamp seen by peer2) | built | **not run** (needs peer2) | same † ; ask user |
| `xrr:save_refused` | built (`xrr_net_server.script` `OnPeerQuicksaveRequest`) | **not run** | † on lua_api Save/transition note, or the save-gate guide's test note (`docs/plans/docs_cleanup/xrr_coop_save_gate.md` already flags it unrun since fd20e5b19) |
| G4 unknown-name drop, G5 oversized refusal, G6 solo return | built; G6 is `false` only when not hosting (§2.3) | **not run** | ask user; low risk (static) |
| G8 mid-transition send | built (watermark drop) | not stated | ask user |
| G9 host receive path code read | **passes**: payload sender unused on host, both relayed legs use the restamped `w.buf` (`RW` `handle_script_event`) | code read | none (done here) |
| Host-only run that did pass: G1 shape, warfare capture tip host → one peer, base Anomaly | — | **ran** | the only verified leg |

Questions for the user: have any peer-originated sends, the save refusal, or a peer2 run happened since?

## 5. Contradictions summary

Full pairs in `contradictions_M_SE.md`. Highlights:

- SE1 "false solo": guide and source G6 imprecise — host alone returns `true` for scope 0 only; scope 1
  and 2 on a lone host return `false` + log.
- SE2 "refuses a bad target": guide overstates; a peer's targeted send always returns `true`.
- SE3–SE5 source body stale: `PEER_SCREEN_MSG` "three kinds" (now kind 2 only), `SendPeerScreenMsg` named
  as a neighbour binding (gone), `WORLD_HUD_TIMER` named as a live slot (absent from the table).
- All line references in the source are against frozen `develop` @ b44315ffe and are stale.

## 6. Code findings (not fixed)

(a) Wrong / imprecise code comments:
- `SE`, comment above `send`: "Returns false solo or when refused (oversized name/args, bad target)".
  Imprecise: an empty name is also refused; a hosting machine with no peers returns `true` for target
  `""`; a peer's "bad" netid returns `true` (host drops). Low.
- None wrong in `RW`: `send_to_ready_peer` "Not send_rpc_to: a joining peer has no world…",
  `handle_script_event` "trusted only on a peer: the host stamped it" and "The sender's client is not
  trusted to have enforced the caps" all match the code.

(b) Suspected defects:
- **Low, out of this channel's scope:** `xrr:save_refused`'s recipient is the `requester` netid read from
  the `PEER_QUICKSAVE_REQUEST` payload (`net/xrr_net_rpc.cpp` `handle_peer_quicksave_request`,
  `rd.r_u64()`; the handler has no connection argument), not stamped from the connection, so a modified
  peer could aim the refusal notice at another peer. Harmless (a toast), sure about the mechanism.
- **Very low:** if `_G.OnScriptEvent` were ever absent, `xrr_lua_call_safe` drops the event with no log
  (`core/xrr_lua_call.h`, `!lua_isfunction` branch). Not reachable in practice: the module auto-loads at
  `on_game_start` and dispatch runs only under `game_live`.
- Not a defect, by design: the host dispatches events from a peer that is still joining (no readiness
  check on the sender in `RW` `handle_script_event`).

## 7. Stale claims in other docs

- `docs/README.md` row: "replacing SendPeerScreenMsg" — fine; goes with the source.
- `docs/gamma/nito_pack_triage_2026-09-21.md` "15 uses of `xrr_script_event.send`": the repo's own
  scripts hold 2 sends + 2 registers (`xrr_patch_warfare.script`, `xrr_net_server.script`,
  `xrr_net_client.script`); the 15 presumably counts a NITO-pack patch set not in the tree. Not checked
  further (low confidence it is stale).
- Links to the source to repoint at deletion: `docs/plans/docs_cleanup/closeout_A.md` row
  (`xrr_script_event_channel.md` ≈183 → `peer_world_actions.md#decisions-that-stand`), `docs/README.md`.
  No guide links the source.
