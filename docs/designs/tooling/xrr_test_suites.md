# Scripted test suites: many tests per game launch

Status: stage 1 built. Run on base Anomaly (`base_sample`, a host abort, a peer
abort, a dead peer actor) and on GAMMA (`gamma_29`: 19 tests in 3 launches,
16 min). Part of stage 2 done (the four leave-waiting tests, `pstor_caps`' key);
the rest of stage 2 and stage 3 are proposed.

`test.ps1` launches the game once per test file: host, then peer, join, run, quit.
On base Anomaly that overhead is about 20–25 s. On GAMMA it is minutes, which
makes a full pass over the 55 files in `tools/xrr_test/tests/` an afternoon. This
design lets one launch run an ordered list of tests. It is built for the green
pass, the common case: a test that aborts ends its launch, and the remainder is
relaunched. Nothing has to keep running after an abort. The `-Test <file>` path
keeps today's behaviour.

## Decisions for the user

1. **What follows an abort, crash or stall in test *k*.** Proposed: `test.ps1`
   relaunches the remainder from *k+1* on its own, so an unattended GAMMA pass
   finishes. Each relaunch starts past the test that ended the last one, so it
   cannot loop. `-NoRelaunch` stops after the first launch and prints the
   `-From` line instead. A `t.check` failure is not an abort: the launch goes on.
2. **Merges and splits:** the four in §Merges and splits, nothing more.
3. **Tests that restart the Lua VM** (level change, save load, new game, peer
   rejoin) keep a launch of their own. Resuming a suite after a restart is not
   proposed.
4. **One fixture per environment.** Holds for the 19 `29` tests in `gamma_29`:
   on GAMMA's `test_place` each finds what it needs, and the failures below are
   not fixture problems. Not yet checked for the `29` tests outside that suite.
   Today tests name `29` or `test_place`.
   Proposed: a suite names its fixture, and a test's `save` is only its default
   for a single run. Unproven: only four tests have archived GAMMA runs, and some
   `29` tests need level content (`activatables_wraps` a door and a button,
   `campfire_matches` and `lua_cpp_batch1` a campfire, `quest_reward_fixes` an
   online stalker). If the shared tests do not all pass on one fixture, they take
   two launches, one per save, and the counts below grow by one.

## What a launch costs

From the runs in `_build/_test/`, timestamped since `test.ps1` forces
`log_timestamps 1` (the GAMMA installs had it off).

| Run | Base Anomaly | GAMMA |
| --- | --- | --- |
| launch → host `READY` | 10–15 s | 103–122 s |
| launch → peer joined, first test | 20–34 s | 166–177 s |
| `smoke` (3 s of test) | 27 s host + peer | 83 s host only |
| `rescuer_downed_mid_hold` | 98 s | 320 s |

So a GAMMA host + peer launch spends about 3 min before its first test. The 48
files that give a verdict take 48 launches today, about 2.5 h of loading. Under
this design they take 10 launches, about 30 min of loading. Measured: the 19
tests of `gamma_29` ran in 3 launches (two aborts relaunched the rest) in 16 min.

## The tests by slot

The slot is decided by hand and recorded only by where a test sits in a suite file.

| Slot | Tests |
| --- | --- |
| **first**: needs the peer's first actor update, so it must be test 1 | `peer_emission_managers`, which snapshots the managers at file load |
| **shared**: runs anywhere in a launch | `activatables_wraps`, `avatar_state_identity`, `avatar_weapon_slot`, `campfire_matches`, `code_hygiene`, `corpse_gates`, `creature_mirror_fixes`, `deferred_deadlines`, `despawn_request`, `downed_player_targeting`, `gamma_furniture_pickup`, `gamma_gift_after_create`, `gamma_item_mdata_riders`, `gamma_patch_fixes`, `gamma_stealth_per_player`, `irc_preconditions`, `is_enemy_peer_identity`, `item_possession`, `item_sync_gaps`, `lua_cpp_batch1`, `lua_cpp_batch2` (without its session-end tail), `mirror_lifecycle`, `net_dispatch_fixes` (without its teardown checks), `paw_switched_off_task` (host only), `peer_release_and_patch_guards`, `peer_save_load`, `pstor_caps`, `quest_reward_fixes`, `rescuer_downed_mid_hold`, `session_rules`, `smoke`, `squad_rows`, `squad_task_giver`, `task_shadow`, `upstream_2026_10_11`, `world_actions_fixes`; then, last, `new_storylines_scanner` |
| **end**: asserts on how the launch ends, so it must be the last test | `peer_leaves` (new, §Merges and splits), `player_record` (the peer's actor dies), `host_ends` (the `reader_guards` + `session_end` merge) |
| **alone**: restarts the VM, or breaks what follows it | `level_transition`, `gamma_dao_regen`, `save_load_cut`, `gamma_offline_item_state`, `corpse_join`, `new_game_ends_session`, `refused_change_level` |
| **probe**: measures; its checks only confirm the measurement ran. Not in a regression suite | `aim_point_offset`, `is_enemy_cost`, `pda_ranking`, `npc_stream_budget`, `devtools_profile`, `gamma_coop_profile` |
| **tool** | `repl` |

The GAMMA regression pass is 10 launches:
- **Launch 1:** `peer_emission_managers`, the shared tests, then `peer_leaves`.
- **Launch 2:** `player_record`.
- **Launch 3:** `host_ends`.
- **Launches 4–10:** the 7 `alone` tests, one each.

**Notes on the slots.**
- **`refused_change_level` runs alone.** After its refused `LOAD_LEVEL` the
  peer still applies the discarded `WORLD_CREATE`'s riders (info portions, actor
  pstor, Jupiter shadows), and the next test's peer no longer finds the host's
  avatar. Reproduced twice, on GAMMA, with `net_dispatch_fixes` after it; that
  test passes alone. Whether the host then treats the peer as on Jupiter is not
  yet confirmed †.
- **`new_storylines_scanner` goes last** because it jumps the clock to 21:30 and
  fails if its story tasks already exist.
- **Leave waits:** `activatables_wraps`, `campfire_matches`, `session_rules` and
  `lua_cpp_batch1` end their host function by waiting for
  `GetPeerCount() == 0`, only so that clearing their keys cannot race the peer's
  last read. They are shared once that wait becomes `t.peers_done()` (§Runner).

## What breaks when tests share a launch today

- **The VM restart reruns from the top.** A host that drops to the menu reloads
  the fixture, and the runner starts again. In a suite this would silently rerun
  every earlier test.
- **The test file is loaded twice.** `on_menu` calls `load_spec()` for `save`
  and `connect`, so file-scope code also runs in the menu VM. `start_role` then
  loads the file again in the game VM.
- **Some test files act when they are loaded.** `level_transition` wraps
  `news_manager.send_tip`, `gamma_dao_regen` wraps two DAO functions, and
  `peer_emission_managers` snapshots the managers. All three run at file load.
- **The end of a test is the end of the launch.** The runner quits when the role
  function returns, and the host waits for peers to leave. Four shared tests wait
  for that departure themselves (§The tests by slot).
- **A runner key is reused.** `pstor_caps` uses `xrr_t_go`, the runner's own go key.
  - Other key names repeat across tests: `xrr_test_ids` in 6, `xrr_test_phase`
    and `xrr_t_phase` in 4 each, and others.
  - That only matters after an abort, because every test clears its own keys
    when it finishes, and an abort ends the launch here.
  - A peer holds at most 32 vars, a cap enforced on the host and on the peer
    (`xrr_net_script.cpp`). The runner's 2 keys count against it.
    `player_record`, the one test that probes the cap, already tolerates them.
- **Three log scans have no start mark.** Most log-reading tests take a mark
  first. The exceptions read the whole log: `deferred_deadlines`
  (`check_no_drops`), `lua_cpp_batch1` and `lua_cpp_batch2`. In a shared launch
  they would see earlier tests' lines.
- **Leaks on success.**
  - Console variables: `downed_player_targeting` and `rescuer_downed_mid_hold`
    leave `g_god off` and `xrr_rescue 1`, and `mirror_lifecycle` and `squad_rows`
    leave `xrr_rpc_stats 1`, which is harmless.
  - Corpses: `corpse_gates`, `item_sync_gaps`, `mirror_lifecycle` and
    `session_end` never release theirs.
  - Actors: some tests leave an actor teleported. `downed_player_targeting`
    leaves the peer about 400 m away.
  - Inventory and money: matches from `campfire_matches`, money from
    `quest_reward_fixes`, the peer's rank from `code_hygiene`.
- **No stall is caught.** The coroutine and its deadline run only from
  `actor_on_update`, which a dead actor never gets. That is why `player_record`
  ends in the same tick as its kill. Today `test.ps1`'s `-TimeoutSec` is the only
  backstop, for a whole launch.

## Runner

Changes to `modxml_xrr_test.script` and `test.ps1`.

**Suite file.**
- `tools/xrr_test/suites/<name>.txt` has a first line `save <name>`, then one
  test file name per line, in run order. Base Anomaly and GAMMA get separate
  files, so nothing in a test says which environment it needs.
- `test.ps1 -Suite <name>` runs it as one launch. It passes the list with
  `-xrr_suite "<file>"` and the fixture with `-xrr_save`, so the menu never loads
  a test file.
- A full pass is several `test.ps1 -Suite` calls, one per launch: a wrapper
  script, or a few lines.
- Remote roles copy the listed test files into the run folder, as they copy the
  one file today.

**Loop and barrier.**
- Test 1 loads at `start_role`, where today's single test loads. That keeps a
  `first` test's file-scope code at the peer's first update. Every later test
  loads at its own `BEGIN`.
- The host starts test *k* by setting `xrr_t_go = <run>|<k>` on every peer. This
  is today's go, with an index added.
- Each peer runs *k*'s peer function and answers `xrr_t_end = <run>|<k>|<status>`.
  A test with no peer function answers at once.
- The host runs its own function, waits for every peer's `xrr_t_end` and moves
  on to *k+1*. Each key has one writer: the host writes `go` and the peer writes
  `end`. The peer stops clearing `go`, which it does today in `run_role`.
- `t.peers_done()` (host) waits for every peer's `xrr_t_end` for *k*. On the
  launch's last test it instead waits for the peers to leave, as today. The four
  leave-waiting shared tests call it before they clear their keys, so they run
  the same alone and in a suite.
- On the launch's last test a peer quits as soon as its function returns, as
  today, and the host's existing wait for peers to leave ends the launch.
- A single `-Test` run is a suite of one, with no cursor.
- Each test body runs in a Lua thread of its own, resumed from the launch's
  coroutine. A luabind callback the engine holds is bound to the thread that set
  it (`docs/engine/lua-script-env.md`, callbacks). With one thread for the whole
  launch, a callback left by an earlier test fired into the thread a later test
  was suspended in. That is how `activatables_wraps` died with
  `cannot resume dead coroutine` as the eleventh test, though it passed alone.

**Abort, timeout and missing peer, all raised inside the test's coroutine.**
- `t.wait` and `t.wait_until` check after each yield, and fail the test with
  today's `error(FAIL, 0)` when:
  - the test's own `timeout`, counted from its `BEGIN`, has passed;
  - on the host, `GetPeerCount()` has dropped below `-xrr_peers` (not inside
    `t.peers_done()` on the last test);
  - on a peer, the host's `go` no longer names *k*.
- The tick loop resumes a sleeping coroutine early once its deadline passes, so
  a test asleep in `t.wait` also hears it.
- Because the failure is raised as an error, each test's own `pcall` and
  `guarded` restores run unchanged (`refused_change_level`, `activatables_wraps`,
  `session_rules`, `lua_cpp_batch2`).
- An abort ends the role: `DONE aborted`, then quit. The other roles notice
  through the conditions above, or the `test.ps1` watchdog catches them.

**Restart marker.** Each role writes `<run>|<k>` to `cursor` in its run folder:
the `-xrr_repl` directory, which already exists per role, locally and remotely.
If a world comes up and the cursor already names a test, that test is charged
`ABORTED world restarted` and the launch ends.

**Home reset.** Between tests each role puts its own actor back where test 1
started, facing the same way, at health 1. It is three lines, and it covers the
most common leak: an actor left far away or hurt. Other leaks are fixed in the
tests themselves (§Test fixes).

**Report and watchdog** (`test.ps1`).
- The runner logs `[xrr_test][<role>] BEGIN <test> timeout=<s>` and
  `END <test> ok|failed|aborted failures=N`. `PASS` and `FAIL` lines keep their
  format and belong to the open `BEGIN`.
- `test.ps1` prints one row per test, with each role's verdict.
- **Per-test clock.** `test.ps1` reads the open `BEGIN`'s timeout from each log.
  When that plus 60 s passes, it kills the launch and charges the open test
  `STALLED`. This catches a dead actor, a hung load screen and a runner that
  never ticks.
- **Exit watchdog.** Once any role has exited, the others get 60 s. The rule
  `test.ps1` applies after the host exits today then covers any role.
- **Crash.** A crashed role charges the open test `CRASH`. The rest are
  relaunched per decision 1. The exit-time checks (`DONE ok`,
  `InternalCloseLog`, exit code) still apply to each launch.
- **Options.** `-From <test>` starts a suite at a test. `-Isolated` runs each
  test of a suite in its own launch, to tell a real failure from a leak between
  tests.
- **Timeout.** In suite mode `-TimeoutSec` defaults to the sum of the test
  timeouts plus a load allowance. The per-test clock is what normally fires
  first.

## Test fixes

These are small hand edits, done once:
- **The four leave-waiting tests:** replace the `GetPeerCount() == 0` wait with
  `t.peers_done()`.
- **`pstor_caps`:** rename its `xrr_t_go`.
- **`deferred_deadlines`, `lua_cpp_batch1`, `lua_cpp_batch2`:** take a log mark
  before scanning.
- **`downed_player_targeting`, `rescuer_downed_mid_hold`:** restore `g_god` and
  `xrr_rescue` in their own restore path.
- **The tests that leave corpses:** release them, or accept them; nothing else
  reads them back.

## Merges and splits

Batching separate tests is where the time goes. A merge saves seconds and costs
failure isolation, so there are only these four:

- **`reader_guards` + `session_end` → `host_ends`.**
  - Both repeat the same three checks: the reset seen on the peer, the host no
    longer hosting, the host playing on solo.
  - Their setups differ: gear, money and a dropped item, or a live mirror and a
    corpse.
  - They use different fixtures (`29` and `test_place`), and `reader_guards`'
    gear and money checks depend on its fixture's sidecar, so the merged test
    must run on the suite fixture first.
  - `reader_guards`' header names `Malformed message` as its subject, but nothing
    checks it. `test.ps1` fails this launch if that line appears.
- **`peer_leaves` (new).** It takes the two tails that need a departure:
  - `lua_cpp_batch2`'s session-end blob check;
  - `net_dispatch_fixes`' teardown counts (`Peer disconnected` once, no
    `RELIABLE SEND FAILED`, no `(unregistered)`).

  Both originals then become shared. Each could end its own launch only if it
  ran last.
- **`smoke`** is the first shared test in every suite file, not a prologue. It
  needs no code.

Clusters that repeat a setup stay separate tests, because each checks different
code behind the same setup:
- squad ahead + goodwill: `squad_rows`, `squad_task_giver`, `irc_preconditions`,
  `creature_mirror_fixes`;
- a stalker killed into a corpse: `corpse_gates`, `item_sync_gaps`,
  `mirror_lifecycle`, `session_end`, `lua_cpp_batch2`;
- peer crouch, weapon and fire: `avatar_state_identity`,
  `gamma_stealth_per_player`, `aim_point_offset`;
- peer downed at 0.08 health: `downed_player_targeting`,
  `rescuer_downed_mid_hold`.

## Stages

1. **Runner and report** (§Runner).
   - Prove the single `-Test` path gives the same verdicts as before.
   - Run a five- or six-test suite on base Anomaly: `smoke`,
     `peer_release_and_patch_guards`, `despawn_request`, `item_possession`,
     `squad_task_giver`, `session_rules`.
   - Run each `29` test alone on the GAMMA suite fixture, which settles decision 4.
2. **Test fixes, the merges and splits, and the suite files** for base Anomaly
   and GAMMA. Then the first full GAMMA pass, which also measures what
   `log_timestamps` now records.
3. **Only if stage 2's numbers ask for it:**
   - a helper library for the roster, spawn, log and phase code repeated across
     tests (45 files walk the roster by hand). It saves no launches, and every
     test it touches needs re-verifying on both environments;
   - multi-launch suite files;
   - log scans that apply to every launch;
   - resuming a suite after a VM restart.

## Findings from the first GAMMA runs

Each failure was rerun alone on GAMMA to tell a real failure from a leak between tests.

| Test | Alone | Finding |
| --- | --- | --- |
| `deferred_deadlines` | fails | The peer logs `[xrRazom][PDA] gave up on role srv=… spot=ui_pda2_mechanic_location`: a deferred PDA role gives up on GAMMA. Open. |
| `session_rules` | aborts | Fair Fast Travel's `utils_catspaw_mapspots.script:135` calls `pairs(nil)` on the `get_all_mapspots` result while the test runs. Open, for mod triage. |
| `pstor_caps` | failed, now passes | The test matched the host's PeerPstor line by the lowercased nickname; GAMMA's default `Peer` is logged as typed. Fixed in the test. |
| `activatables_wraps` | passes | Died in a suite with `cannot resume dead coroutine`. Fixed in the runner (one Lua thread per test). |
| `net_dispatch_fixes` | passes | Fails right after `refused_change_level`; that test now runs alone. |
| `item_possession` | — | Aborted once ("the dropped gift on the ground"), passed in the same slot in another run. Intermittent, not yet looked at. |
| `is_enemy_peer_identity` | — | Its "verdicts mostly agree" threshold failed once on base Anomaly (10 of 28 differ, 7 allowed). Intermittent. |

## Risks

- **A long launch puts more at stake per crash.** Launch 1 runs about 25 min of
  tests †. The relaunch from *k+1* bounds the loss to the test that crashed.
- **Leaks the home reset does not cover:** world state, inventory, money, rank,
  the clock and story state. Mitigation: a fixed order, so a leak reproduces;
  `-Isolated` to bisect; and the tests that change what they cannot restore run
  last.
