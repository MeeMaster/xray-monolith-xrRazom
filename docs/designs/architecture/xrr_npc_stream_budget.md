# NPC stream budget: send scheduling, the 200 m sim bubble, and the mirror buffer

Status: built, all four stages, and run in the scripted pump-station test
(`tools/xrr_test/tests/npc_stream_budget.lua`), and judged by eye in play on base Anomaly with one
peer on the host's machine. On GAMMA it has run scripted with two peers, one on a second machine,
under light load only; GAMMA under load and by eye are open (†).

Mirrors 100 m and more from a peer step and snap, with or without a scope. Three limits stack, and
each one alone keeps the far NPCs choppy:

1. **The host has nothing new to send.** Past the 100 m crow wedge, an NPC far from the host moves
   once per schedule tick: 360–625 ms ([NPC refresh and interpolation](../../engine/actor-avatar-npc.md#npc-refresh-and-interpolation)).
2. **The per-tick extraction cap is always full.** At most 20 NPCs are extracted per tick
   (`XRR_AMORT_CAP`), round-robin, with no notion of which are late. This is audit item 9 in
   [83_complexity_audit.md](../../perf/83_complexity_audit.md), and a standing decision in
   [networking.md](../../engine/networking.md#the-hosts-npc-stream-rates) ("no near-first priority, on
   purpose… a capped near share would need a design, and none is chosen").
3. **The peer's buffer is no deeper than the send interval.** Mirrors render 50 ms in the past
   (`NET_Latency`). Every in-view tier past 50 m sends every 3rd tick or slower, which is 48–50 ms at
   62.5 FPS and longer below it. Any late arrival makes the buffer underrun: the mirror holds, then
   jumps.

Mechanism and decisions of the stream today: [npc_mirror_sync.md](../../guides/npc_mirror_sync.md#the-npc-stream).

## Evidence

Base Anomaly, host + 1 peer at the pump station, the host 350–400 m away. Both sessions are from
2026-11-07.

| Session | Alive NPCs | Due per tick | Extracted per tick | Scope NPCs | `AI_STATE_B` on the peer |
|---|---|---|---|---|---|
| 05:28 (no zoom) | 125–134 | 23–35 | 20 in every line | 0 | 62.6 packets/s, 330–490 B |
| 05:46 (binoculars) | 168–192 | 23–**90** | 20 in every line | up to **52** | 62.6 packets/s, up to 580 B |

From the host's `[xrr-stats]` lines (`bcast=npc/eligible/emitted`, `crow=…scope=`) and the peer's
`[RPC-stats]`. The `bcast` fields are the last tick's values, printed every 10 s, so each session
gives only a handful of samples. `emitted` counts extractions, including checks that sent nothing.

- The scope tier works: binoculars crowed up to 52 NPCs on the host. The NPCs still stuttered.
- The cap binds in every sample. Zooming makes it worse: 52 NPCs that each want 20 Hz is about
  1,040 extractions a second, against 1,250 a second for every NPC together (20 × 62.5 ticks).
- The packets are half full: 580 B is about 20 entries of about 28 B, against an 1,100 B limit.
- In July the same deficit was measured (eligible 43–82, emitted pinned at 20), and a starved stream
  was shown to look like "stuttering stalkers with latency-like periodic teleports". The fix was
  shelved because that bug was a different one (`git show 783b91cc2:docs/plans/multithreading/100_peer_bubble_starvation_diagnosis.md`,
  §9.3–9.5).

**Two facts the guide should carry** (with Stage 1):
- `on_host_tick` fires at most once per call, once per host frame. Below 62.5 FPS the tick is the frame,
  every interval stretches with it, and `m_accum` builds a backlog that later makes the tick fire every
  frame. The "~60 Hz cap independent of host FPS" comment in `target_period_ms` is false in both
  directions.
- Past 200 m nothing is in the view cone (`XRR_TX_RADIUS_SQ` is 200 m), so `relevance_skip` takes
  `max(XRR_SKIP_VERY_FAR, XRR_SKIP_OUT_OF_CONE)` = 12 unless scoped. `XRR_SKIP_VERY_FAR` is reached
  only inside the cone-leave grace. The guide's "past 200 m: every 8th" row is about 5 Hz in practice.

## Stage 0 — instruments

Host `[xrr-stats]` fields. Both need accumulators that reset per 10 s window, beside `crow_peak`.

- **`extract_us=avg/max`:** time per tick of the send loop: every `extract_and_dispatch_global` call
  plus the per-peer deltas and writes, which is what the ceiling bounds. `scan_us=` times the sweep
  only. Stage 1's extraction ceiling comes from this number, divided by that tick's `emitted`.
- **`late=avg/max`:** `(m_tick − last_checked_tick) / skip`, sampled in the sweep for each due
  (NPC, peer) pair that has a baseline, on every tick it stays due. 1.0 means on time. It is the
  quantity Stage 1 schedules on, so it measures the fix directly.

## Stage 1 — schedule by lateness, budget by bytes

All in `XrrAiBroadcast::on_host_tick` (`ai/xrr_ai_broadcast.cpp`). Wire-neutral: no protocol change.

1. **Lateness per (NPC, peer).** The sweep already runs `relevance_skip` per pair. It also computes
   `(m_tick − last_checked_tick) / skip`, and +∞ for a peer with no baseline yet. `NpcEntry` keeps the
   NPC's maximum, with ties broken by the maximum finite lateness. A joining peer makes every NPC +∞;
   the tie-break keeps the other peers' latest NPCs first while every NPC is still new to it. Part-way
   through the join, the NPCs not yet sent to the joiner sort ahead of all others (about 9 ticks at
   234 NPCs; accepted).
2. **Sort `eligible` by lateness, descending, and walk it.** `m_cursor` goes.
3. **Budget each peer's packet by bytes.** A peer has room while
   `t.w.buf.size() + XRR_MAX_ENTRY_BYTES <= XRR_BULK_CHUNK_BYTES`. Before extracting an NPC, the loop
   checks that at least one of its due peers has room. An NPC due only for full peers is skipped
   without extraction and without counting against the ceiling. It stays due, and its lateness grows.
4. **The room test comes before the baseline is created.** Today `peer_map[t.netid]` creates a
   `PeerSentState` before the byte check. A skip there leaves a zeroed baseline, and the full first
   send never happens. That path is unreachable today (the `static_assert`) and normal under Stage 1,
   so the test moves ahead of the create-on-miss.
5. **An extraction ceiling for CPU, set from `extract_us`.** It counts extractions only, after the
   room test. `XRR_AMORT_CAP` and its `static_assert` go: the byte test holds the one-chunk invariant
   directly. Set to 64 (`XRR_EXTRACT_CEIL`): Stage 0 measured ~1.4 µs per extraction (28 µs avg for 20,
   218 µs worst tick), and the zoomed pump-station case had up to 57 due. `bulk_max=` joins the stats
   line for the ≤ 1,100 B gate.
6. **Drop the load tiers in `target_period_ms`.** At 234 NPCs × 1 peer the sweep took 43–82 µs. A
   second peer pushes this session's registry past 300, the period goes to 33 ms, and every rate halves,
   scope included. The tiers are defended on sweep cost, and the measured cost doesn't support them.
   `scan_us=` stays in the stats line to watch 3–4 peers. The registry also counts NPCs that are dead
   but still online. The 33/66 ms tiers also hid an unbounded `m_accum` backlog at low host FPS, so the
   carried remainder is now capped at one period.

**Why lateness rather than near-first.** Near-first starves far mirrors, and a capped near share
needs a split constant, favours one band by hand, and starves whatever shares the remainder.
Lateness divides by each NPC's own interval, so under overload every tier slows by the same factor,
and an NPC left out grows later every tick until it wins. With several peers this holds only
roughly: extraction is per NPC, so one order, keyed on each NPC's latest peer, serves all of them. The scope tier, and any tier added later,
join the order with no extra rule. This replaces the networking.md standing decision; that section is
rewritten with Stage 1.

**What stays the same.**
- One packet per peer per tick, at most 1,100 B, so the peer's receive thinning (the last 4 bulks per
  sender per frame, `XRR_AI_BULK_KEEP` in `xrr_net_rpc.cpp`) still keeps every packet.
- Deltas and the per-peer baselines. Extraction detects edges against the per-NPC `AiSentState`, so a
  peer skipped for room never loses an edge.

**What it costs.**
- Worst case 1,100 B × ~62 ticks ≈ 69 KB/s per peer, against ~36 KB/s at peak today. A host with
  3 internet peers can send ~200 KB/s (~1.7 Mbit/s) on the NPC stream alone.
- What GNS does with unreliable sends over a slow uplink has not been checked †
  (`XRR_NET_SEND_RATE_MIN` is 256 KB/s per connection, `net/xrr_net_sockets.h`). A per-peer
  bytes-per-second budget is the next dial if it matters.
- Twice-full packets lose twice the deltas per dropped packet. The heartbeat doesn't carry
  `AI_WEAPON_STATE` or `AI_INVULN`, so a lost change of a still NPC waits for its next change. This is
  true today and gets more likely.
- Coalescing an 1,100 B bulk with other unreliable messages could split it across datagrams, which
  the 1,100 B limit exists to prevent. The bulk is sent with `k_nSteamNetworkingSend_UnreliableNoNagle`,
  so nothing later joins it; whether GNS splits it with data queued earlier in the frame is unchecked †.
- Under pressure, `last_sent_tick` ages, so the heartbeat's full-mask resends grow exactly when bytes
  are short.
- One `std::sort` of the due list per tick (90 entries at most in these sessions).

## Stage 2 — the sim bubble reaches the send cone

NPCs 100–200 m in front of a peer are sent at 10 Hz, but the host moves them only at schedule rate.
That is the case reported without a scope. Two of the bubble's copies move to 200 m:

1. **The crow wedge**, `XRR_PEER_CROW_RADIUS_SQ` (`mirror/xrr_mirror_registry.cpp`), to the 200 m of
   `XRR_TX_RADIUS_SQ`.
   - `crow_classify`'s unknown-facing fallback is a sphere at the same radius, so it gets a constant of
     its own and stays at 100 m. A 200 m sphere would crow in every direction, which networking.md rules
     out.
2. **The bones bubble**, `XRR_PEER_BONES_RADIUS` (`CalculateBonesThread`, `xrEngine/EngineThreading.cpp`).
   - Its comment states the rule: it "must cover the peer crow wedge", because a crowed NPC without
     per-frame bones plays root motion on frozen bones, and on the host that motion is the position
     being streamed.
   - It is a sphere today, and a 200 m sphere is ×4 the area in every direction. Past 100 m it gets
     the crow wedge's shape: the loop already has the peer's facing for its scope branch.

So the 100 m wedge exists in two copies, crow and bones, and the scope sightline in three. All must
agree; networking.md lists them.

**Cost.** The wedge's area grows ×4. The wedge peak was 6–21 at 100 m, so expect roughly 25–85
crowed, with bones for each. The bones wedge also admits every other kinematics visual in it (corpses,
skeletal props), so its per-peer count grows by about ×2.2 whatever the crow count; on GAMMA that can
cost more than `crowpk=` suggests. Gate: the wedge peak in `crowpk=` and the host's frame time with
`xrr_perf_probe 1`. In the scripted test (base Anomaly, one peer) the wedge peak went from 8–12 to
39–49, and the host's frame time did not move: mean 13.3 ms at the frame cap in both, p99 17–26 ms
against 18–21 ms, the `crow` zone 0.02–0.04 ms. GAMMA, more peers and the look of it in play are not
checked †.

## Stage 3 — the mirror buffer

Stages 1 and 2 give the host smooth state and the room to send it. A mirror still interpolates only if
each sample arrives before the render time passes the previous one.

**Slack.** A sample is stamped `host_ms + offset_ms`, where the offset tracks the fastest arrival seen
(`xrr_apply_npc_state_bulk`, `mirror/xrr_mirror_apply.cpp`). A typical arrival is later than the
fastest: by host frame jitter, up to one peer frame (sockets are read once per frame), and any
deferral past the 4 ms dispatch budget. So slack = `NET_Latency − interval − lateness`. It is about
zero for every tier sent every 3rd tick at 62.5 FPS, and negative below that FPS or under Stage 1
overload.

### Decided: deepen the buffer for mirrors (Option B)

Taken on 2026-11-07. Option A stays below as the alternative considered. The engine doc's rule is
rewritten in the Stage 3 commit, not before: until then it still describes the code.

The engine doc has a standing decision: "do not change `NET_Latency` or the engine's interpolation",
and "a per-mirror deeper buffer carries the same risk"
([actor-avatar-npc.md](../../engine/actor-avatar-npc.md#npc-refresh-and-interpolation)). The
commit that wrote it (`412d95e5c`, a doc consolidation) gives no reason beyond "both are global".
Option B is a deeper buffer by another route, so it overturns that decision.

**Option A — keep the buffer: send in-view tiers every 2nd tick.** `XRR_SKIP_MID`, `XRR_SKIP_FAR` and
`XRR_SCOPE_SKIP` go to 2: ~33 ms at 62.5 FPS, so ~17 ms of slack, about one peer frame at 60 FPS.
- A peer under 60 FPS, a host under ~50 FPS (2 ticks = 2 frames ≥ 40 ms), or Stage 1 overload still
  underruns.
- In-view demand grows ×1.5–3, which Stage 1 spreads across every tier.

**Option B — an allowance on the mirror timeline.** Stamp each sample at `host_ms + offset_ms + J`,
with `XRR_SKIP_FAR` 6 → 3.
- `J = L + M`:
  - `L`, the lateness term, is a decaying maximum of `raw − offset_ms`, floored at 0. It cancels late
    arrivals and adds nothing on its own. It decays 10 ms per 100 ms, ten times faster than `J`
    slews: at the slew rate one 300 ms spike held `J` at the cap for ~25 s.
  - `M` is a fixed margin of one host frame (~16 ms). That is what turns ~0 slack into some.
- `J` is clamped to 16–60 ms (the margin is its floor). The upper bound is fixed by `apply_net_update`'s 110 ms compress window:
  a rebase puts the queue's base at stamp − 110, and that must stay behind the render time
  (now − 50), so `J − lateness ≤ 60`.
- `J` moves by at most 1 ms per 100 ms. Each change alters the dt between stamps, which the stalker's
  speed estimate and the ODE velocity read. An NPC sent every k ticks sees k times the slew between
  its samples.
- `J` does not see the interval itself stretch: a host under 62.5 FPS, or Stage 1 overload, shows up
  as underruns. `late=` on the host and an underrun count on the peer show which.

How each consumer of a mirror's `NET` queue behaves under `+J`:

| Consumer | Measures from | Under `+J` |
|---|---|---|
| `shedule_Update` trim (`CCustomMonster`, `CAI_Stalker`) | `timeServer() − 50` | trims `J` later; queue depth grows by `J` × send rate, within `NET_DEQUE_MAX` 12 at 62.5 Hz |
| 150 ms hold, `CCustomMonster::UpdateCL` | render time vs newest stamp | snaps `J` later |
| stalker stale test (350 ms), `CAI_Stalker::UpdateCL` | `timeServer()` vs newest stamp | fires `J` later |
| gap test (200 ms) and timeline reset, `apply_net_update` | stamp vs stamp | unchanged |
| stalker speed and ODE velocity | newest two stamps | unchanged, except during a slew |
| `net_Spawn`'s two seed samples | peer clock, unshifted | reconciled by `apply_net_update`'s `fresh_proxy` rebase, which must stay |
| a non-stalker past its live window (`CCustomMonster::shedule_Update` pushes `timeServer()` once `xrr_peer_world_live` is false) | peer clock, unshifted | can land up to `J` behind the last bulk stamp, out of order; needs the same monotonic guard as `apply_net_update` (a corpse, low impact) |

Hits don't move. A peer's hit on a mirror is decided on the peer and applied on the host by id
([A peer's hit on a mirror](../../guides/npc_mirror_sync.md#a-peers-hit-on-a-mirror)).

What B costs:
- Everything applied on arrival rather than through the queue now leads the drawn pose by 50 + `J`
  instead of 50. That covers flags (gait, crouch, mental, firing, reload, strap), weapon state,
  invulnerability and health, `NPC_EDGE_BATCH` (planner, weapon, monster control edges: a mirror
  starts its own jump `J` earlier relative to its drawn position), and `NPC_SHOTS`.
- A tracer from a sprinting NPC starts up to ~0.4 m behind where the host fired it, at `J` 60 and
  ~6 m/s.
- About 10 lines in `xrr_apply_npc_state_bulk`, the guard above, and `J` plus an underrun count in the
  peer's stats.

**Why B.** A cannot reach a peer below 60 FPS. B's offsets (≤60 ms on state applied on arrival) are
small next to the 50 ms already there. It is built after Stages 1–2 have run, and only if `late=` is
near 1. The Stage 3 commit rewrites the engine doc's rule to name what stays forbidden
(`NET_Latency`, the engine's interpolation) and what is allowed (the mirror bulk timeline).

## Order and gates

1. **Stage 0 alone.** One pump-station session with binoculars gives `extract_us` and `late=` as the
   baseline.
2. **Stage 1.** Gates:
   - `late=` max near 1 in a normal session;
   - more than 20 extractions per tick when demand needs it;
   - packets ≤ 1,100 B;
   - the host's frame time unchanged.
3. **Stage 2.** Gates: the wedge peak and frame time; the no-zoom 100–150 m case looks smooth.
4. **Stage 3 (Option B).** Gate: the binocular case looks smooth, and the peer's underrun count
   stays near zero. The count takes only samples whose spacing fits the buffer (`NET_Latency + J`):
   counting every late sample also took the out-of-cone and grace tiers, spaced 128–192 ms by design,
   and read ~5,000 per 10 s. In the scripted test, `J` settled at 24–30 ms and underruns ran 0–96 per
   10 s against ~9,000 samples. Host frame time was ~1 ms worse in mean than Stage 2's run (13.3–15.1
   against 13.3 ms) while the host's own `bcast` zone stayed at 0.12–0.14 ms (Stage 2: 0.10–0.14), so
   the delta is outside the stream; host and peer share one machine and the peer now applies about
   twice the 100–200 m samples †.

Each stage is its own commit and updates, in the same commit:
- [npc_mirror_sync.md](../../guides/npc_mirror_sync.md);
- [networking.md](../../engine/networking.md#the-hosts-npc-stream-rates);
- [actor-avatar-npc.md](../../engine/actor-avatar-npc.md#npc-refresh-and-interpolation), for Stages 2–3.

None needs a protocol bump.

## Rejected

- **A second chunk per tick to raise the cap.** The receive thinning would have to keep both chunks,
  and it doubles the fragment-loss surface. The packet is half empty today, so bytes aren't the limit
  yet.
- **A looser 1 m teleport threshold or a longer hold.** They hide a sparse source; they don't fix it.
- **Raising `NET_Latency`.** It is global: the host's export and every vanilla network object use it.
