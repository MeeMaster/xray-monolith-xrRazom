# Implementation Prompt — NPC Weapon Fire Sync (Phase B + C)

> Self-contained prompt for an external LLM. The implementer must read every referenced file:line
> before writing a single line of code.

---

## Bug / Task

Peer clients see mirror NPCs aim and move correctly but never fire. The mirror weapon sits in the
`eIdle` state indefinitely, so there are no muzzle flashes, fire sounds, or bullet tracers on the
peer. Additionally, when the mirror does eventually fire (once this is wired), its bullets will
register real hits on the peer client, causing every enemy struck by the host NPC to take double
damage. Both problems must be fixed together: Phase B wires the fire signal; Phase C gates damage.
The full inventory and weapon section for the mirror is already synced (Phase A, complete).

---

## Root cause

**No fire signal reaches the peer.** The host-side broadcast function `derive_flags_stalker()` in
`xrr_ai_broadcast.cpp:75` computes the flags byte that rides in `ALIFE_NPC_STATE_BULK` (mask bit
`AI_FLAGS = 0x0010`). Bit `0x40` is explicitly reserved for `FLAG_FIRING` (`xrr_ai_broadcast.cpp:64`)
but is never set — `IsWorking()` (`ShootingObject.h:65`, returns `bWorking`) is never checked.

**No edge detection on the peer.** The `AI_FLAGS` block in `xrr_net_rpc.cpp:635` receives the
flags byte but only handles `FLAG_STRAPPED` (0x20) and fires the Lua `OnMirrorStateChange`
callback. There is no per-mirror "last flags" cache and no rising/falling edge check for bit 0x40.
Even if the bit arrived, nothing would call `inventory().Action(kWPN_FIRE, CMD_START)` on the
mirror.

**Magazine depletion will stop the mirror.** `WeaponFire.cpp:68` has `VERIFY(m_magazine.size())`
— the magazine vector must be non-empty or the assertion fires. Each shot decrements `iAmmoElapsed`
(`Weapon.h:1021`) and pops `m_magazine`. Without a refill helper the mirror weapon reloads after
one magazine, sits in `eReload` indefinitely, and stops firing. <- check if reload not handled by engine automatically

**Mirror bullets register real hits.** `SendHitAllowed()` at `ShootingObject.cpp:439` returns
`true` for any NPC parent (`OnServer()` is always true in Anomaly). Mirror NPC bullets therefore
deal real damage to nearby entities on the peer, doubling the host's applied damage.

---

## Fix approach

Add `FLAG_FIRING = 0x40` to the `AiFlagBit` anonymous enum in `xrr_ai_broadcast.cpp` and check
`IsWorking()` on the active weapon inside `derive_flags_stalker()` — this costs zero wire bytes
because the flags field is already transmitted. On the peer side, add a `std::unordered_map<u16, u8>
m_mirror_last_flags` field to `XrrNetManager` (private section, `xrr_net_manager.h:176`), keep it
in sync with `unregister_mirror` / `clear_mirror_map`, and use it in the `AI_FLAGS` block of the
`ALIFE_NPC_STATE_BULK` handler to detect rising and falling edges of bit 0x40, then call
`inventory().Action(kWPN_FIRE, CMD_START/STOP)` directly on the mirror `CAI_Stalker`. Before
triggering fire start, check the mirror weapon's `iAmmoElapsed`; if it is below a threshold (5),
refill `iAmmoElapsed` to `iMagazineSize` and push a full `m_magazine` vector — the simplest correct
approach is to call `WeaponMagazined::UnloadMagazine(false)` (no ammo spawn) then reload from the
weapon's `ammo_class` section. Finally, add a single `xrr_is_mirror_npc()` guard at the top of
`SendHitAllowed()` in `ShootingObject.cpp` so mirror bullets carry `send_hit = false` and create
only visual effects.

---

## Wire format change

No new messages or fields. `FLAG_FIRING = 0x40` rides in the existing `flags` byte of
`ALIFE_NPC_STATE_BULK`'s per-entity `AI_FLAGS` block. The wire layout is unchanged.

| Bit | Name | Value | Meaning |
|-----|------|-------|---------|
| 0x40 | FLAG_FIRING | 0 or 1 | Host NPC active weapon `IsWorking()` |

---

## Files to change

---

**`src/xrGame/xrRazom/xrr_ai_broadcast.cpp`**

- Function: anonymous `AiFlagBit` enum ending at line 65; `derive_flags_stalker()` lines 75–109
- What to add: In the enum block (after `FLAG_STRAPPED = 0x20` at line 63), add `FLAG_FIRING = 0x40`.
  In `derive_flags_stalker()`, after the `FLAG_STRAPPED` check (lines 82–84), add: cast
  `s->inventory().ActiveItem()` to `CWeapon*`; if non-null and `w->IsWorking()` is true, set
  `flags |= FLAG_FIRING`. This check runs even when `bfScriptAnimation()` is true — a scripted NPC
  can still fire. Do not skip it in the early-return path at line 91–92; move the `FLAG_FIRING`
  check before that early return, or duplicate it after.
- Pattern to follow: existing `FLAG_STRAPPED` check at `xrr_ai_broadcast.cpp:82–84` — same
  `smart_cast<CWeapon*>(s->inventory().ActiveItem())` pattern
- Required includes: `ShootingObject.h` (for `IsWorking()`) — check if already transitively
  included via `Weapon.h`; if not, add it

---

**`src/xrGame/xrRazom/xrr_net_manager.h`**

- Private section around line 176 (after `m_mirror_map` declaration)
- What to add: `std::unordered_map<u16, u8> m_mirror_last_flags;` — key is `client_id`, value
  is the previous flags byte. Initialize to empty (default-constructed). Also add a declaration for
  the new helper `void refill_mirror_weapon(CAI_Stalker* st);` (implemented in
  `xrr_net_manager_send.cpp`).
- Pattern to follow: `m_mirror_map` declaration at line 177 — same container style
- Required includes: `<unordered_map>` already present; add `#include "ai/stalker/ai_stalker.h"`
  if not already included in the .cpp where the helper is implemented

---

**`src/xrGame/xrRazom/xrr_net_rpc.cpp`**

- Function: `ALIFE_NPC_STATE_BULK` handler, `AI_FLAGS` block, lines 634–668
- What to add: After the existing `FLAG_STRAPPED` handling block (which ends around line 668),
  and before the closing brace of the `if (mask & AI_FLAGS)` block, add the fire edge detection.
  Read `prev_flags = mgr->m_mirror_last_flags[client_id]` (default 0 on first access). Compare
  `(flags & 0x40)` vs `(prev_flags & 0x40)`. On rising edge (was 0, now 1): cast `mon` to
  `CAI_Stalker*`; if valid, call `mgr->refill_mirror_weapon(st)` then
  `st->inventory().Action(kWPN_FIRE, CMD_START)`. On falling edge (was 1, now 0): cast `mon` to
  `CAI_Stalker*`; if valid, call `st->inventory().Action(kWPN_FIRE, CMD_STOP)`. After both
  branches, store `mgr->m_mirror_last_flags[client_id] = flags`. Also erase `client_id` from
  `m_mirror_last_flags` inside `unregister_mirror()` (wherever that is called) and inside
  `clear_mirror_map()`.
- Pattern to follow: existing `FLAG_STRAPPED` block at `xrr_net_rpc.cpp:643–668` — same
  `smart_cast<CAI_Stalker*>(mon)` null-check pattern; same Msg trace style for debug logging.
  Add a `[xrRazom][fire]` log on rising and falling edges (e.g., `[xrRazom][fire] FIRE START
  mirror=%u host=%u` / `FIRE STOP`).
- Required includes: `xr_level_controller.h` for `kWPN_FIRE`; `Inventory.h` for `CMD_START` /
  `CMD_STOP` — verify both are already included at the top of `xrr_net_rpc.cpp`; add if missing

---

**`src/xrGame/xrRazom/xrr_net_manager_send.cpp`**

- New function: `XrrNetManager::refill_mirror_weapon(CAI_Stalker* st)` — add near the end of the
  file, after the existing `fire_mirror_state_change()` helper (around line 372)
- What to add: Get `CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem())`.
  If null, return. If `w->GetAmmoElapsed() >= 5`, return (magazine is not depleted). Otherwise call
  `w->UnloadMagazine(false)` (false = do not spawn ammo pickups) to clear the old magazine state,
  then call `w->Load_Ammunition(false)` if such a method exists, or directly set `w->iAmmoElapsed =
  w->iMagazineSize` and call `w->InitAmmoType(...)`. The safest approach: call
  `w->UnloadMagazine(false)` then immediately refill `iAmmoElapsed = iMagazineSize` and push
  `iMagazineSize` copies of a default `CCartridge` using the weapon's `ammo_class` config key — see
  how `CWeaponMagazined::LoadAmmo()` or `Reload()` does it. If that is complex, a pragmatic
  fallback: set `iAmmoElapsed = iMagazineSize` and `m_magazine.assign(iMagazineSize, m_magazine.empty()
  ? CCartridge() : m_magazine.front())` — keeps the existing cartridge type, avoids the VERIFY.
- Pattern to follow: `CWeaponMagazined::UnloadMagazine()` in `WeaponMagazined.cpp` — read for
  magazine vector manipulation pattern. `iAmmoElapsed` and `iMagazineSize` fields: `Weapon.h:1021–1022`
- Required includes: `WeaponMagazined.h`, `Weapon.h`, `ai/stalker/ai_stalker.h`

---

**`src/xrGame/ShootingObject.cpp`**

- Function: `SendHitAllowed()` at line 439
- What to add: At the very top of the function body (line 440, before the
  `IsServerControlHits()` check), add: `if (pUser && xrr_is_mirror_npc(pUser->ID())) return false;`
  This single guard makes every bullet from a mirror NPC carry `send_hit = false` — bullet tracers
  and particle effects still render, but no damage is applied.
- Pattern to follow: existing `xrr_is_mirror_npc()` guard pattern at `ai_stalker.cpp:1018` and
  `CustomMonster.cpp:361`
- Required includes: `#include "xrRazom/xrr_engine_bridge.h"` — add to the include block at the
  top of `ShootingObject.cpp` if not present

---

## Constraints (must not violate)

- `xrr_is_mirror_npc(id)` from `xrRazom/xrr_engine_bridge.h` is the only valid mirror-detection
  call. Never use `Local()` / `Remote()` to gate NPC logic.
- The `ObjectHandler` planner must stay suppressed on mirrors (already guarded at
  `ai_stalker.cpp:1018`). The fire drive deliberately bypasses it via `inventory().Action()`. Do
  not re-enable or call planner methods.
- `inventory().Action(kWPN_FIRE, CMD_START)` must only be called on a `CAI_Stalker*`, never on
  an `CActor*` mirror — there are no actor mirrors yet.
- `m_magazine` must have at least one element before `FireTrace()` is called (`WeaponFire.cpp:68`
  has `VERIFY(m_magazine.size())`). The refill helper must guarantee this.
- No new `XrrMsgType` enum entries are needed for this task. Fire signal rides in the existing
  `AI_FLAGS` mask bit of `ALIFE_NPC_STATE_BULK`.
- No Lua string-eval RPC calls.
- Never edit `D:/Games/.../gamedata`. All script changes go in the repo at
  `xrRazom/gamedata/scripts/`.
- `u64` values must not cross luabind — not relevant here (no u64 involved), but keep the rule
  in mind if adding new Lua callbacks.

---

## Acceptance / verification

**Build command:** `build.ps1` from the repo root (MSBuild v143 + Win10 SDK 22621 + stdcpp17).

**Log lines to watch for:**

Host (confirms FLAG_FIRING is being set and broadcast):
```
[xrRazom] AI_FLAGS mask=0x0010 flags=0x4x  (any flags byte with bit 0x40 set)
```
Peer (confirms edge detection and fire call):
```
[xrRazom][fire] FIRE START mirror=<client_id> host=<host_id>
[xrRazom][fire] FIRE STOP  mirror=<client_id> host=<host_id>
```

**Visual / behavioural pass criteria:**

1. Join a level as peer. Walk near an active combat zone.
2. A stalker NPC that is firing on the host shows muzzle flash, fire sound, and bullet tracers on
   the peer.
3. The fire stops when the host NPC stops firing (falling edge within ~100 ms).
4. The peer player is NOT damaged by mirror bullets from an NPC that is not targeting them on the
   host (damage gating confirmed).
5. Mirror NPCs that are reloading on the host do not show continuous fire on the peer (magazine
   refill only happens on the peer side and does not affect host state).
6. Host NPC health pool of enemies is NOT doubled (double-damage regression test).

---

## Out of scope

- Grenade throwing by NPC stalkers — different system (`eWorldOperatorThrowGrenade` planner action,
  entity spawning required). Covered in a separate doc.
- Monster melee attacks — different hit system (`CMeleeChecker`/`CMeleeManager`), no weapon
  involvement. Covered in a separate doc.
- Player-to-player weapon fire — covered in `docs/player_sync_plan.md` (actor state stream, not
  yet started).
- Reload animation sync — mirror reload is already suppressed by the magazine refill helper; a
  dedicated reload message is not needed this pass.
- Weapon condition / degradation on mirror — cosmetic, deferred.
- Lag compensation or interpolation of fire timing — deferred.
- The `OnMirrorStateChange` Lua callback and `xrr_net_client.script` — no changes needed for
  fire sync. The existing callback handles strapped state; fire is handled entirely in C++.
