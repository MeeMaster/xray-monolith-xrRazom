# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this repo is

xrRazom is a peer-to-peer co-op networking layer bolted onto STALKER Anomaly (xray-monolith engine). Its own code lives in `src/xrGame/xrRazom/` (C++) and `xrRazom/gamedata/scripts/` (Lua), and it modifies engine files where that is the right place — added methods (e.g. `CWeaponMagazined::RefillMagazineForMirror`), gated branches (e.g. the mirror path in `CAI_Stalker::OnItemDrop`), engine fixes, and engine features.

### Engine edits: three kinds

Sort every engine edit by one test: **is it correct with no co-op session at all?**

- **Co-op hook** — no: it is only right because a host, peer or mirror exists. Gate it on the `xrr_engine_bridge.h` predicates (`xrr_is_host()`, `xrr_peer_world()`, `xrr_is_npc_mirror(obj)`, `xrr_is_remote_authored(obj)`, `xrr_is_player_dummy(id)`, session-active checks) so solo runs the upstream path. Non-trivial logic goes behind a bridge free function; the engine file keeps a call and a few lines, commented as xrRazom.
- **Engine fix** — yes, it corrects a defect (crash, race, use-after-free, plainly wrong behaviour). Ungated and inline, with no xrRazom include, in its own `fix(engine):` commit that carries no co-op work, so it stays portable to upstream as-is.
- **Engine feature** — yes, an intended change or extension that solo is better for, e.g. one actor animation state machine serving both the avatar and the third-person actor, or MP paths the engine never finished. Ungated, in its own commit. Where a solo player would notice and might not want it, prefer a config default that keeps upstream behaviour.

Every ungated behaviour change — fix or feature — gets a row in `docs/engine/upstream-divergence.md` in the same commit. An edit that is neither gated nor recorded there is a defect: gate it, record it, or restore upstream.

**Formats are stricter.** A save, spawn or wire format change never spends upstream's version numbers (`SPAWN_VERSION` and its kin): extend with a length-checked trailing field or tag that an upstream reader never reaches, so neither side misreads the other's saves when upstream bumps its own version.

Merge cost comes from hunk size inside upstream functions, not from whether a hunk is gated: a 100-line gated block conflicts on every merge, a one-line fix does not. "Engine feature" is no way around *align with vanilla* below — extending what the engine left unfinished qualifies; rewriting a working vanilla mechanism because co-op found it awkward is a co-op hook in disguise.

---

## Architecture principle: align with vanilla, don't reinvent it

When a sync does markedly **more** than vanilla does for the same visible effect — spawning/destroying entities where vanilla flips the active slot, force-placing items, hand-rolling a state machine the engine already runs, `GE_DESTROY`-ing things under live objects — treat that over-complexity as a symptom of an **architectural mismatch**, not the normal cost of the feature. When a fix needs *yet another* guard / retry / strip / defer layered on a hand-rolled engine substitute, stop and align with the vanilla mechanism (inventory slot switch, `strapped_mode`, natural `OnActiveItem`/`OnHiddenItem` show-hide) instead of adding another patch. Two sources of truth for one engine concept (two systems both populating a mirror's weapon) is the same smell. Most of the recent commit history has been unwinding early-development syncs that fought the engine — don't add to that pile; surface the mismatch and fix the model.

## How to work here

**Push back.** If a simpler approach exists, say so. Disagreeing with the ask, out loud, before building it is wanted here. (Routine ambiguity: decide it and state the assumption — the harness already covers when to ask.)

**Simplicity first.** Minimum code that solves the problem, nothing speculative — no unrequested features, no abstractions for single-use code, no "flexibility" nobody asked for, no error handling for impossible cases. If 200 lines could be 50, rewrite it. This is *align with vanilla*, turned on your own code.

**Subagents:** allowed — review is an especially good use. Always pass an explicit `model:`: sonnet for bulk, search, and mechanical work; opus for tasks that require real thinking — never Fable. If a fan-out is going to need a big number of agents, warn the user before starting.

---

## Build & deploy

**Never run `build.ps1` or MSBuild unprompted — the user triggers builds. Run one only when the user explicitly asks for a build.**

`.\build.ps1` builds DX11-AVX, stages and deploys to every Default target; `-SkipBuild` for a script-only change. The other switches (`-Config`, `-All`, `-To`, `-Mod`, `-MCM`) are documented in the script header.

Toolchain: MSVC v143, Win10 SDK 10.0.22621.0, `/std:c++17`.  
Solution: `src/engine.sln`, project: `src/xrGame/xrRazom/xrRazom.vcxproj`.  
The steps live in `lib/` (`xrr-common`, `-compile`, `-pack`, `-stage`, `-deploy`, `-gamma`, `-fomod`); `build.ps1` / `build_gamma.ps1` / `release.ps1` are sequence and switches only.

⚠ **Install roots are per-machine and the repo guesses none.** They exist solely
in **`build.local.ps1`** (repo root, gitignored, dot-sourced by
`Initialize-XrrBuild`): `$XrrDeployTargets` — one `@{ Name; Root; Default }` row
per install — plus `$XrrGammaEnvs` (`@{ Name; Mo2; Game; Default }`) and
`$XrrGammaPeerRoot`. `build.local.example.ps1` documents every setting. **Read
`build.local.ps1` before trusting any concrete path below**, on this or any other
checkout — a fresh clone compiles and packs with no local config, and simply
never deploys.

**`-To <names>`** picks targets by name, Default or not; omit it and every
`Default` row is deployed to. A typical setup has `host` + `peer` as Default and
extra installs (a second peer, an SMB share on another machine) as opt-in rows — so
an extra install is a row rather than something hand-managed. A missing target root
is a hard error, so a deploy never silently writes nowhere; but **an opt-in target
only receives what a run names it in**, so before trusting a multi-peer log compare
`bin\AnomalyDX11AVX.exe` timestamps across the installs involved.

**GAMMA test environment:** `.\build_gamma.ps1` — same philosophy (`-SkipBuild` for script-only; `-SkipFlatten` for fast iteration; `-Mod ua,xrmpe` optional MO2 add-ons; `-Zip` release artifact) and the same `-To <names>`, over `$XrrGammaEnvs` (typically `host` Default and an opt-in row for another machine — close Mod Organizer **on that machine too**, it can't be detected from here). Host = the real GAMMA install (MO2 at the row's `Mo2`, gamePath `Game`): exes + loose companion gamedata go into `Game`, xrRazom's gamedata becomes the single top-priority MO2 mod "xrRazom Co-op". Peer = `$XrrGammaPeerRoot`, a hardlink-flattened materialization of the MO2 VFS merge, launched directly without MO2 and always driven from the first `-To` environment. Full model in the script header. The manual-build rule applies to this script too.

**Script edits:** always edit `xrRazom/gamedata/scripts/` in the repo. Never touch an install's `gamedata` directly — deploy overlays the staged tree and **prunes** every `*.script` the stage doesn't carry (configs/textures are overlaid, not pruned); any scratch file in the source dir WILL deploy. Script subfolders (`scripts/mod_patches/`) are source organisation only: `Get-XrrFlatGamedata` (`lib/xrr-common.ps1`) hoists them into a flat `scripts\` for every deploy, zip and MO2 mod, and a name clash across folders is a build error.

## Logs

Every install writes its log in place, at `<install root>\appdata\logs\xray_<windows user>.log`
(no sandbox redirect exists; the engine's `-overlaypath <dir>` re-roots `$logs$` and `$app_data_root$`,
but it has never been tried in co-op).
Resolve the roots from `build.local.ps1` — never from memory: vanilla installs =
the `Root` of the matching `$XrrDeployTargets` row; GAMMA host = the
environment's `Game` in `$XrrGammaEnvs`; GAMMA peer = `$XrrGammaPeerRoot`. A log
directory may also hold stale files from an old username — trust the freshest
mtime, not the first name match.

An install on another machine carries the **same filename** as the local ones and
its log arrives over SMB, so the `cwd="…\bin"` attribution rule below is not optional there — a remote
log is trivially mistaken for a local one once it has been copied anywhere.

⚠ **The engine TRUNCATES the log on every launch** — one `Detected CPU` header
per file, never appended. The next session destroys the previous one's evidence,
so **archive all logs before relaunching** when a run is worth keeping. The
`.bkp` beside the `.log` is the *previous* session — the only way to check
whether a warning pre-dates a change.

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
- Use the `log-errors` / `log-events` skills (host), `log-health` (a long session's
  health, segment by segment, per level) and the `peer-session-triager` agent
  (host + peer together).

---

## GAMMA mod-issue triage

All work — GAMMA co-op included — happens on `develop-mt`, the multi-threaded engine and the only maintained line; its upstream is `themrdemonized/all-in-one-vs2022-wpo-mt`. The single-threaded `develop` is frozen: no commits, no cherry-picks in either direction. GAMMA is a mod set, not an engine variant, so it gets no branch of its own. MT-origin failures (races, tick ordering, MT-only crashes) are ordinary work now, but they land in their own commits — never mixed with mod patches or gap fixes. `release.ps1` cuts the release from this checkout alone — one engine, no ST build.

GAMMA co-op runs against ~577 active mods; we have no full map of what can break where. **The end goal of GAMMA support is not support for individual mods — that is the inevitable by-product — but a flexible, robust mod-support architecture: adding support for the next mod should reuse what already exists, not add to it.** Every mod-related problem goes through explicit triage — never jump straight to a fix:

1. **Investigate the issue.** Find the actual root cause first: host + peer logs, the offending mod's source under the GAMMA MO2 root's `mods\<name>\` (`Mo2` in `build.local.ps1`), our hook surface (`docs/gamma/HOOK_SURFACE.md`). Prior inventory and verdicts: `docs/gamma/INVESTIGATION_RESULTS.md`, `docs/gamma/BLOCKER_PLAN.md`. Name the mod and the mechanism before classifying anything.

2. **Classify it** — dedicated mod patch, or a general xrRazom gap in mod support?
   - **Mod-specific:** the mod does something only it does; patching it locally is the whole fix.
   - **General gap:** a *class* of mod behaviour we don't handle (exemplar: B4 — peer-side `alife():release` sweeps from `actor_on_update`; one structural guard covers every mod in the class). If several mods could trigger the same failure, it's a gap — prefer the structural fix over per-mod patches. This is the align-with-vanilla principle applied to mod support.

3. **Fix per class:**
   - **Mod patch** → `scripts/mod_patches/xrr_patch_*.script` / config override. One dedicated patch per mod — never fold several mods into a shared patch file. Exception: a mod's redundant world-init on the peer (a first-run spawner, a release sweep) is muted by one row in the shared `xrr_patch_peer_world_init.script`, not a file of its own.
   - **Gap fix** → a structural change in xrRazom proper, in its own clean commit — never mixed with mod patches.

**Protocol changes for mod compat must generalize.** If a compat fix seems to need a new RPC, first look for the general mechanism: extend an existing message (sub-action byte, sentinel flag — see *Message protocol*) or design one message that covers the whole *class* of mod behaviour. Per-mod, non-reusable wire cases are how we drown. Improving the network layer is welcome — but the design gets thought through and stated out loud before a slot is minted.

---

## xrRazom C++ layout

Why the code is cut this way, and what `XrrNetManager` still owns: `docs/guides/code_architecture.md`. Known structural debt, not to be added to: `docs/known-debt.md`. Contributor rules in short: `CONTRIBUTING.md`.

`src/xrGame/xrRazom/` holds all own code. One line per subsystem folder below — `ls` the folder for its current file list (the set changes often, so it is **not** enumerated here). Listed files are the non-obvious *anchors* worth knowing by name.

- **core/** — engine bridge, serialisation, Lua glue. Anchors: `xrr_engine_bridge.h` (the only xrRazom header engine files include, bar the declaration-only boot headers `net/xrr_net_init.h` and `net/xrr_steam.h` in `x_ray.cpp`), `xrr_buf.h` (`XrrWriter`/`XrrReader`), `xrr_lua_call.h` (u64-safe Lua helpers).
- **net/** — transport + RPC. Anchors: `xrr_net_rpc.h` (`XrrMsgType` enum + `AiStateMask` + `XrrRpcDispatcher`), `xrr_net_rpc.cpp` (inbound dispatch — the `dispatch_typed` chain and the residual handlers), `xrr_net_manager.h/cpp` (the `XrrNetManager` singleton = `XrrNet()`), `xrr_transport.*` (Steam SDK **or** standalone GNS), `xrr_net_handshake.*` (HELLO + config fingerprint). `xrr_rpc_*.cpp` = per-domain inbound handler groups.
- **player/** — the peer avatar. Anchors: `xrr_peer_avatar.*` (`CXrrPeerAvatar`, the `CActorMP`-derived entity), `xrr_peer_proxy.cpp` (spawn), `xrr_player_manager.*` (netid↔proxy registry), `xrr_peer_db.*` (persistent peer data + save sidecar).
- **mirror/** — peer-side clones of the host's online NPCs. Anchors: `xrr_mirror_registry.*` (per-mirror state, the spawn/setup queues, the peer-world flag and task shadows), `xrr_mirror_apply.*` (apply incoming NPC state to a mirror).
- **sync/** — one `xrr_<domain>_sync.*` per replicated subsystem (container, trade, pda, physics, artifact, telekinesis, heli, relation, route, encyclopedia, achievement, world objects, …). `xrr_mirror_map.*` is host-ID adoption + id diagnostics (ids are shared host ids — the translation map it's named for is gone); `xrr_pstor_*` is the pstor (persistent-storage) serializer.
- **ai/** — `xrr_ai_broadcast.*`: the per-tick `ALIFE_NPC_STATE_BULK` delta encoder.

---

## Engine injection pattern

Engine files `#include "xrRazom/core/xrr_engine_bridge.h"` — that is the **only** xrRazom header they see (bar the two declaration-only boot headers in `x_ray.cpp`). All injection points are free functions declared there:

```cpp
bool xrr_is_host();
bool xrr_peer_world();                           // a peer's world, until its objects are removed
bool xrr_peer_world_live(const CEntity*);        // ...and alive outside a host-driven Die()
bool xrr_is_npc_mirror(const CObject*);          // CCustomMonster or CAI_Crow in a peer world
bool xrr_is_host_creature_se(const CSE_Abstract*);
bool xrr_is_remote_authored(const CObject*);     // live npc mirror or avatar (class)
bool xrr_is_player_dummy(u16 id);
void xrr_on_object_net_spawn(CGameObject*);
void xrr_on_entity_die(CGameObject*);
void xrr_on_mirror_hit(CGameObject* victim, const SHit&);
void xrr_relay_npc_hit_to_peer(u16 target_local_id, const SHit&);
// ... (see xrr_engine_bridge.h for full list)
```

**Never use `Local()` / `Remote()` flags to detect xrRazom mirrors** — those gate dormant vanilla MP paths. Inside a creature-class method use `xrr_peer_world()` (the class already says "the host's"); in generic code use `xrr_is_npc_mirror(obj)` / `xrr_is_remote_authored(obj)`; avatars by class or `xrr_is_player_dummy(id)`. There is no mirror set: on a peer every `CCustomMonster` and `CAI_Crow` is the host's.

## Engine reference docs

`docs/engine/` holds engine and vanilla behaviour by subject, with xrRazom's additions; each fact names the code it describes. Read the matching doc before changing that area:

- `docs/engine/actor-and-avatar.md` — the actor's movement and health, the peer avatar and how code and Lua see it, hits.
- `docs/engine/mirror-npcs.md` — what a mirror NPC still runs, monster abilities on mirrors, NPC refresh and interpolation, bones and perception on the host.
- `docs/engine/npcs-against-players.md` — how host NPCs choose, hold, see, aim at and shoot a player; the Lua enemy filter; GAMMA stealth.
- `docs/engine/build-configs.md` — which builds evaluate `VERIFY`, what the shipping build does not check, cross-module include paths, the vanilla 1.5.3 commit.
- `docs/engine/alife-objects-ids.md` — ids, spawning and registering, release and destroy, online/offline switching, saving, items.
- `docs/engine/lua-script-env.md` — the Lua VM, globals and namespaces, luabind binding rules, callbacks, monkey-patching (`xrr_patch_*`), engine lifecycle from Lua.
- `docs/engine/networking.md` — network threads, the dispatch pumps and when a message may dispatch, sending and reach, clock sync and weather keyframes, the NPC stream, wire traps.
- `docs/engine/rendering.md` — objects never drawn after a load-time spawn, outfit visuals, attachments and bone callbacks, the first-person camera and HUD.
- `docs/engine/animation.md` — the actor's torso hold clips, full-body gestures, HUD hand animations.
- `docs/engine/physics.md` — corpse and grab physics, ragdoll playback, throws, the live creature's capsule, collision damage.
- `docs/engine/profiling.md` — the `rs_stats` frame profiler, Optick threads in `ProfiledDX11`.
- `docs/engine/threads-timing.md` — the MT frame and what runs on which thread, the scheduler's two queues, Lua on workers, which xrRazom hooks run on a worker (and the rules for a new one), the threading console variables, the level loader, frame time during a join, MT upstream merges. The MT track's standing decisions and merge record are in `docs/mt/`.
- `docs/engine/upstream-divergence.md` — every ungated engine change from upstream (fixes, features, formats) and the ones still owed a gate or a restore; the upstream-merge checklist.
- `docs/engine/ui.md` — script windows and their callbacks, the Lua inventory and trade windows, the main menu, map spots, fonts and HUD text.
- `docs/engine/config-loading.md` — dxml and XML loading, string tables, ltx and DLTX loading, system ini reloads.
- `docs/engine/options-store.md` — the options store and console variables.
- `docs/engine/vanilla-game-logic.md` — info portions and their replication, the encyclopedia funnel, relations and goodwill, the `reset_all_relations` bug, level-transition seams, time events, level sizes.

A new engine or vanilla fact goes into the matching doc, committed with the work that found it — not into memory.

## Subsystem guides

`docs/guides/` holds how each co-op subsystem works: the mechanism, the decisions that stand, the known gaps. Read the matching guide before changing that subsystem:

- `world_sync_overview.md` — how the host's world reaches a peer: the model, the join end to end, the cut, world-wide state; links `world_sync_objects.md` (non-creatures, item facts, restrictors, zones) and `world_sync_creatures.md` (creature rows, MirrorRegistry and the predicates, squads).
- `session_lifecycle.md` — connect, join, transitions, saves, settings, pstor, C++↔Lua.
- `item_sync.md` — one host id per item, the lease, possession, intents, Lua item data, bolts, loot.
- `player_sync.md` — the peer avatar feed, the PeerDb record, faction and goodwill, wounded and rescue.
- `npc_mirror_sync.md` — mirror NPCs: the NPC stream, hits both ways, player-owned hit perks, companions.
- `peer_world_actions.md` — use-intent verbs, Hideout Furniture, placed stashes, live-monster use, the world clock.
- `quest_task_sync.md` — tasks, rewards, info portions, news, achievements, the Bar arena.
- `vehicle_sync.md` — cars, passengers, mounted guns.
- `coop_ui.md` — party panel, map marks, tags, connection health, locked panels.
- `code_architecture.md` — how the C++ is cut and what `XrrNetManager` still owns.

For mod authors and players: `modding_guide.md`, `lua_api.md`, `hosting_guide.md`. GAMMA per-mod notes are in `docs/gamma/mods/`.

A change that alters a mechanism, a standing decision or a known gap updates its guide in the same commit. Code is cited by file + function, never by line number; **†** marks what was not run in-game.

---

## Message protocol

**`XrrMsgType`** slots are declared one row each in `src/xrGame/xrRazom/net/xrr_msg_table.h`; the enum in `xrr_net_rpc.h`, the RPC-stats log names and the join-flow set are macro expansions of that table. **Rows carry no wire value** — the compiler numbers them in row order, so adding a message is one row filed in the section it belongs to, with nothing to look up and nothing to bump. Deleting or moving a row is equally free: `xrr_msg_table_fingerprint()` hashes the row order into `HELLO` and the host rejects a peer whose table differs at the handshake. One row is pinned: `HELLO` itself is matched by raw first byte before that check can run, so it stays row 0 (a `static_assert` in `xrr_net_rpc.cpp` enforces it).

> **Don't cache the protocol version.** `XRR_PROTOCOL_VERSION` is canonical only in `xrr_net_handshake.cpp`. Changing the message *set* needs no bump (the table fingerprint covers it), but changing an existing message's payload — or `HELLO`'s own shape — still does. Read it at the source.

**Reuse before minting a slot:**

- *Sentinel flags* when the wire shape + logical domain match exactly — e.g. `ALIFE_NPC_SCRIPT_ANIM` uses `flags=0xFF` for "clear all".
- *Leading sub-action byte* to group same-domain variants under one message — e.g. `MAP_SPOT_DELTA` (role/faction/sterrain/stash add+remove), `MONSTER_ABILITY_EFFECT` (`effect_type`), `MONSTER_CONTROL_EDGE` (jump/rotation/psy/threaten edges).

**Adding a message — four symmetric changes:**

1. `net/xrr_msg_table.h` — one table row: name, join-flow flag, short log name, comment. The enum, the RPC-stats log name and the join-flow set are all generated from it, so this is the only place a slot is declared.
2. Writer — a **free function in the message's owning domain module**: `void xrr_<domain>_<verb>(XrrNetManager* mgr, …)`, declared in that module's header, defined in its `.cpp`, sending through `mgr->send_rpc_*()` / `mgr->send_to_host_*()`. Name it domain-first (`xrr_<domain>_*`; `xrr_send_<domain>_*` is equally established). The one hard naming rule: it must not collide with an `xrr_engine_bridge.h` entry point — a bridge function and its implementation sharing a name in one TU is a same-TU overload set, which is how `xrr_send_*` / `xrr_relay_*` / `xrr_on_*` names go wrong. It goes on `XrrNetManager` (`xrr_net_manager.cpp`) only if it must touch manager-private state — adding a public accessor to satisfy this rule does not count. Say which private, in the declaration comment.
3. `net/xrr_net_rpc.cpp` or the domain's `net/xrr_rpc_*.cpp` — reader (a case in the `dispatch_typed` chain: pre-gates, the six `xrr_dispatch_*_msg`, the residual switch; `docs/guides/code_architecture.md#inbound-dispatch`)
4. `xrr_net_client.script` / `xrr_net_server.script` — Lua handler (if needed)

**Wire format:** `XrrWriter` / `XrrReader` from `xrr_buf.h`. The `XrrMsgType` byte is prepended by `XrrRpcDispatcher::send_reliable` / `send_unreliable` — don't put it in the payload vector.

**Handshake:** `xrr_net_handshake.cpp` owns the `HELLO` exchange. Its first byte is `XRR_PROTOCOL_VERSION` — bump it on any HELLO wire-format change so a stale install rejects cleanly instead of mis-parsing. HELLO also carries a trailing `u32` config fingerprint (CRC32 over the entire merged `pSettings`, computed once in `xrr_local_config_fingerprint()`); the host hard-rejects a peer whose fingerprint differs (mod/addon mismatch) via `CloseConnection`, and the reason string surfaces on the peer through `m_pending_error` → `PendingError()` polled in `xrr_menu.script`'s `Update`.

**`u64` in Lua bindings:** luabind passes a `u64` through a `lua_Number` (double), which truncates real Steam IDs (~57 bits) at the 53-bit mantissa boundary — a round-trip silently corrupts the low bits (`docs/engine/lua-script-env.md`, luabind binding rules). Use the decimal-string helpers in `core/xrr_lua_call.h`:

- `xrr_lua_push_u64_str(L, v)` — direct push from RPC handlers
- `xrr_str_to_u64(s)` — parse from a luabind `pcstr` parameter
- For luabind return values, use a function-static `char buf[32]` + `snprintf` returning `const char*` (luabind copies into a Lua string before returning)

Never use `lua_pushnumber(L, (lua_Number)netid)` or take a `double netid` parameter — that's the bug we keep regressing into.

**`AiStateMask`** (also in `xrr_net_rpc.h`): delta bits for `ALIFE_NPC_STATE_BULK`. Only set bits are serialised. `PLAYER_RADIATION`, `PLAYER_LEAN`, `PLAYER_VEL`, `PLAYER_PHYS` are player-proxy-specific.

---

## Lua scripts

`xrRazom/gamedata/scripts/` — `ls` for the full set. Anchors:

- `xrr_core.script` — init, module registration, `bind_avatar` (the peer avatar's Lua binder, wired via `[xrr_avatar] script_binding`).
- `xrr_callbacks.script` — lifecycle callbacks (`actor_on_first_update`, etc.).
- `xrr_net_client.script` / `xrr_net_server.script` — peer-side / host-side RPC handlers.
- `modxml_xrr_options.script` — the Settings → xrRazom Co-op page (three sub-pages) + the keybind-group dxml injection. The settings themselves are **engine console variables** owned by `src/xrGame/xrRazom/core/xrr_settings.h` and registered in `console_commands.cpp`; nothing is mirrored into Lua. Read one with `get_console_cmd`, write one with `exec_console_cmd` + `cfg_save`.
- `xrr_menu.script` — the main-menu patch (host/join UI); vanilla's `ui_main_menu.script` is patched, not replaced.
- `xrr_patch_*.script` — per-domain vanilla monkey-patches (quests, weather, anomalies, activatables, pda, inventory, …); the third-party-mod patches live in `mod_patches/`. Patch vanilla here via `module.ClassName` — never edit `deps/` (reference-only, never deployed).

**Cross-script globals:** write `_G.MyName = value`; read as `MyName`. Never use `setfenv` on xrRazom modules.

**No existence guards on what always ships.** Never write `if bind_item then`, `level and level.x`, `XrrNet and XrrNet()` for a base Anomaly module, a repo-root `gamedata/scripts` module, an xrRazom module or an engine global: a shipped module auto-loads on first read and an engine global is registered at VM init, so neither is ever nil (`docs/engine/lua-script-env.md`, auto-load). Guard the module only for a mod that may be absent (`if meat_spoiling then`); check an unlocalized file-local by its field (`bind_item.item_condition`). Two real exceptions: `modxml_*` code gates once on `get_console_cmd(0, "xrr_player_name")` (it runs at the main menu on exes without the xrRazom dll), and `_G.X` names another script publishes (`XrrIsClient`, …) need their guard where they can run before that script.

**Lua accessor objects** (registered in `xrr_net_script.cpp`):

| Accessor | Lua type | Backed by | Purpose |
| --- | --- | --- | --- |
| `XrrNet()` | `XrrNetType` | `XrrNetManager` | Session / connection / config |
| `XrrPlayers()` | `XrrPlayersType` | facade → `XrrNetManager` | Peer proxy, animation, save/load |
| `XrrMirrors()` | `XrrMirrorsType` | facade → `XrrNpcInfoSync` | The companion roster |
| `XrrAlife()` | `XrrAlifeType` | facade → `XrrNetManager` | Entity lifecycle, ID mapping, tasks |
| `XrrWorld()` | `XrrWorldType` | facade → sync modules | Weather, anomalies, interactables, containers |
| `XrrMcm()` | `XrrMcmType` | facade → `XrrMcmSync` | Host-authored MCM settings + the peer's overlay reads |
| `XrrPda()` | `XrrPdaType` | facade → achievement / route / encyclopedia / info-filter / pda sync | The actor's own knowledge and record: once-only grants that replicate without echoing, plus PDA stats and ranking |

There is no `_G.GameManager` global — scripts call `XrrNet()` (and the other accessors) directly.

**DLL → Lua → DLL round-trips are forbidden.** If C++ fires a Lua callback and that callback's only work is to call back into C++ (XrrNet / XrrPlayers / engine methods), that is a loop — move the logic to C++.

**Heavy sync logic belongs in C++.** Lua gets only essentials: callbacks, MCM, thin wrappers. Promote Lua prototypes to C++ when they need performance, stability, or closure from Lua's scripting environment.

---

## Runtime topology

- `XrrNetManager::instance()` — singleton; Lua sees it as `XrrNet()` (session/config only).
- `XrrNetManager::is_host()` — true on the server-side process. `IsGameTypeSingle()` is always true in Anomaly; ignore it entirely.
- Only the main thread reads the sockets and dispatches; the GNS poll thread only runs callbacks. Which pump runs when, and what may dispatch before the world is live: `docs/engine/networking.md`.
- Join is two-phase: Phase A = host sends bulk snapshots; `JOIN_PRE_COMPLETE` closes Phase A. On the peer it is held with the actor-state messages (`is_actor_state_msg`) and replays at the binder's first update, which marks the join complete. Phase B = real-time delta stream begins. What each phase sends: `docs/guides/world_sync_overview.md`.
- Peer avatars: host spawns a `CXrrPeerAvatar` per peer — `CActorMP` → `CActor`, section `[xrr_avatar]`, clsid `XRRAVATR`. Actor-derived, **not** a stalker: it rides the engine's own remote-player machinery, and the spawn force-strips `M_SPAWN_OBJECT_ASPLAYER` so it is an actor-shaped entity that is never THE player. Its script clsid is distinct from `clsid.actor`, so vanilla `IsStalker` / `character_community` don't recognise it — `xrr_patch_common` handles that per site. Peer sees a local copy. `XrrNetManager::register_player_dummy` / `release_player_dummy` track the `netid ↔ avatar id` mapping (one id, the same on host and peer).
- Mirror NPCs: peer spawns local clones of host's online creatures. `MirrorRegistry` holds their per-id state; no list of them exists. State delivered via `ALIFE_NPC_STATE_BULK` (unreliable, per-tick delta-encoded).

---

## Configs & assets

xrRazom's own configs, UI strings and the peer-proxy OMF animations live under `xrRazom/gamedata/` (`ls` it). The peer avatar profile is `configs/mod_system_xrr_proxy.ltx`.

The vanilla configs + scripts are not in the repo; unpack them once into a reference folder outside it, with any install's converter: `<install root>\tools\converter.exe -unpack -xdb -dir <out> <install root>\db\configs\configs.db0`, and the same for `scripts.db0`. Each archive makes its own top folder under `<out>`; the same converter opens any other `.db0` (meshes, levels, `db\mods\`), and its `-flt <mask>` filter is a substring match, not a glob (`-flt ".omf"`, never `"*.omf"`). That tree is the **base game only**, none of the overlays below.

**Repo-root `gamedata/`** is the engine's own companion gamedata — upstream "modded exes" script/config side (`axr_main` override, `callbacks_gameobject` engine→Lua callbacks, dxml, options UI). It ships **loose** everywhere, never packed: `build.ps1` deploys it into the install's `gamedata\`, and every zip (`build.ps1 -Zip`, `release.ps1`, `build_gamma.ps1 -Zip`) carries it as `Anomaly\gamedata\` beside `Anomaly\bin\`. Don't forget it exists: it overrides base scripts at runtime.

Runtime script override chain (highest wins):
1. base `db/configs/*.db0` (≈ the unpacked reference above)
2. `db/mods/*.db0` — `10_fdda` / `11_ua` = `3rd party mods\*\gamedata`
3. loose install `gamedata\` = **repo-root `gamedata/`**, then xrMPE (never packed — an archive loses to every loose file, so under MO2 any mod would override it), then deployed `xrRazom/gamedata/` + MCM over it (no file paths overlap today)

**String tables are not UTF-8.** `configs/text/{eng,rus,ukr}/*.xml` are windows-1251 without a BOM; the Edit tool writes UTF-8 and corrupts every non-ASCII byte already there (all Cyrillic, and eng's `•` bullets), so a table with non-ASCII content is spliced from PowerShell in cp1251, never edited in place — the method is in [`docs/engine/config-loading.md`](docs/engine/config-loading.md#dxml-and-xml-loading). Every new string goes into eng, rus **and** ukr, and the three locales' `<string>` counts must match afterwards.

When hunting live script behaviour, search all three layers — the repo already contains layers 2–3 as plain files (repo-root `gamedata/`, `3rd party mods/`, `xrRazom/gamedata/`), so grep those before unpacking anything.

---

## Commit discipline

**Do not commit before the user has tested the change in-game.** "Implement this" ≠ "commit this". Wait for an explicit commit instruction after in-game verification. A request to "commit", "split into commits" or a "go" never covers untested pieces: leave those in the working tree and say which ones and why.

Commit subject `type(scope): lowercase summary` (`fix`/`feat`/`docs`/`refactor`/`test`, a scope such as `gamma`, `sync`, `join`, `ui`), then a prose body with the mechanism and why. A mod patch and a structural gap fix are separate commits.
