# Runtime cvar divergence — what the HELLO fingerprint does NOT cover

Date: 2026-07-05. Deep dive from the doc 94 follow-ups. The config
fingerprint (CRC32 over merged `pSettings`, hard-reject at HELLO) guarantees
host and peer agree on **ltx configs** — weapon damage tables, alife.ltx
switch distances, mod set. It covers **zero runtime console variables**, and
the M1/M2 merge just shipped a large Modded Exes MCM surface
(`gamedata/scripts/options_modded_exes_*.script`) that lets every player
retune engine behaviour mid-session, independently, with no rejection and no
warning. This doc classifies that surface for co-op.

## 0. The classification model

Authority in xrRazom is simple: **the host simulates the world; peers render
mirrors and submit inputs (movement, shots, interactions).** A cvar therefore
falls into one of three classes:

- **Class L — local-only.** Affects presentation or local performance;
  divergence is invisible to the other side. Free.
- **Class H — host-defines-session.** Read only by the authoritative sim.
  The peer's copy is inert (mirror AI is suppressed); the host's value
  silently applies to everyone's gameplay. Divergence is not a desync — it's
  a *governance* fact players should know.
- **Class P — peer-affects-authority.** Read by peer-side code whose OUTPUT
  the host trusts. Divergence changes authoritative outcomes. This is the
  class that needs a must-match (or host-clamp) mechanism.

## 1. Class P — the ones that matter (small list, real effect)

The peer→host hit relay (`xrr_send_peer_npc_hit`, `xrr_rpc_npc_hit.cpp:338`)
sends `hit.power`, `hit.dir`, `boneID`, `impulse` **computed by the peer's
local weapon + bullet simulation**; the host applies them as-is (same for the
before-gate PvP relay). So anything that changes the peer's local ballistics
changes authoritative damage:

| cvar(s) | exposed in | effect via |
|---|---|---|
| `g_firepos`, `g_firepos_zoom`, `g_aimpos`, `g_aimpos_zoom`, `g_firedir_third_person`, `g_nearwall*` | 3d_ballistics panel | fire origin/direction → hit vs miss, bone hit, wallbang geometry |
| `mt_bullets` | optimizations panel | bullet workload timing (one-frame trace deferral) — marginal, but the trace is peer-local |
| `g_bullet_time_factor`-type bullet cvars (existing) | console | trajectory → hit results |

Verdict: today divergence here means "two peers with different ballistics
settings do measurably different damage with identical weapons." Not
corruption — an *authority fairness* gap. Options, in preference order:

1. **Document-and-accept** (co-op with friends, not competitive): add a note
   to the session-setup docs; revisit if it ever bites.
2. Host-broadcast its Class-P values at HELLO and have peers apply them for
   the session (restore on leave) — ~20 lines using the existing config
   channel, no protocol slot needed if folded into the HELLO extension.

Recommendation: (1) now, (2) if a real complaint appears. No fingerprint
change — these are legitimately user-tunable solo settings; rejecting on them
would be hostile.

## 2. Class H — host's knobs silently tune everyone's session

The whole `options_modded_exes_stalkers.script` panel (~30 cvars:
`ai_vision_speed_boost`, `ai_reload_threshold`, `ai_aim_*`,
`ai_enemy_inertia_*`, `ai_grenade_throw_*`, `ai_fire_*`, `ai_cover_*`,
`g_npcs_look_at_actor*`), plus `g_ai_unlimited_ammo`, `ai_enhanced_vision`,
`ai_die_in_anomaly`-class toggles, and the runtime
**`al_switch_distance` / `al_switch_factor`** console commands — which, per
doc 94 §A4, now also scale NPC *vision* range.

On peers all of these are inert (mirrors don't run the AI that reads them).
Consequences:

- No desync possible. ✅
- The host player's MCM choices ARE the co-op difficulty/behaviour settings
  for the whole session — including ones GAMMA presets change. Worth one
  line in the user-facing setup notes; nothing to build.
- `al_switch_distance` deserves a callout: a host typing it mid-session now
  changes NPC eyesight globally (A4) *and* the sim bubble geometry the
  broadcast assumes. If we ever clamp anything Class-H, clamp this one to
  config value during sessions.

## 3. Class L — free to diverge

Everything render/perf/presentation: the mt_* family and `lua_parallel_gc*`
(frame model — stability profile per doc 94 §A1, but no sync semantics),
`scheduler_batch_size` (local cadence backstop, doc 97), `mt_calc_bones`,
wallmark cvars, `r_*`, `vid_monitor`, UI/HUD panels, `dump_cvar`. Peers and
host may differ freely. Two footnotes:

- A peer with `mt_scheduler 0` vs host `1` changes nothing on the wire —
  both sides' xrRazom ticks stay main-thread (doc 95 §0) — but bug reports
  must record BOTH sides' mt_* values or A/B conclusions are garbage. Add
  them to the `[xrr-stats]` header line or the session log preamble
  (~5 lines, worth it before the friend session).
- `scheduler_flush` is script-driven (load screens) and self-clearing; not a
  user knob.

## 4. Actions distilled

1. Log both sides' mt_* + Class-P cvar values once per session start
   (host log + peer log) — cheap, makes every future report interpretable.
2. One paragraph in the user-facing setup notes: "host's AI settings apply
   to the session; keep ballistics settings matched between players."
3. Defer the HELLO Class-P sync (option 2 in §1) until a fairness complaint
   materializes.
4. Re-run this classification when merging upstream tags that add MCM
   panels (same trigger as the doc 94 §B3 gamedata re-check).
