# 86 — Optick host captures: solo vs peerless host vs one peer (GAMMA, 2026-09-15)

Investigation report — **no code changes**. First use of the `ProfiledDX11`
build (Optick 1.4; the `ProfiledDX11` solution config and the `xrr::*` zones
were wired the same day) on a GAMMA host. Six captures in
`D:\Playground\OptickCaptures\`, named `<mode>_host_<w|wo>_gear.opt`:

| mode | meaning |
|---|---|
| `solo` | hosting off, plain single player |
| `peerless` | hosting on, nobody joined |
| `1peer` | one peer connected (second PC) |
| `w_gear` / `wo_gear` | host actor with its full inventory / emptied (assumed — not confirmed with the tester) |

Same save, same big level, ~65–85 s of steady state each. Parsed with the
scratchpad scripts `optick_parse.py` / `optick_compare.py` / `optick_tree.py`
(a Python reader of the `.opt` gzip stream; the Optick GUI has no export).

**What the captures contain:** instrumentation zones (the engine's
`START_PROFILE` / `PROF_EVENT` sites plus the `xrr::*` zones), CPU frame
markers, and the secondary thread's zones. **No callstack samples and no
context switches** — the capture ran without Optick's autosampling / kernel
tracing, so everything below is zone-attributed; code without a zone lands in
its parent's *self* time. A re-capture with sampling on is the follow-up (§5).

---

## 1. Headline

| ms / frame (main thread) | solo wo | solo w | peerless wo | peerless w | 1peer wo | 1peer w |
|---|---|---|---|---|---|---|
| CPU frame mean | 29.4 | 32.2 | 28.1 | 30.7 | 31.0 | 35.0 |
| CPU frame median | 29.1 | 31.4 | 28.5 | 30.5 | 30.8 | 34.1 |
| CPU frame p99 | 54 | 59 | 52 | 61 | 59 | 66 |
| `Process seqFrame` (engine update) | 19.9 | 21.0 | 18.3 | 20.4 | 20.8 | 24.7 |
| `Process seqRender` | 6.8 | 7.2 | 6.4 | 6.6 | 6.8 | 6.7 |
| `Suspend threads` (wait for 2nd thread) | 1.5 | 1.7 | 1.6 | 1.6 | 1.5 | 2.2 |
| `xrr::update` | 0.01 | 0.01 | 0.02 | 0.02 | 0.35 | 0.35 |

- **Hosting with nobody joined costs nothing measurable.** Peerless is within
  scene noise of solo (it even reads ~1 ms faster). `xrr::update` is 0.02 ms.
- **One peer adds +2.5 ms (wo gear) / +4.3 ms (w gear) per frame** over the
  peerless host, at 30 fps a drop of roughly 3–4 fps on this machine.
- **xrRazom's own per-tick code is 0.35 ms of that** (`xrr::update`, §3).
  The remaining 2–4 ms is engine work the session induces: NPC scheduling
  (§2a), more online objects and client updates (§2b), and a longer wait for
  the secondary thread (§2c).
- **Render is flat across all six** (6.4–7.2 ms). Report 80's suspected
  "+3–6 ms render" bucket does not reproduce with a fixed viewpoint.
- The main thread is CPU-bound at ~30 ms: no idle inside the frame; the
  secondary thread spends 20–26 ms of every frame in `Wait for device`.

---

## 2. Where the peer's +2.5..4.3 ms goes

### (a) NPC `schedule_update` — +1.6 (wo) / +2.2 (w) ms — the biggest slice

| per frame | solo wo | solo w | peerless wo | peerless w | 1peer wo | 1peer w |
|---|---|---|---|---|---|---|
| `stalker/schedule_update` ms | 10.4 | 11.3 | 9.4 | 11.0 | 11.0 | 13.2 |
| calls / frame | 9.0 | 9.6 | 8.5 | 9.2 | 9.3 | 10.4 |
| ms / call | 1.15 | 1.17 | 1.11 | 1.20 | 1.19 | 1.27 |
| of which `vision` | 3.6 | 4.1 | 3.3 | 3.8 | 3.6 | 4.2 |
| `inherited` (CustomMonster) | 2.3 | 2.6 | 2.2 | 2.3 | 2.7 | 2.9 |
| `think/brain` | 2.1 | 2.3 | 2.0 | 2.3 | 2.3 | 2.8 |
| `memory/update` (Memory Manager) | 1.9 | 2.0 | 1.7 | 2.2 | 2.1 | 2.7 |

Two mechanisms, both verified by the host log's `[xrr-stats]` line for the
peer session (21:14–21:15):

- **More thinks per frame**: +0.8..1.2 `schedule_update` calls/frame. The log
  shows `sched=2500–2800` per 10 s — ~9 `shedule_Scale` calls per frame where
  the peer bubble beat the host camera. The peer was standing away from the
  host, so NPCs near the peer think at the near-player rate. This is the
  plan-81 W1 bubble cost, now measured: ~+1.4 ms/frame at this distance.
- **Each think ~6–7 % dearer**: one more `CEntityAlive` to track in vision and
  memory (`inherited` and `memory/update` grow the most).

`crow=34 (core 33, dummy 1)` in the same log line: 33 NPCs are force-crowed
around the peer. Their `client_update` / `CalculateBones` show up in §2b.

### (b) `CLevel::OnFrame` — +0.3 (wo) / +1.0 (w) ms

Holds the per-frame object updates: `CKinematics::CalculateBones` (~118
calls/frame, 1.3 ms, flat), `stalker/client_update` (77–82 calls/frame, ~1 ms),
`objects::object` lookups (97 → 154 per frame with the peer w gear), and
`xrr::update`. The w-gear peer run has the most online objects (the avatar's
materialised inventory) and the highest `client_update` cost (1.24 vs 1.05 ms).

### (c) `Suspend threads` — +0.6 ms (w gear only)

The main thread waits here for the secondary thread to finish its frame
(`seqParallel` → `seqFrameMT` → parallel Lua GC → `Synchronization`). On the
secondary thread `seqLuaGC` is 4.3–4.7 ms every frame; with the peer w gear it
is the longest (4.71 ms) and `seqFrameMT` the longest (1.86 ms). More Lua
garbage per frame is the plausible driver (proxy wrappers, net callbacks); a
sampled capture would settle it.

### (d) `Process seqFrame` self — flat (4.6–5.2 ms)

Unzoned update work (Lua `actor_on_update` chains, actor update, physics step
dispatch). The peer adds at most +0.6 ms here; the avatar's own `CActor`
update is inside this bucket and cannot be split without sampling.

---

## 3. xrRazom zones (host with one peer, ms/frame, calls/frame, max ms)

| zone | ms/frame | calls | max | note |
|---|---|---|---|---|
| `xrr::update` | 0.35 | 1.0 | 0.7 | whole tick |
| `xrr::squad` | 0.16 | 1.0 | 0.5 | amortised a-life walk (plan 81 W7): a chunk every frame while a pass runs, so it is a steady 0.16 ms rather than a 2 s spike |
| `xrr::broadcast` | 0.15 | 1.0 | 0.4 | AI + phys + corpse + artifact + heli; phys scan ~130 objects/frame, corpse scan ~220/frame (`[xrr-stats]`) |
| `xrr::dispatch` | 0.007 | 1.0 | 0.2 | ~17 inbound msgs/s |
| `xrr::crow` | 0.007 | 1.0 | 0.0 | |
| `xrr::player_sync` | 0.004 | 1.0 | 0.2 | |
| `xrr::polls` | 0.006 | 1.0 | 0.1 | same in solo (the 26-poll sweep found by the inactive-session audit) |
| `xrr::drains`, `npc_edges`, `dispatch_join` | ≤0.001 | | | |

Solo / peerless: `xrr::update` 0.01–0.02 ms — the inactive-session floor is
real but negligible, as the audit predicted.

---

## 4. The "gear" column

Loading the host's inventory costs +2.5..4 ms in **every** mode, solo
included, so it is not a co-op effect. It shows mostly as more and dearer
`schedule_update` calls (+0.6 calls/frame, `vision` +0.4–0.6 ms) and, with a
peer, more online objects. Whether that is the inventory itself or scene drift
between captures (NPC count, time of day) cannot be told from zones alone —
the two gear captures of each mode were separate sessions. Treat the gear
delta as unattributed until a sampled capture or a same-session A/B.

---

## 5. What to do with this

1. **Re-capture with sampling.** In the Optick GUI capture settings enable
   autosampling (kernel tracing; GUI run as administrator) so `CallstackPack`
   records land. That splits the unzoned buckets: `seqFrame` self, the avatar's
   `CActor` update, Lua time inside `schedule_update`, and the GC tail behind
   `Suspend threads`.
2. **Bubble cost is now a number**: ~+1.4 ms/frame with the peer at this
   distance, from +0.8..1.2 extra thinks/frame. Plan 81 W1 (think-rate floor
   for peer-bubble promotions) is the lever; a co-located capture would show
   the floor without it.
3. `xrr::squad` at 0.16 ms/frame is the largest own zone. Its chunk size is
   the knob if it ever matters; today it is 0.5 % of the frame.
4. Render is not a co-op cost. Drop report 80's render bucket from the ladder.

---

## 6. Second round: elevated game, sampling on (`el_*_host_w_gear.opt`)

Same three modes, game launched as administrator so the kernel logger could
start. Sampling works: ~900 user-mode samples/s on the primary thread (1 kHz
minus time in the kernel). Parsed with `optick_samples.py` (per-capture JSON),
`optick_samples_cmp.py` and `optick_under.py`.

**Two of the three captures are usable.** `el_1peer_host_w_gear` holds
syscall-entry stacks only — zero profile samples — so the one-peer
function-level attribution is still missing. `el_peerless_host_w_gear` is
a heavier scene than the solo one (10.8 NPC thinks/frame vs 8.2, 41 ms frames
vs 29), so it is not a hosting-cost comparison either; it does confirm the
same cost structure at a larger NPC load.

| solo, user-mode samples/frame (≈ ms) | |
|---|---|
| total | 26.2 of a 29.0 ms frame (the rest is kernel: present, waits, ioctls) |
| inside `lua_pcall` | 10.7 — **41 %** of user-mode time is Lua called from C++ |
| `CAI_Stalker::shedule_Update` | 10.3 (8.2 NPCs/frame; per NPC ~1.25 ms) |
| `CScriptBinder::shedule_Update` (all binders' Lua update) | 5.4 |
| `CRender::Render` | 6.0 |
| `lj_gc_step` on the main thread | 3.4 — 13 %; `gc_sweep` alone 2.0 |
| `Feel::Vision::o_trace` (NPC vision ray casts) | 3.3 — `walker` / `ray_collider` leaves 2.5 |
| `CActor::shedule_Update` (the host actor's Lua update chain) | 2.5 |
| `lua_pushstring` from `luabind::class_registry::get_registry` | 1.9 — a registry lookup per luabind member call, and the GC step it triggers |
| `CKinematics::CalculateBones` | 1.6 |

Reading of the engine-level part (nothing here is xrRazom's):

- **Lua GC runs on the main thread despite the parallel GC.** `seqLuaGC` on the
  secondary thread burns 4.2 ms/frame, yet the main thread still pays 3.4
  ms/frame in `lj_gc_step`, entered from allocation sites (`lua_pushstring`,
  `lua_pushlstring`, `lj_BC_TNEW`). The allocator-debt steps are not diverted by
  the parallel stepping. GC pause/stepmul tuning or a bigger parallel step is
  a general host win, solo included.
- **luabind member dispatch** (`class_registry::get_registry` → `lua_pushstring`,
  `function_dispatcher`, `lua_class_gettable`, `find_class`) is ~3–4 ms/frame of
  the Lua total. Same shape as report 80 §3c's functor-resolution note.
- The actor's own scheduled update is 2.5 ms/frame of Lua (`actor_on_update`
  chains across ~577 mods). A peer avatar is a second `CActor` running the
  binder in [xrr_core.script](../../xrRazom/gamedata/scripts/xrr_core.script)
  (`bind_avatar`); whether it costs a fraction or the same is the first thing
  the one-peer sampled capture should answer.

**Re-capture needed:** one peer, game elevated, sampling on. Start the capture
in a fresh game process (the failed capture was the third in one process) and
check it with the parser before analysing: `user` in the summary must be in
the tens of thousands, not 0. Then `optick_under.py` on
`CActor::shedule_Update`, `CAI_Stalker::shedule_Update`, `xrr::update` and
`lua_pcall` gives the per-peer attribution this report is still missing.

**Sampling rule (established over both rounds):** only the first Optick
capture in a game process carries profile samples; the second and later
captures in the same process hold syscall stacks only. One capture per launch.

---

## 7. Third round: base Anomaly, same save (`anomaly_*_host_w_gear.opt`)

Vanilla install (no GAMMA), quiet spot: ~1 NPC think per frame, 45 NPC
client updates per frame in all three runs, so the modes are comparable.
Solo and one-peer carry samples; peerless (second capture in its process)
does not.

| ms / frame, main thread | solo | peerless host | one peer |
|---|---|---|---|
| CPU frame mean | 6.5 | 8.3 | 9.2 |
| `Process seqFrame` self (unzoned update) | 1.0 | 2.3 | 2.5 |
| `Suspend threads` | 0.7 | 1.0 | 1.0 |
| render | 2.7 | 2.9 | 3.0 |
| `CLevel::OnFrame` | 1.15 | 1.17 | 1.41 |
| `xrr::update` | 0.01 | 0.02 | 0.14 |

**Hosting itself costs +1.8 ms here, and one peer +0.9 ms on top.** The
samples name the hosting cost: `CActor::shedule_Update` goes from 0.51 to
1.85 samples/frame (solo → one peer), and 1.14 of that is
`CScriptGameObject::IterateInventory` called from Lua. That is
`get_personal_item_count` in
[xrr_patch_quests.script:106](../../xrRazom/gamedata/scripts/xrr_patch_quests.script),
run from the `check_task` override (line ~847): while `XrrIsHosted()`, every
fetch task with a pass table at stage 0 iterates the actor's whole inventory
with a Lua closure per item, on every `task_manager:update()`, which vanilla
calls from every actor update. Peerless is `XrrIsHosted()` too, hence the
same +1.3 ms of unzoned Lua there (its `seqFrame` self and the secondary
thread's extra GC match the one-peer run). Cost scales with active fetch
tasks × inventory size; the GAMMA host with a full ruck pays more.

Fix, behaviour-preserving: the team pass only matters when a peer
contributes (`peer_contrib and satisfied`), so query `PartyItemCount` for
the task's sections first and skip the personal counts when every peer
count is 0; when one is not, count all sections in one inventory pass. That
makes the peerless cost zero and the one-peer cost proportional to actual
peer holdings. Not implemented in this report.

The one-peer extras beyond hosting: `xrr::update` 0.14 (squad 0.04,
broadcast 0.07 — the crow set is 8 NPCs, the bubble beat the camera ~2×
per frame), `CLevel::OnFrame` +0.24 (the avatar's `UpdateCL` and 40 extra
`objects::object` lookups per frame), and `CActor::shedule_Update` for the
second actor. The avatar's own update is 0.01 samples/frame — it is not the
second `CActor` that costs, it is the quest patch above.

---

## 8. Fourth round: GAMMA, one capture per launch, all three sampled (`gamma_*_host_w_gear.opt`)

Same save and spot; this time the scene held still (4.0–4.2 NPC thinks/frame,
64 client updates/frame in all three), so the modes are comparable. Host
logs of the peerless and one-peer sessions are archived in
`D:\Playground\OptickCaptures\logs\`.

| ms / frame, main thread | solo | peerless host | one peer |
|---|---|---|---|
| CPU frame mean | 18.8 | 18.5 | 20.0 |
| user-mode samples/frame | 16.7 | 16.4 | 17.8 |
| render (`seqRender`) | 6.05 | 6.01 | 6.35 |
| `seqFrame` self (unzoned) | 2.77 | 2.85 | 3.17 |
| NPC `schedule_update` | 5.08 | 4.83 | 5.03 |
| `CLevel::OnFrame` | 2.67 | 2.64 | 3.02 |
| `xrr::update` | 0.01 | 0.02 | 0.25 |
| `Suspend threads` | 1.07 | 1.04 | 1.10 |

**Hosting is free on GAMMA** (peerless = solo within noise; the quest team
pass of §7 does not fire on this save). **One peer costs +1.2 ms/frame**
(+6 %), split by the samples:

| bucket | Δ samples/frame | what it is |
|---|---|---|
| `xrr::update` | +0.24 | squad scan 0.10, AI/phys/corpse broadcast 0.09, dispatch + inbound 0.02 — reached via `CActor::UpdateCL`, which is why that function "grows" |
| render | +0.3 | the avatar and its gear in view (fixed camera, peer beside the host) |
| `seqFrame` self / Lua | +0.4 | `lua_pcall` +0.5 inclusive; monster `shedule_Update` +0.27 (mutants near the peer), `CMemoryManager::update` +0.1, `CActor::shedule_Update` +0.12 |
| `CLevel::OnFrame` minus `xrr::update` | +0.1 | avatar `UpdateCL` 0.05, bones +0.06 |
| NPC stalker thinks | 0 | 4.0 → 4.2 thinks/frame; log `sched=963/10 s` ≈ 1.3 bubble promotions per frame with the peer standing beside the host — the bubble is near its floor here |

The avatar itself stays cheap (`CXrrPeerAvatar::UpdateCL` 0.05, its scheduled
update inside the 0.12). The per-peer floor on GAMMA is therefore ~1 ms of
engine-side work plus 0.25 ms of xrRazom's own tick; the split-up bubble
cost (§2a, ~+1.4 ms when the peer stands away) comes on top of that.

**Where a host-side win would come from, ranked by size, all captures:**

1. Lua GC on the main thread (3.4 ms/frame in the first GAMMA round, ~1 ms here) — an engine/GC-tuning item, benefits solo.
2. luabind member dispatch (~1.8 samples/frame in `function_dispatcher`, plus `lua_pushstring` 0.9) — engine item.
3. The quest team pass (§7) — xrRazom's, save-dependent, ~1 ms/frame per host with active fetch tasks; fix sketched.
4. Peer-bubble think promotion (§2a) — plan 81 W1, the only co-op cost that grows with distance.
5. xrRazom's tick, 0.25 ms — squad chunking and broadcast; nothing to gain worth a change.

---

## 9. Follow-up (2026-09-16): the team pass fixed, and the per-think wrappers audited

**Team pass verified.** A peerless Base Anomaly capture after the fix
(`anomaly_host_solo_quest_fixed.opt`): frame 8.2 → 7.5 ms (122 → 133 fps),
inventory scans 1.07 → 0, Lua GC on the main thread 1.06 → 0.39, luabind
dispatch 1.43 → 0.34, actor update 1.71 → 0.65 — all back at solo level.

**Root cause behind every remaining wrapper cost: the facade accessors
allocate.** luabind's pointer converter creates a fresh userdata on every
pointer return (`3rd party/luabind/detail/policy.hpp` ~654, no identity
cache), so each `XrrNet()` / `XrrPlayers()` call is ~70 B of GC garbage, and
the `XrrIsHosted()` / `XrrIsClient()` predicates built on them cost one to
three of those per call. Wrappers that gated on the predicates paid up to
four allocations and four luabind crossings before deciding there was no
session.

Audited sites (all ran peerless), ranked by cost on a GAMMA host:

| site | per call, before | fix |
|---|---|---|
| `xr_logic.pick_section_from_condlist` wrap, `xrr_patch_quest_story_effects` — every condlist evaluation, hundreds/frame | 4 userdata + 4 crossings to resolve the gate | gate on the `XrrSessionActive` global |
| `process_npc_usability` / `meet_sync_active`, `xrr_patch_meet` — per NPC per motivator update | 3 userdata + 4 crossings | `XrrHosting` / `XrrPeerCount` globals |
| `evaluator_danger:evaluate`, `xrr_patch_common` — per NPC danger evaluation; on GAMMA Stealth Overhaul calls the wrapped `is_enemy` from inside it | closure + 2 `_G` writes + pcall + userdata, and an `IsStalker` re-swap that deopts LuaJIT traces | vanilla path when `XrrPeerCount == 0`; replacement hoisted to module scope with a depth counter |
| `is_enemy` / `ignore_enemy_by_overrides` — per (NPC, candidate) per think, and per frame from Weapon Cover Tilt's aim check | userdata + 3 crossings | `XrrPeerCount` gate, cached facade |
| `alive_proxies()` (meet + common twins) — per NPC think with a peer | fresh table + 1+N crossings, called up to 3× per think | one module table rebuilt once per ms |
| `push_peer_npc_flags` | closure per NPC per 500 ms | module function passed to pcall |
| `actor_is_safemode` / `actor_has_weapon` overrides, heli `is_enemy`, anomaly before-activate, `schemes_ai_gamma` selectors | userdata + crossings per call | `XrrPeerCount` gate, cached facade |

**The mechanism:** `XrrNetManager::push_lua_session_flags()` writes three
plain Lua globals — `XrrSessionActive`, `XrrHosting`, `XrrPeerCount` (the
dummy count, so it is right on both host and peer) — on every transition:
session entry, client connected, session end, dummy register/release, and
world load (the VM is rebuilt per game start; `xrr_core` seeds them at load
too). `xrr_core`'s predicates now fetch the manager once. Hot paths read the
globals and touch a facade only when a dummy exists.

**Re-profiled, peerless, one capture per launch.** Base Anomaly
(`anomaly_host_peerless_fixed`): every Lua row at solo level (GC 0.35 vs
solo 0.34, dispatch 0.39 vs 0.26 ms); the frame moved 7.5 → 7.9 ms against
the quest-fix-only run, all of it render and NPC count, i.e. scene. GAMMA
(`gamma_host_peerless_fixed`): 18.51 → 18.29 ms, Lua 5.16 → 5.01, GC
1.19 → 1.11, dispatch 1.77 → 1.72 — a ~0.2 ms improvement, inside the
run-to-run band. The accessor churn was real but smaller than the call
counts suggested at this NPC density; the change is kept for its shape (no
allocation, no crossing while nobody is connected), not for a measured
frame-rate win. The one-peer case, where the wrappers actually do work, is
not re-profiled.

## 10. Open

- **Repeat the three-state measurement on `develop-mt`** (solo, peerless host, one-peer host),
  under the rule of §6 and §8: the game process elevated, one capture per launch, and the
  capture's user-mode sample count checked > 0. Every number above is from the
  single-threaded engine.
