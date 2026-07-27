# Handoff — who mints the peer's bolts?

Status: **ANSWERED. Fix applied and GATE-PASSED 2026-07-27 (see §Gate result). Uncommitted.**
Branch: `refactor/shared-id-space-wave-0` (NEVER push — design private).
Opened 2026-07-27 (end of the Stage 5 session); answered 2026-07-27.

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

This is the §4.1 leak class: the host re-entered a world whose generator never
knew about the leases it granted in the previous entry, and re-minted into the
range the peer had drawn from. Same mechanism the bolts rode, different
squatters. Entries 3 and 4 loaded *different* saves — no overlap, zero
fallbacks. So Wave 3/4's criterion is now **"host-save-load lease forgetting +
1 quest item"**, not "bolts".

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
