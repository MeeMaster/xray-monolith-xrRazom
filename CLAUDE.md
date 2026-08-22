# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this repo is

xrRazom is a peer-to-peer co-op networking layer bolted onto STALKER Anomaly (xray-monolith engine). Its own code lives in `src/xrGame/xrRazom/` (C++) and `xrRazom/gamedata/scripts/` (Lua), but it **does** modify engine files directly where needed — added methods (e.g. `CWeaponMagazined::RefillMagazineForMirror`), gated branches (e.g. the mirror path in `CAI_Stalker::OnItemDrop`), and small defensive fixes.

The constraint is **behavioural, not territorial**: never change vanilla / single-player behaviour unless that *is* the task. Every engine-side edit must be guarded by the `xrr_engine_bridge.h` predicates (`xrr_is_host()`, `xrr_is_mirror_npc(id)`, `xrr_is_player_dummy(id)`, session-active checks) so the baseline code path is byte-for-byte unchanged when xrRazom is inactive. Prefer `xrr_engine_bridge.h` free-function injection for non-trivial logic (keeps engine files clean); keep inline engine edits minimal, guarded, and commented as xrRazom.

---

## Architecture principle: align with vanilla, don't reinvent it

When a sync does markedly **more** than vanilla does for the same visible effect — spawning/destroying entities where vanilla flips the active slot, force-placing items, hand-rolling a state machine the engine already runs, `GE_DESTROY`-ing things under live objects — treat that over-complexity as a symptom of an **architectural mismatch**, not the normal cost of the feature. When a fix needs *yet another* guard / retry / strip / defer layered on a hand-rolled engine substitute, stop and align with the vanilla mechanism (inventory slot switch, `strapped_mode`, natural `OnActiveItem`/`OnHiddenItem` show-hide) instead of adding another patch. Two sources of truth for one engine concept (two systems both populating a mirror's weapon) is the same smell. Most of the recent commit history has been unwinding early-development syncs that fought the engine — don't add to that pile; surface the mismatch and fix the model.

## How to work here

**Push back.** If a simpler approach exists, say so. Disagreeing with the ask, out loud, before building it is wanted here. (Routine ambiguity: decide it and state the assumption — the harness already covers when to ask.)

**Simplicity first.** Minimum code that solves the problem, nothing speculative — no unrequested features, no abstractions for single-use code, no "flexibility" nobody asked for, no error handling for impossible cases. If 200 lines could be 50, rewrite it. This is *align with vanilla*, turned on your own code.

---

## Build & deploy

**Never run `build.ps1` or MSBuild unprompted — the user triggers builds. Run one only when the user explicitly asks for a build.**

```powershell
# Default: build DX11-AVX + deploy scripts, exe, GNS dlls to both test installs
.\build.ps1

# Script-only change (no C++ touched):
.\build.ps1 -SkipBuild

# Other configs:
.\build.ps1 -Config DX11
.\build.ps1 -All          # all DX8..DX11-AVX
```

Toolchain: MSVC v143, Win10 SDK 10.0.22621.0, `/std:c++17`.  
Solution: `src/engine.sln`, project: `src/xrGame/xrRazom/xrRazom.vcxproj`.

Deploy targets — **two, not three**: the host and peer 1 install roots. Both are
`$HostRoot` / `$PeerRoot`, defaulting to `D:\Games\Anomaly xrRazom\` and
`D:\Games\Anomaly xrRazom Peer\`.

⚠ **Install roots are per-machine.** The defaults live at the top of `build.ps1`
/ `build_gamma.ps1`; a machine that differs overrides only the changed lines in
**`build.local.ps1`** (repo root, gitignored, dot-sourced by both scripts —
`$HostRoot`, `$PeerRoot`, `$RemoteRoot`, `$GammaRoot`, `$GameRoot`,
`$GammaPeerRoot`, `$RemoteGammaRoot`, `$RemoteGameRoot`, `$MSBuildPath`). Every
concrete path below is therefore the *default*, not a guarantee — **read
`build.local.ps1` before trusting one**, on this or any other checkout.

⚠ **A peer-2 install (e.g. `D:\Games\Anomaly xrRazom Peer - Copy\`) is NOT a
deploy target** — `build.ps1` has no knowledge of it and must be updated by hand
for a three-machine run. It drifts silently and routinely. **Before trusting any
multi-peer log, compare `bin\AnomalyDX11AVX.exe` timestamps across all installs**
— a peer on a stale build produces a log that looks valid and answers a
different question.

**`-Remote`** adds the second physical machine (192.168.88.210) over SMB, in
both scripts: `build.ps1 -Remote` → `\\192.168.88.210\d\Anomaly xrRazom Peer`
(gets exactly what the local peer gets), `build_gamma.ps1 -Remote` →
`\\192.168.88.210\d\Anomaly` + MO2 at `\\192.168.88.210\d\GAMMA` (the host
deploy, incl. modlist registration; its peer flatten, if any, is its own).
Close Mod Organizer **on that machine too** — it can't be detected from here.

**GAMMA test environment:** `.\build_gamma.ps1` — same switch philosophy (`-SkipBuild` for script-only; `-SkipFlatten` for fast iteration; `-UA`/`-XrMPE` optional MO2 mods; `-Zip` release artifact). Host = the real GAMMA install (MO2 `D:\GAMMA`, gamePath `D:\Anomaly`): exes + loose companion gamedata go into `D:\Anomaly`, xrRazom's gamedata becomes the single top-priority MO2 mod "xrRazom Co-op". Peer = `D:\Games\Anomaly GAMMA Peer`, a hardlink-flattened materialization of the MO2 VFS merge, launched directly without MO2. Full model in the script header. The manual-build rule applies to this script too.

**Script edits:** always edit `xrRazom/gamedata/scripts/` in the repo. Never touch `D:/Games/.../gamedata` directly — `build.ps1 -SkipBuild` mirrors the folder (adds, updates, **prunes**; any scratch file in the source dir WILL deploy).

## Logs

**Sandboxie was removed 2026-07-21.** There is no `C:\Sandbox\...` path any more;
every install writes its log in place, at `<install root>\appdata\logs\xray_riabk.log`.
The roots below are the **defaults** — a machine with a `build.local.ps1` override
puts the same log under its configured root instead, so resolve the root first:

- **Host:**   `$HostRoot` → `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- **Peer 1:** `$PeerRoot` → `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- **Peer 2:** (hand-managed, may not exist) `D:\Games\Anomaly xrRazom Peer - Copy\appdata\logs\xray_riabk.log`
- **GAMMA host:** `$GameRoot` → `D:\Anomaly\appdata\logs\xray_riabk.log`
- **GAMMA peer:** `$GammaPeerRoot` → `D:\Games\Anomaly GAMMA Peer\appdata\logs\xray_riabk.log`
- **Remote peer** (192.168.88.210, `-Remote`): `\\192.168.88.210\d\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- **Remote GAMMA** (192.168.88.210, `-Remote`): `\\192.168.88.210\d\Anomaly\appdata\logs\xray_riabk.log`

The remote pair carries the **same filename** as the local installs and arrives
over SMB, so the `cwd="…\bin"` attribution rule below is not optional there — an
`\\192.168.88.210\…` log is trivially mistaken for a local one once it has been
copied anywhere.

⚠ **The engine TRUNCATES the log on every launch** — one `Detected CPU` header
per file, never appended. The next session destroys the previous one's evidence,
so **archive all logs before relaunching** when a run is worth keeping.

The on-disk log fully flushes only on clean exit (main menu → Quit, never
Alt-F4); while the game is running the most recent lines stay buffered.

Reading them:

- Attribute every line to a machine **before** reasoning — identify each install
  from its own `steam init context: cwd="…\bin"` line rather than the path you
  opened, so a stale file cannot masquerade as a fresh one.
- PowerShell matching is case-insensitive by default, and `release` contains
  `lease`. Anchor patterns on their `[xrRazom][…]` prefix; `[regex]::Matches` is
  case-sensitive when that matters.
- Read whole logs as line arrays, not as one `-Raw` blob: a `[^\r\n]*<id>[^\r\n]*`
  regex over a 3 MB string backtracks catastrophically and hangs.
- Use the `log-errors` / `log-events` skills (host) and the
  `peer-session-triager` agent (host + peer together).

---

## GAMMA mod-issue triage

GAMMA co-op work happens here on `develop`, on the single-threaded engine — deliberately: it is the most stable test environment. GAMMA is a mod set, not an engine variant, so it gets no branch of its own. Multithreading is the one branch-worthy difference: a nice-to-have that lives on `develop-mt` (formerly `develop-gamma`); MT-origin failures (races, tick-ordering, MT-only crashes) are investigated and fixed on that branch only and never mix into mod-compat work here. The flow is `develop` → `develop-mt`; an MT-side fix worth having on both is cherry-picked back individually.

GAMMA co-op runs against ~577 active mods; we have no full map of what can break where. **The end goal of GAMMA support is not support for individual mods — that is the inevitable by-product — but a flexible, robust mod-support architecture: adding support for the next mod should reuse what already exists, not add to it.** Every mod-related problem goes through explicit triage — never jump straight to a fix:

1. **Investigate the issue.** Find the actual root cause first: host + peer logs, the offending mod's source under `D:\GAMMA\mods\<name>\`, our hook surface (`docs/gamma/HOOK_SURFACE.md`). Prior inventory and verdicts: `docs/gamma/INVESTIGATION_RESULTS.md`, `docs/gamma/BLOCKER_PLAN.md`. Name the mod and the mechanism before classifying anything.

2. **Classify it** — dedicated mod patch, or a general xrRazom gap in mod support?
   - **Mod-specific:** the mod does something only it does; patching it locally is the whole fix.
   - **General gap:** a *class* of mod behaviour we don't handle (exemplar: B4 — peer-side `alife():release` sweeps from `actor_on_update`; one structural guard covers every mod in the class). If several mods could trigger the same failure, it's a gap — prefer the structural fix over per-mod patches. This is the align-with-vanilla principle applied to mod support.

3. **Fix per class:**
   - **Mod patch** → `xrr_patch_*.script` / config override. One dedicated patch per mod — never fold several mods into a shared patch file.
   - **Gap fix** → a structural change in xrRazom proper, in its own clean commit — never mixed with mod patches.

**Protocol changes for mod compat must generalize.** If a compat fix seems to need a new RPC, first look for the general mechanism: extend an existing message (sub-action byte, sentinel flag — see *Message protocol*) or design one message that covers the whole *class* of mod behaviour. Per-mod, non-reusable wire cases are how we drown. Improving the network layer is welcome — but the design gets thought through and stated out loud before a slot is minted.

---

## xrRazom C++ layout

`src/xrGame/xrRazom/` holds all own code. One line per subsystem folder below — `ls` the folder for its current file list (the set changes often, so it is **not** enumerated here). Listed files are the non-obvious *anchors* worth knowing by name.

- **core/** — engine bridge, serialisation, Lua glue. Anchors: `xrr_engine_bridge.h` (the *only* header engine files include), `xrr_buf.h` (`XrrWriter`/`XrrReader`), `xrr_lua_call.h` (u64-safe Lua helpers).
- **net/** — transport + RPC. Anchors: `xrr_net_rpc.h` (`XrrMsgType` enum + `AiStateMask` + `XrrRpcDispatcher`), `xrr_net_rpc.cpp` (all inbound handlers — `dispatch_one` switch), `xrr_net_manager.h/cpp` (the `XrrNetManager` singleton = `XrrNet()`), `xrr_net_manager_send.cpp` (generic outbound RPCs), `xrr_transport.*` (Steam SDK **or** standalone GNS), `xrr_net_handshake.*` (HELLO + config fingerprint). `xrr_rpc_*.cpp` = per-domain inbound handler groups.
- **player/** — the peer avatar. Anchors: `xrr_proxy_stalker.*` (`CProxyStalker` entity), `xrr_player_manager.*` (netid↔proxy registry), `xrr_peer_db.*` (persistent peer data + save sidecar).
- **mirror/** — peer-side clones of the host's online NPCs. Anchors: `xrr_mirror_registry.*` (the mirror set), `xrr_mirror_apply.*` (apply incoming NPC state to a mirror).
- **sync/** — one `xrr_<domain>_sync.*` per replicated subsystem (container, trade, pda, physics, artifact, telekinesis, heli, relation, route, encyclopedia, achievement, world objects, …). `xrr_mirror_map.*` is host-ID adoption + id diagnostics (ids are shared host ids — the translation map it's named for is gone); `xrr_pstor_*` is the pstor (persistent-storage) serializer.
- **ai/** — `xrr_ai_broadcast.*`: the per-tick `ALIFE_NPC_STATE_BULK` delta encoder.

---

## Engine injection pattern

Engine files `#include "xrRazom/core/xrr_engine_bridge.h"` — that is the **only** xrRazom header they see. All injection points are free functions declared there:

```cpp
bool xrr_is_host();
bool xrr_is_mirror_npc(u16 id);
bool xrr_is_player_dummy(u16 id);
bool xrr_is_mirror_torch_item(u16 id);
void xrr_on_object_net_spawn(CGameObject*);
void xrr_on_entity_die(CGameObject*);
void xrr_send_peer_npc_hit(u16 target_client_id, const SHit&);
void xrr_relay_npc_hit_to_peer(u16 target_local_id, const SHit&);
// ... (see xrr_engine_bridge.h for full list)
```

**Never use `Local()` / `Remote()` flags to detect xrRazom mirrors** — those gate dormant vanilla MP paths. Use `xrr_is_mirror_npc(id)` / `xrr_is_player_dummy(id)` instead.

Key engine files that call xrRazom: `Level_start.cpp`, `Actor.cpp`, `Actor_Network.cpp`, `CustomMonster.cpp`, `entity_alive.cpp`, `alife_update_manager.cpp`, `alife_storage_manager.cpp`, `CGameObject::net_Spawn`, `CEntityAlive::Die`, `CSoundPlayer::play()`.

---

## Message protocol

**`XrrMsgType`** (enum class, u8) is defined in `src/xrGame/xrRazom/net/xrr_net_rpc.h`. The enum is grouped into logical sections and numbered contiguously (no gaps) — append a new type at the **end of its matching section**.

> **Don't cache slot numbers or the protocol version.** The next-free `XrrMsgType` slot is canonical **only** in `xrr_net_rpc.h`; `XRR_PROTOCOL_VERSION` only in `xrr_net_handshake.cpp`. They move nearly every feature — read them at the source. (A deliberately-stale convenience copy lives in the `reference-wire-slots-and-proto` memory; it is not authoritative.)

**Reuse before minting a slot:**

- *Sentinel flags* when the wire shape + logical domain match exactly — e.g. `ALIFE_NPC_SCRIPT_ANIM` uses `flags=0xFF` for "clear all", `0xFE`/`0xFD` for prop attach/detach (name field carries the prop section).
- *Leading sub-action byte* to group same-domain variants under one message — e.g. `MAP_SPOT_DELTA` (role/faction/sterrain/stash add+remove), `MONSTER_ABILITY_EFFECT` (`effect_type`), `MONSTER_CONTROL_EDGE` (jump/rotation/psy/threaten edges).

**Adding a message — four symmetric changes:**

1. `xrr_net_rpc.h` — enum entry (with comment)
2. `xrr_net_manager_send.cpp` (or `xrr_net_manager.cpp`) — writer (outbound RPC method)
3. `xrr_net_rpc.cpp` — reader (`dispatch_one` switch case)
4. `xrr_net_client.script` / `xrr_net_server.script` — Lua handler (if needed)

**Wire format:** `XrrWriter` / `XrrReader` from `xrr_buf.h`. The `XrrMsgType` byte is prepended by `XrrRpcDispatcher::send_reliable` / `send_unreliable` — don't put it in the payload vector.

**Handshake:** `xrr_net_handshake.cpp` owns the `HELLO` exchange. Its first byte is `XRR_PROTOCOL_VERSION` — bump it on any HELLO wire-format change so a stale install rejects cleanly instead of mis-parsing. HELLO also carries a trailing `u32` config fingerprint (CRC32 over the entire merged `pSettings`, computed once in `xrr_local_config_fingerprint()`); the host hard-rejects a peer whose fingerprint differs (mod/addon mismatch) via `CloseConnection`, and the reason string surfaces on the peer through `m_pending_error` → `PendingError()` polled in `ui_main_menu:Update`.

**`u64` in Lua bindings:** luabind cannot bind `u64` directly, and `lua_Number` (double) truncates real Steam IDs (~57 bits) at the 53-bit mantissa boundary — a round-trip silently corrupts the low bits. Use the decimal-string helpers in `core/xrr_lua_call.h`:

- `xrr_lua_push_u64_str(L, v)` — direct push from RPC handlers
- `xrr_str_to_u64(s)` — parse from a luabind `pcstr` parameter
- For luabind return values, use a function-static `char buf[32]` + `snprintf` returning `const char*` (luabind copies into a Lua string before returning)

Never use `lua_pushnumber(L, (lua_Number)netid)` or take a `double netid` parameter — that's the bug we keep regressing into.

**`AiStateMask`** (also in `xrr_net_rpc.h`): delta bits for `ALIFE_NPC_STATE_BULK`. Only set bits are serialised. `PLAYER_RADIATION`, `PLAYER_LEAN`, `PLAYER_SHOTS` are player-proxy-specific.

---

## Lua scripts

`xrRazom/gamedata/scripts/` — `ls` for the full set. Anchors:

- `xrr_core.script` — init, module registration.
- `xrr_callbacks.script` — lifecycle callbacks (`actor_on_first_update`, etc.).
- `xrr_net_client.script` / `xrr_net_server.script` — peer-side / host-side RPC handlers.
- `xrr_binder_player.script` — `CProxyStalker` Lua binder.
- `modxml_xrr_options.script` — the Options → xrRazom page (three sub-pages) + the keybind-group dxml injection. The 16 settings themselves are **engine console variables** owned by `src/xrGame/xrRazom/core/xrr_settings.h` and registered in `console_commands.cpp`; nothing is mirrored into Lua. Read one with `get_console_cmd`, write one with `exec_console_cmd` + `cfg_save`.
- `ui_main_menu.script` — main-menu override (host/join UI).
- `xrr_patch_*.script` — per-domain vanilla monkey-patches (quests, weather, anomalies, activatables, pda, inventory, …). Patch vanilla here via `module.ClassName` — never edit `deps/` (reference-only, never deployed).

**Cross-script globals:** write `_G.MyName = value`; read as `MyName`. Never use `setfenv` on xrRazom modules.

**Lua accessor objects** (registered in `xrr_net_script.cpp`):

| Accessor | Lua type | Backed by | Purpose |
| --- | --- | --- | --- |
| `XrrNet()` | `XrrNetType` | `XrrNetManager` | Session / connection / config |
| `XrrPlayers()` | `XrrPlayersType` | facade → `XrrNetManager` | Peer proxy, animation, save/load |
| `XrrMirrors()` | `XrrMirrorsType` | facade → `MirrorRegistry` | Mirror NPC ID lookup |
| `XrrAlife()` | `XrrAlifeType` | facade → `XrrNetManager` | Entity lifecycle, ID mapping, tasks |
| `XrrWorld()` | `XrrWorldType` | facade → sync modules | Weather, anomalies, interactables, containers |

There is no `_G.GameManager` global — scripts call `XrrNet()` (and the other accessors) directly.

**DLL → Lua → DLL round-trips are forbidden.** If C++ fires a Lua callback and that callback's only work is to call back into C++ (XrrNet / XrrPlayers / engine methods), that is a loop — move the logic to C++.

**Heavy sync logic belongs in C++.** Lua gets only essentials: callbacks, MCM, thin wrappers. Promote Lua prototypes to C++ when they need performance, stability, or closure from Lua's scripting environment.

---

## Runtime topology

- `XrrNetManager::instance()` — singleton; Lua sees it as `XrrNet()` (session/config only).
- `XrrNetManager::is_host()` — true on the server-side process. `IsGameTypeSingle()` is always true in Anomaly; ignore it entirely.
- The GNS poll thread calls `enqueue()` on the inbound queue. `dispatch_pending()` drains it on the main game tick (`XrrNetManager::update`).
- Join is two-phase: Phase A = host sends bulk snapshots; `JOIN_PRE_COMPLETE` closes Phase A and opens the peer's first-update gate. Phase B = real-time delta stream begins.
- Player proxies: host spawns a `CAI_Stalker`-backed `CProxyStalker` per peer. Peer sees a local mirror of this stalker. `XrrNetManager::register_player_dummy` / `release_player_dummy` track the `netid ↔ host_id ↔ client_id` mapping.
- Mirror NPCs: peer spawns local `CAI_Stalker` clones of host's online entities. `MirrorRegistry` tracks them. State delivered via `ALIFE_NPC_STATE_BULK` (unreliable, per-tick delta-encoded).

---

## Configs & assets

```
xrRazom/gamedata/
  configs/mod_system_xrr_attachments.ltx  ← weapon attachment overrides
  configs/mod_system_xrr_proxy.ltx        ← proxy stalker profile
  configs/text/eng|rus/ui_xrrazom.xml     ← UI strings
  meshes/actors/modded_stalker_animations/ ← OMF animation assets for peer proxy
```

Unpacked vanilla configs for reference: `D:\Playground\anomaly_unpacked\configs\` (+ `scripts\` — **base game only**, none of the overlays below).

**Repo-root `gamedata/`** is the engine's own companion gamedata — upstream "modded exes" script/config side (`axr_main` override, `callbacks_gameobject` engine→Lua callbacks, dxml, options UI). `build.ps1` packs it into `db/mods/00_modded_exes_gamedata.db0` in the installs. Don't forget it exists: it overrides base scripts at runtime.

Runtime script override chain (highest wins):
1. base `db/configs/*.db0` (≈ the `D:\Playground\anomaly_unpacked` reference)
2. `db/mods/*.db0` — `00_modded_exes` = **repo-root `gamedata/`**, `10_fdda` / `11_ua` / `12_xrmpe` = `3rd party mods\*\gamedata`
3. loose install `gamedata\` = deployed `xrRazom/gamedata/` + MCM

When hunting live script behaviour, search all three layers — the repo already contains layers 2–3 as plain files (repo-root `gamedata/`, `3rd party mods/`, `xrRazom/gamedata/`), so grep those before unpacking anything. To unpack a `.db0`: `"D:\Games\Anomaly xrRazom\tools\converter.exe" -unpack -xdb -dir <out> <file.db0>`.

---

## Commit discipline

**Do not commit before the user has tested the change in-game.** "Implement this" ≠ "commit this". Wait for an explicit commit instruction after in-game verification.
