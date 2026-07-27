# Handoff brief: shared-ID-space pivot session

> ## ⛔ SUPERSEDED 2026-07-25 — HISTORICAL ONLY. DO NOT FOLLOW.
>
> Every operational instruction below is now wrong:
>
> - **The worktree it names does not exist.** `D:\Playground\prison\xray-monolith-pivot`
>   and branch `refactor/shared-id-space` (last commit e47dbe9e5) are stale
>   leftovers, safe to delete.
> - **The work moved into the MAIN working copy**
>   (`D:\Playground\prison\xray-monolith-xrRazom`), on branch
>   **`refactor/shared-id-space-refactor`**. The main copy is NOT on `develop`.
> - **Wave 0 is long shipped.** As of 2026-07-27: Waves 0/0.5/1 and Wave 2
>   Stages 0–5 are all shipped and gate-passed, proto **65**.
>
> Current entry points: `xrr_shared_id_space.md` for design rationale,
> **`xrr_track_b_possession.md` for live status** (canonical), and
> `xrr_multipeer_log_analysis_prompt.md` for the next gate.
>
> The branch rules and repo conventions in §"Branch rules" / §"Non-negotiable
> repo conventions" below are still accurate and still binding — in particular
> **never push the branch** and **never run builds or commit unasked**.

You are working in the **pivot worktree** (`D:\Playground\prison\xray-monolith-pivot`,
branch `refactor/shared-id-space`). The main working copy at
`D:\Playground\prison\xray-monolith-xrRazom` stays on `develop` for parallel
bug-fixing — you never touch it. This brief is self-contained because this
session does not load the main copy's memory directory.

## Mission

Execute the shared-ID-space plan: **read `docs/plans/xrr_shared_id_space.md`
in full before any code** — it is the approved-for-exploration design (Track A:
peer reserves host alife IDs; Track B: item possession refactor). Start with
**Wave 0** (§7) and stop for user review at each wave gate.

Wave 0 scope (no behavior change, no wire change):
1. `bIsFree` probe on the ID generator (`src/xrGame/id_generator.h`).
2. Bounded `tfGetID` overload + floor/ceiling plumbing — present but **armed by
   nothing** (`xrServer::PerformIDgen`, `src/xrGame/xrServer.h:177`).
3. Host high-water telemetry: log max live ID + virgin-tail position at
   session start, to size the partition point `F` (§8 risk 1).
Gate: solo smoke test, byte-identical behavior. The user runs all builds and
all in-game tests.

## Branch rules (critical)

- **NEVER push `refactor/shared-id-space` to origin.** The design is not
  public yet. All commits stay local until the user says otherwise.
- Rebase onto `develop` regularly to absorb bug fixes:
  `git fetch . develop && git rebase develop` (develop advances in the main
  working copy; same `.git`, so no fetch from origin needed).
- Commit per completed+user-tested step, same style as history
  (`refactor(ids): …`, `feat(ids): …`).

## Non-negotiable repo conventions (normally carried by memory)

- **User triggers all builds.** Never run `build.ps1` or MSBuild. Script-only
  change → user runs `.\build.ps1 -SkipBuild`.
- **Do not commit before the user has tested in-game** and explicitly says
  commit. Solo smoke gates included.
- **Deploy target is shared** with the develop copy (both `build.ps1` deploy to
  `D:\Games\Anomaly xrRazom\` + Peer install). Coordinate with the user about
  which branch is currently installed; Wave 0 needs only a solo host run.
- Engine files may only include `xrRazom/core/xrr_engine_bridge.h`; inject via
  free functions declared there, self-gating, byte-identical when inactive.
- **Never** use `Local()`/`Remote()` to detect mirrors; `IsGameTypeSingle()`
  is always true in Anomaly — ignore it. Use `xrr_is_mirror_npc(id)` /
  `xrr_is_player_dummy(id)`.
- `XrrMsgType` slots are canonical only in `src/xrGame/xrRazom/net/xrr_net_rpc.h`
  (enum currently ends 0x9F, next free 0xA0). `XRR_PROTOCOL_VERSION` is
  canonical only in `xrr_net_handshake.cpp` (currently 59). Bump on ANY wire
  change — Wave 0 must have none.
- luabind cannot carry u64: Steam netids cross the Lua boundary only as
  decimal strings (`core/xrr_lua_call.h` helpers). Never `lua_Number`.
- Script edits go in repo `xrRazom/gamedata/scripts/` only — never edit
  `D:/Games/...` directly; `xrRazom/deps/` is reference-only, patch vanilla
  via `xrr_patch_*.script`.
- Heavy sync logic lives in C++; Lua gets callbacks/MCM/thin wrappers only.
  No DLL→Lua→DLL round-trips.
- Online entity release must use GE_DESTROY (`xrr_release_entity`), never
  `alife->release()` on an online object.
- Simplicity first: if a change needs another guard/retry/defer layered on a
  hand-rolled substitute for a vanilla mechanism, stop and align with the
  vanilla mechanism instead (that principle is the reason this pivot exists —
  see plan §2.1).

## Key code anchors

- `src/xrGame/id_generator.h` — `CID_Generator::tfGetID(requested)`; the
  requested-ID branch is battle-tested (save-load re-reserve, offline switch).
- `src/xrGame/xrServer.h:177` — `PerformIDgen`; generator geometry at :144.
- `src/xrGame/alife_simulator_base.cpp:108` — the peer-side fresh-mint
  hardcode (`PerformIDgen(0xffff)`) Track A parameterizes.
- `src/xrGame/xrRazom/sync/xrr_mirror_map.*` — the translation layer this
  plan ultimately deletes (Wave 4; do not touch before then).
- `src/xrGame/xrRazom/sync/xrr_container_sync.cpp` — the seam inventory of
  plan §2.1 lives here; later waves collapse it. Read-only for Wave 0/1.

## Logs (for gate verification)

- Host: `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`
- Peer: `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`
- Log flushes fully only on clean exit; recent lines stay buffered while the
  game runs.

## Working style

State assumptions explicitly; read the actual engine source before coding
against it; if the plan disagrees with what the code says today, surface the
mismatch instead of silently adapting. Report failures as failures. Track the
wave gates as a checklist and never let one pass silently.
