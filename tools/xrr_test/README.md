# Scripted in-game tests

Dev-only. Nothing under `tools\` is staged, so none of this reaches a release or dev zip.

```powershell
.\test.ps1 -Test tools\xrr_test\tests\smoke.lua          # host only
.\test.ps1 -Test tools\xrr_test\tests\smoke.lua -Peer    # host, then peer joins over LAN
.\test.ps1 -Test tools\xrr_test\tests\squad_rows.lua -Peer -Gamma   # GAMMA host via MO2 + flattened peer
```

`-Gamma` takes the host from `$XrrGammaEnvs` (`-GammaEnv <name>`, default the Default row),
launched with `ModOrganizer.exe -p <$XrrGammaProfile> run <exe> -a <args>`, and the peer from
`$XrrGammaPeerRoot`. Deploy with `build_gamma.ps1` first; the test's `save` must exist in the
GAMMA game's `appdata\savedgames`. An MO2 the run started is closed at the end.

`test.ps1` copies `modxml_xrr_test.script` into the deployed install(s), launches with
`-ltx xrr_test.ltx -nointro -xrr_role <role> -xrr_test "<file>"`, waits for exit
(killing stragglers at `-TimeoutSec`), removes the runner, and copies the logs to
`_build\_test\<stamp>-<test>\`. Exit code 0 only if every role logged `DONE ok`
and no `FATAL ERROR`, then exited cleanly: its log ends with
`[xrLogger] InternalCloseLog called` and the process returned 0. A role that
passed but failed that last check is reported as `CRASH at exit`.

## Test file

```lua
return {
    save      = "<host save name>",   -- loaded from the host's main menu
    connect   = "127.0.0.1:27015",     -- optional, peer's target
    timeout   = 300,                   -- seconds from the role's first update
    join_timeout = 300,                -- host waits this long for -Peer peers before host(t)
    peer_grace = 120,                  -- host waits this long for peers to quit first
    keep_open = false,                 -- true: don't quit at the end (debugging)
    host = function(t) ... end,
    peer = function(t) ... end,        -- runs after the join settles
}
```

Role functions run as coroutines from `actor_on_update`, so they can block:

| call | effect |
| --- | --- |
| `t.wait(sec)` | sleep in game time |
| `t.wait_until(pred, sec, what)` | poll `pred()` each tick; fail on timeout |
| `t.check(cond, name, detail)` | log `PASS name` / `FAIL name: detail`, keep going |
| `t.fail(msg)` | log `FAIL msg` and abort the role |
| `t.cmd(c)` | run a console command |
| `t.log(msg)` | log a `[xrr_test]` line |

Every line is flushed immediately, so a crashed run still shows how far it got.
Saves are per-machine; a test's `save` must exist in the host install.

A test that reads its own log mid-run (`pstor_caps.lua`, `save_load_cut.lua`) must:
- name the file `xray_<os.getenv("USERNAME")>.log`: `user_name()` can read `player` on a
  peer, while the file keeps the Windows user's name it was opened with;
- call `flush()` and then `t.wait(1)` before reading: `flush()` only asks the logger thread.

A host save load sends each peer through the main menu on a live link (the DETACH
rebuild); the runner reconnects a peer only when `XrrNet():IsConnected()` is false.
