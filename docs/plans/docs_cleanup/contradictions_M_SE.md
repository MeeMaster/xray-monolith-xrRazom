# Contradictions: xrr_script_event_channel (package M, prefix SE)

Source = `docs/designs/architecture/xrr_script_event_channel.md`. `RW` =
`src/xrGame/xrRazom/net/xrr_rpc_world.cpp`, `NS` = `net/xrr_net_script.cpp`, `NM` =
`net/xrr_net_manager.cpp`, `SE` = `xrRazom/gamedata/scripts/xrr_script_event.script`.

| # | Doc | Doc says | Code does | Anchor | Confidence | Who is right |
| --- | --- | --- | --- | --- | --- | --- |
| SE1 | modding_guide §7; source status line + G6 | `send` returns `false` solo. Source: "a host with no peers returns true" | `is_session_active()` = `m_is_host \|\| peer connected`; on a host, scope 0 returns `true` with zero ready peers (`route_any_to_any` → `send_rpc_all_except` returns on empty `ready_conns`). Scope 1 on the host → `false` + "host cannot send to itself"; scope 2 on a lone host → `false` + "not connected or not ready". So the source's caveat is right for `target = ""` only, and the guide omits it | `RW` `xrr_script_event_send`, `send_to_ready_peer`; `net/xrr_net_manager.h` `is_session_active`; `NM` `route_any_to_any`, `send_rpc_all_except` | high | code; guide needs the return table |
| SE2 | modding_guide §7 | "It refuses … a bad target, and logs the refusal for you" | Refused at the sender only: a target string that `xrr_str_to_u64` parses to 0, `"host"` on the host, and on the host a netid that is not a connected ready peer. On a peer, scope 2 always returns `true`; an unknown / unready / self netid is dropped on the host with a host-only log ("dropped: target %llu is not connected or not ready", "dropped: peer %llu addressed itself") | `NS` `lua_players_send_script_event`; `RW` `xrr_script_event_send`, `handle_script_event` | high | code |
| SE3 | modding_guide §7 | "refuses a name over 64 bytes" | also refuses an empty name (`name_len == 0`) | `RW` `xrr_script_event_send` | high | code (guide incomplete) |
| SE4 | source §5 | "`PEER_SCREEN_MSG` stays. Its three kinds are xrRazom's own" | `_G.OnPeerScreenMsg` handles kind 2 only; the only sender is C++ `xrr_world_send_peer_screen_msg(mgr, requester_netid, 2, waiting_nick)`. Kinds 0/1 became `xrr:warfare_capture_tip` / `xrr:save_refused`. The source's own status line says so; the body is stale | `xrr_net_client.script` `OnPeerScreenMsg`; `net/xrr_net_level_change.cpp`; `RW` `xrr_world_send_peer_screen_msg` | high | code (status line) |
| SE5 | source §2.3, §1 | binding sits "beside `SendChat`, `SendPeerScreenMsg` and `SendMoneyTransfer`"; `SendPeerScreenMsg` is the nearest thing | no `SendPeerScreenMsg` `.def` in `XrrPlayersType`; lua_api lists it as removed | `NS` `XrrPlayersType` defs | high | code |
| SE6 | source §1, §5 | `WORLD_HUD_TIMER` is one of xrRazom's typed slots, "not migrated" | no `WORLD_HUD_TIMER` row in the table (lua_api: `SendHudTimer` removed, the peer draws restrictor timers itself); `WORLD_EFFECTOR` and `WORLD_USE_INTENT` exist | `net/xrr_msg_table.h` | high | code |
| SE7 | source §2.1 | row comment "any↔any: a named mod event for one player or all; the host stamps the sender" | row comment is "any↔any: a named mod event; the host stamps the sender" | `net/xrr_msg_table.h` `SCRIPT_EVENT` | high | trivial; drop |
| SE8 | source, throughout | line refs (`xrr_rpc_world.cpp:611`, `:220`, `xrr_net_client.script:1116`, `xrr_net_level_change.cpp:1002`, `xrr_use_intent.script:30`, `xrr_net_manager.cpp:1170/1145/1127/1211/549-559`, `xrr_rpc_join.cpp:740/807`) "against `develop` @ b44315ffe" | `develop` is frozen; every ref has moved (e.g. the use-intent drop is now in `handle_use_intent`, the use-intent Lua host gate is `XrrIsHost()` in `xrr_use_intent.script`, `xrr_msg_queue_drop_preceding` is called from `xrr_rpc_join.cpp` at two sites). Function names all still exist | named functions above | high | drop the line numbers |
| SE9 | source §2.2 (pre-status) | host relay restamps (no cap re-check mentioned in §2.2) | host re-checks caps before restamp ("dropped: peer %llu sent name=…"); the status line records this deviation | `RW` `handle_script_event` | high | code (status line) |
| SE10 | `SE` comment above `send` | "Returns false solo or when refused (oversized name/args, bad target)" | as SE1–SE3: empty name also refused; hosting alone returns `true` for `""`; a peer's bad netid returns `true` | `SE` `send`; `RW` `xrr_script_event_send` | high | code; comment imprecise (low) |
| SE11 | `docs/gamma/nito_pack_triage_2026-09-21.md` | "15 uses of `xrr_script_event.send`" | repo scripts: 2 `send` + 2 `register` (`xrr_patch_warfare.script`, `xrr_net_server.script`, `xrr_net_client.script`) | grep `xrr_script_event\.(send\|register)` over `*.script` | low (likely counts a NITO patch set outside the tree) | unresolved; not this package |

Confirmed with no contradiction (for the record): caps 64/4096 refuse-not-truncate; scope 0/1/2
semantics; host stamps sender from `netid_by_conn` and drops an unknown connection; ready-only on both
host legs; scope 2 `target == sender` drop; host scope 1 refusal; no-session `false` silently;
`dispatch_pending` only under `game_live`; level-change watermark drop (`xrr_msg_queue_drop_preceding`,
`SCRIPT_EVENT` not a world family); unknown name → one `printe` line, no callstack; `register` warns on
overwrite; auto-load via `axr_main.on_game_start`; G9 code read passes (both relayed legs send the
restamped buffer).
