# Mod investigation — Perk-Based Artefacts (Demonized) on GAMMA

Investigation only: no code changed. Source read from the GAMMA MO2 root `D:\GAMMA\mods\`,
resolved against the `G.A.M.M.A` profile's `modlist.txt` and confirmed against the flattened
peer install.

Tester reports this answers:

1. Scar (`af_zhelch`) "can just kill a peer when worn" — intended?
2. Dragon's Eye (`af_dragon_eye`) and Miser's Skull (`af_skull_miser`) only work on the host.
3. Cell (`af_cell`): "attempting to use like a grenade" crashes all other players.

## 1. Which files are live

Five files across four mods make up the feature. `modlist.txt` is highest-priority-first.

| File | Winning mod | Role |
| --- | --- | --- |
| `perk_based_artefacts.script` | **G.A.M.M.A. Artefacts Reinvention** (outranks `52- Perk-Based Artefacts` in `modlist.txt`) | the perk engine, 4842 lines |
| `momopate_pba_tweaks.script` | G.A.M.M.A. Actor Damage Balancer | replaces perks at file scope: the whole `af_sandstone` and `af_repei` tables, Claw's `on_before_hit` / `on_death`, Lighthouse's `on_death`, and dispatch entries for Lucifer, Black Angel, Sandstone and Elektron. Its timed effects go through its own `s_event` global (`= perk_based_artefacts.add_simple_timed_effect`) |
| `grok_bo.script` | G.A.M.M.A. Close Quarter Combat | stubs PBA's three **stalker** callbacks, calls the perks itself |
| `grok_actor_damage_balancer.script` | G.A.M.M.A. Actor Damage Balancer | stubs PBA's three **actor** callbacks, calls the perks itself |
| `arszi_psy.script` | G.A.M.M.A. Psy rework | the psy-health pool PBA reads and writes |

A perk's live body is whichever of the two files assigns it last; read both before trusting either.

The Reinvention copy differs from mod 52's: the `af_ball` monster-use wrappers
(`generic_object_binder.use_kick` / `.update`) are commented out and replaced by an
`on_key_press` handler; several LUT indexes are clamped to 5; `on_before_level_changing` is gone.
For that reason [peer_world_actions.md](../../guides/peer_world_actions.md#using-a-live-monster)
relays only vanilla's kick in GAMMA.

## 2. How the mod works

**Belt scan.** `refresh_artefacts` iterates `db.actor:iterate_belt` into a module-local
`artefacts` table (`section → {count, ids, names}`), re-run on `actor_item_to_belt/slot/ruck` and
`actor_on_item_drop`. Every perk dispatch goes through one function:

```lua
process_artefacts = function(artefacts_table, ...)
    for artefact, props in pairs(artefacts) do
        if artefacts_table[artefact] then
            artefacts_table[artefact](db.actor, props.count, props.ids, props.names, ...)
```

So a perk always means "this machine's local belt, applied to `db.actor`". Nothing in the mod has a
notion of a second player.

**Hook families** (one `artefact_on_*_functions` table each):

| Family | Raised from | Example perks |
| --- | --- | --- |
| on update, 10 Hz | PBA `actor_on_update` | Scar, Sun, Peas, belt degradation |
| actor before-hit / hit / before-death | `grok_actor_damage_balancer` → `PBA_a_obh` / `PBA_a_ohc` / `PBA_a_obd` | Cell, Cocoon, Black Angel, Seraphim |
| stalker before-hit / hit / death | `grok_bo.npc_on_before_hit` → `PBA_obh` / `PBA_ohc` / `PBA_odc` | Dragon's Eye, Miser's Skull, Claw, Thistle, Beacon |
| monster before-hit / hit / death | PBA's own registered callbacks | Dragon's Eye, Claw, Thistle, Beacon |
| weapon fired, item use, trade, drag-drop, equip, key press | PBA's own callbacks | Spike, Moh, Fountain, Bat, Ball |

**The GBO takeover** is the part that matters for co-op. `grok_bo.script` (G.A.M.M.A. Close Quarter Combat's copy) overwrites
`perk_based_artefacts.npc_on_before_hit`, `npc_on_hit_callback` and `npc_on_death_callback` with
empty functions at file scope; PBA later registers those empty functions. GBO then drives the
stalker perks from inside its own before-hit handler:

```lua
pbadamage = hit(shit)
PBA_obh(npc, pbadamage, bone_id, flags)          -- before-hit perks, on a copy
shit.power = pbadamage.power
...
npc:set_health_ex(npc.health - life_remove)      -- GBO applies the damage itself
if npc.health <= 0 then PBA_odc(npc, shit.draftsman) end   -- death perks
PBA_ohc(npc, shit.power, shit.direction, shit.draftsman, bone_id)
shit.power = 0.0001                               -- engine applies nothing
```

A stalker's death perk therefore fires only when **that script's own `set_health_ex`** takes the
NPC to zero. Monsters are untouched by this: PBA's monster callbacks stay registered.

**Psy health.** PBA aliases `arszi_psy`'s private table once, at first update
(`get_actor_psy_table`: it calls `arszi_psy.save_state` on the live m_data and keeps
`m_data.psy_table`). `arszi_psy.actor_on_update` writes `set_health_ex(0)` every game second while
psy ≤ 0.001 — GAMMA's Psy rework replaced the original delayed death scene with that.

**Timers.** `time_elapsed` is game seconds since campaign start divided by the time factor, so
cooldowns and effect durations are in real seconds. Timed effects run their body on every 10 Hz
cycle until they expire.

## 3. Scar — the kill is the mod's design; co-op turns it into a down

`af_zhelch`, perk "Insanity". Every 100 ms:

- health < 0.97 → `+0.003` health, `-0.00125` psy (0.0125 psy/s);
- otherwise `+0.0035` psy;
- then, off a 60 s cooldown, a `0.25 + 2.5 × (1 − psy)` percent roll for one of 21 "possession"
  actions, picked uniformly.

Five of the 21 hurt psy, as a timed effect whose body runs every cycle:

| Action | Drain | Total |
| --- | --- | --- |
| ×2 | 0.006 × 10 Hz × 5 s | 0.30 |
| ×1 | 0.0075 × 10 Hz × 10 s | 0.75 |
| ×1 | 0.009 × 10 Hz × 15 s | **1.35** |
| ×1 | the same 1.35, then `set_psy_health(-1)` at +21 s ("fatality" / `af_zhelch_suicide`) | lethal |

Base psy regen is 0.0005 per game second (≈ 0.003/s real), and the Scar carries no
`telepatic_immunity` in this config, so two of the 21 actions kill from full psy on their own. That
is true in single player. **Yes, intended** — nothing in xrRazom produces it.

Tester evidence (`D:\Playground\xrr-logs\2026-10-01_gamma-long-session_peer-ctd\xray_epilepsy.log`,
peer, mod v1.3 proto 114):

```
03:48:54.607 [possess] move af_zhelch(...) -> 0 (self)
03:49:38–40  inventory opened/closed (belt)
03:49:42.754 Missing ogg-comment ... perk_based_artefacts\psy_1.ogg     ← a hurt_psy action; Scar-only sound
03:49:56.574 [wounded] ENTER cause=1 hp=0.100                            ← LETHAL_CLAMP, no hit on the host log
03:50:55.743 [wounded] REVIVE hp=0.300 / EXIT reason=0
```

13.8 s from the psy action to a scripted zero-health write with no combat on either log matches the
15 s action (≈ 0.1 psy/s). `cause=1` is `XRR_WCAUSE_LETHAL_CLAMP`: `arszi_psy`'s `set_health_ex(0)`.

What co-op changes:

- A psy death is a **down**, not a death + reload.
- On rescue, `xrr_patch_arszi_psy` lifts psy only when it is still ≤ 0.001, and only to 0.3. The
  Scar stays on the belt: at hp 0.3 it drains psy for the ~22 s it takes to heal to 0.97, and at
  psy 0.3 the action roll is 2 % per cycle. A second down soon after a rescue is predicted.
  **Not observed** — the log shows no re-ENTER before the 04:10 reload.
- One thing in that log does not fit: no `[arszi_psy] revived` line at 03:50:55, so psy was above
  0.001 at the rescue. Neither `set_psy_health` clamps below zero, and with the Scar worn at
  hp 0.1 the net rate stays negative (−0.0125/s against +0.003/s), so after a 1.35 drain psy
  should have been well under the threshold 59 s later. Either the action was a shorter one and
  something else finished the job, or something lifted psy during the down. Open question for the
  tester (drugs taken, whether the Scar was still on the belt).
- `psy_table` is in the `xrr_peer_mdata` manifest, so a peer's low psy survives a rejoin. Scar's
  cooldown (`perk_based_artefacts_cooldowns`) travels too; timed effects and status effects do not.

**Class:** mod behaviour, not a co-op defect. The revive floor is the only xrRazom-owned part.
Ask the reporting tester whether the peer went down repeatedly or once before changing anything.

## 4. Dragon's Eye and Miser's Skull — two separate faults

### 4a. The peer's own perks never land (known general gap)

A peer's shot runs the before-hit chain twice: locally on a copy
(`raise_before_hit`, `xrr_rpc_npc_hit.cpp`), and on the host for real.

On the peer, against a **stalker**:

- `PBA_obh` runs with the peer's belt. Dragon's Eye sets `power = 1000` on the copy — the copy is
  discarded by design, and the relayed hit is the original.
- GBO's `npc:set_health_ex(...)` is refused on a mirror (`xrr_health_writable`; the log line is
  `script health write on <id> refused: its health is streamed from the owner`). `npc.health` never
  reaches zero inside the handler, so **`PBA_odc` never runs**. Miser's Skull and the Dragon's Eye
  corpse explosion are death perks: dead for a peer on every stalker kill. So are Claw's meat,
  Beacon's teleport and Sandstone's kill buff, on stalkers.

Both halves were one gap: the player-owned *mutation* half of a fused before-hit consumer is discarded on the peer and cannot be
evaluated on the host without the peer's artefact state. On GAMMA the death half falls into the
same hole because GBO fuses it into the damage write. General gap, per-peer-state class — not a
PBA patch. Both halves are built: [player-owned hit perks](../../guides/npc_mirror_sync.md#player-owned-hit-perks).

Against a **monster** the death callback does fire on the peer (`NPC_DIED` → `Die(local actor)`,
`who:id() == AC_ID` passes), so the mod's death bodies run there — see 4c.

### 4b. The host's perks fire for the peer's hits (mod-patch class — fixed)

Wrapping `perk_based_artefacts.npc_on_before_hit` / `monster_on_before_hit` at `on_game_start` does
not decline peer hits on stalkers: `grok_bo` loads before any `xrr_patch_*`, so the stalker wrap
lands on GBO's empty stub while the live path, `PBA_obh` / `PBA_ohc` / `PBA_odc`, runs unwrapped.

Under `xrr_patch_common`'s identity swap (`db.actor = avatar`), a peer's hit on a stalker passes
GBO's `draftsman:id() ~= db.actor:id()` gate and runs `process_artefacts` over the **host's**
`artefacts` table with the avatar as `actor`:

- host wears Dragon's Eye → the peer's shots get the 5 % instakill and the corpse explosion;
- host wears Miser's Skull → the peer's headshot kills drop money;
- host wears Beacon → `actor:set_actor_position` is called on the avatar;
- the host's Lucifer condition moves on the peer's kills.

This is exactly "only works on the host", seen from the other side: the perks work off the host's
belt for everyone and off a peer's belt for no one. The monster path was declined correctly
(`monster_on_before_hit` is not stubbed by GBO).

The fix declines at the one function every dispatch goes through instead of at each entry:
`xrr_patch_pba` replaces `perk_based_artefacts.process_artefacts` and returns when `db.actor` is a
player dummy, i.e. when the call is running under a peer's identity. PBA's own callers, GBO and the
damage balancer all resolve that field at call time, so one wrap covers stalkers, monsters and any
dispatcher a later GAMMA adds. It does not stop `PBA_obh` writing `last_npc_hit` for a peer's hit;
the host's own next hit overwrites it before any host death perk reads it.

### 4c. Dragon's Eye on a peer's monster kill

The mod's `af_dragon_eye.on_death` spawns `ied_new_blow` with `alife_create_item` and indexes the
result; a world spawn returns nil on a peer, and a Lua error is fatal in a release build. On a peer,
`xrr_patch_pba` `dragon_eye_on_death` replaces that body inside a peer's own death dispatch
(`peer_death`): it plays the gib effect, records `corpse.explode`, and `pba:corpse` asks the host,
whose `host_corpse` → `explode_corpse` spawns and detonates the IED. Claw's meat and Miser's money go
the same way (`claw_on_death`, `skull_miser_on_death`).

## 5. Cell — no such path in this GAMMA

`af_cell` is `class = ARTEFACT`, inherits `slot = -1` from `af_base`, has no
`artefact_activation_seq`, no use functor, and is absent from `[artefact_spawn_zones]`
(`CArtefact::Action(kWPN_FIRE)` requires both a hand slot and that entry). Its only perk is
passive: 15–65 % of incoming `fire_wound` power converted to radiation, in the actor before-hit
family. No enabled or disabled mod in the local MO2 set, and nothing in `downloads`, gives any
artefact a throw or grenade use.

Two lookalike leads, both dead: `af_ah_s1` (New Storylines' quest artefact "Aroth-8") reuses the
Cell mesh but is a passive `SCRPTART` with the same `slot = -1` and no script use beyond its quest
spawn; and PBA's bundled `custom_functor_autoinject.script` is a generic context-menu framework
that PBA itself registers nothing in.

So the report cannot be traced from source here. Either the tester's mod set differs
(local: PBA `.27`, Artefacts Reinvention `d2022.1.30`), or "use like a grenade" names something
else. Needed from the tester: exact steps, who performed them, their mod list delta, and the
crashing machines' `.log` + `.bkp` + `.mdmp`.

## 6. Other peer-side observations, unverified in-game

- Hits **on** a peer arrive as `NPC_HIT_PEER` and run the peer's own actor before-hit chain, so
  Cell, Cocoon, Black Angel and Seraphim read the right belt.
- Black Angel's reflect calls `who:hit(s_hit)` on the attacker's mirror with the actor as
  draftsman — it re-enters the mirror relay as an ordinary peer hit.
- Belt degradation calls `alife_release(obj)` on a worn-out artefact from `actor_on_update`; the
  peer release guard's verdict on a peer-owned item was not traced.
- With peers connected, PBA's phantom-star / invisibility veto in `xr_meet.evaluator_contact.evaluate`
  is honoured (`xrr_patch_meet` wraps the original). It applies per NPC, so it also suppresses the NPC's
  reactions to the peers †.
- Ball's kick (`on_key_press`, kUSE) calls `target:set_health_ex(0.01)` — refused on a mirror — and
  then `target:hit(h)`, which relays. The kick lands without the guaranteed kill.

## 7. Classification

| Item | Class | Action |
| --- | --- | --- |
| Scar kills | mod-intended; co-op revive interaction | none until the tester answers "once or repeatedly" |
| Peer's own Dragon's Eye / Miser's Skull / stalker death perks | general gap (per-peer state on the host), already recorded | implemented, both halves: [player-owned hit perks](../../guides/npc_mirror_sync.md#player-owned-hit-perks) |
| Host's stalker perks firing for peer hits | mod patch — `xrr_patch_pba` missed the GBO path | fixed at `process_artefacts` |
| Dragon's Eye monster-kill nil deref on a peer | mod patch | that body is replaced on a peer by the death half of the player-owned hit perks |
| Cell crash | unreproducible from source | tester details + dumps |

## 8. Traps when reading this mod

- A stalker's death raises a synthetic hit first: `xr_motivator.script` `death_callback` calls
  `hit_callback(…, "from_death_callback")`, so `npc_on_hit_callback` fires with a string for a bone just
  before `npc_on_death_callback` (repo-root `bind_monster.script` does the same for monsters). Any
  hit-callback listener that reads the bone must skip it (`xrr_patch_pba` `note_kill_bone`).
- Thistle's `on_hit` (`momopate_pba_tweaks`, `af_repei`) holds the victim's game object in a 3.5 s timed
  effect and errors if the object is gone before it ends; single player has the same bug. In a session a
  mirror can be released under it, so `xrr_patch_pba` `guard_thistle_hud` looks the id up each cycle.
