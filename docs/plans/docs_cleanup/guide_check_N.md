# Guide check: package N

Spot-check of `docs/guides/npc_mirror_sync.md` claims that overlap the package's topics, what
`docs/engine/actor-avatar-npc.md` (`AAN`) already holds about hits, and the RG6 comment verdict.

## 1. `npc_mirror_sync.md` claims checked

| # | Guide section | Claim | Code | Verdict |
|---|---|---|---|---|
| G1 | Shells | `CWeaponMagazined::OnShot` (and the GL's) calls `xrr_on_weapon_shot`; counts a host stalker's shell (`note_npc_shot`) | `WeaponMagazined.cpp` / `WeaponMagazinedWGrenade.cpp` call it; `xrr_on_weapon_shot` (`ai/xrr_ai_broadcast.cpp`): local actor → `note_actor_shot`; other `CActor` (avatar) → nothing; then host + active peers + `CAI_Stalker` + not a dummy → `note_npc_shot` | ✔ (add: the same seam records the local actor's shot for `ACTOR_SHOTS`) |
| G2 | Shells | `flush_npc_shots` sends `NPC_SHOTS` on any frame with shells pending, `u16 count` then `u16 id, u8 shells` | `XrrAiBroadcast::flush_npc_shots`, called from `xrr_net_manager.cpp`; `send_rpc_all`; shells clamped to 255 | ✔ (shell count saturates at 255 — missing, minor) |
| G3 | Shells | `xrr_apply_npc_shots` calls `fire_mirror_shells` | `mirror/xrr_mirror_apply.cpp`: resolves via `xrr_resolve_mirror_obj`, skips non-stalker or dead | ✔ |
| G4 | Shells | Burst extends queue when working; idle restarts stop/ready/queue/start; `eReload` → `eIdle` first; refill `MirrorRegistry::refill_weapon` → `RefillMagazineForMirror` before each replay | `fire_mirror_shells`: `refill_weapon(st, force=true)` every call; `IsWorking()` → `SetQueueSize(+shells)`; else `eReload`→`SetState(eIdle)`, `kWPN_FIRE CMD_STOP`, `ForceReadyToFire`, `SetQueueSize`, `CMD_START`. Only a `CWeaponMagazined` active item replays. `refill_weapon` (`mirror/xrr_mirror_weapon.cpp`) without force skips when ≥ 5 rounds left | ✔ |
| G5 | Shells | "Damage never rides the replay … the hit reaches the peer as `NPC_HIT_PEER` ([Hits](…#hits))" | Mirror bullets send no hit: `CShootingObject::SendHitAllowed` false for `xrr_is_remote_authored_or_corpse` shooter. `NPC_HIT_PEER` is sent by `xrr_relay_npc_hit_to_peer` from `CXrrPeerAvatar::Hit` | ✔ fact; **link target wrong**: `AAN` "Hits" covers peer→NPC only; `NPC_HIT_PEER` is in `AAN` "The peer avatar" (`Hit` override) and `player_sync.md` "Health is the owner's". The receive side (below, G7) is documented nowhere in detail |
| G6 | Effects on the peer's actor | `xrr_handle_npc_hit_peer` adds "the monster hit feedback (shake, effector, movement lock)" for a Wound or Strike hit whose attacker is a monster mirror | `xrr_apply_monster_hit_fx` (`net/xrr_rpc_npc_hit.cpp`): the `monster_claws` HUD static (claw marks), an `effector_monster_hit_<0..7>` cam effector chosen by angle (skipped if `effBigMonsterHit` already active), `lock_accel_from_monster_hit(power)`; gate `ht == Wound or Strike` and `smart_cast<CBaseMonster*>(attacker)` | wording: "shake" is the claw-marks overlay + cam effector; say "claw marks, camera effector, movement lock" |
| G7 | (missing) | — | `NPC_HIT_PEER` receive: `xrr_handle_npc_hit_peer` applies to `Level().CurrentEntity()` only if alive; attacker = `mirrors().resolve_obj(attacker_id)`, else the actor itself ("damage applies, no cascade"); `ea->Hit(&hit)`. Send `xrr_relay_npc_hit_to_peer`: host + session + target is a local dummy; **skips a `CCustomZone` attacker** (the peer runs the synced zone itself); the host actor's own hit only with `xrr_friendly_fire()`; payload `u16 attacker id (0 = none), XrrHitWire` via `send_rpc_to(peer_netid)` | add to the guide (it is the live-layer counterpart of the peer→NPC path) or to `player_sync.md` (package P, done) — writer to decide; the guide must at least link correctly |
| G8 | Reload | `apply_firing_state` / `apply_weapon_state_sync` use raw `SetState` | not re-read in full; `apply_firing_state` header "Knife and reload edges only: bullets arrive on NPC_SHOTS" consistent | ✔ (not fully re-verified) |
| G9 | Meet reactions | `xrr_patch_meet.script`, gate `XrrHosting and XrrPeerCount > 0`, `xrr_flags[pid]`, `xrr_focus_id`, `IsProxySafemode` / `IsProxyWeaponStrapped` | all present | ✔ |
| G10 | Talking | `can_peer_talk_eval`; `mm.use == "false" and npc:is_talk_enabled()` → allow; `handle_npc_lock` (`net/xrr_rpc_npc_trade.cpp`) calls `_G.xrr_on_peer_npc_talk` / `_refused`, both set `after_first_meet`; host log lines | all present (`talk REFUSED` Msg, `peer talk refused:` log) | ✔ |
| G11 | Wounded dialog | `__help_wounded`, `__help_wounded_bandage`, `transfer_medkit_to_hip`, `GetPeerLocalIdByConn`, `wounded_helped` | present in `xrr_patch_wounded.script` | ✔ |
| G12 | Helicopters | `xrr_is_mirror_heli` is `xrr_is_peer_session()`; `CHelicopter::OnShot` passes `send_hit` false for a mirror | `sync/xrr_heli_sync.cpp`; `HelicopterWeapon.cpp` `send_hit = OnServer() && !xrr_is_mirror_heli(ID())` | ✔ |
| G13 | Teardown | `xrr_cleanup_monster_ability_effects` at level teardown | called from `net/xrr_net_level_change.cpp` | ✔ |
| G14 | (missing) | No companion section; no "hits on mirrors" section; no invulnerability text in the guide | — | to be written from the three ledgers |

No guide claim in these sections found **wrong** in substance; G5 (link) and G6 (wording) need fixing,
G7/G14 are gaps.

## 2. What `engine/actor-avatar-npc.md` already holds (link, don't repeat)

- "Hits" intro: draftsman = `shit.draftsman`/`SHit::who`; `SHit` ctors zero `weaponID`; every relay
  carries the real `weaponID` in `XrrHitWire` (`core/xrr_hit_wire.h`).
- "Before-hit callbacks run on both machines": steps 1–6 of the peer→host path (`xrr_on_mirror_hit`,
  `raise_before_hit`, discard, `PEER_NPC_HIT`, host `xrr_handle_peer_npc_hit` under
  `patch_before_hit_identity_swap`, echo → health lowered never to zero + `eHit`); the peer's draftsman is
  id 0 so literal-zero tests pass there; trace both machines for any before-hit consumer; silent kills
  example; GBO applies damage inside before-hit (CQC copy) and the mirror refuses its `set_health_ex`;
  CQC `momo_multihit_fix` vetoes a second-bone hit. It links the design for "the accepted misses" —
  **that link dies with the design**; repoint to the guide section that receives the misses.
- "Invulnerability and relayed hits": lift for one `Hit()` when `is_relation_enemy(avatar)`; non-enemy:
  monster dropped on arrival, stalker still through `Hit()`; only the relation clause of
  `actor_true_enemy` replicated.
- "Hit and death order": death queued; echo precedes `NPC_DIED`; echo parks lethal health at `EPS`; the
  last echo for a stalker is its lethal hit.
- "Scripted health writes and death": the wounded seam (actor); GAMMA health writers.
- "Callbacks past the binder gate": `eHit` raised on a mirror on purpose, by the echo.
- "The peer avatar": `Hit` relays (`xrr_relay_npc_hit_to_peer` / `xrr_send_peer_actor_hit`).
- "Info portions" (avatar) — relevant to companions' `npcx_` and to `CXrrPeerAvatar::TransferInfo`.

**Not in `AAN`** (so the guide gets them): the send-side gates exactly (`xrr_peer_world()` at the sites,
local-actor `who` only, non-actor hits dropped), the echo's applied test (health drop or stalker hit-memory
stamp) and its payload, monster-vs-stalker echo raise rules (N9), the relation-sync request after every
relayed hit, the hit-scale trailer and Lua API, the accepted misses, the decisions, the health-write guard
(`xrr_script_health_write_refused` — check whether `AAN` "Scripted health writes" mentions the mirror
refusal: it links "[scripted health writes]" for the mirror refusal, so a one-line anchor exists), the
`NPC_HIT_PEER` receive path (G7).

## 3. `CWeaponRG6::RefillMagazineForMirror` comment (`src/xrGame/WeaponRG6.cpp`)

**Comment says:** spawn at most one rocket, because "multiple synchronous SpawnRocket calls in the same
frame exhaust the peer mini-server's ID block pool (R_ASSERT2 "Not enough IDs" at id_generator.h:100)".
The same rationale is cited by `CWeaponSSRS::RefillMagazineForMirror` (`src/xrGame/WeaponSSRS.cpp`,
"see the matching RG6 override for the rationale (peer mini-server ID-pool exhaustion …)").

**What the code does:**
- `CWeaponMagazined::RefillMagazineForMirror` (`WeaponMagazined.cpp`): `UnloadMagazine(false)`, magazine
  refilled to `iMagazineSize` with cartridges of the synced `m_ammoType`; no rockets touched.
- `CWeaponMagazinedWGrenade::` and `CWeaponRPG7::RefillMagazineForMirror`: base refill, then one
  `SpawnRocket` if none is attached (single-rocket weapons; RPG7 also `UpdateMissileVisibility`).
- `CWeaponRG6::RefillMagazineForMirror`: base refill, then **one** `SpawnRocket` if
  `!getCurrentRocket()`. Vanilla RG6 keeps one rocket entity per loaded round (`net_Spawn` spawns
  `iAmmoElapsed` rockets, `AddCartridge` one per cartridge). `CWeaponRG6::FireStart` fires only with
  `getRocketCount()` ≥ 1, launches and drops the current rocket, and for a mirror/avatar firer with
  `iAmmoElapsed > 1` immediately spawns the next one ("One spawn per real launch") so the next replayed
  round has a rocket after the async spawn → `GE_OWNERSHIP_TAKE` attach.
- `MirrorRegistry::refill_weapon` (`mirror/xrr_mirror_weapon.cpp`) runs the refill on **every** replayed
  burst (`fire_mirror_shells`, force) and on reload edges; the refill resets the magazine to full without
  consuming rockets.
- `CRocketLauncher::SpawnRocket` (`RocketLauncher.cpp`) builds a `CSE_Temporary` with `ID = 0xffff` and
  sends it through `Level().Send`; the server mints an id. On a peer that id comes from the host-leased
  pool (`xrr_lease_draw`, `core/xrr_id_space.cpp`, 512 initial, refilled below a threshold) and falls back
  to the local generator when the pool is dry (logged `lease pool DRY`).
- `CID_Generator::tfGetID` (`src/xrGame/id_generator.h`) raises `R_ASSERT2(m_available_count, "Not enough
  IDs")` only when **no block** has a free id (`m_available_count` counts non-empty blocks; it drops only
  when a block's last id goes) — i.e. the whole 16-bit space is in use. The assert is no longer at line
  100 (xrRazom probes were added to the header).

**Verdict:** the stated mechanism is **wrong for the current tree** (and implausible as stated: a few
spawns in one frame cannot empty every block). The line reference has rotted. The real reason for one
rocket: `FireStart` needs only one attached and chambers the next itself after each launch; the refill runs
on every replayed burst and never consumes rockets, so spawning a cylinder's worth whenever none is attached
would mint a batch of real entities per refill while earlier spawns are still in flight. (The comment
predates the shared id space; whether it was ever true is not settled from code.) This is a comment fix,
not a defect.

**Proposed replacement (RG6):**
```cpp
// xrRazom: a mirror never reloads, so chamber a rocket here when none is attached. One is all
// FireStart needs (it chambers the next after each launch); each is a real entity, and the gate
// stays open until the async spawn attaches, so a batch here could repeat.
```
**Proposed replacement (SSRS):**
```cpp
// xrRazom: a mirror never reloads, so chamber one rocket here when none is attached: firing
// needs only one, and this refill runs on every replayed burst.
```
SSRS has no mirror re-chamber in its fire path (no `firer_is_mirror` in `WeaponSSRS.cpp`; its
`UpdateCL` skips `SyncRockets` for a mirror parent), so its comment must not point at RG6's
"chambers the next after each launch".

## 4. Other comments seen
- `CWeaponMagazinedWGrenade::RefillMagazineForMirror` (`WeaponMagazinedWGrenade.cpp`): "Mirrors mirror
  of ReloadMagazine's tail rocket-respawn but called from the xrRazom refill path." — garbled ("Mirrors
  mirror of"); suggest: "// xrRazom: a mirror never runs the GL reload, so re-attach the underbarrel
  rocket whenever the refill fills the GL magazine, as ReloadMagazine's tail does."
- `xrr_patch_companions.script` `tasks_guide` comment — see companions ledger §8.
