# RPG sync — implementation brief

## Goal

Sync RPG-7 (and any RocketLauncher-derived weapon) fires across peers so that
peer-fired rockets appear on every client with correct origin + trajectory.
Currently RPG shots are not mirrored at all.

Scope: **player + NPC** (the engine patch keys on `xrr_is_mirror_npc`, which is
true for both player proxies and NPC mirrors — same code, no extra cost).
RG6 is out of scope for this pass.

## Approach: natural fire path (like underbarrel grenade)

Same pattern shipped for the underbarrel grenade launcher
([commit 5648373a](src/xrGame/WeaponMagazinedWGrenade.cpp) and the
[dcb344ef aim fix](src/xrGame/WeaponMagazinedWGrenade.cpp#L424)):

1. Host's player_sync already broadcasts `FLAG_FIRING` + `shot_delta` whenever
   the active weapon's `iAmmoElapsed` decrements. RPG fires DO decrement
   `iAmmoElapsed` — `CWeaponRPG7::switch2_Fire` launches the rocket, then the
   next `CWeaponMagazined::state_Fire(dt)` tick runs the standard
   `m_magazine.pop_back()` / `--iAmmoElapsed` loop ([WeaponFire.cpp:141-142](src/xrGame/WeaponFire.cpp#L141)).
   So `compute_shot_delta` already picks RPG fires up — no host-side RPC.
2. On the peer, `apply_fire` already drives the proxy's
   `inventory().Action(kWPN_FIRE, CMD_START)` based on `FLAG_FIRING` + `shot_delta`.
   This runs through the proxy's `CWeaponRPG7::switch2_Fire` and launches a
   rocket locally.
3. Two engine patches are needed to make step 2 actually produce a rocket
   that flies the right way (mirrors run a different code path than live
   stalkers — see "Engine analysis" below).

No new XrrMsgType. No new C++ source files in xrRazom/. Pure engine patches
+ one xrr hook.

## Engine analysis — what's currently broken

### Bug 1: `g_fireParams` returns zero direction on mirrors

`CWeaponRPG7::switch2_Fire` at [WeaponRPG7.cpp:113-136](src/xrGame/WeaponRPG7.cpp#L113-L136)
calls `E->g_fireParams(this, p2, d2)`. For mirrors (proxies and NPC mirrors),
our sync layer pushes script animations, so `g_fireParams` takes the
script-animation branch which returns `weapon->get_LastFD()` — zero on mirrors
whose bone hierarchy doesn't drive the weapon's XFORM rotation. Same root
cause as the underbarrel bug.

### Bug 2: even if we used `eye_matrix.k`, it's stale

`CCustomMonster::shedule_Update` early-returns for `xrr_is_mirror_npc` at
[CustomMonster.cpp:334](src/xrGame/CustomMonster.cpp#L334), and
`CAI_Stalker::shedule_Update` jumps `inherited::inherited::shedule_Update`
which skips CustomMonster's body entirely. `Exec_Visibility()` never runs →
`eye_pp_s0()` never runs → `eye_matrix` stays at identity (.k = world +Z).
That's exactly the underbarrel-grenade bug we just fixed in `dcb344ef`.

### Bug 3: proxy RPG may have no rocket attached when fire fires

`CWeaponRPG7::switch2_Fire` gates the launch on `getRocketCount()`. After a
shot, `OnEvent(GE_LAUNCH_ROCKET)` detaches the rocket, and `ReloadMagazine`
only re-spawns one as part of the reload sequence. The mirror weapon receives
`FLAG_FIRING` from the host before its proxy has gone through any reload —
so the second peer-side fire wouldn't have a rocket to launch.

Underbarrel solved this with `CWeaponMagazinedWGrenade::RefillMagazineForMirror`
([WeaponMagazinedWGrenade.cpp:559](src/xrGame/WeaponMagazinedWGrenade.cpp#L559)),
called from `MirrorRegistry::refill_weapon` whenever `FLAG_FIRING` flips on
([xrr_mirror_weapon.cpp:33-49](src/xrGame/xrRazom/mirror/xrr_mirror_weapon.cpp#L33-L49)).
Same hook works for RPG — we just need a `CWeaponRPG7::RefillMagazineForMirror`
override that also calls `SpawnRocket`.

## Per-file changes

### `src/xrGame/WeaponRPG7.cpp` — fix aim direction on mirrors

In `CWeaponRPG7::switch2_Fire` (currently lines 105-162), replace the
`E->g_fireParams(this, p2, d2)` branch with the same mirror-aware logic the
underbarrel launcher uses. Skeleton:

```cpp
void CWeaponRPG7::switch2_Fire()
{
    m_iShotNum = 0;
    m_bFireSingleShot = true;
    bWorking = false;

    if (GetState() == eFire && getRocketCount())
    {
        Fvector p1, d1, p, d;
        p1.set(get_LastFP());
        d1.set(get_LastFD());
        p = p1;
        d = d1;

        CEntity* E = smart_cast<CEntity*>(H_Parent());
        const bool firer_is_mirror = (E && xrr_is_mirror_npc(E->ID()));

        if (E && !firer_is_mirror)
        {
            Fvector p2, d2;
            E->g_fireParams(this, p2, d2);
            p = p2;
            d = d2;

            if (IsHudModeNow())
            {
                Fvector p0;
                float dist = GetRQ().range;
                p0.mul(d2, dist);
                p0.add(p1);
                p = p1;
                d.sub(p0, p1);
                d.normalize_safe();
            }
        }
        else if (firer_is_mirror)
        {
            // Same reasoning as WeaponMagazinedWGrenade::LaunchGrenade
            // (commit dcb344ef): mirrors skip Exec_Visibility so eye_matrix
            // is stale; reproduce eye_pp_s0's HPB formula from NET_Last.o_torso.
            if (CCustomMonster* m = smart_cast<CCustomMonster*>(E))
            {
                Fmatrix aim;
                aim.setHPB(-m->NET_Last.o_torso.yaw,
                           -m->NET_Last.o_torso.pitch, 0);
                d = aim.k;
                if (fis_zero(d.square_magnitude()))
                    d = E->XFORM().k;
            }
            else if (E)
            {
                d = E->XFORM().k;
            }
            p = p1;  // keep weapon's last fire point as origin
        }

        // ... existing LaunchRocket / SetInitiator / OnServer event ...
    }
}
```

Add `#include "xrRazom/core/xrr_engine_bridge.h"` and `#include "CustomMonster.h"`
near the top. Verify `xrr_is_mirror_npc` is already exported there (it is —
[xrr_engine_bridge.h:19](src/xrGame/xrRazom/core/xrr_engine_bridge.h#L19)).

### `src/xrGame/WeaponRPG7.h` + `.cpp` — add RefillMagazineForMirror override

```cpp
// WeaponRPG7.h
virtual void RefillMagazineForMirror();

// WeaponRPG7.cpp
void CWeaponRPG7::RefillMagazineForMirror()
{
    inherited::RefillMagazineForMirror();   // refills magazine to iMagazineSize
    if (iAmmoElapsed && !getRocketCount())
        CRocketLauncher::SpawnRocket(m_sRocketSection.c_str(), this);
    UpdateMissileVisibility();
}
```

Mirrors `CWeaponMagazinedWGrenade::RefillMagazineForMirror` at
[WeaponMagazinedWGrenade.cpp:559-568](src/xrGame/WeaponMagazinedWGrenade.cpp#L559-L568).

### No xrr/ changes

The existing `MirrorRegistry::refill_weapon` already calls
`RefillMagazineForMirror` on the active item ([xrr_mirror_weapon.cpp:45](src/xrGame/xrRazom/mirror/xrr_mirror_weapon.cpp#L45)),
and our new override is reached automatically once the proxy has the RPG
equipped.

The existing `compute_shot_delta` in [xrr_player_sync.cpp:194](src/xrGame/xrRazom/player/xrr_player_sync.cpp#L194)
smart-casts to `CWeaponMagazined*` — RPG inherits via `CWeaponCustomPistol`
→ `CWeaponMagazined`, so the cast succeeds. No change.

The existing `apply_fire` in [xrr_proxy_stalker.cpp:157](src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp#L157)
drives `inventory().Action(kWPN_FIRE, CMD_START)` for any non-knife
`CWeaponMagazined`. No change.

## Verification

In-game test on host + Sandboxie peer:

1. Host picks up RPG-7 + rockets, fires at a target. Peer should see the
   proxy lift the RPG, fire animation play, rocket fly toward the host's
   aim point, explode on impact.
2. Aim above/below horizon and left/right. Verify the peer-side rocket
   tracks `NET_Last.o_torso` (the player's actual aim), not the proxy's
   body-forward.
3. Fire repeatedly without manually reloading on host (vanilla RPG
   reloads automatically when ammo is in inventory). Verify each
   subsequent shot on peer has a rocket attached (i.e.
   `RefillMagazineForMirror` ran each `FLAG_FIRING` edge).
4. Swap RPG → AK → RPG mid-fight. Verify mirror weapon swap still works
   (no regressions from the new RefillMagazineForMirror override).
5. Reverse roles: peer fires the RPG, host sees it. Player-sync is
   symmetric so this should just work, but verify once.

## Open questions / edge cases

- **NPC RPG fires.** Stalkers carrying RPGs do exist (rare). They'd flow
  through the same engine patch since `firer_is_mirror` is true for NPC
  mirrors too. The host's `xrr_ai_broadcast` already encodes
  `torso_yaw/torso_pitch` from `m_head.current.yaw/pitch` so
  `NET_Last.o_torso` is populated for NPC mirrors. Expect to work without
  extra hooks — but worth a smoke test if we encounter an RPG-wielding NPC.
- **Damage attribution.** The mirror-fired rocket sets
  `pGrenade->SetInitiator(H_Parent()->ID())`. For player proxies, this is
  the proxy's local id, not the host id. The existing peer-NPC-hit
  forwarding via `xrr_send_peer_npc_hit` should map back to the right peer.
  Verify by checking the host's faction-attribution log after a peer
  RPG kill.
- **Rocket explosion at peer-side.** `CExplosiveRocket::Explode` already
  has the `xrr_is_mirror_npc(Initiator())` gate from the underbarrel commit
  (see `Explosive.cpp` change in commit 5648373a) — so peer-spawned rockets
  visually explode but don't double-deal damage. Confirm this gate covers
  the RPG case (the gate is on the initiator, not the weapon class, so it
  should).
- **`get_LastFP` vs `get_LastFP2`.** RPG uses `get_LastFP` (the main
  fire-point bone), unlike the underbarrel grenade which uses
  `get_LastFP2`. The mirror branch above keeps `p = p1 = get_LastFP()`.
  Worth visually confirming the rocket spawns at the RPG muzzle, not the
  stalker's hand.

## Out of scope

- RG6 (6-rocket revolving launcher). Same RocketLauncher base, similar fix
  pattern, but uses `FireStart` instead of `switch2_Fire`. File for a
  follow-up if needed.
- Helicopter rocket fires (HelicopterWeapon.cpp). Helicopters aren't part
  of the multiplayer scope.
