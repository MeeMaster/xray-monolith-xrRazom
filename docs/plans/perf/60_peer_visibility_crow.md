# Plan 6 — Peer-authoritative crow set (peer-reported render visibility)

Status: **proposed, not started.** Gate: ship the 2026-07-04 batch and prove
`xrr_crow_occl` in a real remote-peer session first — this plan *supersedes*
that ray heuristic, so there is no point building it until the interim is
measured. Companion research: three engine digs (2026-07-04) established the
mechanism (HOM viewpoint-locked; `hom_frame` is the reusable per-object render
signal; vanilla MP has no precedent; peer-side send is feasible) — provenance
inline below.

Reference: [`00_overview.md`](00_overview.md) ladder, [`20_bubble_control.md`](20_bubble_control.md)
(the mechanism this replaces), [`batch_2026-07-04_state.md`](batch_2026-07-04_state.md).

## Goal

Replace the host-side *approximation* of peer visibility — the fixed 100 m ×
~140° wedge plus the `xrr_crow_occl` AI-vision raytest — with the peer's
**actual render visibility**. The peer already runs a real frustum + HOM pass
over the host's NPCs every frame (they are local mirror clones it draws); it
reports the set of host-ids it drew, and the host force-crows exactly that set
(∪ a host-side core sphere, with a grace window). Result: the crowed population
shrinks to *truly-visible* NPCs → **less host `UpdateCL`** (the actual goal:
host computes less); host ray cost goes to zero; and the verdict is the most
vanilla-accurate possible because it *is* the peer's HOM+frustum, not a
reconstruction of it.

This is the sim-side analogue of "align with vanilla, don't reinvent it": the
host stops guessing what the peer can see and instead consumes the peer's real
renderer output.

## Evidence / why

**HOM cannot be reused host-side (dig 1).** `CHOM` ([`HOM.cpp`](../../src/Layers/xrRender/HOM.cpp))
builds one occlusion buffer per frame from `Device.mFullTransform` (the single
active host camera), on the render thread, from the designer-authored
`level.hom` occluder mesh. Every `visible()` overload tests that one camera's
buffer — there is **no arbitrary-viewpoint API**. Answering "can peer P see
this NPC" host-side would require re-rasterizing all `level.hom` occluders from
P's frustum every frame, per peer — a full extra HOM pass each. That is why
`xrr_crow_occl` fell back to the raytest; the fallback was correct.

**But the crow *signal* is reusable — it's just computed on the wrong machine.**
Vanilla's crow rule ([`xr_object.cpp:373-386`](../../src/xrEngine/xr_object.cpp))
does not query HOM live; it reads a per-object flag, `vis_data::hom_frame`
([`vis_common.h:12`](../../src/xrEngine/vis_common.h)), stamped `= Device.dwFrame`
in [`CGameObject::renderable_Render()`](../../src/xrGame/GameObject.cpp) (:755)
*when the object is actually drawn*. The crow test is then just "rendered in the
last ~2 frames AND within 60 m". That flag is produced **for free by whoever
renders the object** — and the peer renders the mirror. The host can't render
the peer's view; the peer already has.

**Both current approximations mis-estimate the real set.** The wedge
over-includes (crows through walls when occl is off; the whole 140° cone); the
ray under-culls (static geometry only — misses dynamic occluders: other NPCs,
crates, dynamic doors) *and* over-culls (single eye→chest ray drops a
head-visible target). The peer's real visibility is tighter than either and
handles dynamic occluders at no cost.

**Vanilla MP offers no precedent to imitate (dig 2), only to contrast.**
`CActorMP` and the full `game_cl_*/game_sv_*` stack exist (dormant behind
`IsGameTypeSingle()`), but the server broadcasts one identical update stream to
all clients ([`xrServer.cpp:290-345`](../../src/xrGame/xrServer.cpp)); relevance
is per-entity movement state (`Net_Relevant()`), never any client's viewpoint;
a client uploads only its own actor ([`Actor_Network.cpp:820`](../../src/xrGame/Actor_Network.cpp))
and reports nothing about what it sees. There is **zero** precedent for
client→server visibility or server-side PVS/interest culling. What CActorMP
*does* provide (and xrRazom already leans on) is the smooth-remote-motion
template — interpolation deque + CrPr physics correction — which is orthogonal
to crowing and confirms force-crow's only job is keeping the host's *source*
data fresh, not the peer's smoothness.

## Design — five stages, each independently shippable

All host-side work stays behind the existing `m_is_host && m_game_loaded &&
!peers.empty()` gate; SP/peerless untouched. **This is the one perf plan that
DOES change the wire** (a new peer→host message) — justified because it is a new
feature, not a refactor. Bump `XRR_PROTOCOL_VERSION` in
[`xrr_net_handshake.cpp`](../../src/xrGame/xrRazom/net/xrr_net_handshake.cpp).

### Stage A — peer producer: build the visible-id set

New peer-side function (in `player/` or a small `xrr_peer_visibility.*`),
called from the `PLAYER_STATE` tick ([`xrr_player_sync.cpp:540`](../../src/xrGame/xrRazom/player/xrr_player_sync.cpp)):

- Walk `mirrors().client_ids()` (iterable set, [`xrr_mirror_registry.h:153`](../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.h)).
- `net_Find(local_id)` → read the render-recency flag on `Visual()->getVisData()`.
- Keep if rendered-this-frame **and** within a crow-relevant distance of the
  local actor (bounds the set to what the host needs to crow; the peer's render
  distance already caps it — a light cull avoids reporting far background NPCs).
  Keep the scoped long-range case (report scoped-visible targets too).
- Map survivors to host-ids via `mirrors().host_id(local_id)` (O(1),
  [`xrr_mirror_registry.cpp:320`](../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp))
  → collect `u16` host-ids.

**The one thing to nail empirically — which render flag.** `hom_frame` is
dual-purpose: `HOM::visible()` writes it as a *future* re-test stamp
(`dwFrame + delay`), and `renderable_Render()` overwrites it to `dwFrame` on a
real draw. So `hom_frame == Device.dwFrame` means drawn-this-frame while
`hom_frame > Device.dwFrame` means HOM-*culled*. `accept_frame`
([`vis_common.h:11`](../../src/xrEngine/vis_common.h), set in dsgraph build) may
be a cleaner "accepted into the render graph" signal. **Prototype both against a
known-visible and a known-occluded mirror and pick the one that separates
cleanly.** Note the frame ordering: the peer reads the flag during `UpdateCL`
(before *this* frame's render), so the freshest reliable value is "rendered last
frame" — use a small tolerance (`flag + 2 >= Device.dwFrame`, mirroring vanilla's
`+ 2`). Do **not** use `dwFrame_AsCrow` — it is polluted by schedule ticks
(`MakeMeCrow` fires from `shedule_Update` too), so it is true for off-screen
NPCs.

### Stage B — wire: dedicated message, peer → host, unreliable

- New `XrrMsgType` — read [`xrr_net_rpc.h`](../../src/xrGame/xrRazom/net/xrr_net_rpc.h)
  for the next-free slot at implementation time (currently **`0x98`**;
  `0x95`–`0x97` are taken — MEMORY.md's "0x95" is stale). Name e.g.
  `PEER_VISIBLE_SET`. **Not** an `AiStateMask` bit — that `u16` is fully
  allocated and the free-looking bits (`0x40`/`0x80`/`0x1000`) are reserved for
  decode-compat, "do not reuse".
- Payload: `u16 count` + `count × u16 host_id`. Full set every send (no delta —
  ~61 bytes at 30 NPCs, ~121 at 60; trivial on a 17 Hz unreliable channel, and
  a full set self-heals packet loss). Bandwidth is explicitly a non-constraint
  per the project goal.
- Cadence: piggyback the 60 ms `PLAYER_STATE` accumulator (or its own, same
  rate). Sent via `send_to_host_unreliable`. Peer-side only (host with peers
  never sends its own — the host is authoritative and doesn't crow for itself).
- Host handler ([`xrr_net_rpc.cpp` dispatch_one](../../src/xrGame/xrRazom/net/xrr_net_rpc.cpp)):
  store the set into per-peer state keyed by the sender, with an arrival
  timestamp (alongside `PeerView.hid`, [`xrr_net_manager.h:577`](../../src/xrGame/xrRazom/net/xrr_net_manager.h)).

### Stage C — host consumer: union + core sphere + grace

`xrr_crow_set_rebuild` ([`xrr_mirror_registry.cpp:788`](../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp))
gains a source mode. When peer-reported:

- `s_crow_set` = **union over peers** of their reported host-id sets — each id
  validated live (`net_Find` present, not a proxy) before insertion.
- **∪ host-computed 25 m core sphere** per peer (`XRR_PEER_CROW_CORE_SQ`,
  [`:633`](../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp)) — always,
  computed host-side. Covers melee range and the just-appeared/latency case so
  point-blank NPCs never wait a round-trip. (Retaining the core here is exactly
  the [core-is-cheap-and-protects-close-combat argument](20_bubble_control.md).)
- **Grace window** `XRR_VIS_GRACE_MS` (~500–700 ms, mirror of
  `XRR_OCCL_GRACE_MS` [`:718`](../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp)):
  keep an id crowed for that long after it last appeared in any peer's set.
  Absorbs the 1-tick arrival lag, unreliable packet loss, and brief occlusion
  flicker in one mechanism.
- Player dummies always members (unchanged, [`:800`](../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp)).
- Counters: keep `crow_forced`; add peer-set size + grace-held count to
  `[xrr-stats]`.

### Stage D — fallback + cvar

- Console cvar `xrr_crow_source` (0 = current wedge + `xrr_crow_occl`, 1 =
  peer-reported). Default 0 until a real-peer session validates 1.
- **Per-peer auto-fallback**: if a peer's most-recent set is older than
  `STALE_MS` (~300 ms — join, loading, alt-tab, a render hitch), fall back to
  the wedge for **that peer only** (one lagging peer must not starve the
  others). The wedge/occl code therefore stays live as the safety net — not
  dead, not removed until this is proven across a campaign.

### Stage E — (bonus, separate commit) gate the think bubble too

The same per-peer visible set can gate the *think* bubble
(`xrr_nearest_peer_dist_sq` → `shedule_Scale`, the omnidirectional
perception/Lua/planner cost — see the two-bubble analysis in
[`20_bubble_control.md`](20_bubble_control.md)): only pull an NPC's think
cadence toward near-camera rate if it is in a peer's visible set (∪ core). This
attacks the larger, currently-untouched host cost. Own cvar
(`xrr_think_source`), measured **separately** — never A/B a crow-source change
and a think-source change in the same window (MT-interaction rule,
[`00_overview.md`](00_overview.md)).

## Steps

1. Stage A + a peer-side debug log (visible-set size + a couple ids). Verify the
   flag choice in-game against a known wall/known-visible mirror. **No wire yet.**
2. Stage B wire + host receive + log the received set. Protocol bump.
3. Stage C host consume behind `xrr_crow_source 1`; core-union + grace.
4. Stage D per-peer fallback + cvar default handling.
5. Stage E think-bubble gating — later, separate commit + separate A/B.
6. Each stage: Stan builds, co-op test per validation, commit per stage.

## Validation

- **Correctness.** Under `xrr_crow_source 1`, `crow_forced` tracks what the peer
  actually sees: indoor / behind-cover NPCs drop out with **no peer-visible
  stutter for NPCs the peer is looking at**. `crow_forced` should be ≤ the wedge
  count, and ≤ wedge+occl in cluttered interiors.
- **Reveal latency.** NPC stepping into the peer's view is crowed ≤ ~2
  `PLAYER_STATE` ticks late; verify the core-sphere + grace cover it with no
  perceptible reveal-stutter. This is the headline risk — test turning quickly
  toward a previously-hidden NPC at 30–80 m.
- **Packet loss.** On the unreliable channel, the grace window must prevent
  de-crow flicker; verify under induced loss.
- **Fallback.** Force a peer hitch (alt-tab / loading screen) → host falls back
  to the wedge for that peer, no frozen NPCs, no orphaned crow entries.
- **Latency A/B vs current occl.** Subjective: does the ~1-tick reveal lag
  matter versus the raytest's zero-lag-but-coarse verdict?
- **SP / peerless parity.** Whole path host+peers-gated; single-player and
  peerless-host byte-for-byte unchanged; the new message never sent solo.

## Risks / rollback

- **Reveal latency (1 RTT + tick).** Mitigated by the host core sphere + grace.
  If still visible, add a third union term: a cheap host-side forward *wedge*
  used purely as an "about-to-be-seen" pre-crow (predicts the reveal the peer
  hasn't reported yet). Rollback: `xrr_crow_source 0`.
- **Render-flag ambiguity** (`hom_frame` vs `accept_frame`). Resolved
  empirically in Stage A; if neither separates cleanly, last resort is a tiny
  peer-side render hook that stamps mirrors explicitly. Prototype-gated — do not
  build the wire until Stage A's flag is proven.
- **Set now reflects the peer's FOV / render distance.** Generally desirable
  (crow what they see); a peer with a short render distance reports fewer → host
  crows fewer → correct, not a bug. Note it so it isn't mistaken for one.
- **Wire / version.** Protocol bump; stale installs are rejected cleanly by the
  version + config-fingerprint handshake, not mis-parsed.
- **Peer CPU.** A small added walk on the peer (a few dozen mirrors, O(1) each,
  main thread). Peer has headroom (peer perf is not the constraint); host loses
  the ray budget entirely.

## Interactions

- **Supersedes** `xrr_crow_occl` (Plan 2 Stage C) as the primary occlusion
  mechanism. Keep the ray path as the Stage-D fallback; consider removing it
  only after this is proven across a full campaign.
- **Composes with** the cap (`xrr_crow_cap`, Plan 2 B) — but real visibility
  already bounds the set, so the cap is likely unnecessary under this source and
  can stay at 0.
- **Do not co-measure** with Stage E (think-source) or the 2026-07-04 batch
  cvars in the same A/B window.

## Done when

`xrr_crow_source 1` is stable in a real remote-peer session: the host crow
population tracks peer visibility, no reveal-stutter beyond the grace window,
per-peer fallback proven under a peer hitch, default flipped ON; the wedge +
`xrr_crow_occl` path demoted to fallback. Numbers recorded below.

## Results

### Baseline — wedge-only crow load (2026-07-04, branch `perf/peer-visibility-crow`)

Scenario: save right after the guide transition to Rostok → run with the peer
from the entrance to the bar entrance → 360° spin → run down into the bar →
settle with no NPC in direct visibility. Host `[xrr-stats]` (10 s snapshots,
`xrr_crow_occl 0` = raw occlusion-blind wedge):

| Time | phase (inferred) | crow | **wedge** | core | scope | dummy | sched/10s |
|---|---|---|---|---|---|---|---|
| 17:05:38 | just loaded, bubble inactive | 0 | 0 | 0 | 0 | 0 | 0 |
| 17:05:48 | running to bar | 7 | 6 | 0 | 0 | 1 | 554 |
| 17:05:58 | nearing entrance | 10 | 3 | 6 | 0 | 1 | 759 |
| 17:06:08 | **360 at entrance** | 16 | **13** | 2 | 0 | 1 | 1148 |
| 17:06:18 | post-spin | 8 | 5 | 2 | 0 | 1 | 1030 |
| 17:06:28 | descending in | 12 | 4 | 7 | 0 | 1 | 1152 |
| 17:06:38 | inside bar (dense) | 15 | 6 | 8 | 0 | 1 | 1225 |
| 17:06:48 | **settled, none in direct view** | 10 | **6** | 3 | 0 | 1 | 1245 |

**Findings.** (1) The headline: settled with *no NPC in direct visibility*, the
wedge still force-crows **6 NPCs** through the bar walls (occlusion-blind) — the
exact population this plan deletes; peer-reported visibility should report ∅
there, dropping wedge→0 while core=3 + dummy=1 stay. (2) The 360 spike hits
`wedge=13` (81 % of the crow set) — the turning case. (3) Wedge is 40–80 % of the
crow set across the run. (4) `scope=0` throughout (no scoped combat). (5)
`sched` (the *think* bubble, omnidirectional) runs ~100–125 hits/s **continuously
even when settled with nothing visible** — untouched by the crow work, the bigger
untapped lever (Stage E / Plan 2's separate concern).

Caveat: 10 s snapshots are instantaneous, not window-maxima — the true 360 spike
likely exceeded 13. A `crowpk=` window-max was added to `[xrr-stats]` after this
capture to close that gap on the comparison run.

### After Plan 6

*(fill after implementation + real-peer A/B — re-run the identical scenario under
`xrr_crow_source 1` and compare the `wedge` column; settled/occluded rows should
collapse toward 0.)*
