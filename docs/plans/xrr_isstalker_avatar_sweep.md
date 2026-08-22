# IsStalker avatar sweep — findings

Audit date: 2026-08-15. Artifact: https://claude.ai/code/artifact/c7ee1cf0-0a5a-40e9-94b0-1db828aa943e

Implementation landed 2026-08-15 (uncommitted, not yet tested in-game) — see §Implementation at the end.

## Question

Vanilla `_g.script:2838` `IsStalker(o,c)` tests a hardcoded clsid list
(`script_stalker`, `script_actor`, `stalker`, `actor`). `clsid.xrr_avatar` is not in
it, so `IsStalker(<peer avatar>)` is false everywhere. The decision NOT to patch
`_G.IsStalker` globally is settled — this sweep is the evidence for it, and the
per-site classification it produces.

## Scope

| Layer | Path | Sites |
| --- | --- | --- |
| base Anomaly | `D:\Playground\anomaly_unpacked\scripts` | 141 |
| repo-root companion gamedata | `gamedata/scripts` (→ `00_modded_exes_gamedata.db0`) | 6 |
| xrRazom own | `xrRazom/gamedata/scripts` | 9 real calls (+13 comment lines) |
| GAMMA live | `D:\GAMMA\mods\*\gamedata\scripts` | 170 |
| 3rd party mods | `3rd party mods/` | 0 |

`xrRazom/deps/` excluded — reference-only, never deployed.

**GAMMA needed resolving first.** A raw grep finds 410 sites in 176 files, but most
are dead: several mods ship a copy of the same script and MO2 priority means only one
runs. Resolving every filename collision against the selected profile (`G.A.M.M.A`,
607 active — *not* the 309-mod `GAMMA Custom`) leaves **84 files / 192 live sites**.
The other ~92 files never execute.

Coverage was reconciled against an independently generated inventory: every real call
site in all four layers is classified.

## Ground truth

**One registration, two class identities.** `object_factory_register.cpp:260`:

```cpp
ADD(CXrrPeerAvatar, CSE_ALifeCreatureActor, CLSID_XRR_PEER_AVATAR, "xrr_avatar")
```

That single entry backs the client class *and* the server class, so `se_obj:clsid()`
returns `clsid.xrr_avatar` exactly as `obj:clsid()` does. The blind spot therefore
covers the ~50 server-side `IsStalker(nil, se_obj:clsid())` alife sweeps, not just
client-object checks. This roughly doubles the affected surface and was the single
most load-bearing fact in the audit.

**Two structural facts do most of the classifying:**

- The avatar's `script_binding` resolves to an empty function (`xrr_core.bind_avatar`),
  so it has **no Lua binder** — it never enters `db.OnlineStalkers` or `db.storage`
  naturally. A large family of sites is unreachable outright.
- Its CSE **is** in the alife registry on host and peer alike — `flCanSave=FALSE`
  excludes it from *saves*, not from the live registry — so every
  `for i=1,65534 do sim:object(i)` sweep enumerates it.

**Host/peer asymmetry.** On a peer, only the *other players* are avatars; mirrored host
NPCs keep their real section and clsid, so `IsStalker` answers correctly for them. Mirror
AI is severed in C++, so all AI-side streams are host-only — which is why nearly every
confirmed gap is host-side.

**Where an avatar can appear** (22 streams mapped; abridged):

| Stream | Avatar present |
| --- | --- |
| `db.OnlineStalkers`, `db.storage` (natural) | no — no binder |
| `db.storage` (xrRazom heli-poll stub), `db.heli_enemies` | host only, `.object` only |
| `alife():object(id)` / `iterate_objects` / `server_objects_registry` | yes, both machines |
| `level.object_by_id`, `level.iterate_nearest`, `gameobjects_registry` | yes, both machines |
| `on_death` / `on_hit` `who`, AI `best_enemy`/`best_danger`, sound callback | host only |
| zone enter/exit `obj`, anomaly activation `obj` | yes |
| `db.actor` / `AC_ID` | no |
| `level.iterate_online_objects` | does not exist in this engine |

## Results

326 classifications over 325 distinct sites. 39 candidate gaps went through three
adversarial lenses (reachability / collateral damage / already-solved); a claim survived
only if fewer than two lenses refuted it.

| Category | Count |
| --- | --- |
| (a) confirmed gap — avatar should count as a stalker | 17 |
| (b) must keep excluding | 75 |
| (c) unreachable | 212 |
| claimed (a), refuted | 21 |

### (a) Confirmed gaps

| Layer | Site | Function | Symptom | Conf |
| --- | --- | --- | --- | --- |
| base | `xr_motivator.script:394` | `motivator_binder:death_callback` | **Root of the largest chain.** Sole dispatcher of `npc_on_death_callback`; refuses to fire for an avatar killer, so every downstream consumer is dark | high |
| base | `game_relations.script:499` | `online_npc_on_death` | Peer kills never move faction relations; second lock on the same door as `xr_motivator:394` | med |
| base | `dynamic_news_manager.script:560` | `monster_on_death_callback` | Peer mutant kills produce no radio gossip | high |
| base | `dynamic_news_manager.script:1619` | `RadioInHeli` | News prints literal `"not a monster"` where the enemy description belongs | med |
| base | `pda.script:474` | `calculate_rankings` | Teammates never appear on the PDA ranking board, on any machine | med |
| base | `xr_danger.script:103` | `npc_on_hear_callback` | NPCs may not take the scripted danger reaction to a peer's gunfire | **low — unproven** |
| base | `xr_camper.script:273` | `action_patrol:process_danger` | Camper NPCs track a peer's recorded shot position, not current position | **low** |
| base | `mob_camp.script:204` | `mob_camp:select_state` | Camping mutants ignore peer fire from beyond perception range | **low** |
| xrRazom | `xrr_patch_pda.script:486` | `on_ranking_request` | Peer's "your place" understated by one per teammate ranked above | med |
| gamma | `ish_kill_tracker.script:421`, `:153` | `new_kill`, `safename` | Milspec PDA logs every peer kill as killer "The Zone" | high |
| gamma | `factionID_hud_mcm.script:419` | `actor_on_update` | Aiming at a teammate shows no faction-ID card | high |
| gamma | `ui_paw_reticle.script:105` | `IsValidTagTarget` | Aiming at a teammate shows no identification reticle or name | high |
| gamma | `tasks_placeable_waypoints.script:876` | `valid_waypoint_target` | Pinning a teammate silently no-ops | med |
| gamma | `visual_memory_manager.script:117` | `get_visible_value` | Peers are measurably harder to re-detect than the host in the same cover | med |
| gamma | `dynamic_news_manager.script:560` | `monster_on_death_callback` | GAMMA override, same as the base site | high |
| gamma | `pda.script:479` | `calculate_rankings` | GAMMA override, same as the base site | med |

### (b) Must keep excluding — why

75 sites. The representative reasons, which are the real argument against a global patch:

- **`xr_corpse_detection.script:333`** — the canonical case. Including avatars enqueues a
  dead player into `self.a.memory`; the action that follows ends in
  `corpse:transfer_item(item, npc)` — an NPC stripping a downed player's whole inventory.
- **`bind_monster.script:196`, `bind_heli.script:254`, `bind_physic_object.script:154/166`** —
  the peer's counter is already credited authoritatively from C++
  (`xrr_rpc_npc_hit.cpp`, `patch_heli_kill_attribution`). Including the avatar would be a
  second, divergent credit.
- **`xr_motivator.script:366`** — inert even in vanilla (loads `s_kill_count`, clamps, saves
  the same value back), and `save_var` on an avatar writes into the transient heli-poll
  `db.storage` stub that is deleted on disconnect.
- **`ui_inventory.script`** (10 sites) — NPC-only inventory affordances.

### Refuted claims (21) — what would have been wasted work

- Most were **downstream duplicates** blocked by the same upstream gate
  (`xr_motivator:394`), not independent sites.
- **`dynamic_news_manager.script:869`** — symptom was backwards. The scan excludes id 0, so
  vanilla never gossips about *any* player; including the avatar would ADD chatter that
  single-player never produces.
- **`visual_memory_manager.script:64`** — dead code behind a hardcoded
  `local npcxnpc_flash = false`.
- **`xrs_facer.script:114`** (and the repo-root copy) — `IsStalker` is not the binding
  constraint. `check_enemy` is clsid/`AC_ID`-based and refuses an avatar regardless.
- Two claims **refuted themselves** — the classifier's own recommendation was "no action
  required" (`bind_anomaly_field:513`, already covered by
  `patch_anomaly_before_activate_proxy_bypass`).

## Byproduct finding — not an IsStalker issue

Two GAMMA claims (`gameplay_peace_zone:44`, `grok_sin_allied_to_mutants:25`) were refuted
because **`on_enemy_eval` never dispatches for an avatar at all**. Its only dispatch point
is `SendScriptCallback("on_enemy_eval", …)` inside `xr_combat_ignore.is_enemy`
(`xr_combat_ignore.script:85`) — and our own `patch_combat_ignore_proxy_bypass`
(`xrr_patch_common.script:224-235`) short-circuits with its own result *before* the original
body runs whenever the enemy is a player dummy.

Every mod hooking `on_enemy_eval` is therefore inert for peers: Duty truce zones,
Sin/mutant alliance, companion protection. This is a **general gap** in our own patch
affecting a whole class of mods, and no amount of `IsStalker` work would have surfaced it.

## Verdict

**The settled decision holds.** 75 sites need the avatar excluded, several as load-bearing
safeguards rather than no-ops. Per-site judgment was correct.

**But the gaps cluster far more tightly than 17 fixes suggests.** `xr_motivator:394`
dominates: it is the sole dispatcher of `npc_on_death_callback`, so faction relations, death
news, `death_time` on the corpse, and NPC reaction to bodies are all dark for peer kills.
Most refuted claims were refuted because they sat behind this one gate.

> **Trap to clear first.** `xrr_net_client.script:1088` (`xrr_on_host_npc_death`) is
> registered on `npc_on_death_callback` and sends `killed_stalkers`/`killed_monsters` via
> `SendStatIncrement`. It has never fired for a dummy killer. Opening the gate makes it fire,
> **double-counting** against the C++ `rpc_stat_increment` path. Guard it before landing the
> fix, or the first symptom is inflated kill counters.

**GAMMA findings are one class, not many mods.** Nearly every live GAMMA gap is the same
shape — a mod reads the crosshair target or a kill event, filters on `IsStalker`, drops
remote players. Per the CLAUDE.md triage rule this is a *general gap*; the reusable
primitive is target identification, and it wants one mechanism, not an `xrr_patch_*` per mod.

### Suggested order

1. Guard the `xrr_net_client` double-count, then open `xr_motivator:394` —
   `game_relations:499` comes with it.
2. Fix the `on_enemy_eval` suppression in `patch_combat_ignore_proxy_bypass` — class-wide
   mod-compat gap.
3. The two PDA-ranking sites — a real correctness bug in our own `xrr_patch_pda`, whose
   in-file comment at `:479-481` asserts the opposite of what the code does.
4. Design one target-identification mechanism; let the GAMMA HUD/tracker mods reuse it.
5. **Leave the three low-confidence AI sites alone** (`xr_danger:103`, `xr_camper:273`,
   `mob_camp:204`) until a tester reports the behaviour — unproven by the audit's own
   admission.

### Checked and cleared (no action)

- The uncommitted `patch_character_community_avatar` returns the raw
  `obj:character_community()`, which matches how vanilla `character_community` treats the
  real actor (`_g.script:2429-2432` returns `actor_<faction>` unstripped).
- The uncommitted `xrr_patch_meet` `player_faction()` `actor_` strip mirrors vanilla
  `xr_meet.script:592` (`character_community(db.actor):sub(7)`), and its conditional prefix
  test is safer than vanilla's blind `:sub(7)`, which would mangle a plain seeded community.
- `IsStalker` is the only `Is*` helper in `_g.script` referencing actor clsids. The six
  sibling hardcoded `clsid.actor` checks in base scripts are genuine actor-identity tests
  (e.g. `utils_obj.is_actor`) where excluding the avatar is correct.

## Implementation (2026-08-15, uncommitted)

All Lua except one comment fix in `xrr_rpc_npc_hit.cpp` — **no rebuild required**,
`build.ps1 -SkipBuild` deploys everything. Every wrapper engages only when the
target/killer is an avatar (`IsPlayerDummy`), so solo and non-avatar paths call the
originals untouched.

**The mechanism.** `call_with_proxy_isstalker` (the existing scoped IsStalker swap in
`xrr_patch_common`) is now exported as `_G.XrrAvatarAwareCall` — the one
target-identification primitive every per-site wrapper reuses. No global `IsStalker` flip,
per the audit's 75 keep-excluding sites.

**Fixed, in the audit's suggested order:**

1. **Double-count trap cleared first**: `xrr_on_host_npc_death` (xrr_net_client) +
   its registration (xrr_callbacks) + `_G` export **deleted** — its only reachable branch
   (dummy killer) duplicated the authoritative C++ attribution in `xrr_rpc_npc_hit.cpp`,
   including sub-key rank/rep deltas that C++ deliberately does not send. Dead code until
   the gate below opened; would have double-counted after.
2. **Death gate opened** — `patch_motivator_death_dispatch` (xrr_patch_common) re-dispatches
   `npc_on_death_callback` + sets `death_time`/`death_by_id` after the original
   `motivator_binder:death_callback` when the killer is an avatar. Listeners see the same
   shape as a monster killer (a `who` failing `IsStalker`), which they already handle.
3. **`game_relations.online_npc_on_death`** — avatar-aware wrapper, re-registered (it is
   registered by function value before our on_game_start). Its `db.storage[killer_id].object`
   read resolves via the heli-poll stub.
4. **`on_enemy_eval` restored** — the `is_enemy` dummy bypass now dispatches the callback
   avatar-aware and honors `flags.override` before its direct relation check. Un-inerts
   truce zones / alliances / companion protection for peers (the audit's byproduct gap).
5. **PDA rankings** — REWORKED after the first in-game test: routing avatars through the
   vanilla CSE sweep (scoped swap / clsid test) crashed `on_ranking_request` at `se:alive()`
   — the avatar CSE does not serve the stalker luabind surface — killing the response and
   leaving the peer board empty. Now: vanilla `calculate_rankings` runs untouched, then
   `xrr_patch_pda` post-inserts each avatar into the visible slice by rank; entries, the
   place loop, and the host-side row renderers (`set_name/description/icon/hint`) all read
   avatars through their CLIENT object (`avatar_entry_obj` — avatars are always online on
   the host, and CActor exports the same `character_*` API `db.actor` uses). Rankings
   user-verified working after the rework; the temporary CSE-surface probe was removed
   once it produced the verdict below.
6. **Dynamic news** — `DynamicNewsManager:monster_on_death_callback` + `:RadioInHeli` class
   patches (registered as `self` → dispatch-time lookup; covers the GAMMA override by name).
7. **GAMMA target-ID class**, one patch file per mod, each no-ops when its mod is absent:
   `xrr_patch_kill_tracker.script` (ish_kill_tracker `new_kill` re-registered on both death
   callbacks + `safename`), `xrr_patch_faction_id.script` (see below — reworked),
   `xrr_patch_stealth.script` (`get_visible_value` — engine resolves the functor per call;
   gated on `stealth_mcm` so plain Anomaly's gap-free variant is untouched),
   `xrr_patch_paw.script` (reticle `IsValidTagTarget`/`GetTargetName` + waypoint
   `valid_waypoint_target`).

   *Faction-ID card: REMOVED 2026-08-16 (user's call — no demand, no complaints).*
   Three attempts failed to render, each eliminating a layer; postmortem for any
   future attempt:
   - Attempt 1 (scoped IsStalker swap around `actor_on_update`): probe showed every
     gate input passing except the community — avatars carry `actor_<faction>`
     **by design** (the live value tracks GAMMA's outfit disguise; an armor-less peer
     correctly reads `actor_stalker`), while the mod keys `HUD.factions` by plain
     names. A swap can't fix a table-key mismatch.
   - Attempt 2 (drive the mod's `display()` directly with the stripped community):
     zero-lenience exit cleared the card on single-frame pick-ray dropouts.
   - Attempt 3 (1s hold through dropouts): transition logs prove `display("stalker",
     name, rank)` executed with a valid key and HELD for 3+ seconds — user still saw
     nothing. `display()` does not visibly render when driven from outside the mod's
     own flow, mechanism unknown. One logged oddity worth noting: an exit fired with
     the crosshair still on the avatar's id (`cleared: to=30163`) — IsPlayerDummy
     transiently false for a live avatar id, unexplained.
   **Class lessons that stand regardless:** avatars carry `actor_*` communities, so
   mods keying tables by plain faction names drop them even after an IsStalker fix;
   and `npc_ident.script` does not exist in the GAMMA loadout, so PAW's reticle
   identification layer is inert there.

**Deliberately NOT fixed** (per audit: low confidence, unproven): `xr_danger:103`,
`xr_camper:273`, `mob_camp:204`. Revisit only on a tester report.

**Diag verdict (2026-08-16 run):**
`avatar cse diag: id=58394 se_clsid=207 clsid.xrr_avatar=207 alive_m=nil rank_m=nil name_m=nil`
— the audit's "one registration, two class identities" clsid ground truth HOLDS at runtime,
but the avatar CSE exposes **none** of the trader/creature luabind methods: `alive`,
`rank`, `character_name` all nil. Every Lua-side `se:` method call on an avatar CSE
crashes; C++ `smart_cast` access (xrr_relation_sync's SetRank mirror) is unaffected.
Rule going forward: **avatar state is read through the client object, never the CSE.**
(The clsid comparison itself — and therefore the scoped IsStalker swap — is sound; what a
swap-admitted CSE must never be handed to is vanilla code that then calls CSE methods on
it.) One residual mystery stays unexplained and moot: in the crashing run, the swap pass
inside `calculate_rankings` should have tripped its pcall log on the same reads and did
not; the reworked code no longer has that path.

**Verification gates (in-game, pending):**

- G1 (host): peer kills a stalker → faction-relation change + death news fire; PDA
  Statistics counter on the peer increments by exactly 1 (no double count).
- G2 (both): PDA ranking board shows teammates; peer's "your place" counts teammates
  ranked above.
- G3 (GAMMA): Milspec kill log names the peer (not "The Zone"); faction-ID card and PAW
  reticle/pin work on a teammate.
- G4 (GAMMA): NPC re-detects a hiding peer comparably to the host (stealth memory).
- G5 (regression): solo + host-without-peers behave identically to before (all wrappers
  gated on IsPlayerDummy).
