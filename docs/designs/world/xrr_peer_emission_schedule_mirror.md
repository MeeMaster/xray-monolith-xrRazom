# Peers have no emission schedule — the pre-blowout countdown is never replicated

Status: **implemented and verified in-game 2026-08-26** (GAMMA host + peer,
protocol 88). The diagnosis in §2 was code-read only when written; a pre-fix
run then reproduced it exactly — host played all five crow stages, peer played
none. Post-fix, gates G1, G2 and G4 pass (§9); G3, G5 and G6 remain unrun.

Trigger: `11- Preblowout Murder - Ethylia` warns of an incoming emission with
crow calls. It works on the host and not on peers. Context:
[xrr_patch_weather.script](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script),
[item_sync.md, stash reads](../../guides/item_sync.md#stash-reads-the-world-m_data-mirror) (the
self-healing host-owned-mirror pattern reused here).

## 1. How the mod works

One file, `gamedata/scripts/surge_manager.script`, a full override. Diffed
against `xrRazom/extracted/vanilla_scripts/surge_manager.script` it adds exactly
three things:

1. Six `crow*` entries in `self.blowout_sounds` (`:134-139`), pointing at
   `ambient\blowout\cut\{close,closemedium,medium,prettyfar,far,veryfar}`.
2. `play_sound_radius(sndobj, radius, min, max)` (`:549`) — picks a random
   bearing, offsets `db.actor:position()` by 1000 m along it, `play_at_pos`.
3. A **pre-surge block** (`:621-657`) inside `CSurgeManager:update()`, in the
   `not self.started` branch, plus a `presurge_played` reset in `end_surge`
   (`:347`).

The whole trigger is one expression, evaluated once per real second:

```lua
if(math.abs(self._delta - g_time:diffSec(self.last_surge_time)) < presurge_time) then  -- 360 game-sec ≈ 60 real-sec at 6×
```

Five latched stages (`presurge_played[1..5]`, module upvalue, reset only in
`end_surge`) fire crows at closing bearings as the countdown drains. Nothing
else — no callbacks, no hooks, no state of its own.

So the mod is a pure **reader of the countdown to the next emission**: `_delta`
(game seconds until the next surge, measured from the anchor) and
`last_surge_time` (the anchor CTime).

`265- NPCs Die in Emissions for Real` also ships a `surge_manager.script` but is
disabled in both GAMMA profiles, so Preblowout Murder's copy is the live one.

## 2. Root cause — xrRazom replicates emission *edges*, never the *schedule*

| what | carried | where |
| --- | --- | --- |
| `active` (start/end edge) | yes | [xrr_net_manager_send.cpp:849](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:849) |
| `inited_time` (start anchor) | yes | same, trailing Y/M/D/h/mi/s |
| join snapshot of both | yes | `xrr_collect_emission_state` [xrr_patch_weather.script:122](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:122) → [xrr_join_sync.cpp:400](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:400) |
| **`_delta`** | **no** | — |
| **`last_surge_time` / `last_psi_storm_time`** | **no** | — |

`grep -rn "_delta\|last_surge_time" src/xrGame/xrRazom/ xrRazom/gamedata/scripts/`
returns nothing related. The peer applies what it does get by force-starting its
own manager and overwriting `inited_time`
([xrr_patch_weather.script:143](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:143)).

So on a peer those two fields are a **private, locally-randomized schedule**, and
it diverges three independent ways:

- **Independent draw.** `new_surge_time` does
  `self._delta = math_random(freq/2*3600, freq*3600)`. Host and peer each draw
  their own. Even if both end an emission on the same synced clock second, the
  next countdowns differ by up to `freq/2` hours of game time *by construction*.
- **Foreign anchor at join.** `last_surge_time` comes from the peer's own save,
  while the clock it is diffed against is the host's (adopted via `TIME_SYNC`).
  `diffSec(last_surge_time)` is typically already far past `_delta + 360`, so
  `math.abs(...) < 360` is false from the first tick — silence.
- **Frozen countdown.** When the peer's countdown expires, `update()` falls
  through to `self:start()`, which the peer patch no-ops
  ([xrr_patch_weather.script:400](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:400)).
  Neither `_delta` nor `last_surge_time` advances. Only a host emission *ending*
  (the peer runs its own `end_surge` → `new_surge_time`) re-anchors it.

Player-visible: the host is warned; the peer gets either nothing, or one crow
volley at a random offset announcing a blowout that never comes, while the real
one arrives silent.

## 3. What is not broken

The emission itself is correctly replicated and should stay untouched:

- `started`, `inited_time`, the surge stages (siren at `diff_sec>=25`, waves,
  weather fx) all run on the peer off the host's anchor.
- `bind_anomaly_zone.script:307`, `bind_stalker.script:68`,
  `bind_stalker_ext.script:338` read `started` / `inited_time` / `finalize` only.
- The anabiotic ride-out, the `time_forwarded` latch on host-applied time
  advances, and the peer's `end_surge` lifecycle are all already handled in
  `xrr_patch_weather.script`.

The gap is strictly the *pre*-emission countdown.

## 4. Classification — general gap, not a mod patch

Per the GAMMA triage rules this is a class of behaviour, not something only
Preblowout Murder does. Other readers of the same two fields, all broken on a
peer today:

| consumer | line | effect on peer |
| --- | --- | --- |
| `dynamic_news_manager:ReportNextEmission` | vanilla `:1792`; the **live** copy is `116- Dialogues Expanded`'s at `:1795` | PDA/radio "emission expected in N hours" reports a fabricated N |
| `psi_storm_manager:new_psi_storm_time` | vanilla `:136-137`; two overrides ship it — `19- Horror Overhaul` and `G.A.M.M.A. Short Psi Storms`, both `:132-135`, identical schedule structure (modlist order decides which is live) | psi-storm scheduling deconflicts against a phantom surge window |
| `WeatherManager:change_period` | `level_weathers.script:247` | `pre_blowout_period` set on bogus input (visible effect masked by host-driven weather, since only `select_weather` is suppressed on the peer) |
| Preblowout Murder crows | `:621` | this ticket |

A per-mod patch for the crows leaves the other three broken. The fix belongs in
xrRazom proper, in its own commit, with no mod-specific code.

## 5. Design — extend the emission anchor with the schedule

Feed the peer's **stock** scheduler the host's numbers and let every consumer —
vanilla, modded, present and future — read the truth from vanilla's own fields.
Align with vanilla: do not intercept the mod, do not mint a per-mod message.

**Contract:** on a peer, `_delta` and `last_surge_time` /
`last_psi_storm_time` are host-owned read-only mirrors. The peer never writes
them; the host's value is authoritative.

### 5.1 Wire — reuse `EMISSION` / `EMISSION_SYNC_WITH`

Same logical domain, same shape, no new slot. Append after the existing
`inited_time` components:

```
u32  delta                            -- game seconds
u16 Y, u8 M, u8 D, u8 h, u8 mi, u8 s  -- last_*_time anchor
```

11 bytes; `EMISSION` grows to 20. Components only, no clock arithmetic — same
reason already documented at
[xrr_net_manager_send.cpp:851](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:851)
(`generate_time()` cannot take a negative second offset). Reader keeps the
existing tolerant-tail pattern in `handle_emission` /
`handle_emission_sync_with`
([xrr_rpc_world.cpp:223](../../../src/xrGame/xrRazom/net/xrr_rpc_world.cpp:223), `:324`).

Bump `XRR_PROTOCOL_VERSION` (currently 87,
[xrr_net_handshake.cpp:16](../../../src/xrGame/xrRazom/net/xrr_net_handshake.cpp:16))
so a stale install is rejected rather than mis-parsing.

### 5.2 The trap: the schedule must ship when *no* emission is running

This is the half that would silently no-op the whole feature. Both sides
currently short-circuit on `active`:

- `xrr_collect_emission_state` zeroes all seven slots when `not mgr.started`
  ([xrr_patch_weather.script:126-135](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:126)).
- `xrr_apply_emission` returns immediately on `not active`
  ([xrr_patch_weather.script:143](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:143)).

The countdown is only interesting precisely when nothing is running. Both must
be restructured so the `inited_time` half stays gated on `active` and the
schedule half is always emitted and always applied.

This is the load-bearing fix, not a detail: it *is* the join seed. The join
`emission()` is **Phase B** — sent after `JOIN_PRE_COMPLETE`, dispatched only
once the peer's first-update gate has opened
([xrr_player_manager.cpp:114-131](../../../src/xrGame/xrRazom/player/xrr_player_manager.cpp:114))
— and it follows `time_sync()` on the same ordered reliable stream, so the
anchor is never measured against the wrong clock. Being post-gate, though, means
the peer's surge loop is already ticking on its private save-loaded schedule
when the seed lands — see §10, the schedule-received gate. Everything else in §5
is plumbing around this one gate.

The join collector's flat array therefore grows from 7 to 14 numbers per
manager — surge `[1..14]`, psi `[15..28]` — and the layout comment at
[xrr_join_sync.cpp:396-399](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:396)
moves with it.

### 5.3 Host send points — one dirty check, not a list of hooks

The schedule is mutated from more than one place: `new_surge_time` (reached from
`end_surge` and from `skip_surge`), and the `time_forwarded` correction written
straight into `update()` (`self._delta = 3*3600 + diffSec(...)`). Enumerating
them means the next mod that pokes `_delta` silently reopens this bug.

Instead the host compares the two fields against what it last sent, once per
second, in a host `update()` override on each manager (mirroring the peer
override that already exists at
[xrr_patch_weather.script:408](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:408)),
and sends on change. Seven integer compares per manager per second — cheaper than
the `WORLD_MDATA` rotation already shipping. The existing edge sends from the
host `start` / `end_surge` overrides (`:290`, `:297`) stay as they are; the
dirty check simply also covers them.

This is not new machinery: `WORLD_MDATA` on this branch is the same shape — a
periodic diff against the bytes peers were last *sent*
([xrr_world_mdata.cpp:22](../../../src/xrGame/xrRazom/sync/xrr_world_mdata.cpp:22),
`:131`). §5.3 is that pattern applied to two integers. Triggering on value
change rather than on an event edge is also what makes the deferred
`time_forwarded` rewrite safe — see §7's `TIME_SYNC` entry for why every
edge-based carrier misses it.

### 5.4 Peer apply

`xrr_apply_emission` assigns `mgr._delta = delta` and rebuilds the anchor CTime
from components, for both managers (field name differs: `last_surge_time` vs
`last_psi_storm_time`).

The peer additionally stops writing the schedule at all — without this, a
peer-side write lands *after* the host's send, and the host's dirty check will
not fire again because the host's value did not change. The writer set is wider
than `new_surge_time`: `end_surge` writes `last_surge_time = now` directly
(`surge_manager.script:337`; psi `finish` at `:202`) before its
`new_surge_time(false)` call, `skip_surge` writes it from `inited_time`
components, and the `time_forwarded` correction in `update()`
(`self._delta = 3*3600 + diffSec(...)`, surge `:611-616`, psi `:301-306`) runs
on the peer too — the mod's `actor_on_sleep` latches both managers (`:85-86`)
and the peer's own sleep fires that callback via `local_nap_dream`
([xrr_patch_weather.script:101](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:101)).
Patching writers one by one is the same enumeration fragility §5.3 rejects on
the host side, so the peer doesn't:

- The peer's existing `update()` override
  ([xrr_patch_weather.script:408](../../../xrRazom/gamedata/scripts/xrr_patch_weather.script:408))
  snapshots `_delta` + the anchor before `_orig_surge_update` and restores them
  after — every in-tick writer (`end_surge`, `skip_surge`, the `time_forwarded`
  correction, any future mod poke) covered in one place. The vanilla
  `started`/`finished` lifecycle inside the tick is untouched — that half is
  still the peer's job.
- `new_surge_time` → no-op on the peer (both managers), for the out-of-tick
  calls the snapshot can't see.
- Residual: an out-of-tick `end_surge` (e.g. `stop_surge` on level change)
  still writes the anchor directly. A transition re-runs the join stream, so
  the §5.2 seed re-applies it — accepted.

No dedicated `skip_surge` wrap is needed; it only runs inside `update()`.

`presurge_played` is the mod's own upvalue and is not touched — the peer's
`end_surge` resets it on the normal path, exactly as on the host.

## 6. Staging

1. **Stage 1 — wire + apply.** §5.1–5.4 plus the §10 schedule-received gate,
   for the surge manager and the psi manager together. They are the same code path twice; splitting them would
   leave `psi_storm_manager:new_psi_storm_time` deconflicting against a synced
   surge with an unsynced psi schedule, which is worse than either end state.
2. **Stage 2 — none.** There is no follow-on; the mod needs no patch file once
   the schedule is real.

## 7. Rejected alternatives

- **Patch the mod** (`xrr_patch_preblowout_murder.script` broadcasting a crow
  cue). Fixes one symptom of four, mints a per-mod wire case, and leaves the PDA
  forecast lying to the peer. Exactly the per-mod drowning the triage rules warn
  against.
- **Ride the `WORLD_MDATA` channel.** Tempting because both managers do
  persist the schedule to `m_data` — `m_data.PsiStormManager`
  (`psi_storm_manager.script:600`) and `m_data.SurgeManager`
  (`surge_manager.script:1607-1666`), each carrying `_delta` and the anchor.
  But the key is written only inside `save_state`, and `load_state` consumes it
  and then **nils it** — so at runtime the key is absent between a load and the
  next save, or stale after one. The mirror would ship nothing or stale
  numbers. Wrong for both.
- **Seed the schedule on `TIME_SYNC` at join, update on change afterwards.** The
  instinct is right about *where* the risk is: the join is the seed moment that
  matters, and the schedule is then static until the host rewrites it. But
  `TIME_SYNC` is the wrong envelope, and the signatures say why:

  ```
  void time_sync(HSteamNetConnection conn, u64 netid);               // no lua_State
  void emission (HSteamNetConnection conn, u64 netid, lua_State* L); // takes L
  ```

  `time_sync` is pure C++ — it reads `game_time()` / `time_factor()` straight off
  the alife time manager, and so does the steady-state `rpc_time_changed`
  ([xrr_net_manager_send.cpp:957](../../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:957)),
  fired from engine hooks with no script VM involved. `_delta` and
  `last_surge_time` are Lua-owned state living in `surge_manager`; `emission`
  takes `L` precisely because it must call a Lua collector to reach them.
  Carrying the schedule on `TIME_SYNC` means teaching a C++-authored message to
  read Lua state on every clock jump and every time-factor change — the DLL→Lua
  direction the repo avoids — and it buys nothing, because `EMISSION` is already
  Lua-authored and already sequenced immediately after `time_sync` on the same
  ordered reliable stream ([xrr_player_manager.cpp:127-131](../../../src/xrGame/xrRazom/player/xrr_player_manager.cpp:127)).
  The worse variant, worth naming so nobody tries it: leaving `rpc_time_changed`
  C++-only and having Lua send the schedule separately gives two senders writing
  different payloads for one message type.

  What would flip this: the schedule needing to reach a peer when the script VM
  cannot be called (pre-first-update, or a level transition with Lua torn down).
  It does not today.

  Note also that `TIME_SYNC` is edge-driven, not periodic — three senders, all
  edges: `xrr_on_engine_time_advanced` and `xrr_on_engine_time_factor_changed`
  ([xrr_time_authority.cpp:97](../../../src/xrGame/xrRazom/net/xrr_time_authority.cpp:97),
  `:120`) plus join Phase A. Its emission-related edges are the *same two*
  `EMISSION` already has, since the surge sets `set_time_factor` at start
  (`surge_manager.script:223`) and restores it at end (`:303`, `:364`). So it is
  not a denser carrier either. The in-tree comments at
  [xrr_join_sync.cpp:447](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:447)
  and in `handle_time_sync` call it "the periodic post-sleep TIME_SYNC" — there
  is no timer and that wording is wrong.
- **A new `EMISSION_SCHEDULE` message.** Same domain, same cadence, same
  recipients as `EMISSION`. Reuse before minting.
- **Let the peer compute the schedule from the host's clock.** It cannot — the
  next emission time is a random draw the host has already made and stored; it
  is not derivable.

## 8. Non-goals

- The peer still does not start emissions autonomously; `start()` stays no-op'd
  and the host's `EMISSION` remains the sole initiator. An accurate countdown
  will expire on the peer and do nothing — that is correct.
- No change to `inited_time`, the surge stages, the anabiotic ride-out, or
  weather.
- No peer saving. The mirrored fields stay live-only, as with `WORLD_MDATA`.

## 9. Verification gates

- **G0 (diagnosis, before any code).** On host and peer simultaneously, print
  `surge_manager.get_surge_manager()._delta` and
  `game.get_game_time():diffSec(surge_manager.get_surge_manager().last_surge_time)`.
  Confirm the two countdowns are unrelated. This is the whole diagnosis; it
  costs one debug line and no build.
- **G1.** Host and peer at rest, no emission. Peer's `_delta` and anchor match
  the host's within one send tick, and keep matching across a host `end_surge`
  (both re-anchor to the host's new draw, not the peer's).
- **G2 (the ticket).** Host's countdown enters the 360 game-second window; both
  machines log `Played far crows` → `Played medium crows` → `Played close crows`
  in the same order, and the emission follows on both.
- **G3.** Peer's PDA/radio emission forecast ("expected in N hours") reports the
  same N as the host's, within the mod's own accuracy-tier fuzz.
- **G4.** A peer joining mid-session with no emission running receives the
  schedule in the join stream (Phase B, shortly after `JOIN_PRE_COMPLETE` — the
  §5.2 trap) — check `_delta` on the peer once the join stream drains, and log
  how many peer `update()` ticks ran before the seed landed (bounds the §10
  gap).
- **G5.** A peer joining *during* an emission still resumes at the host's phase
  (no regression on the existing `inited_time` path).
- **G6.** A stale peer is rejected by the bumped handshake rather than
  mis-parsing the longer `EMISSION`.

## 10. Risks and open questions

- **Pre-seed ticks on the peer.** These are the expected order, not a maybe:
  the join seed is Phase B — dispatched only after the first-update gate opens,
  behind the large `entities` bulk on the same stream — while `main_loop`
  starts ticking at `afterFirstUpdate`. So the peer's surge loop runs on its
  private save-loaded schedule for the gap between gate-open and seed arrival.
  A phantom schedule inside the crow window could latch `presurge_played`
  stages before the real one arrives, costing the first emission's crows.
  Clearing the mod's latch is *not* the answer (it is the mod's upvalue) —
  **gate the peer's `update()` on having received a schedule**, as part of the
  design rather than a contingency. It composes naturally with §5.4: the same
  override becomes `if not seeded then return end; snapshot; _orig; restore`.
  G4 confirms the gap is bounded; it does not decide whether the gate exists.
- **Send cadence vs. crow window.** The crow window is 360 game-seconds ≈ 60
  real seconds at 6×. A 1 Hz dirty check is two orders of magnitude inside that;
  no concern, but note it if the host loop is ever throttled.
- **`freq` divergence.** `_delta`'s range comes from
  `ui_options.get("alife/event/emission_frequency")`, a per-install option. Once
  `_delta` itself is mirrored the peer's own setting stops mattering for the
  schedule — but its `emission_state` toggle still gates whether the peer runs
  the emission at all. Out of scope here; flagged because it is the next
  question someone will ask.
- **Third-party `surge_manager` overrides.** Any mod replacing
  `surge_manager.script` keeps `_delta` / `last_surge_time` (all three variants
  in the Preblowout Murder package do, and so does the disabled
  `265- NPCs Die in Emissions for Real`). A mod that renamed them would break
  this mirror loudly rather than silently, which is the right failure mode.
