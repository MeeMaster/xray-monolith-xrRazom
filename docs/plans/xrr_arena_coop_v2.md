# Bar arena co-op v2 — diagnosis + stabilization plan

2026-08-06. Follow-up to the June arena work (f7a9c2891, a732e07e3, 4c9d6f7a0).
Symptoms reported: (1) gladiator arena sometimes leaves the peer inside with his
gear not returned; (2) peer has no announcer. Both are one defect — see §3.

**STATUS 2026-08-06 (3rd pass): A, B, C-v3, D, F (save/load mid-match) and G
(peer-triggered reward) IMPLEMENTED — pending build + in-game test.** Test
round 2 verified the clean rung-7 path end-to-end (announcer + exit + gear).
3rd-pass changes are Lua-only, but the C-v3/artifact C++ from the 2nd pass
still needs the full build if not yet built.

**STATUS 2026-08-06 (2nd pass): A, B, C-v3 and D IMPLEMENTED — pending
build + in-game test.** A+B in xrr_patch_client.script (realign helpers + exit
watchdog + teleport_2 exit-ran flag), D in xrr_patch_common.script
(`patch_arena_start_gate`), C-v3 = gear model realigned with the shared-id
container channel (exclusion deleted in xrr_container_sync.cpp +
`patch_arena_gear_ownership` in xrr_patch_common). Also fixed from the first
test run: the ARTIFACT_POS shell-guard crash (xrr_artifact_sync.cpp). C++
touched → needs a full `build.ps1`. E not built (cosmetic).

First test run (peer join at rung 7) results: realign VERIFIED working
(`bar_arena_comment_1 realigned sr_idle@1 -> sr_idle@7` in the peer log); run
ended in the artifact-sync crash before exit could be observed, and exposed
the June gear model destroying world-announced boxed items (see §C).

## 1. Vanilla ground truth (deployed install, decoded from all.spawn custom_data)

Earlier notes guessed the live logic from object names; this is now decoded from
`db/configs/spawns.db0 → all.spawn` (each object's `[logic] cfg = ...`):

| Level object (id) | Runs config | Role |
| --- | --- | --- |
| `bar_arena_sr` (8603) | `bar_arena_sr.ltx` | OLD-arena master machine (doors, monster spawn, actor-in-zone gates, 60 s afraid timeout) |
| `bar_arena_sr_start/_shluz/_fight` (8604-06) | **none** | inert — no custom_data at all (June's "quartet" theory was wrong; parking them is a harmless no-op) |
| `bar_arena_waiter` (8612) | `bar_arena_spam.ltx` | OLD-arena tips: fight_begin + 10 s countdown ticks + `=bar_arena_after_fight` victory tip |
| `bar_arena_waiter_out` (8613) | none | zone only (`on_actor_in_zone` target) |
| `bar_arena_door/_2/_3` (8430-32) | `bar_arena_door1/2/3.ltx` | ph_door, react to `+bar_arena_door_N_open` infos |
| `bar_arena_comment_1` (8594) | `bar_arena_comment_fight_1.ltx` | **gladiator announcer AND exit driver** |
| `bar_arena_comment_1_0000` (8595) | `bar_arena_comment_fight_2.ltx` | second announcer voice, cosmetic (no teleport action) |
| `bar_arena_comment_1_0002..0005` (8596-99) | `bar_arena_comment_death_1..4.ltx` | crowd death reactions (`+bar_arena_public_death`) |
| `bar_arena_triger` (8610) | `bar_arena_triger.ltx` | gladiator machine: spawn enemy → 1 s → `=bar_arena_teleport` (gear→box + loadout) → sr_cutscene (teleports actor via `xr_effects.teleport_actor`) → `+bar_arena_fight_begin` + weapon slot |
| `bar_arena_check_death` (8593) | `bar_arena_check_death.ltx` | inert (`active = sr_idle@nil` in deployed config) |
| `bar_arena_totalizator(_remove)` | `mlr/arena/...` | MLR betting (dropped from co-op scope) |

### The gladiator exit chain (the part that breaks)

`bar_arena_comment_fight_1.ltx` is a **sequential ladder machine**: states
`sr_idle@1 → @2 → … → @8`. State `@N` waits for `+bar_arena_fight_N`, plays the
intro sound, waits for `+bar_arena_fight_N_done`, plays the victory sound, and
only on that sound's `sound_end` fires
`%=bar_arena_teleport_2 -bar_arena_fight_N%` and advances to `@N+1`.

`xr_effects.bar_arena_teleport_2` = move own actor out via
`set_actor_position` (NOT `teleport_actor` → **not covered by the teleport
sync**) + dump loadout into `bar_arena_inventory_box_2` + restore own gear from
`bar_arena_inventory_box`.

So in vanilla, announcer and exit are the same mechanism, its state advances
*only* through its own sound playback, and its state encodes "how many ladder
fights this save has completed".

Entry teleport IS synced: `sr_cutscene` calls `xr_effects.teleport_actor`
(sr_cutscene.script:269), which xrr_patch_teleport wraps → TELEPORT_ALL.

## 2. Current co-op model (shipped June)

- Host runs everything vanilla, unmodified.
- Peer parks the driver restrictors (`bar_arena_sr`, rank_checker, check_death,
  totalizator, the inert trio) — xrr_patch_client.script:136.
- Peer keeps LIVE and self-runs: `triger` (own cutscene/gear-swap/entry),
  `comment_*` (announcer + own exit), `waiter`/spam (tips), doors (react to
  synced infos).
- Coupling = bidirectional info-portion sync only.
- Peer loadout via captured `alife_create` → `xrr_spawn_actor_item` (works, 4/4
  in the logs). Gear boxes excluded from container sync (per-actor local).

The load-bearing assumption: **the peer's local copies of the sequential
machines stay in lockstep with the host's forever.** That assumption is false.

## 3. Root cause of the logged failure (run of 2026-08-0x, 15:07 logs)

Host save had ladder fights 1–6 completed → host's `comment_1` machine restored
from its savegame at `@7`. The peer joins fresh: xrr forces `loaded = false` on
restrictor binders → every peer machine starts at its LTX default —
`comment_1` at **`@1`**, waiting for `+bar_arena_fight_1`, which will never
come again.

Timeline (host + peer logs, both archived mentally from the 15:07 session):

- 15:19:01 peer accepts fight 7 at Arnie (`+bar_arena_fight_7` via talk-open)
- 15:19:02 both teleported in (TELEPORT_ALL / PEER_TELEPORT_REQUEST), peer
  loadout 4/4
- 15:19:46 peer's avatar kills `bar_arena_stalker_7` → host emits
  `fight_7_done`, `public_death`, `fight_7_reward`…
- 15:20:01 **host's** `comment_1` victory sound ends → host runs
  `bar_arena_teleport_2` (self only) + `-bar_arena_fight_7`
- peer: `comment_1` sat at `@1` the whole time → **no intro sound, no victory
  sound, no `bar_arena_teleport_2`** → stuck in the pit, gear still in his
  local `bar_arena_inventory_box`
- 15:20:41 host reloads the level (recovery by hand)

"No announcer" and "peer left in the arena without his gear" are the same bug:
the announcer machine IS the exit driver, and its peer-side state is only
correct when the peer happens to have witnessed every prior ladder fight in
this session. June's verification passed because it tested fight 1 on a fresh
ladder (`@1` was accidentally correct).

Secondary fragility even with correct state: the peer's exit hangs on two full
local sound playbacks (vanilla itself has commented-out `on_timer` fallbacks —
GSC didn't trust `sound_end` either).

Gear-loss severity: while stuck, the peer's own gear sits in the
container-sync-excluded local box. Whether it survives the observed
reload+rejoin (via PeerDb inventory state at last delta) is **unverified** —
ask the user what the peer actually had after rejoining.

## 4. Design

Keep the June model (host 100 % vanilla, peer self-runs per-actor effects) but
remove the false assumption: derive the peer's machine state from synced facts
instead of trusting it to track by luck.

Everything below is peer-side Lua in xrr_patch_client (or a small
`xrr_arena` helper module). No C++, no new wire messages, no proto bump.

### A. Ladder realignment of the peer's announcer machines

The correct `comment_fight_{1,2}` state is fully derivable from synced infos:
`N = first i in 1..8 with not has_info("bar_arena_fight_" .. i .. "_done")`
(the `_done` infos are permanent and already join-synced).

Realign = if the machine's `active_section` is not one of `@N`'s chain states,
`xr_logic.switch_to_section(obj, ini, "sr_idle@" .. N)`.

Run it:
1. when the peer's restrictor binder initializes `bar_arena_comment_1` /
   `_0000` (replaces the blind LTX default), and
2. from `actor_on_info_callback` whenever `bar_arena_fight_N` is given —
   synced infos arrive through `db.actor:give_info_portion` (xrr_rpc_join.cpp
   `handle_info_portion_payload`), so the callback fires on the peer. This
   makes the machine self-healing: any earlier hiccup is corrected at the next
   fight start, before the state matters.

With A in place the whole vanilla chain runs on the peer for any ladder
position: intro announcement, victory announcement, own `bar_arena_teleport_2`
(exit + gear restore). This also restores the announcer, fixing symptom (2).

### B. Exit watchdog (host-authoritative safety net)

Armed inside the existing `bar_arena_teleport` wrapper (peer match entry).
Every ~1 s check:
- disarm when the actor is outside the `bar_arena` script_zone (id 8514) —
  normal exit happened;
- if `bar_arena_fight_N_done` is present AND `bar_arena_fight_N` is absent
  (host has run its exit — `-fight_N` is exactly the host's teleport_2 moment)
  AND the actor is still inside the zone after a grace period (~10 s, enough
  for the peer's own victory sound), run `xr_effects.bar_arena_teleport_2`
  locally + realign per A.

Uses only the already-synced info stream. Double-exit is prevented by the
zone-membership disarm; teleport_2 is idempotent-ish anyway (empty box, second
position set), but the disarm means it never runs twice.

The watchdog also covers the fighting-peer-died case (fight_N still present):
stays armed, and if Arnie's reset/next-fight path eventually clears fight_N it
still fires. A dead/reloading peer is out of scope (vanilla die→reload rule).

### C. Gear model v3 — retire the box exclusion (decided 2026-08-06 after the
### first A/B test run)

The first test run (peer joined fresh at ladder rung 7) proved the June gear
model is incompatible with the shared-id refactor:

**What the June model does.** The gear boxes (8311/8312) are excluded from
container sync (`xrr_is_arena_gear_box` skips in xrr_container_sync.cpp), so
each machine's box is "per-actor local". The peer's deposits therefore reach
the host only as destination-less inventory reports — the host treats each as
"item left the avatar" and `xrr_destroy_avatar_item(transferred)` →
`xrr_release_entity` destroys its world entity; returns are re-minted via
avatar-promote.

**Why that broke.** Under shared ids the peer's boxed item and the host's
destroyed entity are the *same identity*. The host's release runs the generic
world-item destroy hook; for world-announced items (this run: af_blood_lead_box
+ 4× af_grid_up on the peer's belt) it broadcast ITEM_REMOVE(DESTROY), and the
peer's handler — finding its copy parented to container 8311 — obeyed and
**destroyed the peer's real gear** ("releasing the mirror copy",
xrr_world_items.cpp:2039). A host-side broadcast-suppress at the release site
was considered and rejected: it patches the symptom but keeps two sources of
truth for one box alive (the exact smell the repo's architecture principle
names). Gear also remains unrecoverable across any peer crash/rejoin because
the host has forgotten the entities.

**v3: the arena boxes are ordinary boxes.** The post-refactor container
channel already does everything the arena needs, identity-preserving:

- Peer deposit (`transfer_item(item, box)`, PUT direction) runs locally and
  emits an `XRR_INTENT_PUT` fact; `xrr_apply_container_put` Arm 1 *moves* the
  avatar-held entity into the host's box (xrr_container_sync.cpp:1400). No
  destroys, no promotes.
- Peer restore (box→actor, TAKE direction) is routed by the
  `CScriptGameObject::TransferItem` seam into frame-coalesced TAKE intents;
  the host performs the moves and answers with dest-self ITEM_MOVE facts.
- Gear consequently lives in a real host-side box: serialized in the host's
  save, and it survives a peer crash mid-match (the entities exist; recovery
  becomes possible instead of impossible).

Changes:

1. **Delete the exclusion** — `xrr_is_arena_gear_box` and its skip sites in
   xrr_container_sync.cpp. The June 2b problem it solved (both players' gear
   conflated in one box id + each side's `bar_arena_teleport_2` scooping the
   whole box) is solved by (2) instead.
2. **Ownership-filtered restore** (xrr_patch_common, both machines): wrap
   `bar_arena_teleport` to record the ids in the own actor's inventory at
   entry (= the deposit set), and wrap `bar_arena_teleport_2` so the
   box-restore step transfers only recorded ids still in the box, instead of
   vanilla's iterate-everything scoop. Same ~30 lines run identically on host
   and peer; solo (no session) falls through to vanilla untouched.
3. **Peer purge suppression**: `xr_zones.purge_arena_items` on the peer
   releases shared-id entities locally (divergence) — skip it there; the
   host's purge arrives as ITEM_REMOVE facts.
4. Loadout spawn (`xrr_spawn_actor_item`) and the loadout dump into box_2 at
   exit stay as-is — each machine only ever PUTs its own actor's items.

**Test round 3 defect (fixed):** after save/load the peer restored the HOST's
gear, the host got nothing, the peer's own gear stayed boxed — the actor pstor
is SYNCED host→peer (JOIN_ACTOR_PSTOR), so the peer's `load_var` fallback read
the host's record and its exit TAKEs drained the host's ids from the box
before the host's own exit ran. Fix: role split — a peer never touches the
pstor key (PEER_VAR only); the host's key moved to `xrr_local_arena_deposit`
under a new `xrr_local_` pstor prefix that `pstor_strip_key` now excludes from
both pstor sync paths (machine-local namespace, documented in lua_api.md).

Phase-2 CLOSED (2026-08-06, "peer vars"): the deposit record now survives
everything. Host: actor-pstor CSV (savegame). Peer: the record rides the new
**PEER_VAR** channel (0xAF, proto 72) — a general per-peer key→value store the
host persists in the PeerDb sidecar (v11, appended last per-peer field; v9/v10
sidecars load as a strict prefix, existing saves unaffected) and hands back at
every proxy spawn. Lua: `XrrPlayers():SetPeerVar/GetPeerVar` (see
docs/lua_api.md, "Peer vars"). teleport_2's empty-record fallback tries pstor,
then the peer var; if some owned ids aren't in the local box mirror yet
(rejoined peer, contents are pulled on demand) it requests the authoritative
contents and runs one late sweep 3 s later. netproto-reviewer passed the
PEER_VAR wiring clean (one cosmetic note: the 32-var cap warns host-side
only).

### D. Walk-in arena: all-players start gate

Host's `bar_arena_sr` advances on `on_actor_in_zone` for the HOST actor only.
A peer can be left behind a closing door if the host walks ahead.

No peer→host RPC is needed: the host already holds every peer's avatar as a
live level object with synced position, so "all players inside" is a local
computation. Implemented as `patch_arena_start_gate` (xrr_patch_common):

- `on_actor_in_zone` reads `db.actor_inside_zones` (written by
  `bind_restrictor.restrictor_binder:on_enter/on_exit` for `db.actor` only).
  While `XrrIsHosted()`, a 0.5 s ticker owns the three arena entries
  (`bar_arena_waiter`, `bar_arena_sr`, `bar_arena_waiter_out`) and computes
  them as *host inside AND every present, alive peer avatar inside* (avatars
  enumerated via `alive_proxies` — absent/dead/other-level peers don't block).
  The binder's vanilla enter-edge is suppressed for those three names while
  hosted so it can't pre-empt the gate; on session end the ticker writes
  host-only occupancy once and hands the entries back.
- The `@outer` exit gate goes through `xr_conditions.bar_arena_actor_inside` —
  wrapped with the same all-players rule.

Known vanilla-inherited constraint: the `@start` 60 s afraid-timeout still
runs while waiting for stragglers — the whole team must enter within 60 s of
accepting, same pressure as vanilla solo.

### F. Save/load mid-match (2nd test round, 2026-08-06)

Test round 2: the clean rung-7 path passed end-to-end (announcer, exit, gear).
Host save+load mid-fight exposed the next state seam: the host's machines
restore mid-fight FROM THE SAVE, but the rejoining peer rebuilds from LTX
defaults + the ladder realign — which reads "fight not started". Observed:
peer's `triger` replayed the whole entry (camera fly-over, re-deposit), and
`comment_1` replayed the intro before it could reach the victory chain (peer
exited long after the host, both announcements repeated).

Fixes (same files):

1. `arena_ladder_rung` now returns (rung, in_fight): an ACTIVE `fight_N` info
   names the rung outright (it outlives `fight_N_done` in the kill→exit
   window, where counting `_done` misreads the ladder), and in_fight =
   `fight_begin` present OR `fight_N_done` present (the kill removes
   fight_begin).
2. Comment machines realign to `@soundN_end` when in_fight — intro considered
   played, victory chain (and exit) arms directly. `@soundN` stays valid so a
   normally-playing intro is never cut when fight_begin lands mid-sound.
3. `arena_realign_triger`: when in_fight at binder init, force
   `sr_idle@wait_finish` (skip spawn/cutscene/teleport/deposit), re-run
   `enable_ui` (the machine's first update may already have run `@wait_N`'s
   disable_ui), and arm the exit watchdog the skipped entry would have armed.
4. Deposit record persisted as a CSV of ids in the actor's pstor
   (`xrr_arena_deposit` save_var): survives the HOST's save/load, recovered at
   teleport_2 when the module record is empty, cleared after restore. A
   rejoining peer still loses its record (its actor is rebuilt from PeerDb) —
   gear stays safely in the box; host-side attribution remains phase-2.

### G. Reward when the PEER talks to Arnie (confirmed broken, fixed)

`SendQuestReward` fans out over `m_players.peers()` — host-only, empty on a
peer — so a peer-triggered reward paid only the peer and the host got nothing.
Fix: the reward wrap's peer branch takes nothing locally and delegates via the
established pseudo-id channel (`SendQuestAccept("__<fn-name>", arnie_id)` →
`xrr_story_quest_handlers` on the host); the host runs the vanilla fn through
the same wrap's host branch — pays itself, disables the reward infos (synced),
and broadcasts QUEST_REWARD to every peer, originator included. Each player is
paid exactly once; a double-click is idempotent (the second run reads the
already-disabled reward infos as m=0).

### H. Fight-8 loadout: empty G36 + 0-round ammo on the peer (fixed)

`xrr_spawn_section_into_actor` (the peer loadout client-spawn) built a
default-initialized XrrItemSnapshot and the spawn path *bakes* the snapshot
into the CSE — writing `ammo_count = 0` over the ammo ctor's full box
(`a_elapsed = box_size`, 4×15 = the expected 60 AP) and `ammo_elapsed = 0`
into the weapon. Vanilla spawns the weapon EMPTY too (the weapon CSE ctor zeroes a_elapsed;
net_Spawn copies verbatim) — the host's "loaded with AP" is emergent:
CWeaponMagazined::TryReload on an empty magazine scans every ammo_class type
(WeaponMagazined.cpp:322) and the loadout boxes are the only ammo the
stripped player carries, so reload loads AP. The peer's boxes held 0 rounds,
so nothing could ever load. Fix: `XrrItemSnapshot.section_defaults`
(local-only flag) — the bake keeps the CSE ctor's section defaults verbatim
(full boxes, empty weapon — byte-identical to the host's alife_create) and
the deferred `apply_to` is skipped (it would re-apply the zeros post-online).
An earlier draft pre-filled the magazine from the ltx `ammo_elapsed`;
rejected — it minted 30 default-type (non-AP) rounds from nowhere and
diverged from the host. Other snapshot spawns (container loot, gifts, avatar
restore) are unaffected — the flag defaults false.

### Known limitation (multi-peer, pre-existing): a third player far from the
arena when someone accepts a gladiator match still runs his live `triger`
machine — `bar_arena_teleport` strips his gear into the box locally even
though the radius-gated TELEPORT_ALL never moves him. His watchdog disarms on
the distance check (>30 m from the pit), so he isn't teleported by the safety
net either — but the gear-strip itself predates this work. 2-player play is
unaffected; revisit if 3-player arena runs become a thing.

### E. Walk-in arena: missing peer tips (cosmetic, optional)

Peer already gets fight_begin/countdown/victory tips from its live spam
machine. Missing: `=bar_arena_introduce` / `=bar_arena_actor_afraid` (actions
of the parked `bar_arena_sr`, host-only). If wanted: fire
`xr_effects.bar_arena_introduce()` from the info callback on
`+bar_arena_start_introduce` while a monster choice info is present. Low
priority.

## 5. Test gates

1. **Regression (June case):** fresh ladder, peer fights match 1 → announcer
   both sides, both exit, gear restored.
2. **The logged case:** host save with ladder at 7, peer joins fresh, peer
   fights match 7 → peer hears intro + victory announcements, exits, gets gear
   back. (Gate for A.)
3. **Watchdog:** as (2) but sabotage the peer's announcer (temporarily park
   `comment_1` on the peer) → peer still teleported out + gear restored ~10 s
   after the host's exit. (Gate for B.)
4. **Old arena:** host+peer walk-in monster fight — doors cycle, both fight,
   peer sees countdown tips (existing behaviour, must not regress).
5. **C test:** peer process kill mid-match → rejoin → report inventory state.
