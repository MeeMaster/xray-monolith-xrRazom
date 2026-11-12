# Contributing to xrRazom

The rules a change has to meet before it lands. [CLAUDE.md](CLAUDE.md) holds the full working rules
(architecture, protocol, build, logs); this page is the part a contributor needs, with links instead of
repeats.

## Before you change something

- Read the guide for the subsystem you touch (`docs/guides/`, listed in CLAUDE.md "Subsystem guides") and
  the engine doc for the area (`docs/engine/`, CLAUDE.md "Engine reference docs"). A change that alters a
  mechanism, a standing decision or a known gap updates that guide in the same commit.
- Prefer the vanilla mechanism over a hand-rolled substitute (CLAUDE.md "Architecture principle"). Structural
  debt that is known and deliberately not fixed yet is listed in
  [docs/known-debt.md](docs/known-debt.md); don't add to it.
- Mod-compat problems are triaged first: name the mod and the mechanism, then decide whether it is a
  mod patch or a general gap (CLAUDE.md "GAMMA mod-issue triage").

## Engine edits

Sort every engine edit by one test: is it correct with no co-op session at all?

- **No → co-op hook.** Gate it on the `xrr_engine_bridge.h` predicates, so solo runs the upstream path.
- **Yes → engine fix or engine feature.** Ungated, in its own commit with no co-op work in it, and with
  a row in [docs/engine/upstream-divergence.md](docs/engine/upstream-divergence.md) in the same commit.

A save, spawn or wire format change never spends upstream's version numbers. Details and examples:
CLAUDE.md "Engine edits: three kinds".

## Rules that are easy to break

- **Mirrors and avatars:** never detect them with `Local()` / `Remote()`, which gate dormant vanilla MP
  paths. Use `xrr_peer_world()`, `xrr_is_npc_mirror(obj)`, `xrr_is_remote_authored(obj)` or
  `xrr_is_player_dummy(id)` (CLAUDE.md "Engine injection pattern").
- **`u64` in Lua:** a Steam id passed through a Lua number loses its low bits. Cross the boundary as a
  decimal string with the helpers in `src/xrGame/xrRazom/core/xrr_lua_call.h`; never
  `lua_pushnumber(L, (lua_Number)netid)` or a `double netid` parameter (CLAUDE.md "Message protocol").
- **New messages:** one row in `net/xrr_msg_table.h`, a writer in the owning domain module, a reader in
  the dispatch chain, and a Lua handler if needed. Reuse an existing message (sentinel flag, sub-action
  byte) before adding one (CLAUDE.md "Message protocol").
- **Strings:** every new string goes into `eng`, `rus` and `ukr`. The tables are windows-1251; splice
  them as [docs/engine/config-loading.md](docs/engine/config-loading.md#dxml-and-xml-loading) describes,
  never save them as UTF-8.
- **Scripts:** edit `xrRazom/gamedata/scripts/` in the repo, never an install's `gamedata`.

## Testing

A code change is done when it has run in-game in a real session: a host and at least one peer, on
installs deployed from your build (`build.ps1`, set up through `build.local.ps1`; see
[README.md](README.md)). `check-cpp.ps1` is a quick parse-and-typecheck of the C++ you changed without
a build. Scripted host + peer tests run through `test.ps1` (`tools/xrr_test/README.md`).

Say in the commit or PR what was run and what was not. In docs, **†** marks what was not run in-game.

## Commits

- Subject `type(scope): lowercase summary`: `fix`, `feat`, `docs`, `refactor` or `test`, with a scope
  such as `sync`, `join`, `ui`, `gamma`, `engine`. The body is prose: the mechanism and why.
- One concern per commit. An engine fix, an engine feature, a mod patch, a structural gap fix and an
  MT-origin fix each go in a commit of their own.
- Work happens on `develop-mt`. Don't commit binaries.
- Cite code in docs and commit bodies by file and function, never by line number.
