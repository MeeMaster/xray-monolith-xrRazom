# Wounded / Rescue Teammate — implementation results (2026-08-01)

Companion to the wounded-rescue design, now folded into
[player_sync.md](../guides/player_sync.md#wounded-and-rescue). This is the state of the world at the end of the implementation day,
plus the polish backlog — start here tomorrow.

Branch: `feature/wounded-rescue`. Wire: `WOUNDED_STATE = 0xAA`, proto **68**.

## 1. What shipped

| Piece | Where |
|---|---|
| Owner state machine, wire (all 4 subs), rescue logic, tunables | `src/xrGame/xrRazom/sync/xrr_wounded.{h,cpp}` |
| HUD overlay: wounded hint, "Hold [F]" prompt, progress ring | `src/xrGame/xrRazom/ui/xrr_wounded_render.cpp` (hooked in `HUDManager.cpp:286`) |
| Engine seams (all guarded, vanilla-inert solo) | `ActorCondition.cpp` (condition-tick + hit-scale wraps), `EntityCondition.cpp` (bleed scale), `EntityCondition.h` (`xrr_set_last_chance`), `ActorAnimation.cpp` (`M_full` crawl override), `Actor_Movement.cpp` (crawl factor + `CanAccelerate`/`CanJump` gates), `Actor.h` (`m_xrr_wounded`) |
| Lua: input swallow, kUSE intercept, UI close, medkit consume, news toasts | `xrRazom/gamedata/scripts/xrr_wounded.script` |
| Facade for Lua | `XrrPlayers()`: `IsLocalWounded`, `IsPeerWoundedAt(idx)`, `RescueKeyDown/Up` |
| Party-HUD marker (red portrait+name tint) | `xrr_peer_hud.script` |
| Crawl clips | `xrRazom/gamedata/meshes/actors/modded_stalker_animations/xrr_wounded.omf` — 5 motions `xrr_wounded_idle` / `xrr_wounded_walk_{fwd,back,l,r}`, built by `D:\Playground\prison\xRazom-anims\build_xrr_wounded_omf.py` from the bundled xrMPE `stalker_animation_new.omf` |
| Ring art | none — the ring is drawn procedurally (§5.1); the placeholder DDS pair and `make_rescue_ring_dds.py` are gone |
| Strings (eng + rus) | `ui_xrrazom.xml`: `st_xrr_wounded_hint`, `st_xrr_rescue_hold`, `st_xrr_rescue_need_medkit`, `st_xrr_news_{down,rescued,recovered}` |
| Debug | console `xrr_wounded_debug <on|off|enter|exit>` (`enter` also arms the solo gate) |

Tunables (single block at the top of `xrr_wounded.cpp`; MCM sliders are a
polish item): ENTER 0.20, FLOOR 0.10, EXIT 0.30, REVIVE 0.35, DMG_SCALE 0.12,
INVUL 1 s, MOVE_SCALE 0.35, HOLD 3000 ms, DIST 2.5 m, reply timeout 5 s.

## 2. Verified (host + 1 peer, 2026-08-01)

- Wounded enter/exit on both host and peer; healing/self-recovery; forced
  3rd person + input blocks; medkit consumption; PDA news; damage reduction
  + crawl slow; one-shot (lethal-clamp) protection.
- Crawl animations: **failed on the first run** (bundle-only clip delivery —
  the clips live in OMFs no actor/avatar visual loads), fixed by the curated
  `xrr_wounded.omf`, **confirmed working after rebuild** (user, same day).
- netproto-reviewer passed the message end-to-end; its one finding
  (duplicate "peer is down" toast on a mid-join peer: live relay + join-seed
  overlap) is fixed via dedupe-on-insert / skip-unknown-exit in
  `apply_remote_enter/exit`.

Not yet exercised in-game: late-join seeing an already-wounded player,
two-rescuer race (one medkit burned, one denied), hold-break resets
(look away / walk out of range), wounded player during a level transition,
death-while-wounded full flow, no-medkit prompt variant.

## 3. Polish backlog (user, 2026-08-01) — entry points

1. ~~**Progress circle: fill direction, size, placement.**~~ Done — §5.1.
2. **Overall UX.** Candidates from the plan's Stage-4 list: heartbeat/vignette
   on the wounded screen, rescuer-progress echo on the woundee's screen,
   PLAYER_TAG-style world marker over downed players, news wording, MCM
   sliders for the tunables.
3. **2-peer scenario.** What specifically needs a 3-machine run: the
   host-forward paths for RESCUE_REQUEST/RESULT (peer rescues peer), the
   two-rescuer arbitration, a third observer seeing the crawl + marker, and
   the join-seed dedupe (peer C joins while peer X is down → exactly one
   toast). ⚠ remember the third install is NOT a build.ps1 deploy target —
   compare exe timestamps before trusting its log.
4. **Rescuer animation while helping.** No special anim shipped (per plan §1.8).
   Leads: the avatar side already has a use-anim channel — `PEER_ANIM` plays
   torso overlays on avatars (`CXrrPeerAvatar::play_use_anim`; the medkit
   use-classification in `xrr_on_actor_item_use` fans `xrr_use_medkit` out
   when a player eats one). A rescue could reuse exactly that: on grant (or
   during the hold), fan a medkit/bandage torso clip for the rescuer's avatar;
   the rescuer's own first-person view could play the hud medkit anim or
   nothing. Candidate clips to audit in the packs: `xrr_use_medkit` (already
   in `xrr_proxy_player.omf`), kneeling/crouch-use variants in the xrMPE
   OMFs (`diff_omf_names.py` in xRazom-anims lists motion names). Watch the
   interplay: the woundee's avatar is in the crawl full-body override; the
   RESCUER's avatar is normal, so a torso overlay is safe.

## 4. Known rough edges / deliberate scope cuts

- ENTER "cause" byte (threshold vs lethal-clamp) is a heuristic
  (`fsimilar(hp, FLOOR)`) — cosmetic only, nothing consumes it yet.
- News toasts are per-machine locale renders (`news_manager.send_tip`), not
  the GAME_NEWS wire channel — deliberate (simpler, localizes for free).
- A wounded player that level-transitions or rides a save load arrives fresh
  (§5.2 drops the flag on the new actor; HP stays low, no re-entry loop) —
  per plan §3.
- Wounded player's torch/NV left usable (decision §7.7); crouch while
  wounded not blocked (anim override hides it, speed slightly stacks).
- The medkit consumed on grant is picked cheapest-at-request; if it vanished
  before the grant lands, Lua falls back to any rescue medkit, else logs and
  consumes nothing (woundee is still revived).

## 5. Polish pass (2026-08-02) — HUD + world-reload lifetime

### 5.1 HUD

- **Progress ring is procedural now**, and still fills **bottom-to-top** (user
  decision, 2026-08-02 — the fill direction was never the complaint). `draw_ring`
  in `xrr_wounded_render.cpp` builds the annulus as 96 quads and pushes them
  through `UIRender` with `hud\crosshair` (the engine's untextured blended UI
  shader, same one the wire crosshair and the console background use). Each quad
  is clipped against a float water line (`clip_below`, Sutherland–Hodgman), so
  the boundary moves continuously rather than in whole-quad steps.
  What the textures were actually costing:
  * **ellipse** — UI space is 1024×768 stretched *per axis*, so the old square
    `CUIStaticItem` quad rendered ~4:3-wider than tall on any 16:9 display and
    read as off-centre. Radius is now a fraction of screen *height* in pixels.
  * **art dependency** — resolution-independent geometry beats a 64 px DDS
    magnified to ~40 px.
  Not a cause: texel quantisation. `crop_top` / `SetSize` / `SetPos` were all
  floats, so the old boundary already moved continuously — an earlier note here
  claiming ~47 ms steps was wrong. The jumpiness is the pick flicker below, plus
  a linear wipe crossing a circle lighting up at very uneven rates (fast through
  the bottom and top arcs, slow through the sides) — inherent to the shape, and
  the reason the aspect fix matters.
  Knobs: `RING_RADIUS_FRAC` (0.01875 of screen height — outer radius at 80% of
  the old quad's half-height), `RING_THICKNESS`, `RING_SEGMENTS`, `TRACK_COLOR`,
  `FILL_COLOR`.
- **Typography matches vanilla's interaction prompt.** The "Sleep (F)" line on
  a bed is `maingame.xml`'s `quick_info`: **graffiti22**, centre-aligned,
  (225,225,250), at y=670 of the 1024×768 UI space, fed from
  `CActor::m_sDefaultObjAction` via `CUIMainIngameWnd::RenderQuickInfos`. Both
  xrRazom lines now use that font. The rescue prompt takes that exact y (it *is*
  an interaction prompt, and Actor.cpp already suppresses vanilla's own hint on
  a peer avatar, so they cannot collide); the wounded hint is a persistent
  status line and sits one line above at y=600.
- **Hold survives a flickering pick.** `XRR_RESCUE_PICK_GRACE_MS` (400 ms):
  the crosshair ray slides off a crawling silhouette for a frame at a time, and
  every miss used to zero the progress *and* blank the prompt.

### 5.2 Wounded state is per-actor-instance, not per-session

Two reported bugs, one root cause. After a host save load, both the host and
the (fresh-rejoined) peer could not switch weapons or open the PDA, while the
inventory and consumables still worked; the peer also kept showing the host as
wounded in the party HUD.

- `enter_wounded` blocks slots with `SetWeaponHideState(INV_STATE_BLOCK_ALL,
  true)` → `CInventory::BlockSlot` → `++m_blocked_slots[slot]`. `UnblockSlot`
  decrements a `u8` with **no floor** (its `VERIFY2` is DEBUG-only).
- A world reload does not end the session — `on_host_save_load` resets level
  state and the peer's fresh rejoin keeps the connection up, so `end_session`
  (and with it `xrr_wounded_session_reset`) never runs. `s_wounded` survived
  into the new world, and the first condition tick on the **new** actor saw full
  HP and called `exit_wounded` → `SetWeaponHideState(false)` on an inventory
  nobody had blocked → `0 - 1 = 255` on every slot, permanently. Confirmed in
  the 2026-08-02 logs: host `ENTER 14:53:27.876` → `on_host_save_load
  14:53:29.731` → `EXIT 14:53:33.684`; peer `ENTER 14:50:37.597` → fresh rejoin
  → `EXIT 14:50:48.570`, with no `end_session` anywhere between.
- The stale party marker is the same window from the other side: the host's
  EXIT edge went out while the peer was mid-rejoin, and the peer's
  `s_wounded_netids` was never cleared by that rejoin either.

Fix: `xrr_wounded_on_local_actor_spawn()`, called from `xrr_on_object_net_spawn`
when the spawning object is `g_actor` (`CActor::net_Spawn` assigns `g_actor`
before it reaches the seam), **before** the session gate. It *forgets* the state
— clears `s_wounded`, the netid set and the hold, sends one EXIT edge — and
touches no actor, because the object that carried the block no longer exists.
Remote flags come back through the host's `xrr_wounded_join_seed` on the peer's
next CLIENT_READY. This covers save load, new game and level transition with one
seam, and makes §4's "arrives fresh" claim actually true.

## 6. Wounded is STATE, not an event (2026-08-02, after the 3-machine run)

Three findings from a host + 2-peer session. #2 (live wounded broadcast) passed.
The other two, and the two bugs of §5.2 before them, were all one root cause.

| finding | edge-model symptom |
|---|---|
| #1 join while a peer is down → marked wounded in the party HUD, **standing** in the world | the seed's ENTER lands before that peer's avatar `CObject` exists |
| §5.2 peer kept showing a recovered host as down | EXIT sent while that peer was mid-rejoin |
| #3 save while wounded → load → state wiped for everyone | nothing to re-derive from |

Each had already collected its own patch — a join seed, then dedupe-on-insert,
then an avatar-spawn re-apply — and #1 proves the last one still lost the race:
`register_player_dummy` runs off the mirror-spawn **drain**, whose
`switch_online` has only been *queued*, so `net_Find` returns null and the push
is silently dropped. Confirmed in the 16:26 logs: peer 2's two
`register dummy` lines land 2 s and 13 s after its own `CLIENT_READY`.

Replicating a *level* as *edges* is the mismatch. Fixed by moving it:

- **`XRR_MSTATE_WOUNDED` (bit 31)** in the `AI_FLAGS` slice's `PLAYER_STATE`-only
  `u32 mstate` (`ai/xrr_ai_flags.h`). `EMoveCommand` stops at `1<<14`, so the top
  half is free — **no new wire field, no proto bump**, which matters because the
  third install drifts. Every engine consumer of `mstate` tests a specific `mcX`
  bit, so it is inert on the receiving actor.
- It lands in the word `g_SetAnimation` **already hands to
  `xrr_wounded_full_body_clip`**: state and the pose it drives are one packet,
  so the crawl needs no lookup and has nothing to arrive out of order.
- `xrr_wounded_observe` (the sole writer of the remote set) is called from
  `handle_player_state` **before** the avatar resolve, which is exactly the
  early-return that used to lose the race.
- Both writers go through `derive_player_mstate` — the delta poll *and*
  `send_full`'s join-time absolute. The second one read `MovingState()` directly
  and would have handed a joiner the bit clear.
- **Retired:** `xrr_wounded_join_seed`, dedupe-on-insert, `set_avatar_flag`,
  `xrr_wounded_on_avatar_spawn`, and `m_xrr_wounded` on avatars (it now serves
  only the local player's three `Actor_Movement` gates). `ENTER`/`EXIT` survive
  as **news only** — the toast wording (rescued by whom / self / died) is the
  one thing the stream cannot express, and losing a line of flavour text is
  harmless where losing state was not.

### 6.1 Save/load now keeps you down (#3)

`s_entry_check_pending`, set on every local-actor spawn, makes the first
condition tick evaluate the **absolute** HP once: armed and at/below `ENTER_T`
→ enter. The falling-edge test cannot see a player who was already down when the
world was written, so a save taken while wounded used to load you standing at
15% HP, unable to re-enter until you healed past 30% and dropped again — and it
let you quicksave out of being downed. Held rather than consumed while `!arm`
(on a host save load the peers are still reconnecting for the first few ticks);
released when HP climbs out of range. Hysteresis (exit 0.30 > enter 0.20) keeps
it from looping.

It is deliberately evaluated on the condition tick, not at `net_Spawn`:
`SetWeaponHideState` is a no-op unless the actor is the live control entity,
which it is not yet during spawn. For the same reason `enter_wounded` now
records whether the block actually issued (`s_weapons_blocked`) and
`exit_wounded` only undoes what was done — an unmatched `UnblockSlot` is what
caused §5.2, and it has no floor outside DEBUG.

Not yet re-tested in-game: everything in §5 and §6.
