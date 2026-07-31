# Handoff — who mints the peer's bolts?

Status: **CLOSED 2026-07-27 — but this doc answers only the FIRST of three bolt
defects. Read the epilogue below before acting on anything here.**
Branch: `refactor/shared-id-space-refactor` (renamed from
`…-wave-0`; NEVER push — design private).
Opened 2026-07-27 (end of the Stage 5 session); answered and closed same day.

> ### Epilogue — two further defects, found after this doc was written
>
> The mint site identified here (`CInventoryOwner::spawn_supplies`) was real and
> the guard shipped (`c1e1ebbcd`, later **widened** — see below). But bolts kept
> appearing in the logs afterwards, for two unrelated reasons this doc does not
> cover. All three are now fixed:
>
> 1. **The guard was too narrow.** It keyed on `xrr_is_mirror_npc`, which covers
>    live mirrors only — a corpse spawned through the corpse channel is a stalker
>    clone too, and minted its own bolt. Widened to any peer session
>    (`a0e72d8c7`): on a peer, EVERY stalker is a host-owned clone.
> 2. **The engine NPC bolt is invisible to id-keyed lookups.**
>    `Level().spawn_item("bolt")` creates a server entity with **no alife-registry
>    entry**, and every resolver looked only at the registry. So the reconcile
>    census could not see a bolt copy (→ doubled bolts on pre-session corpses) and
>    takes could not resolve one (→ corrective send + phantom). Fixed with
>    `xrr_server_entity` (registry, then `xrServer::ID_to_entity`) across every
>    resolver, the census, release, and the occupant diagnostic (`a0e72d8c7`).
> 3. **The remaining "bolt" fallbacks were never about bolts.** Host ids in a bolt
>    band collided because the host *dropped* its peer lease records when its own
>    alife reloaded, then re-minted into the freed band — the NPC-bolt online wave
>    just happened to be the reloaded world's first minter. Fixed by re-taking the
>    lease in the rebuilt generator (`be907da32`). See
>    `xrr_track_b_possession.md`.
>
> **Method note worth keeping:** two confident, plausible bolt theories were
> published (in this doc and in-session) before the right mechanism landed. Both
> were argued from code reading; both fell to a log line that named the actual
> occupant. The diagnostic that finally settled it — tagging a bare-reservation
> occupant as `IN LEASE POOL` vs not — cost three lines and ended the guesswork.
> The `(%s)` trap recorded in §"Why it produced …" is part of the same lesson:
> that field names the *incoming* item, not the occupant.

---

## The answer

**`CInventoryOwner::spawn_supplies()` — [InventoryOwner.cpp:384](../../src/xrGame/InventoryOwner.cpp:384).**
One `bolt` per **client-side stalker `net_Spawn`**, i.e. one per mirror NPC and
one per player-avatar dummy the peer creates.

Call chain:

```
CGameObject::net_Spawn            GameObject.cpp:459   spawn_supplies()  [virtual]
  └─ CAI_Stalker::spawn_supplies  ai_stalker.cpp:1496
       └─ CObjectHandler::spawn_supplies                (CObjectHandler : CInventoryOwner —
            = CInventoryOwner::spawn_supplies            object_handler.h:25)
                 └─ Level().spawn_item("bolt", …)  InventoryOwner.cpp:385
                      └─ M_SPAWN, ID = 0xffff       Level_network_spawn.cpp:237,247
                           └─ xrServer::Process_spawn "Simple spawn" branch
                                PerformIDgen(0xffff) → xrr_note_fresh_id_mint(id,"bolt")
                                                       xrServer_process_spawn.cpp:117-119
```

Why the earlier passes missed it: this is the **client** `spawn_supplies`, a
different function from the CSE-side `CSE_ALifeHumanAbstract::spawn_supplies`
that was already ruled out (and is peer-guarded at
`alife_human_abstract.cpp:86-88`). It is also **not** gated by alife —
`CGameObject::spawn_supplies` returns early on `ai().get_alife()`
(GameObject.cpp:556), but `CAI_Stalker` calls the `CObjectHandler` branch in
addition to `inherited::`, and that branch has no such gate.

### Evidence (measured, not inferred)

Stalker-class mirrors counted from `MirrorSpawn: … sec=` lines, monsters
excluded (`CInventoryOwner::spawn_supplies` returns early for `CBaseMonster`).

| peer log | `MirrorSpawn` total | monsters | stalker-class | `bolt` fresh mints |
| --- | --- | --- | --- | --- |
| `xray_riabk.bkp` | 73 | 22 | **51** | **51** |
| `xray_riabk.log` | 32 | 3 (crow) | 29 | 28 |

`.bkp` is 51/51. The `.log` row is **exact once `xrr_avatar` is excluded** — it
is actor-backed and mints nothing (see §Secondary finding), so that session is
28 CAI_Stalker mirrors ↔ 28 bolts. Applying the same exclusion to `.bkp` leaves
it one over; unexplained, and immaterial at this ratio.

### Both standing hypotheses are dead

- **Per-throw regeneration — no.** `CMissile::spawn_fake_missile`
  (Missile.cpp:182-216) does mint `*cNameSect()`, which for a held bolt *is*
  `bolt` — but it contributed **zero** in both measured sessions (51/51 and
  28/29 are fully explained by clone spawns). `wpn_fake_missile` is a separate
  section, grenade-launcher ammo only (`fake_grenade_name` in
  `weapon_ammo.ltx:4742`), so the 6 `wpn_fake_missile` mints are GL shots and
  say nothing about bolts.
- **Actor default loadout at world creation — no.** `CActor::spawn_supplies()`
  is an empty body, both calls commented out (Actor.cpp:2738-2742). The actor
  never takes this path.
- **Lua layer — no.** No `"bolt"` spawn in any deployed script layer.

### Why it produced `reserved, NO entity (lease pool?)`

That string is the `occ == nullptr` branch of `xrr_adopt_host_id`
(xrr_mirror_map.cpp:66-68): the ID is reserved in the peer's `xrServer`
generator but no alife entity answers to it. A clone's bolt reaches exactly
that state once the mirror is released and the ID is deliberately **not**
returned (`engine_vffreeid_unchecked` — forget, never free). It is a permanent
squat, not a transient.

**Note on the numbers in the original handoff:** ids 308/309/332 were read from
`ADOPT-OVER-RELEASED` lines, which are a *different* diagnostic — and its `(%s)`
field is the caller's `what` label for the **incoming host** item, not the
released occupant (xrr_mirror_map.cpp:81-83). That burst is the 640-entry gear
re-adoption at world-create, not a fallback. The only real bolt adopt fallback
in either log is `xray_riabk.bkp:7089`, `host_id=35056`.

---

## The fix (applied, unbuilt)

[InventoryOwner.cpp:378](../../src/xrGame/InventoryOwner.cpp:378) — skip the
client-side bolt for a peer's mirror clone:

```cpp
const bool xrr_mirror_clone =
    xrr_is_peer_session() && xrr_is_mirror_npc(game_object->ID());

if (use_bolts() && !xrr_mirror_clone)
    Level().spawn_item("bolt", …);
```

The gate below ran with an additional `|| xrr_is_player_dummy(...)` conjunct.
It was **removed after the gate** as provably dead (see §Secondary finding): a
peer avatar is a `CXrrPeerAvatar`, i.e. a `CActor`, so it takes the empty
`CActor::spawn_supplies` and never reaches this line. The term could never
evaluate true here, so behaviour is unchanged by construction — but the removal
itself is **unbuilt**. Ordering is safe — the
host↔client mapping is registered before `switch_online`, deliberately so the
engine sees the clone as a mirror "from its very first net_Spawn"
(xrr_mirror_spawn.cpp:213-217), and `switch_online` only queues the client
object anyway.

`xrr_is_peer_session()` is false on host and solo, so both take the vanilla
path byte-for-byte.

### Expected gate result

- `bolt` disappears from the peer's session-end mint census (or drops to the
  handful the peer's own actor throws).
- Adopt fallbacks: 9 → 1 (`mlr_strelok_item_01`), the Wave 3/4 criterion.
- ~51 leased IDs per session returned to the pool.

## Gate result — 2026-07-27, PASS

One session, 4 world entries (3 host save loads: quicksave_18 → same save again →
quicksave_15 → 22), peer throwing `bolt_bullet` cartridges in entries 1, 3, 4.

- **`bolt` is gone.** Zero in the top-40 of all five census blocks (4 bootstrap +
  1 session end). The session-end tail is 26 sections / 26 mints — all
  singletons — so at most one could hide there, against 28 and 51 before.
- Peer session mints 149. `bolt_bullet: 3` is the peer's OWN
  `CMissile::spawn_fake_missile` per throw — correct, peer-owned, not the target.
- `0 starved mints` on all four entries; lease pool 1722–1923 undrawn of 2048.
- **Adopt fallbacks: 7 across 4 entries, none a bolt.** Entry 1 = 1
  (`mlr_strelok_item_01`, the known one). Entry 2 = 6. Entries 3 and 4 = **0**.

### The 6 in entry 2 are a different class, not a regression

Entry 2 is the reload of the **same** save. Occupants are all peer lease-pool
draws sitting just above the peer's frontier (~18944):

```
host_id=19457 (mutant_part_dog_tail) — occupant xrr_squad_beacon
host_id=19713 (boots)                — occupant xrr_squad_beacon
host_id=19968 (wpn_axe3)             — occupant sim_default_killer_2
host_id=19201 (device_pda)           — occupant sim_default_bandit_2
host_id=19202 (ammo_9x19_fmj)        — occupant sim_default_isg_4
host_id=18047 (matches)              — occupant mlr_strelok_item_01
```

**Traced 2026-07-27 — they are PRE-GRANT MINTS, not the §4.1 leak class.**
(An earlier draft of this section guessed §4.1; the mint order disproves it.)

Pool-less mints per entry, read off the `[mint] #N id=` lines relative to the
`lease grant: N/N ids accepted` line:

| entry | save | pool-less mints before the grant | fallbacks |
| --- | --- | --- | --- |
| 1 | quicksave_18 | **0** (grant first; all ids ≥26093 = pool) | 1 (quest) |
| 2 | quicksave_18 **again** | **17** — 18751, 18752, 18944, 18945, 19200–19204, 19456, 19457, 19712, 19713, 19968, 19083–19085 | **6** |
| 3 | quicksave_15 | 10 — 18751–18760, all `xrr_squad_beacon` | 0 |
| 4 | 22 | **0** (grant first; all ids ≥52737 = pool) | 0 |

Every colliding id is in that set. With no pool, the peer's generator allocates
from its bootstrap tail, which lands straight in blocks 74–78 — the *same*
window the host allocates from:

```
[13:28:12.915] possess] gear mint: 1952 shared ids for 'kulya' (frontier block 74)
[13:28:15.797] idspace] lease: granted 2048 ids (blocks >= 74)
```

Two allocators, one window, only one of them coordinated. Entry 3 had the
window open too; its 10 mints simply missed.

**Ruled out:** host join ordering is already correct — `host_grant_lease` runs
before `sync_join_all` (`xrr_rpc_join.cpp:790-814`, with a comment describing
this exact class). Grant acceptance was `2048/2048` on all four entries. The
peer's grant handler is immediate, no deferral (`xrr_id_space.cpp:456-474`).
The `[SQD] scan` line is *not* evidence of a send — it prints even when
`send_rpc_all` finds no ready peer.

**Still open:** why entry 2's join bulk drained *before* the grant when the host
sends the grant first. Not answerable from these logs — **the peer install has
`log_timestamps 0`** (`user.ltx:300`; the host has `1`), so the two logs cannot
be aligned. Set it to 1 before the next run.

**Why this survived Stage 0.5's grant-order fix:** `s_peer_starved_mints` arms
only once `s_peer_pool_granted_total != 0` — the pre-grant window is explicitly
excluded and commented "not starvation" (`xrr_id_space.cpp:536-539`). All four
entries reported `0 starved mints` while 27 pool-less mints happened. The
instrument was blind to the one failure it exists to catch.

**Instrumented (2026-07-27, unbuilt):** `s_pregrant_mints` /
`s_pregrant_above_frontier` in `core/xrr_id_space.cpp`, set from
`xrr_lease_draw`'s no-lease-yet branch and tallied in `note_pregrant_mint`,
reported on the census line:

```
[mint]   N of them PRE-GRANT (no lease yet), M at/above the frontier block
```

Segment-scoped like the census, so bootstrap reports its own (all pre-grant,
0 above frontier — a useful invariant check) and the session segment reports
the number that matters. No wire change.

### Measured 2026-07-27 (5 entries, timestamps on both sides) — and fixed

The counter answered it, and the answer killed two of the three candidate fixes.

```
14:12:55.762  HOST  lease: granted 2048 ids (blocks >= 74)     ← sent
14:12:55.790  PEER  world live (bootstrap census closes)
14:12:56.180  PEER  mint #6  id=19201 sim_default_bandit_2     ← pool-less
14:12:56.183  PEER  mint #11 id=19457 xrr_squad_beacon         ← pool-less
14:12:56.185  PEER  mint #14 id=19968 sim_default_killer_2     ← pool-less
14:12:56.214  PEER  fallback host_id=19457 (mutant_part_dog_tail)
14:12:56.253  PEER  lease grant: 2048/2048 accepted            ← 463 ms late
```

**The grant was sent 28 ms BEFORE the peer's world went live and still landed
463 ms after it.** Transit + dispatch, not ordering — so "send it earlier" was
already true and "gate the drain" would not have covered the peer's own alife
spawning squads in the window either.

Per entry, pre-grant mints at/above the frontier vs fallbacks: `0/1(quest)`,
`0/6`, `15/6`, `15/4`, `9/0`. Entry 5 had the **largest** window (1.37 s) and
zero fallbacks — whether a pool-less mint collides is luck, which is why the
count drifts between sessions instead of staying fixed.

**Fix (proto 63, implemented, unbuilt):** LOAD_LEVEL carries the lease inline —
`u16 count + count × u16`, written after the `XrrLoadKind` byte and before the
optional gear bundle. The peer stashes it (its generator still belongs to the
world being torn down) and reserves it in `xrr_inject_peer_gear` at
`CLevel::net_start2`, the same seam the gear bundle uses — before its first
update, so nothing can mint pool-less. `handle_client_ready` skips granting when
that lease exists; `ID_LEASE_GRANT` (0xA0) now serves refills only. Gear is
minted before the lease so a tight window shorts the lease rather than dropping
the player's items. Not sent on the DETACH — that one is minted from the world
the host is discarding.

**Gate round 1 (proto 63 build): FAILED, 7 → 1268 fallbacks. Cause found, fixed,
needs a re-run.** The design is right — entry 1 (fresh join) applied the lease at
net_start2 and injected `1952 of 1952 bundle entries (0 id fallback(s))` 37 ms
later. The defect was seam coverage: the lease was hooked only into
`xrr_inject_peer_gear` (net_start2), but on a save-load rejoin LOAD_LEVEL lands
~4 s AFTER net_start2 — the same split `XrrPendingRestore` already documents
("net_start2 if it beat the actor, otherwise try_restore"). So the stash waited
for the NEXT entry's net_start2 and reserved 2048 ids on top of that entry's
freshly minted gear: 1054 of entry 7's 1103 fallbacks read
`reserved, NO entity (lease pool?)`, and its session census ballooned to 1248
mints as every refused adopt fresh-minted instead. Per entry: 0, 1, 9, 1, 77, 0,
1103, 77. Fix: also consume the stash at `set_game_loaded(true)`; the apply
swaps the vector out, so one seam firing empties it and no stash can outlive its
own entry (measured arrival: 6-62 ms before that entry's game_loaded).

**Gate round 2 (proto 63 + game_loaded seam): PASS.** 7 world entries, mixed
same-level reloads and cross-level save loads. `lease grant: 2048/2048 ids
accepted` lands immediately after the census in every entry; `0 starved mints`
×7; pre-grant at/above the frontier 0 in six entries and 8 in one (no fallback
from it). **Adopt fallbacks: 3, all the same quest item** — `host_id=18047
(matches)` occupied by `mlr_strelok_item_01`, in 3 of the 7 entries. Zero
non-quest fallbacks, from 1268 the round before and 7 at the pre-change
baseline. That is Wave 3/4's criterion met, with the quest item accepted as
recommended.

(Round 1's numbers were also invalid for an unrelated reason worth remembering:
the exe deployed 12 s AFTER the game exited, so that run used the previous
binary. Check the deploy timestamp against the log window before reading a gate.)

**Folded into the same build — peer load-screen hold on save loads (Stage 5
regression, user-observed).** The peer walked into a cross-level save-loaded
world ahead of the host and watched it populate. `xrr_should_hold_load` is
driven solely by `set_pending_world_sync`, and the only place that was ever set
true is `handle_load_level`'s `else if (was_in_game && !fresh_rejoin)` branch —
the ordinary cross-level transition. Stage 5 added `|| is_save_load` to
`fresh_rejoin` (1a118acb6 / 7771e6a89), routing every save load into the boot
branch instead, and the hold was left behind. Before that, a cross-level save
load had `same_level == false` and took the transition branch. Measured cost:
~0.9 s between the peer's world going live and `JOIN_BULK_COMPLETE` landing, and
`pending_world_sync=0` on all four entries. Fix: arm it in the `fresh_rejoin`
branch too — on BOTH LOAD_LEVELs of a save load, because `reset_level_state()`
clears the flag on every pass, so arming only on the DETACH would let the bundle
disarm it. Release path is unchanged and confirmed present
(`JOIN_BULK_COMPLETE received` fires on every entry, with `has_pending_spawns=1`
at that moment, so the mirror drain is waited on too). Composes with the lease
seam: the hold keeps the load image up but `FrameMove` still ticks, so
`actor_on_first_update` → `set_game_loaded(true)` → the lease apply all still run.

**Round 2 of the hold: armed, still ineffective — second fix.** The arm fired on
every save load, yet `JOIN_BULK_COMPLETE received pending_world_sync=0` on all
seven entries. Cause: a save load's TWO LOAD_LEVELs take DIFFERENT branches. The
DETACH arms it (`fresh_rejoin`), but by the time the bundle arrives the peer has
already cleared `game_loaded`, so `was_in_game` is false, `fresh_rejoin` is
false, and it lands in the **pre-game** branch — after `reset_level_state()` has
cleared the arm, and that branch never re-armed. Measured: armed 15:56:57.649,
cleared 15:57:03.346, world live 5 ms later with the flag at 0. Fix: arm in the
pre-game branch too. Every path out of it ends with the peer entering the host's
world and they all release on the same JOIN_BULK_COMPLETE, so it is armed for
the whole branch rather than special-cased to the detached-rejoin bundle.

**The last fallback traced, and guarded (user's call, 2026-07-27).** The 3
surviving fallbacks were one recurring collision: `host_id=18047 (matches)`,
occupant `mlr_strelok_item_01 spawn_id=-1`. Not the gear bundle (that is re-keyed
above the frontier every entry) — it is the **container channel**, box 8323,
whose host contents include `matches@18047`. It recurs because the peer rebuilds
from `all.spawn` every entry, so its id assignment is deterministic and the
squatter lands on 18047 every time.

The squatter comes from `CSE_ALifeObject::spawn_supplies(ini_string)`
(alife_object.cpp:19) — a level object's configured `[spawn]` content, minted at
world creation as a child with `m_tSpawnID = -1`. **STATIC_LIVE_SET cannot see
it**: that pass matches ghosts by spawn id against the host's live registry
bitset, and these children have none. It releases 584-1266 registry ghosts per
entry and structurally cannot touch this one.

Note the asymmetry that made it look like a one-off: `CSE_ALifeHumanAbstract::
spawn_supplies` is ALREADY peer-guarded (alife_human_abstract.cpp:86); the
generic object path never got the same treatment. Guard added there now, with
creatures excluded via the engine's own `cast_creature_abstract()` idiom — human
NPCs are handled a level up, and the ACTOR must keep its PDA + starting gear
(`CSE_ALifeCreatureActor::spawn_supplies` routes through this function via
qualified `inherited::` calls). The trader path is untouched: it calls the
`(LPCSTR)` overload directly, not the no-arg one.

**THE GUARD WAS WRONG AND IS REVERTED (gate, 2026-07-27). Do not re-attempt it.**
Fallbacks went 3 → **1757**. Ids come from one counter in creation order, and
`[spawn]` contents are minted INLINE in the middle of the world-build loop:
`CALifeSimulatorBase::create` mints the registry object's id, registers it, then
calls `spawn_supplies()`, whose children take the next ids before the loop moves
on. Suppressing them shifts every later registry object downward, and the gap
widens with each one skipped.

**The measurement that shows it: peer bootstrap mints 18755 → 18659, ~95 fewer
allocations per world build.** Registry entry N therefore sits ~95 ids lower on
the peer than on the host by the end of the level, so `host_id=13555
(inventory_box) — occupant lights_hanging_lamp` is not a crate problem at all —
they are different objects that now share a number.

(An earlier note here cited `host_id − occupant spawn_id` = 1/2/3 as the
evidence. That statistic measures the peer's own id-to-registry-index offset, not
the host↔peer divergence — right conclusion, wrong number. The ~95 missing mints
is the one that demonstrates it.)

**The invariant this violated is the one every adoption rests on** — "occupancy
is exactly all.spawn, which both machines build identically". The peer's id
assignment during world creation must stay byte-identical to the host's, so
NOTHING may be added to or removed from that sequence.

It also explains why the existing `CSE_ALifeHumanAbstract::spawn_supplies` peer
guard is safe while this one was not: Anomaly's spawn registry holds essentially
one creature (NPCs are runtime mints), so suppressing creature loadouts at world
creation shifts nothing — `[spawn]` level objects are everywhere. The risk I
predicted for this change (peer boxes missing content the host never syncs) was
the wrong risk entirely; the real one was id-sequence divergence, and it is fatal
rather than cosmetic. A rationale comment now sits at the call site.

**So `mlr_strelok_item_01` is ACCEPTED**, as the plan originally recommended: one
deterministic squatter refusing one container item per world entry, one
mirror_map row.

**Diagnostic sharpened for that gate:** the occupant line now carries
`parent=%u`. With `spawn_id=-1` the parent is what says which world-creation
path minted the squatter — so if 18047 survives this guard, the next log says
immediately whether the guard was simply in the wrong place.

**Inherited exposure, not introduced here:** `xrr_should_hold_load` has no
deadline. If the host dies mid-save-load the peer holds on the load screen
indefinitely. The cross-level transition path has had exactly this property
since the hold was written; extending it to save loads does not change the
shape, and a timeout would be a behaviour change to an existing gate. Flagged,
not built.

**Named residual:** if a LOAD_LEVEL lease ever lands AFTER its own
`game_loaded`, it will be applied to the following entry and reproduce exactly
this collision. Not seen in 8 entries, and not guarded structurally — a
sequence-stamp would be speculative machinery against an ordering with no
evidence. The detector is loud and specific: a burst of
`reserved, NO entity (lease pool?)` during a gear restore.

**Noted, deliberately not done — run-length encoding the lease.** It goes out as
2048 × `u16` (4098 B with the count), the inherited `ID_LEASE_GRANT` shape. The
ids are *usually* one long ascending run: `tfGetID(invalid, lo, hi)` picks a
block by free-TIME (`SID_Block::operator<`, id_generator.h:35 — not by count),
pops from a list the constructor built ascending then reversed, and drains a
block fully before moving on; virgin blocks all share `tStartTime`, and blocks
are contiguous in id space. A lease is minted above the frontier, so virgin is
the common case (entry 1: 26093, 26094, 26095 …). Blocks with holes scramble it
(entry 4: 52737, 52742, 52744, 52745, 52746, 52756 …), so `(start, count)` pairs
would need a fallback not to be *worse* there. Skipped because the bytes are not
new — the same payload previously rode `ID_LEASE_GRANT` — and it is once per
world entry per peer on a message already carrying a 1952-item bundle. Revisit
only if LOAD_LEVEL size becomes a measured constraint.

**Also fixed:** the census segment label. `reset_mint_stats("bootstrap
segment")` dumps the segment that just *ended*, which from entry 2 onward is
`[previous entry's session] + [this entry's bootstrap]` — one census over two
different things, and the reason the pre-grant mints first read as bootstrap
allocation. The session segment is now closed at world unload.

### What to watch in the gate

- A mirror NPC's **corpse** no longer has a locally-minted bolt. The host's NPC
  still has its own, so `xrr_reconcile_container` pass 3 should spawn it under
  the host's ID — which is the desired outcome (one identity, not two). Verify
  by looting a mirror corpse and confirming the bolt appears with no
  `taken locally` / pass-2 fuzzy-match line.
- Confirm nothing regressed for the peer's **own** actor bolt (throw a few).

---

## Side check — does the fake missile reach PeerDb? (asked 2026-07-27)

**No, by construction — two independent gates. The logs neither contradict nor
prove it, and it is worth knowing why.**

- `spawn_fake_missile` parents the fake to the **missile**, not the actor
  (`Missile.cpp:203`, `parent_id = ID()`). A `CMissile` is not a
  `CInventoryOwner`, so nothing Takes it → `CActor::OnItemTake` never fires →
  `xrr_on_actor_item_take` never runs → **no `INV_ITEM_OP` ADD**.
- `send_inventory_snapshot` iterates `actor->inventory().m_all`
  (`xrr_player_sync.cpp:1128`), which only holds Taken items → **not in
  `PLAYER_INVENTORY`** either. Those two are PeerDb's only write paths.

**Why the logs can't settle it:** `INV_ITEM_OP` has *no logging at all* (silence
means nothing — trap (a)), and every PeerDb size reading this session was taken
either right after a restore or right after the sidecar was re-read from disk,
never after a throw inside the same entry. The host also never saved, so no
sidecar was written (newest is 02:52). Consistent-but-not-conclusive: all three
restores were lossless (`given 1952 / store 1952`, `640/640`, `470/470`).

**The 30-second test that would prove it:** throw ~5 cartridges, then host **F5**,
then reload. `store_inventory items=N` and the `N-item bundle` line must match
the pre-throw restore count.

Related, checked and clean: the host spawns one `bolt_bullet` world entity per
peer throw (10 this session, `handle_player_grenade_throw` →
`a->spawn_item`) — **not** a leak, because `peer_activate_throw` calls
`set_destroy_time(m_dwDestroyTimeMax)` (`Missile.cpp:896`), so it self-destructs
like vanilla. `wpn_fake_missile` never appears in the host log at all; the 6 on
the peer are GL ammo from its own world load, unrelated to bolts.

## Secondary finding — WITHDRAWN 2026-07-27, it does not exist

I claimed the host mints a bolt into each peer's avatar (and that this explained
`kulya`'s 10 bolts in the sidecar). **Wrong — the avatar is actor-backed, not
stalker-backed.** `CXrrPeerAvatar : CActorMP : CActor`
(`player/xrr_peer_avatar.h:25`, `actor_mp_client.h:8-10`) with no
`spawn_supplies` override, so it takes `CActor::spawn_supplies()` — the empty
body at `Actor.cpp:2738`. It never reaches the bolt line, on either machine.
The 10 bolts are ordinary looting (user, 2026-07-27).

**Consequence: the guard's `xrr_is_player_dummy(...)` conjunct was dead code**
— an avatar dummy is a `CXrrPeerAvatar`, so the predicate could never be true
at this call site. **Removed 2026-07-27** (user), after the gate. The term was
unreachable, so this cannot change behaviour; it still needs a compile.

It also sharpens the evidence table above: session `xray_riabk.log` had 29
stalker-class mirrors of which **one was `xrr_avatar`**, so 28 CAI_Stalker
mirrors ↔ 28 `bolt` mints — exact, not the census-boundary artefact I attributed
it to. `xray_riabk.bkp` is then 50 expected vs 51 measured, i.e. off by one in
the *other* direction; unexplained and not worth chasing at this ratio.

---

## Working constraints (unchanged)

- The user triggers all in-game tests. Do not run the game.
- Build with `.\build.ps1 -SkipGamedata -SkipSteamDeploy` (script-only:
  `-SkipBuild`). Never commit before the user has tested and said so.
- Read BOTH logs before reasoning from code — host
  `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`, peer
  `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`. The host log only
  flushes on a clean exit; ask the user to quit before analysing.
- **Log-reading traps** (each cost time in the Stage 5 session, and one of them
  cost this one too): (a) several handlers log ONLY on failure, so *silence
  means success*; (b) raw string counts over a multi-peer file or a truncated
  census answer a different question than the one asked; (c) **a diagnostic's
  `(%s)` field is whatever the caller passed — read the `Msg` call before
  reading the line.** Parse, don't grep.

## Related

`docs/plans/xrr_track_b_possession.md` §Stage 5 (as-built + gate) and §5
(measured Wave 1 residuals). Memory: `project_shared_id_space`,
`engine_deferred_state_seams`, `engine_vffreeid_unchecked`.
