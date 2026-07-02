# Wave 6 (Stage 9 — structural improvements) — open questions & decision log

Status legend: **BLOCKING** = implementation waits on your answer.
**REVIEW** = I'd implement on my own judgment; veto/adjust if wrong.
**REFUTED** = finding disproven during re-scope; no change proposed.

Every item below was re-scoped against the **current** post-Wave-5 code (branch
`refactoring_cleanup`) and each load-bearing claim adversarially verified by a second
agent reading the files independently. Line numbers are current unless marked stale.

---

## Decisions (user, 2026-07-03) — IMPLEMENTED, awaiting in-game test

**Wave 6 = a 5-item set, all wire-neutral, one build. Everything else dropped or deferred.**

| Item | Decision | Files touched |
|---|---|---|
| **B14-minimal** | ✅ implemented | 5 mine/sleep writers → `rpc_*` in `xrr_net_manager_send.cpp` (+ `.h` decls); wrappers in `xrr_net_script.cpp` are one-line forwarders |
| **B15 proxy health** | ✅ implemented | guarded `SetfHealth(_max(health, EPS))` in `xrr_rpc_player_sync.cpp`; `GetPeerHealthAt`→`GetfHealth` in `xrr_net_script.cpp`; `NET.back()` workaround deleted |
| **conn → u32** | ✅ implemented | `xrr_net_script.cpp` — 2 `double conn_d`→`u32`, all 3 redundant `HSteamNetConnection` casts removed |
| **relocate-relations** | ✅ implemented | `xrr_snapshot/restore_proxy_relations` moved `xrr_peer_proxy.cpp`→`xrr_relation_sync.cpp` (renamed w/ `xrr_` prefix); 3 relation includes dropped; callers + 2 peer_db comments updated |
| **R2-A** | ✅ implemented | `xrr_player_sync.cpp:729` `CurrentViewEntity()`→`Actor()` |
| B8 enum | ❌ dropped | — |
| B13 world_items | ❌ dropped (premise false) | — |
| strap-puppet | ❌ dropped (A already done, B keep wall-clock) | — |
| end_session sleep | ⏸ deferred (leave; tighten only if a quit hang is felt) | — |
| R1 cap-unify | ⏸ deferred (unreachable churn; 1-line-per-site if wanted) | — |
| R2-B PDA-slot | ❌ dropped (inert — no consumer) | — |

No protocol bump. **Build required** (C++ touched) — user triggers it. No commit until tested.

---

## Headline findings (read first)

1. **No protocol bump anywhere in Wave 6.** All ten re-scoped items are **wire-neutral**.
   Stage 9 is pure internal restructuring — no `XrrMsgType`, no HELLO, no
   `XRR_PROTOCOL_VERSION` move under any variant. (The one theoretical exception, R1's
   string-cap widening, only changes fanned-out bytes for a name longer than its current
   cap, which no shipped Anomaly id reaches — see R1.) So there is **nothing to coordinate**
   on the wire this wave.

2. **Two items I recommend DROPPING outright** because Waves 1–5 or a factual re-read
   dissolved their premise: **B8 (JoinPhase enum)** — Wave 2 already consolidated the
   teardown the enum was meant to fix, and the booleans are genuinely non-collapsible; and
   **B13 (world_items ownership-event)** — the finding's premise is factually wrong on
   current code (the ownership event is the *opposite* path).

3. **The three high-churn decisions you flagged:** B8 → **DROP** the enum (optional tiny
   helper); B14 → **do the MINIMAL tier only** (mine/sleep writers), the "two-sources"
   rationale for the wider tier turned out overstated; B15 → **DO with a `>0` clamp** (the
   clamp, not invulnerability, is the load-bearing safety — details below).

4. **Same-file collision map** (for sequencing, not correctness): `xrr_net_script.cpp` is
   touched by **B14 / B15 / conn-u32** on *disjoint* line ranges — suggested order if you take
   the net_script items: conn-u32 → B14-minimal → B15 (each edits a distinct range).
   **No other collisions:** relocate-relations is alone in `xrr_peer_proxy.cpp`, and strap-puppet
   (which needs no work) is in `xrr_proxy_stalker.cpp` — the earlier assumption that those two
   shared a file was wrong.

### At-a-glance

| # | Item | Status | Wire | Churn | Risk | My call | Type |
|---|------|--------|------|-------|------|---------|------|
| B8 | JoinPhase/LevelPhase enum | REFRAME | none | M | MED | **DROP** (opt. tiny helper) | REVIEW |
| B15 | Proxy health single source | OPEN | none | XS | MED | **DO** w/ `>0` clamp | REVIEW |
| B14 | Relocate net_script logic | OPEN | none | S–M | LOW | **MINIMAL tier only** | **BLOCKING** |
| — | conn → u32 across bindings | REFRAME | none | XS | LOW | DO (or drop as trivial) | REVIEW |
| — | Move snapshot/restore_proxy_relations | OPEN | none | XS | LOW | DO | REVIEW |
| I-MED | Strap-gesture puppet | PARTIAL | none | XS | LOW | **DROP both** (A done, B keep wall-clock) | REVIEW |
| — | end_session 200 ms sleep | OPEN | none | S–M | MED | DISCUSS (lean: leave / light tighten) | REVIEW |
| B13 | world_items deferred-reject | REFRAME | none | XS | MED | **DROP** (premise false) | REVIEW |
| R1 | string-list cap unify (63/127/255) | OPEN | none² | XS | LOW | DISCUSS (lean: unify to 256) | REVIEW |
| R2 | send_full divergences | REFRAME | none | XS | LOW | DO actor-source; opt. slot | REVIEW |

² wire-neutral for all shipped content; see R1.

---

## Q1 (B8) — JoinPhase/LevelPhase enum replacing the ~5 lifecycle booleans — **recommend DROP**

**Re-scope.** Post-Wave-2 the gate booleans in `xrr_net_manager.h` are **not** one linear
"join phase" — they are **four orthogonal groups** with different owners and inverse
lifetimes:

- **(A) peer-side per-level join gates**, all cleared together in `reset_level_state()`
  (`xrr_net_level_change.cpp:130-155`): `m_join_complete` (h:702), `m_pending_world_sync`
  (h:669), `m_join_bulk_received` (h:670).
- **(B) bridge-owned directed-change flag** `m_host_directed_level_change` (h:655) — cleared
  by the two engine-bridge seams `xrr_intercept_level_change` / `xrr_override_actor_level`
  (`xrr_net_level_change.cpp:71,127`), deliberately **not** in `reset_level_state`.
- **(C) host-side post-transition settle** `m_host_post_transition` / `m_broadcast_resume_at`
  (h:694-695) — owned by `on_host_level_change` + `set_game_loaded`, **not** touched by
  `reset_level_state`.
- **(D) host-auto latch** `m_host_auto_attempted` (h:686) — re-armed **only** on a fresh
  local-actor `net_Spawn` (`xrr_net_send_level.cpp:147`) and explicitly **surviving**
  `end_session` (so a mid-game disconnect can't re-grab 27015). The exact inverse lifetime of
  the join gates.

Wave 2 already routed **all five** teardown sites (`on_host_level_change`, `on_host_save_load`
×2, `handle_load_level`, `handle_session_reset`) through the single `reset_level_state()`
function, with `end_session()` as its strict superset. **That is exactly the "reset in 3
places with different subsets" hazard B8 named — and it is already gone.** The remaining
subset-differences are deliberate, commented correctness invariants (verified accurate).

**Wire:** NONE (none of these booleans is serialized; they toggle on message *receipt*).
**Behaviour:** a naive linear enum would *change* behaviour by clearing the wrong group
(strand a peer's `PEER_LEVEL_REQUEST`, or drop a queued rejoin). **Churn:** full enum ~80–150
LOC across 5 `.cpp` sites + every reader rewritten; MED risk on the most fragile subsystem.

**Why DROP.** The enum trades five well-named, individually-commented, single-purpose booleans
for one enum plus a transition function riddled with "except on the host / except on
`net_Spawn` / except the bridge owns this one" carve-outs — i.e. *more* state and *more* bug
surface, not less, for zero behavioural gain. Classic align-with-vanilla / simplicity call.

> **DECISION NEEDED (REVIEW):** Agree to **DROP the JoinPhase/LevelPhase enum** from Wave 6?
> Wave 2 already collapsed the subset-divergence hazard into `reset_level_state()` +
> `end_session()`, and the four gate groups are non-collapsible (they live in different
> processes with inverse lifetimes). **Optional** consolation prize: factor a named
> `reset_peer_join_gates()` out of `reset_level_state` and call it from both there and
> `end_session` as a belt-and-suspenders against reporter-trio drift (~15–25 LOC, XS) — but
> `reset_level_state` already essentially *is* that helper, so even this is marginal. My
> recommendation: **drop the enum; skip the helper unless you want it.** Or do you want the
> enum built anyway?

**DECISION (user, 2026-07-03): DROP the enum, no helper.** No code change; the Wave-2
consolidation stands. Item closed.

---

## Q2 (B15) — Proxy health single source of truth — **recommend DO, with a `>0` clamp** ⚠️ *the "needs care" one*

**Re-scope (confirmed live).** Player-proxy health genuinely has two sources of truth:

- Receive path `handle_player_state` (`xrr_rpc_player_sync.cpp:176`) calls the **shared**
  `apply_net_update` (`xrr_mirror_apply.cpp:101-182`), which writes health **only** into the
  proxy's `NET` interpolation deque (`N.fHealth`), never `SetfHealth`. So `p->GetfHealth()`
  stays pinned at spawn-time max forever.
- The workaround: the Lua binding `GetPeerHealthAt` (`xrr_net_script.cpp:321-332`) reads
  `p->NET.back().fHealth` instead of `GetfHealth()`. Its own comment documents this and points
  (stale ref 694-696 → now **850-851**) at the mirror path.
- Mirrors already do it right, in the **caller** (not the shared helper):
  `if ((mask & AI_HEALTH) && mon->g_Alive()) mon->SetfHealth(health);`
  (`xrr_mirror_apply.cpp:850-851`) — the `g_Alive()` guard is the Karlik corpse-resurrect fix.
- **Sole consumer** of proxy health anywhere: `xrr_peer_hud.script:104` (party-roster HP bar).

**The care (verified).** The proxy is a `Local()` `CAI_Stalker`. `CEntityAlive::UpdateCL`
(`entity_alive.cpp:236`) auto-kills any `Local() && !g_Alive() && !AlreadyDie()` entity every
frame via the unconditional `inherited::UpdateCL()` at `CustomMonster.cpp:481-482`.
`invulnerable()` gates **only `Hit()`** (`CustomMonster.cpp:889`), **not** `SetfHealth` or the
auto-kill. So a naive `SetfHealth(streamed 0)` on a live proxy would flip `g_Alive()` false
and the engine would locally `KillEntity` it — racing/double-firing against the authoritative
reliable **`PLAYER_DIED` → `apply_death()`** (`xrr_proxy_stalker.cpp:564-571`). **The `>0`
clamp — not invulnerability — is the load-bearing safety.**

**Wire:** NONE (health already on the wire, `xrr_player_sync.cpp:483`, and read on receive;
this only changes receive-side apply + the binding read). **Churn:** XS (~6–12 LOC, own files).

> **DECISION NEEDED (REVIEW — sign off on the clamp):** In `handle_player_state`
> (`xrr_rpc_player_sync.cpp`, right after the `apply_net_update` call ~line 176), add the
> mirror's guarded `SetfHealth` **clamped strictly positive**:
> `if ((mask & AI_HEALTH) && proxy->g_Alive()) proxy->SetfHealth(_max(health, EPS));`
> (EPS ≈ 0.001), so a streamed `0` can never reach the invulnerable proxy and trip the
> auto-kill; **death stays exclusively on the `PLAYER_DIED` edge**. Then simplify
> `GetPeerHealthAt` (`xrr_net_script.cpp:321-332`) to
> `return p->g_Alive() ? p->GetfHealth() : 0.f;` and delete the `NET.back()` workaround +
> comment. Put the `SetfHealth` in the **proxy caller**, NOT in the shared `apply_net_update`
> (mirrors already `SetfHealth` at 850, so the shared helper would double-apply). Approve the
> `>0`-clamp form, or leave B15 as-is (the HUD already reads correctly today via the
> workaround)?

**DECISION (user, 2026-07-03): DO with the `>0` clamp** as proposed — guarded
`SetfHealth(_max(health, EPS))` in the proxy caller (`xrr_rpc_player_sync.cpp`), simplify
`GetPeerHealthAt`, delete the `NET.back()` workaround. Death stays on `PLAYER_DIED`.

---

## Q3 (B14) — Relocate xrr_net_script.cpp business logic — **BLOCKING: pick a tier (I recommend MINIMAL)**

**Re-scope (all 5 sites still live in `xrr_net_script.cpp`).**

1. **Mine + sleep inline writers** (`:681-742`) — the real convention violation. **Five**
   inline `XrrWriter w;` bodies (`peer_mine_plant`, `mine_sync`, `mine_sync_to`,
   `sleep_request`, `sleep_begin`), all self-gating, all `send_*` inline. These are the
   **only** writers in the codebase that hand-roll `XrrWriter`+send in the binding layer
   instead of an `XrrNetManager::rpc_*` method in `xrr_net_manager_send.cpp` — they break the
   documented 4-step message convention. (Finding named only "mine ~684-720"; the **two SLEEP
   writers are the identical violation** and must be bundled.)
2. **Party-item count/consume distribution** (`:573-613`) — genuine host-side business logic
   (PeerDb walk + distribution algorithm).
3. **`nearest_in_range_xz`** (`:244-279`) — XZ proximity search in the binding layer.
4. **`send_load_level` PeerDb position-restore policy** (`:334-367`) — read/validate/override
   of `pd->last_pos`. ⚠️ **Correction:** the re-scope first billed this as a "two-sources-of-
   truth" duplicate of `xrr_net_level_change.cpp:207-231`; the **verify pass refuted that** —
   `level_change.cpp` only *writes* `pd->last_pos` (the fanned arrival); the read+validate+
   override logic lives **only** in `script.cpp`. There is **no duplicate to dedup**, so
   consolidating here would be *inventing* a shared helper, not removing a smell. This weakens
   the case for touching site 4.
5. **CSV/colon parser** (`:389-410`) — parses `"section:count,…"`; trivial glue.

**Wire:** NONE (verbatim moves emit byte-identical payloads; the self-gates **must** travel
with the writers or a wrong-side call would newly emit).

**Tiers:**
- **A — MINIMAL (recommend):** move the 5 mine/sleep writers into self-gating
  `XrrNetManager::rpc_*` methods in `xrr_net_manager_send.cpp` (+ decls in the header); the
  Lua wrappers shrink to one-line forwarders. Matches the dominant self-gating `rpc_*` pattern
  already there (`rpc_interact`/`rpc_door_state`). ~25 LOC, wire-neutral, LOW risk. This is the
  only *convention* fix.
- **B — + site 4 merge:** now known to be a helper-invention, not a dedup (see correction).
  Downgraded to optional cohesion tidying.
- **C — FULL:** also relocate party-distribution / nearest-search / CSV parser. Mostly
  aesthetic SOLID tidying, no bug-surface reduction, real copy-error risk on correct code.

> **DECISION NEEDED (BLOCKING):** Which tier?
> **(A) MINIMAL** — 5 mine/sleep writers → `rpc_*` in the send file. *My recommendation — it's
> the only documented-convention violation, verbatim + wire-neutral.*
> **(B) A + site-4** — plus the load_level policy (now a helper-invention, not a dedup; take
> only if you want the accessor thinned regardless).
> **(C) FULL** — plus party/nearest/CSV; I'd **skip** this as churn.
> Recommendation: **A only.** If you also want B/C, do B14 **last** among the net_script items
> (its moves shift the most lines). Suggested net_script ordering: conn-u32 → B14-A → B15.

**DECISION (user, 2026-07-03): MINIMAL tier only** — relocate the 5 mine/sleep inline
`XrrWriter` senders into self-gating `rpc_*` methods in `xrr_net_manager_send.cpp`. Site 4
(load_level) and the FULL tier (party/nearest/CSV) are NOT done.

---

## Q4 (conn → u32) — Standardize the connection handle across bindings — **recommend DO (or drop as trivial)**

**Re-scope.** `HSteamNetConnection` is `typedef uint32` (never serialized — it only selects a
socket in `SendMessageToConnection`). Three morally-identical Lua→C++ send bindings type it two
ways: `lua_alife_send_quest_list_response` (`xrr_net_script.cpp:536`) and
`lua_alife_send_ranking_response` (`:624`) take **`double conn_d`** (+ a redundant
`static_cast<HSteamNetConnection>`), while `lua_alife_send_faction_set` (`:558`) already takes
**`u32 conn`**. Everything below the bindings (`rpc_*`, transport) is already uniformly
`HSteamNetConnection`.

**Not a correctness hazard** — a `uint32` round-trips losslessly through a `lua_Number`
(2³² < 2⁵³), and no Lua code does arithmetic on `conn` (it's carried opaquely via
`_G.xrr_quest_accept_conn` / `xrr_cf_task_owner`). This is the **inverse** of the u64/netid
rule: `conn` is exactly the case where a plain number is safe — do **not** fold it into any
"numbers → strings" sweep.

**Wire:** NONE. **Churn:** XS (~4–8 LOC, one file: swap the two `double conn_d` → `u32 conn`,
drop the two casts). Pick **u32** (removes casts) not double (would add one to `faction_set`).

> **DECISION NEEDED (REVIEW):** Standardize the three send bindings on `u32 conn` (change
> `:536` and `:624`, delete their casts; `:558` already matches). Optional cosmetic add-on:
> make the 5 `lua_pushnumber((lua_Number)sender)` push sites in `xrr_rpc_pda.cpp`
> (231/260/272/326/355) symmetric. (a) accept on `u32`, (b) accept + push-site pass, or
> (c) DROP as too trivial for Wave 6? Recommendation: **(a)**, batched into the same
> `xrr_net_script.cpp` edit as B14/B15.

---

## Q5 (relocate-relations) — Move snapshot/restore_proxy_relations into relation_sync — **recommend DO**

**Re-scope.** The two helpers are TU-private statics in
`src/xrGame/xrRazom/player/xrr_peer_proxy.cpp` (the finding's `xrr_proxy_stalker.cpp` ref was
wrong — that file exists but holds the `CProxyStalker` entity, a different concern):
`snapshot_proxy_relations` (`:431-488`) and `restore_proxy_relations` (`:490-517`), section
banner at `:429`, block ends `:517`. Three callers, all `XrrNetManager` methods in the same
file: `spawn_peer_proxy` (`:617`), `release_peer_proxy` (`:673`), `snapshot_all_proxy_relations`
(`:715`).

Destination `sync/xrr_relation_sync.cpp` already owns the near-identical
`xrr_send_relation_sync` (`:48`, same RELATION_REGISTRY walk) and **already includes every
header** the moved bodies need; `xrr_peer_proxy.cpp` already includes
`../sync/xrr_relation_sync.h` (so callers need no new include) and can **drop** three
relation-only includes (`:24-26`). Both TUs already in the vcxproj — no project change.

**Wire:** NONE (pure intra-DLL move; the sidecar layout is serialized separately in
`xrr_peer_db.cpp`, untouched). **Behaviour:** PRESERVING if done as a verbatim cut/paste with
only the linkage change (`static` → external + header decls). **Churn:** XS (~89 LOC moved,
2 files). Genuine cohesion win + a real de-include (Stage-5 spirit).

> **DECISION NEEDED (REVIEW):** Verbatim-move both helpers into `sync/xrr_relation_sync.cpp`,
> declare them in the header, drop the three now-redundant includes from `xrr_peer_proxy.cpp`.
> **No same-file collision** — the strap-puppet item is in `xrr_proxy_stalker.cpp`, not this
> file (an earlier assumption to the contrary was wrong), so relocate-relations can land
> standalone. Approve the move?

---

## Q6 (I-MED, strap-puppet) — Strap-gesture puppet: blend end-callback + single predicate — **recommend DROP both (A already done, B keep wall-clock)**

**Re-scope.** The puppet lives in `player/xrr_proxy_stalker.cpp` (the `CProxyStalker` entity),
**not** `xrr_peer_proxy.cpp`. It reproduces vanilla's animate-then-sling holster/draw gesture so
the peer avatar visibly plays a holster/draw clip before the weapon jumps to/from the back.
Anatomy: wall-clock constants `XRR_STRAP_HOLSTER_MS 700` / `XRR_STRAP_DRAW_MS 600` (`:370-371`);
`apply_strap_transition()` (`:378-429`) opens the window on the `FLAG_STRAPPED` edge and arms
`m_strap_anim_until_ms`; `update_strap_transition()` (`:431-472`, per-tick from `shedule_Update`
`:155`) re-asserts the weapon HUD state each tick and flips `strapped_mode` on the deadline.

**(A) single "puppet allowed?" predicate — already done.** The "4 duplicated wedge guards" are
**already one extracted predicate** `weapon_switch_in_flight()` (`:373-376`), done in
`f3523de9` (Jun 28, ancestor of the Wave-5 tip). Its 4 call sites (`:252/:354/:391/:450`) share
that *condition* but their guarded *bodies differ* — sites 1 & 4 have side-effects
(`m_last_fire_flags = flags`; reset `eIdle` + clear `m_strap_anim_kind`), sites 2 & 3 bare-return
— so no further behaviour-preserving consolidation exists. The finding's "duplicated 4×" premise
is stale (describes the pre-`f3523de9` state).

**(B) blend end-callback instead of wall-clock — DROP.** The callback *mechanism* works on this
path (the legs already use `PlayMotionByParts(…, legs_play_callback, this)`, firing via
`CBlend::update_play`), and holster/draw are `stop_at_end` one-shots so a callback *could* fire.
**But it is not reliable for the torso channel as played:** `drive()` passes a **NULL** callback
to the torso `PlayCycle` (`xrr_proxy_anim.cpp:469`), and the shared torso channel re-`PlayCycle`s
on every pose diff (aim toggle, movement change), which can destroy/replace the holster blend
mid-gesture → the callback would fire early, late, or on the wrong clip without extra bookkeeping.
Align-with-vanilla cuts *against* (B): vanilla drives strap completion off an anim-end callback
via `CStalkerAnimationPair`, but the proxy driver **deliberately bypasses** that machinery
(`take_over_once()` → `am.torso().reset()`, `xrr_proxy_anim.cpp:133-138`) so no stalker blend
competes. Reconnecting the vanilla callback would *re-entangle* the proxy with the exact machinery
the driver was written to escape — more engine-fighting, not less. The wall-clock is the simpler,
appropriate substitute for a state-driven synthetic avatar where only the boolean posture is
synced truth; worst case is a holster clip that visibly cuts/lingers by <200 ms on a remote
avatar. Payoff (700 ms → exact clip length) is cosmetic; churn+risk of (B) not justified.

**Wire:** NONE — the gesture is not its own message; it rides the `FLAG_STRAPPED` (0x20) bit in
the `AI_FLAGS` slice of the existing `PLAYER_STATE`/`ALIFE_NPC_STATE_BULK` channel. Only the
boolean posture is on the wire; the animation + its 700 ms timing are 100% local.

**Status:** PARTIAL — (A) DONE_ALREADY, (B) OPEN-but-DROP-on-merit. **Churn:** XS (A: zero LOC;
B: ~15–25 LOC if pursued). **Risk:** LOW (A) / MED (B).

> **DECISION NEEDED (REVIEW — both resolve to no-op):**
> **(A)** the 4-guard consolidation is already `weapon_switch_in_flight()` (`:373`); the four
> call-site bodies differ (two gate, two clean up state), so no further consolidation is
> behaviour-preserving. **Confirm we close (A) as done.**
> **(B)** replacing the 700 ms strap timer with a blend end-callback is feasible for the *legs*
> but unreliable for the *torso* channel (replays on pose diffs; NULL callback today) and would
> re-entangle the proxy with the `CStalkerAnimationPair` machinery the driver bypasses.
> **Recommendation: keep the wall-clock — confirm we DROP (B).**
> No same-file collision with Q5 (strap puppet is in `xrr_proxy_stalker.cpp`; relations are in
> `xrr_peer_proxy.cpp`).

---

## Q7 (end_session sleep) — 200 ms blocking sleep → linger / staged teardown — **recommend DISCUSS (lean: leave, or light tighten)**

**Re-scope.** `xrr_net_manager.cpp:1304` — `std::this_thread::sleep_for(200ms)`, **host-only**,
inside `end_session()`, on the **main thread**. Teardown order: broadcast reliable
`SESSION_RESET` (`:1284`) → `OnSessionEnd` Lua (`:1295`) → per-peer `CloseConnection(…, true)`
with **linger already enabled** (`:1300`) → 200 ms sleep (`:1304`) → `close_listen_socket`
(`:1305`). The sleep is a crude barrier so the **separate poll thread's** `RunCallbacks()`
(50 ms cadence, `:171-196`) fires ~4× and pushes the queued reliable + linger FIN out the UDP
socket **before** `CloseListenSocket` closes it *ungracefully* (per the GNS header). The peer
path is already non-blocking (`xrr_net_sockets.cpp:111`, linger=false, no sleep) — correctly
different, don't unify.

**Reality check:** fires **once**, host-only, at quit-to-menu — masked by the menu transition;
almost certainly **not** a perceptible hang. Downside of getting a fix wrong is worse than the
stall: dropping the drain loses `SESSION_RESET` delivery → peers hang until timeout (a
regression in the clean-disconnect UX). **Wire:** NONE. **Behaviour:** timing-only.

> **DECISION NEEDED (REVIEW):** Three options —
> **(A) DROP** — leave the 200 ms; it's correct, rarely hit, and masked. *Lean.*
> **(B) LIGHT TIGHTEN** — call `FlushMessagesOnConnection(conn)` per peer after the
> linger-close to force the reliable `SESSION_RESET` onto the wire immediately, then cut the
> sleep to ~50–80 ms (one guaranteed `RunCallbacks` cycle). Same bytes, ~120 ms less stall,
> delivery still guaranteed. ~10 LOC, one file. *Do this only if you've felt a quit hang.*
> **(C) FULL STAGED TEARDOWN** — latch a deadline, return immediately, finish
> `close_listen_socket` after update() pumps ~3 ticks. ~40 LOC + a new teardown state to order
> against the ~30 post-sleep clears; I'd **avoid** it (a state machine to erase a stall nobody
> notices). Recommendation: **(A)**, or **(B)** if you report a real hang.

---

## Q8 (B13, world_items) — deferred-reject → ownership-event alignment — **recommend DROP (premise false)**

**Re-scope.** The finding proposed replacing the one-frame deferred-reject queue
(`xrr_world_items.cpp`: decl `:103-109`, drain `:205-219`, enqueue `:384-425`) with "an engine
event already hooked — `Process_event_ownership`." **That premise is factually wrong on current
code** (verified against both engine hooks):

- `Process_event_ownership` (`xrServer_process_event_ownership.cpp:87`) → `xrr_on_world_item_taken`
  → emits **`WORLD_ITEM_REMOVE`**. It is the item-**TAKEN** / re-parent-to-a-**new-owner** path
  — the logical **opposite** of reject.
- The reject queue exists to absorb the engine's NPC-death **eject-all-then-re-parent-non-
  weapons-back-to-the-corpse** sequence. That re-parent-back is an **internal alife re-attach**
  (sets `ID_Parent` back to non-`0xffff`) that does **not** surface as a client ownership packet
  — so **no event fires at that moment**. The one-frame defer + `is_ground_item_se` re-check
  (`:272-284`, false when `ID_Parent != 0xffff`) is compensating for ordering the engine gives
  no event for.

Removing/rewiring it would resurrect the transient ghost-corpse-loot `SPAWN` bug the queue was
built to prevent. **Wire:** NONE (host-side timing only). Confidence it's a *real* simplification
= LOW (matches the finding's own hedge); confidence a naive rewrite *regresses* = HIGH.

> **DECISION NEEDED (REVIEW):** **DROP B13**, keep the queue + its R5-retained comment. The
> only way to revisit is to first prove the corpse re-grab flows through *some* distinguishable
> engine hook (it currently looks like a bare internal re-attach shared with legit pickups) —
> and even then it'd be a lateral move, not a simplification. Agree to drop, or do you want that
> engine trace done as a separate spike?

---

## Q9 (R1) — string-list fan-out cap unification (63/127/255) — **recommend DISCUSS (lean: unify to 256)**

**Re-scope.** Three host fan-out (re-broadcast) sites cap the copied string via a fixed stack
buffer, each a different size: achievement `char[256]` (`xrr_achievement_sync.cpp:85`), route
`char[64]` ×2 (`xrr_route_sync.cpp:124-126`), encyclopedia `char[128]`
(`xrr_encyclopedia_sync.cpp:58`). Wave 5 unified the **copy idiom** (`xrr_copy_strview`) but
deliberately kept the **sizes** — R1 is exactly that deferred residue.

**Verified against game data:** every real Anomaly id sits far under even the smallest cap —
route map-codes ≤ **5** chars (`txr_routes` tops at 5), achievement ids ≤ ~**19**, encyclopedia
section ids ≤ **56** (< 127). So unifying to `char[256]` is **behaviour-identical for all
shipped content**. The join-bulk path doesn't truncate at all (raw `w_str`), so there's a
latent asymmetry that only matters for a >cap name — unreachable today, and widening would only
make the fan-out *match* the join-bulk. Same class as Wave 5's R3 "unreachable cap" case.

**Wire:** NONE in practice. **Churn:** XS (~3–5 LOC: route 64→256 ×2, encyclopedia 128→256;
achievement already 256).

> **DECISION NEEDED (REVIEW):** Unify the three fan-out buffers to one `char[256]` (optionally
> behind a named `XRR_FANOUT_STR_MAX`), or DROP as pure churn and keep the domain-tight sizes?
> Lean: **unify** (XS/LOW, removes the unreachable truncation asymmetry) — but legitimately
> droppable. Decide together with any leftover R3-style "unreachable cap" item under the same
> rule.

---

## Q10 (R2) — send_full divergences (PDA-slot filter; CurrentViewEntity vs Actor()) — **recommend DO the actor-source fix; slot is optional**

**Re-scope.** Wave 5 extracted the shared serializer `write_player_state`
(`xrr_player_sync.cpp:465-517`), but it serializes fields **verbatim** — it does not derive
`slot` or resolve the actor, so both divergences live at the **call sites**, still open:

- **Divergence 2 (actor source) — the real fix.** The tick uses `Actor()` (`:546`, Wave-2
  death-edge fix); `send_full` still uses `Level().CurrentViewEntity()` (`:729`). During a
  scripted `SetViewEntity`/cutscene at the join instant, `CurrentViewEntity()` can cast to null
  (snapshot silently skipped) or a non-actor. One-line fix to `Actor()`.
- **Divergence 1 (PDA-slot filter) — inert.** The tick forces `slot = NO_ACTIVE_SLOT` when a
  `CPda` is in hand (`:620-624`); `send_full` doesn't (`:751`). **Verified this is an observable
  no-op:** the receiver's `apply_flags` **ignores the `slot` param entirely**
  (`xrr_proxy_stalker.cpp:200-233`), host PeerDb doesn't store slot, no Lua reads `PLAYER_STATE`,
  and the visible weapon is driven by the separately-sent, already-PDA-filtered `PLAYER_EQUIPPED`.
  **So the original finding's "join-with-PDA-open shows the PDA wrongly" is stale/incorrect.**

**Wire:** NONE (same mask/fields; only two computed source values change). **Churn:** XS
(~3 LOC, one file).

> **DECISION NEEDED (REVIEW):** **(A)** change `send_full`'s actor resolution (`:729`) from
> `CurrentViewEntity()` to `Actor()` — the real robustness fix, matches the proven tick
> convention. **(B)** optionally add the tick's PDA-slot override after `:751` purely for
> writer symmetry — **but it fixes no observable bug** (the `PLAYER_STATE` slot field has no
> live consumer). Approve **A only**, **A+B** (B as opportunistic hygiene), or defer both?
> Recommendation: **A now; B opportunistically in the same edit or skip.** (Note: `send_equipped`
> / `poll_equipped` still use `CurrentViewEntity()` but both guard `if(!actor) return`; a broader
> "standardize on `Actor()`" sweep is a separate decision, out of R2 scope.)

---

## Cross-cutting: suggested Wave 6 shape (once you've decided)

- **No protocol bump.** Nothing here touches the wire.
- **If you take the net_script cluster** (B14-A, conn-u32, B15): edit `xrr_net_script.cpp` in
  the order **conn-u32 → B14-A → B15** (disjoint ranges, avoids rebases).
- **relocate-relations** lands standalone (no same-file collision; strap-puppet is a different
  file and needs no work).
- **Drops** (my recommendation): B8 enum, B13, and strap-puppet (both sub-items resolve to
  leave-as-is). **Discuss/optional:** end_session sleep, R1.
- **Clear DOs** (pending your veto): B15 (with clamp), conn-u32, relocate-relations,
  R2-A, B14-A.
