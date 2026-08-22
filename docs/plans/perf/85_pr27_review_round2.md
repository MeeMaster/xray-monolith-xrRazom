# 85 — PR #27 review round 2 (8 findings, validation + fixes, 2026-08-20)

Second review sweep over `develop...perf/host-optimization` (PR #27, branch head
`2127c59e7`). Static review only — nothing built, nothing run. Every finding
below was re-derived against the tree before any code was touched, because the
previous round's post-mortem (doc 84) recorded two fixes shipped for premises
that did not survive contact with the source.

**Score: 3 confirmed, 1 confirmed-as-latent, 1 split, 3 refuted.** Two of the
three refutations re-raise items doc 84 already refuted; both still refute, for
the same reasons, now re-verified against the current head.

---

## 1 — Explosion marks queue forever when `on_host_tick` is off — **REFUTED**

`sync/xrr_physics_sync.cpp:550`, `:561`.

The finding reads the gate on the bridge (`xrr_mark_phys_explosion`,
`:1205`, `is_host()` only) and concludes a peerless host accumulates centers
forever. The bridge has exactly **one** caller, and it is peer-gated one frame
up: `xrr_on_explosive_exploded` (`sync/xrr_destroyable_sync.cpp:90`) returns on
`!mgr->has_active_peers()` *before* reaching the mark at `:92`. With zero peers
nothing is ever queued. This is the same refutation doc 84 recorded; it still
holds at this head.

What is left is a real but bounded window, and it is not the one described. The
caller's gate is `has_active_peers()`; the drain's gate
(`net/xrr_net_manager.cpp:1055`) additionally requires
`Device.dwTimeGlobal >= m_broadcast_resume_at`. During the 750 ms
post-transition settle (`XRR_TRANSITION_SETTLE_MS`, `:272`) peers are present
and the drain is not running, so blasts in that window queue and are drained on
the first tick after it — which is what the drain is for. `reset()` clears the
vector (`:608`) from both `clear_level_sync_state` and `end_session`.

Worst case if a queued center does go stale: `mark_interesting` (`:330`) erases
the id from `m_settled` and inserts a default `PhysSyncEntry`, i.e. a prop
becomes broadcast-eligible for a while. No destructive action. Not fixed.

## 2 — `queue_edge` accumulates on a peerless host, ships stale at first join — **REFUTED**

`ai/xrr_ai_broadcast.cpp:583`, `:600`.

The premise is right and the consequence is wrong. `xrr_send_monster_control_edge`
(`mirror/xrr_mirror_apply.cpp:1173`) gates on `is_session_active()`, which is
`m_is_host || m_client.is_connected()` (`net/xrr_net_manager.h:45`) — true for a
peerless auto-host — so edges *do* accumulate into `m_edge_buf` with no receiver.

They are never delivered. A joiner enters `m_players.peers()` at HELLO
(`net/xrr_net_handshake.cpp:518`), which is what opens the flush gate at
`net/xrr_net_manager.cpp:1083`; readiness is a separate list written later
(`m_ready_peers`, `player/xrr_player_manager.cpp:153`) and `send_rpc_all`
filters on it. So on the first `update()` after HELLO — thousands of ticks
before the peer is ready — `flush_edges` sends to nobody and then clears
unconditionally (`:610`). The solo backlog is discarded, not shipped.
`XrrAiBroadcast::reset()` (`:474`) additionally clears it on the level-load seam
(`net/xrr_net_manager.cpp:365`).

Residual, unchanged from doc 84's note: a solo host carries up to a 32 KB idle
buffer that recycles through the overflow flush. Cosmetic; not fixed, because
fixing a refuted finding is how the last round shipped a bug.

## 3 — `s_pending_avatar_drops` survives session teardown — **CONFIRMED** (fixed)

`sync/xrr_possession.cpp:1072`.

The premise checks out in full. There is no teardown path: `clear_level_sync_state`
(`net/xrr_net_level_change.cpp:56-71`) has no possession entry, and `end_session`
calls only `xrr_drop_all_gear_reservations()`, which touches `s_possession` and
nothing else. `xrr_tick_possession` runs under `game_live` alone — not
session-active, not host — so `drain_avatar_drops()` executes on the first live
frame of whatever comes next, solo game included.

An entry survives only across an interval where the drain does not run (a level
teardown inside its 4-frame window), and `Device.dwFrame` is monotonic, so a
survivor is expired on arrival. `avatar_held_item` (`:1037`) asks only whether
`item_id`'s server entity has `ID_Parent == avatar_id` — both host-lease ids
that are minted again next session. On a match it calls `xrr_release_entity`
and destroys a live item out of a live inventory.

The finding's own follow-up question — does `s_pending_materialize` need the
same treatment — resolves to **yes, and it is worse**: on a stale hit it calls
`xrr_materialize_avatar_inventory` (`:2111`), writing a whole peer inventory
into whatever object now answers to `avatar_id`. It is narrower (it needs the
same peer connected under the same netid for `peer_nickname`/PeerDb to resolve)
but the failure is larger. Two more file-statics in the same file share the
shape and lifetime: `s_pending_settles` (erases a PeerDb inventory entry) and
`s_gear_inflight` (a stale suppression window on a recycled avatar id).

**Fix:** one `xrr_possession_clear_pending()` clearing all four, called from
`end_session`. Deliberately *not* hooked into `clear_level_sync_state`: within a
session the ids keep their meaning across a transition, and a pending
materialise is queued exactly once, from the join path
(`net/xrr_rpc_join.cpp:1032`) — clearing it on a transition would lose the
peer's inventory instead of protecting it. The session boundary is where the
ids stop meaning anything.

## 4 — `dispatch_one` runs on a reference into `m_deferred` — **CONFIRMED, latent** (fixed)

`net/xrr_net_rpc.cpp:1285`.

Both halves of the finding's own trace re-verified. `flush()` (`:375`) and
`purge_type()` (`:388`) are the only mutators, and neither is reachable from
inside a handler today: `end_session` is called only from `update()`
(`net/xrr_net_manager.cpp:803`, `:814`) and the SESSION_RESET handler defers it
(`net/xrr_rpc_world.cpp:459`); `purge_type` runs only at the level-load seam
(`net/xrr_net_manager.cpp:358`). One path the finding did not list — the Lua
binding `XrrNet():EndSession()` (`net/xrr_net_script.cpp:1172`) — is also clear:
its three call sites (`xrr_menu.script:50`, `:177`,
`xrr_ui_peer_faction.script:441`) are all menu/dialog handlers, none reachable
from a dispatch.

So: a latent hazard, not a live bug. Fixed anyway because the cost is three
lines and the alternative is a comment nobody reads before adding the fourth
mutation site. The payload is swapped out of the slot *before* dispatching
(reusing one buffer, so no per-message free), and the loop already re-reads
`size()` each iteration — that pairing is what makes it index-safe. Behaviour is
unchanged: the dispatched slot still ends up empty, and the compaction path
below only ever looks at indices ≥ `def_done`, which the loop never touches.

## 5 — `s_rel_sync_slots` never cleared — **REFUTED**

`sync/xrr_relation_sync.cpp:375`.

Doc 84 already refuted this; re-verified. A stale slot cannot do damage because
`xrr_send_relation_sync` (`:278`) returns at `:284` unless
`player_dummy_peer_netid(proxy_id)` resolves — i.e. unless the id is a live
proxy of a connected peer. The flush tick (`:398`) then clears `dirty` and
erases the slot one window later, so the list self-drains. The two outcomes are
"one O(1) no-op then erase", or "one redundant packet, correctly addressed".

The finding's second half is right to expect a benign answer: `s_next_tg`
(`:1599`) is a monotonic deadline against `Device.dwTimeGlobal`, so a value
carried into a later session is already in the past and the first tick runs
immediately — which is the wanted behaviour, not a defect. Identical to
`s_disguise_next_tg` (`:1633`). Left alone.

## 6 — `xrr_section_is_anim_prop` re-parses LTX on every call — **CONFIRMED, impact overstated** (fixed)

`sync/xrr_possession.cpp:1685`.

The premise is exact: `section_exist` + `line_exist` + `r_bool`, and `line_exist`
re-runs `section_exist` while `r_section` does a `strcpy`+`strlwr` before its own
`lower_bound` (`xrCore/xr_ini.cpp:1566-1621`) — so one call is ~5 binary searches
over every section the modlist defines. The verdict is immutable: `pSettings` is
merged once at startup. 14 call sites confirmed.

The impact claim does not survive, though: **none of the 14 sites is per-frame.**
They are event-driven (item take/drop/mutation, ITEM_INTENT) or bounded loops
run once (`xrr_send_join_world_items`, `player/xrr_peer_db.cpp:203/599`). The
honest figure is single-digit milliseconds inside a join, and microseconds per
player action — cheap insurance, not a hot-path win.

**Fix:** memoised in a function-local `std::unordered_map<xr_string, bool>`
wrapping the unchanged predicate. Same map type PeerDb already keys by
`xr_string` (`player/xrr_peer_db.h:59`). Main-thread only, like every caller.

**One premise of the fix was wrong and had to be corrected.** "The verdict is
immutable because `pSettings` is merged once at startup" — the finding says it,
I wrote it into the first version of the comment, and it is false. The engine
exports `reload_system_ini()` to Lua (`xrServerEntities/script_ini_file_script.cpp:25`,
compiled in via `INI_FILE_EXTENDED_EXPORTS`, bound at `:214`), which `Destroy()`s
`pSettings` and news a fresh one. Base Anomaly never calls it, but **GAMMA does,
from a player-reachable path**: `_g.script`'s `reload_ini_sys()` wrapper (shipped
by the Log-spam-remover mod's `_g.script`) is called from `ui_options.script`'s
`func_localization` on a language change, in six GAMMA mods, and that branch
explicitly handles `level.present()` — i.e. mid-session. MCM binds it to NUMPAD0
too, but only under `DEV_DEBUG`.

A stale verdict would be harmless *today* (nothing in a language reload changes
`anim_item`), which is exactly why it would have sat there until something did.
The memo is therefore keyed to the `pSettings` instance: a pointer compare per
call, cleared when the instance changes. That covers every reload cause rather
than the one that happens to exist, which is the class-not-instance rule the
mod-triage section of `CLAUDE.md` asks for.

## 7 — Four different "is this a bolt" tests — **SPLIT: one confirmed (fixed), two refuted**

`sync/xrr_world_items.cpp:678`, `mirror/xrr_mirror_weapon.cpp:263`,
`mirror/xrr_mirror_spawn.cpp:612`, `sync/xrr_possession.h:323`.

**Confirmed — `xrr_mirror_weapon.cpp:263`.** `snap.section == "bolt" ||
snap.section == "bolt_bullet"` is a literal restatement of `xrr_section_is_bolt`
(`xr_strcmp` is plain `strcmp`, so the two are byte-identical in behaviour),
carrying a second copy of the "why both sections" rationale that the header
already states. Converged onto the predicate; the evidence the local comment
carried (the vanilla scripts that test the pair) moved into the header so the
rationale exists once.

**Refuted — `is_thrown_bolt_expiring` (`world_items.cpp:678`).** It is not
asking about a section. `smart_cast<CMissile*>(obj) && !smart_cast<CExplosive*>(obj)`
tests the live object at a non-alife destroy with `parent_at_destroy == u16(-1)`;
the missile half is the liveness gate that keeps every other non-alife destroy
out of the remove channel, not a bolt test with a class cast for flavour.
Swapping in a section compare drops that half.

**Refuted — `mirror_spawn.cpp:612`, and converging it would be a regression.**
That site reads the section's `class` key and matches `II_BOLT` — the engine's
own discriminator (`Level.cpp:671`) — with a documented fallback: an unreadable
section reads as a bolt, the safe half. `xrr_section_is_bolt` answers *false* for
an unknown section, so folding this site into it would flip that fallback, and
it would answer wrongly for exactly the modded bolt-like section the finding
worries about. The class test is the more mod-correct of the two, not the
duplicate.

The finding's underlying worry is sound — a modded bolt-like section makes these
disagree — but the disagreement is per-site and deliberate at two of the three,
and both of those comments say so. One predicate for four different questions is
not the align-with-vanilla answer here.

## 8 — Disguise evaluator can read an unseeded alive-NPC registry — **REFUTED**

`sync/xrr_relation_sync.cpp:1493`.

The ordering half is exactly right: `xrr_disguise_host_tick` runs at
`net/xrr_net_manager.cpp:1014`, the backfill inside
`XrrAiBroadcast::on_host_tick` at `:1058`, settle-gated where the disguise tick
is not. The window still does not open, for two independent reasons.

**The registry is not backfill-fed.** `add_alive_npc`
(`ai/xrr_ai_broadcast.cpp:545`) is called from `xrr_on_object_net_spawn`
(`sync/xrr_alife_send.cpp:386`), whose only gate is `is_session_active()`
(`:248`) — true on a host from `start_host()` onward, peers or none. So the
registry tracks every NPC that comes online during the session, including
through peerless intervals and through a transition (where `reset()` clears it
and the new level's spawns refill it). `backfill_alive_npcs` covers exactly one
set: NPCs that were already online *before* `start_host()`.

**And that backfill lands before any disguise evaluation can run.** It fires on
the first host tick with `peers()` non-empty — i.e. at HELLO. The disguise loop
needs a proxy in `player_dummy_host_ids()` (registered during the join drain,
many frames later) *and* `pd->disguise_input_seen`, which the tick holds out for
until the peer's first PEER_DISGUISE_INPUT, ~1 s after proxy spawn (`:1648`).
Nothing to fix, and nothing to comment — the invariant is the join sequence, not
this call site.

---

## Fixes in the working tree

| Finding | Files |
| - | - |
| 3 | `sync/xrr_possession.cpp` (+`xrr_possession_clear_pending`), `sync/xrr_possession.h`, `net/xrr_net_manager.cpp` (end_session) |
| 4 | `net/xrr_net_rpc.cpp` (`dispatch_pending` backlog loop) |
| 6 | `sync/xrr_possession.cpp` (`xrr_section_is_anim_prop` memo) |
| 7 (partial) | `mirror/xrr_mirror_weapon.cpp`, `sync/xrr_possession.h` (comment moved) |

## Verification status

**Not compiled, not run.** Builds are user-triggered in this repo. What was
checked instead: every claim above traced to file:line in the current tree; the
`xr_strcmp` == `strcmp` equivalence that makes fix 7 a no-op behaviourally; the
`std::unordered_map<xr_string, …>` shape already compiling in
`player/xrr_peer_db.h`; and the compaction path's index range, which is what
makes fix 4's swap safe.

Checked after the fixes were written, and it changed one of them: whether
`pSettings` can be rebuilt at runtime (it can — see finding 6). Grepped for
callers across all four script layers plus GAMMA's 577-mod set.

Open until a live host+peer run:

- Fix 3 removes an action that only fires on a cross-session id collision — it
  cannot be observed in a normal session, only its absence can (nothing should
  change). Regression surface is the pending lists still working *within* a
  session: peer join → materialise, avatar death → settlement, ITEM_INTENT
  REMOVE → deferred drop.
- Fix 6 changes no verdict, only where it comes from. A wrong memo would show up
  as bolts vanishing from PeerDb again, or anim props being persisted.
