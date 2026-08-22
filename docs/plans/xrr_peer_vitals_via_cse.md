# Peer vitals: restore health through the CSE, not the condition blob

## 1. Problem

Peer health is carried by **two** systems that both claim the same engine concept.

**System 1 — the vanilla-shaped one.** `AI_HEALTH` is a bit in `AiStateMask`.
`xrr_player_sync.cpp:331` sets it on a 0.01 delta and ships it in `PLAYER_STATE`
at ~17 Hz. The host lands it in `PeerPlayerData::health`
(`xrr_peer_db.cpp:98`) and persists it as a plain float in the sidecar
(`xrr_peer_db.cpp:350`, read back at 505).

`pd->health` has **zero read consumers**. It is written every state tick,
persisted across every save, and used for nothing.

**System 2 — the one actually used for restore.** The peer's Lua collector
`xrr_collect_condition_blob` appends `;hp:%.3f;rad:%.3f` to an ad-hoc
`;`-delimited string, pushes it at 5 Hz⁻¹ (once per 5 s) over `PEER_CONDITION`
(0x89), the host stores it opaquely in `pd->condition_blob`, and
`spawn_peer_proxy` echoes it back on the peer's next join, where
`OnPeerConditionRestore` parses it and writes `db.actor.health`.

Everything painful about System 2 follows from it being an invention rather than
the engine's mechanism:

- `CActorCondition::reinit()` on the fresh join actor resets health *after* the
  restore can land, so the applier re-fires itself at 1 s and 3 s via
  `CreateTimeEvent` and hopes one of them wins.
- The fresh actor would otherwise report `hp:1.000` straight over the stored
  value, so `set_local_condition_blob` carries an arm/disarm gate keyed on the
  `CActor*` pointer. If the restore ever lands while `Actor()` is null, the gate
  latches disarmed and the reporter is dead for the rest of the session — only
  `spawn_peer_proxy` can re-arm it, once per proxy.
- The 5 s throttle has no flush on disconnect, so the last 0–5 s of damage is
  lost on every quit-and-rejoin.

None of this is load-bearing. It is scaffolding around a channel that duplicates
one the project already has.

## 2. What vanilla does

Health is a **field of the per-tick object state packet**, not a message.

| | vanilla MP | condition blob |
| --- | --- | --- |
| cadence | 30 Hz (`psNET_ClientUpdate`, `NET_Client.cpp:272`) | 0.2 Hz |
| encoding | 8 bits quantized (`health_bits`, `actor_mp_state.cpp:41`) | ASCII `hp:%.3f` in a string |
| channel | the state packet that already exists | dedicated reliable RPC |
| authority | server only — `net_Import` applies health `if (OnClient())`; `OnHitHealthLoss` returns early `if (!OnServer())` | peer authors its own |
| persistence | none — the server entity *is* the store | opaque string + sidecar + restore RPC + Lua applier |

`CActor::net_Export` (`Actor_Network.cpp:89`) writes `GetfHealth()` as the
**first** field, ahead of position. `actor_mp_state` puts `health` and
`radiation` in the same struct as the physics quaternion.

And the spawn path — this is the part that matters here:

```
CEntityAlive::net_Spawn(DC):
    conditions().reinit();            // resets to max
    inherited::net_Spawn(DC)
      └─ CEntity::net_Spawn(DC):
             SetfHealth(E->get_health());   // CSE value wins, AFTER reinit
```

The engine already solves the reinit race, in the correct order, for free. The
CSE field is the seam.

## 3. Design

**Health moves to the CSE. Radiation stays in the blob. Wounds stay in the blob.**

The peer's join already patches its actor's server entity before the world is
populated — `xrr_override_actor_level()` (`xrr_net_level_change.cpp:109`) moves
the actor's graph vertex and `o_Position` while holding a
`CSE_ALifeCreatureActor*`, before `SLS_Default`. Health seeds there, one line
next to the position it already writes, and the engine applies it through
`CEntity::net_Spawn` after `reinit()`.

This also fixes the *ownership*: health becomes host-authoritative, sourced from
`pd->health` which the host already maintains at 17 Hz. A fresh peer actor can
no longer author full HP over the stored value, because it never authors health
at all.

**Why radiation does not move.** Verified: `CActor::net_Spawn` reads yaw, pitch,
`mstate` and holder from the CSE but never `fRadiation` — the only path that
applies it is `net_Import` (`Actor_Network.cpp:368`), the MP client path, which
is dormant here. There is no engine-native seam, so radiation keeps the existing
applier and its deferred re-apply. Same for wounds, satiety, thirst, sleep and
boosters: those have no engine channel and the blob genuinely earns its place.

The asymmetry is the honest outcome, not a compromise — health is the field with
an exact vanilla mechanism, and it is the field that is broken.

## 4. Edits

### 4.1 Host — carry health on LOAD_LEVEL

`net/xrr_net_send_level.cpp`, `XrrNetManager::send_load_level` gains an explicit
`float health = 1.f` parameter and writes it right after `kind`:

```cpp
w.w_u8(kind);
w.w_f32(_max(health, 0.01f));   // NEW
```

**health must NOT be derived from `pd`.** `pd` gates the gear bundle, and two
senders deliberately pass `nullptr` for it — the cross-level arm of
`on_host_level_change` (the engine restores the inventory) and the save-load
`DETACH` (its generator belongs to the world being discarded). Deriving health
from `pd` heals the peer to full on every level change and on every save load,
because the DETACH is what boots the peer's world and the bundle-carrying second
`LOAD_LEVEL` can land after `net_start2`. Both pass their own `pd->health`.

Call sites: `xrr_net_script.cpp:501` (returning-peer reconnect),
`xrr_net_level_change.cpp:382 / 571 / 729`. `xrr_rpc_join.cpp:695`
(first-ever character select) keeps the default — a new character starts full.

**The floor is mandatory and moves here.** `CEntity::net_Spawn` spawns a dead
actor at `fHealth <= 0`, and the stored health is legitimately 0 for a peer that
died. 0.01 is the floor the Lua applier carried; it belongs on the authority
side now.

Written ahead of the lease block, so the reader's bundle-presence test ("are
there bytes left") is undisturbed and a bundle-less DETACH still carries it.

### 4.2 Peer — carry it to the world-create seam

`net/xrr_rpc_join.cpp`, `handle_load_level` reads the float after `kind` and
passes it to both its `set_pending_join` calls (the pre-game path and the
`fresh_rejoin` re-set).

The read needs its own guard, not just `rd.good()`: `r_f32` on an exhausted
reader returns **0.f** (`r_u8` bounds-checks and yields zero) and `good()` is
`p <= end`, still true with nothing left. A truncated or stale-sender packet
would seed 0 and bring the peer up dead. `if (!(join_health > 0.f)) join_health
= 1.f;` — the `!(x > 0)` form catches NaN too.

`net/xrr_pending_join.h` — `set()` gains `health`, plus a `health()` accessor.
`net/xrr_net_manager.h` — `set_pending_join` gains `float health = 1.f` (the
default serves SHOW_START, a brand-new character with no PeerDb record);
`pending_join_health()` added.

### 4.3 Peer — seed the CSE

`net/xrr_net_level_change.cpp`, `xrr_override_actor_level()`, alongside the
position it already writes:

```cpp
actor->o_Position.set(x, y, z);
actor->set_health(mgr->pending_join_health());   // NEW
```

`set_health` is the `CSE_ALifeCreatureAbstract` accessor (same one
`xrr_rpc_alife.cpp:229` uses).

### 4.4 Delete the peer-authored half

`xrRazom/gamedata/scripts/xrr_net_client.script`:

- `xrr_collect_condition_blob` — drop the `;hp:%.3f;rad:%.3f` append **for `hp`
  only**; keep `rad`. The `if db.actor then` block becomes rad-only.
- `OnPeerConditionRestore` — drop `local hp = ...` and the
  `if hp then db.actor.health = clamp(hp, 0.01, 1) end` line. The
  `if hp or rad or wnd` guard becomes `if rad or wnd`. `apply_vitals` and its
  1 s/3 s re-apply stay, now serving radiation and wounds.

No migration. A stale sidecar blob still containing `hp:` is simply not parsed;
the next report sheds the field.

### 4.5 Remove the instrumentation

The six `[cond-diag]` blocks added during this investigation come out with the
change.

### 4.6 Death: a dead peer does not resurrect by rejoining

`pd->health` had no notion of death. `xrr_player_sync_update` fires `PLAYER_DIED`
once and then **stops** the state stream (its `!is_alive` arm returns early), so
the last `AI_HEALTH` the host ever received is the tick before the killing blow —
never 0. `handle_player_died` did not touch the stored health. A peer who died
and rejoined without taking `load_last_save` therefore came back alive at its
pre-death HP, bleeding from the still-stored `wnd:`.

- `net/xrr_rpc_player_sync.cpp`, `handle_player_died` host arm: `pd->health = 0.f`.
  Written **before** the `if (!avatar) return;` early-out so the mark lands even
  when the avatar cannot be resolved.
- `send_load_level` no longer floors. Zero travels the wire.
- The receive guard can no longer be a value test — `r_f32` on an exhausted
  reader also returns 0.f, so "truncated" and "dead" are indistinguishable by
  value. It tests `rd.ok`, which `r_u8` clears on overrun.

**The kill happens after spawn, not at world-create.** The first attempt seeded
`fHealth = 0` onto the CSE and let `CEntity::net_Spawn` bring the actor up dead.
It **hung the peer on the load screen** — force-close required. Two reasons not
to retry it:

- Measured: the peer never got the world. (Not `CLIENT_READY` — that hook sits
  outside the `!g_Alive()` branch in `CActor::net_Spawn` and fires either way.
  Most likely the death UI coming up behind the held load image.)
- Even had it loaded, the death would have been cosmetic. `CEntity::net_Spawn`
  stamps `m_level_death_time` on a `<= 0` spawn → `AlreadyDie()` is true →
  `CEntityAlive::shedule_Update`'s `if (Local() && !g_Alive() && !AlreadyDie())
  KillEntity(...)` never fires → `Die()` never runs. A corpse pose with no death
  sequence and no death screen.

So `xrr_override_actor_level` floors the seed to 0.01 — **the engine is never
handed a dead actor** — and latches the intent on `XrrNetManager::m_join_died`
(the latch is needed because `clear_pending_join()` runs at the end of that
hook, long before the kill seam). `update()` then drops health to 0 on the first
tick where `game_live && !m_pending_world_sync` — the same "world is genuinely in
the player's hands" pair the PLAYER_STATE gate uses. Because the actor spawned
*alive*, `m_level_death_time` is 0, `AlreadyDie()` is false, and
`shedule_Update` runs its own `KillEntity(ID())` on the next tick: real `Die()`,
real ragdoll, real death screen, working `load_last_save`.

The latch is cleared in `end_session` — a peer can disconnect mid-load before
the seam ever sees a live world, and the next actor it owns may be a solo one.

**The floor moves to the sidecar write**, and lives only there. The live value
stays 0 (that is what makes the rejoin dead), but a save must remain loadable:
bake 0 into the sidecar and `load_last_save` restores a dead peer, who dies, who
loads the same save. The escape from death cannot itself be the trap.

**Watch in the gate.** The peer is briefly alive at 1% between world-live and the
kill tick — one frame, but if the load hand-off is slow enough to be visible the
player may see it. If that reads badly, the seam can move behind a short frame
count rather than back to spawn time.

### 4.7 OPEN — save+load after a peer death returns the peer at 1%, not dead

Deferred by the user, not an oversight: it is the direct cost of the sidecar
floor in §4.6. `pd->health` is 0 for a dead peer, the floor rewrites it to 0.01
on the way into the save, so loading that save spawns the peer alive at 1% and
`m_join_died` is never latched.

The floor exists to stop the death loop (bake 0 into a save and `load_last_save`
restores a dead peer, who dies, who loads the same save). Fixing this properly
means separating "is dead" from "how much health", so a save can record death
without the health field being the thing that carries it — a `bool died` on the
PeerDb record, persisted, sidecar-version-bumped, and consulted alongside health
at the join seam. Then the floor can stay (health is always a live value) while
death survives a save honestly, and the loop is broken at the load end instead:
a peer loading into a recorded death gets the kill seam, and its next
`load_last_save` finds the same recorded death — so the escape has to be
something other than reloading, which is a design question, not a code one.

Not attempted. Everything above ships without it.

## 5. What this does not fix

- **The 5 s throttle with no disconnect flush** still loses the last 0–5 s of
  satiety/thirst/sleep/radiation/wounds. Health is now immune (17 Hz), the rest
  is not. Out of scope; the values decay slowly enough that 5 s is noise.
- **The pointer-keyed arm/disarm gate** stays, because the blob stays. Its
  permanent-disarm failure mode is now survivable rather than silent: health
  rides a different channel, so a dead reporter costs hunger/thirst drift, not
  the player's HP.
- **Bleed-out on rejoin.** A peer that disconnects near death returns at the
  floor with its wounds restored at full size and dies in seconds — observed at
  22:44:39 in the 2026-07-30 run. Faithful, but an unwinnable rejoin. Named, not
  addressed.

## 6. Wire / compat

`LOAD_LEVEL` gains a `f32`. Per the branch rule
(`feedback-no-bump-unpublished-branch`) `XRR_PROTOCOL_VERSION` is **not** bumped
while this branch is unpublished — but this is a breaking wire change, so both
installs must be redeployed together, and the bump is owed at publish.

Sidecar layout is **unchanged**: `pd.health` has been a persisted float since
v3. No `XRR_PEERS_VERSION` bump.

## 7. Gate

Two machines, host + peer 1, no third observer needed.

1. Peer joins at full HP. Host shoots it to roughly half. Peer quits to menu and
   rejoins **immediately** (inside the old 5 s throttle window — this is the case
   the blob could never carry).
   → peer returns at the damaged HP.
2. Repeat, but rejoin after 30 s.
   → same.
3. Peer at half HP; host F5 then F9 (host save/load, which replaces PeerDb from
   the sidecar).
   → peer returns at the HP that was current at save time, from `pd.health`.
4. Host kills the peer outright. Peer takes `load_last_save`.
   → peer returns at the save's HP, alive. (Passed 2026-07-30: seeded `hp=0.547`
   against `quicksave_3`'s stored `0.547`.)
4b. Host kills the peer outright. Peer quits to menu and rejoins **without**
   loading. → the load completes normally, then the actor dies on arrival with
   the ordinary death sequence and a working death screen. It must NOT hang on
   the load screen (that was the CSE-seed attempt) and must NOT stay alive at 1%.
4c. Kill the peer, then have the host quicksave while the peer is dead, then have
   the peer `load_last_save`. → peer returns alive at 1%, and can act. A second
   death-and-load must not loop.
5. Confirm the peer's blob no longer contains `hp:` — read any sidecar written
   after the change.
6. Solo (no session): start a game, take damage, save, load.
   → unchanged. `xrr_override_actor_level` early-returns on `!has_pending_join()`,
   so the seed cannot touch the single-player path.

## Status + lessons (moved out of the memory index 2026-07-31)

**COMMITTED `a2e5bcf33`, user-tested** — rejoin at damaged HP ✅, death does not
resurrect ✅. Health left the condition blob for the actor's CSE seed on
`LOAD_LEVEL` (`pd->health` had zero read consumers); radiation and wounds stay in
the blob (there is no CSE→spawn path for `fRadiation`).

**OPEN, user-deferred:** a save + load after a peer death returns the peer at 1 %,
not dead. That is the cost of the sidecar-write floor that stops the
`load_last_save` death loop; closing it needs a persisted `died` flag separate
from health — §4.7.

**Lessons.** Never hand world-create a dead actor: it hangs the load screen, and
`m_level_death_time` also makes `AlreadyDie()` true so `Die()` never runs — spawn
alive and kill at world-live instead. And `PLAYER_DIED` is an EDGE off
`last_alive` (which inits false), so killing before the peer has reported itself
alive once sends nothing and freezes the stream.

⚠ `LOAD_LEVEL` gained an `f32` at unchanged proto — redeploy both installs together.
