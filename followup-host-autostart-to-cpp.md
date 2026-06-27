# Follow-up: promote host auto-start transport selection out of Lua

> Follow-up to commit `182726bc` (peer `game_loaded` flip moved from a skippable
> Lua callback to the C++ engine tick). Same architecture smell, next target.

## Context

`xrRazom/gamedata/scripts/xrr_callbacks.script`, the host auto-start block inside
`actor_on_first_update` (~lines 77–118). When MCM hosting is enabled and no
session is active, it decides Steam-P2P vs LAN, starts the listener, shows a tip,
and calls `xrr_net_client.OnConnected(true)`:

```lua
local steam_host = HostSteam and XrrNet():IsSteamMode()   -- DLL read
if steam_host then
    pcall(function() XrrNet():StartHost(0) end)           -- DLL call
else
    if HostSteam then printf("...LAN fallback...") end
    pcall(function() XrrNet():StartHostLAN(port) end)     -- DLL call
end
...
xrr_net_client.OnConnected(true)
```

## The smell

1. **DLL→Lua→DLL round-trip.** The transport-selection *decision* —
   `IsSteamMode()` / has-P2P / `StartHost(0)` vs `StartHostLAN(port)` — is pure
   C++ transport state, but it round-trips through Lua to decide. Borders on the
   no-DLL→Lua→DLL-loop rule. C++ should own *how* to start; Lua should only say
   *whether* (MCM intent).
2. **Critical host-lifecycle logic riding a skippable callback.** Like the gate
   flip just moved, this hangs off `actor_on_first_update`. (Reliability matters
   less here — the host's local load isn't the fragile network new-game boot —
   but the architecture smell is the real driver.)

## Goal

Collapse the transport-selection + start into a single C++ entry point. Lua keeps
only what's genuinely Lua-essential: the MCM config (`HostEnabled` / `HostPort` /
`HostSteam`) and the player-facing `news_manager.send_tip`.

## Suggested shape

A C++ method, e.g. `XrrNet():StartHostAuto(port, want_steam)` (luabind in
`xrr_net_script.cpp`, impl in `xrr_net_manager.*` alongside `StartHost` /
`StartHostLAN` / `IsSteamMode`), that internally picks Steam vs LAN, starts the
listener, fires `OnConnected`, and **returns the chosen mode** (e.g. 0 = failed,
1 = LAN, 2 = Steam) so Lua shows the correct tip without re-deriving the decision.
Then the Lua block reduces to: MCM/level gate → one `StartHostAuto` call → tip
based on the returned mode.

## Must-not-regress constraints

These comments encode hard-won bugs — preserve the behaviour:

- **Steam `virtual_port` = 0**, *not* the LAN UDP port. Passing `27015` as the
  Steam virtual_port made the host listen on vport 27015 while peers target 0 →
  rendezvous silently fails with `end_reason 5003`. The peer's overlay-join drain
  connects on `virtual_port=0` (`xrr_net_manager.cpp` `join_host` default arg) —
  the two must match.
- **Steam→LAN fallback when Steam isn't up.** `HostSteam` is intent only; if
  `IsSteamMode()` is false, fall back to LAN (with the one-time log), or
  `StartHost(0)` no-ops on the engine's `has_p2p()` guard and no socket opens.
- Skip `fake_start` (immediately transitions, kills the GNS socket).
- Don't change solo / hosting-disabled behaviour.

## Files likely involved

- `xrRazom/gamedata/scripts/xrr_callbacks.script` — slim the block
- `src/xrGame/xrRazom/net/xrr_net_manager.h/.cpp` — `StartHostAuto`
- `src/xrGame/xrRazom/net/xrr_net_script.cpp` — luabind binding
- `xrr_net_client.script` — confirm `OnConnected` stays Lua or moves with it

## Principles

Align-with-vanilla / critical sync in C++, Lua gets only MCM + UI; minimal change,
guard everything, keep the inline subtleties as code comments where they move.
