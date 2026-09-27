# Nearest-player actor gates in `xr_logic` switch conditions

**Status:** superseded by `xrr_host_authoritative_restrictors.md` (host drives
restrictor sections; the §2 predicate table is reused there). Written 2026-07-28.
**Branch context:** observed on `refactor/shared-id-space-refactor` during the
2026-07-27 3-machine session (host + 2 peers).

---

## 1. Origin

Triage of the 2026-07-27 multi-peer logs found `zat_b18_reset_memory` flipping at
**~430 transitions/s on every machine simultaneously** (~32,500 events per machine
over the session), sustained, and landing while a talk window was open — which
rebuilds the dialog question list on every edge
(`CActor::OnDisableInfo` → `TalkMenu->NeedUpdateQuestions()`,
`src/xrGame/actor_communication.cpp:86`) and makes dialogs unusable.

The name-by-name `BlockInfoPortion` remedy is whack-a-mole. A corpus sweep found
the structural reason.

### The vanilla mechanism

`zat_b18_noah.ltx` **gives** the info from four sections via
`on_actor_dist_ge_nvis = 100`, and `zat_b18_noah_door.ltx` **clears** it via
`on_info = {+zat_b18_reset_memory} %… -zat_b18_reset_memory …%`. A player parked
in the band where Noah is online (his logic ticks) but ≥100 m away (the rule is
permanently true) makes it flip every frame. **This oscillator exists in
single-player and is harmless there** — nothing observes the edges.

### Why co-op turns it pathological

`on_actor_*` conditions resolve against **`db.actor` — a singleton**. Each machine
therefore evaluates against *its own* actor and gets a *different* answer, so the
derived info must be synced to be correct. That sync is what puts a per-frame
vanilla oscillator on a reliable network channel, multiplied by peer count.

This is the same root cause `docs/plans/multithreading/104_actor_anchor_inventory.md`
records as **"xr_logic on_actor_dist_le/ge scheme dormancy (MAJOR)"** (class B,
actor-singleton), seen from the other side: doc-104 saw *host blind to peers*;
this saw *peers syncing derived state back*. The peer→host info sync is the
**de-facto workaround** for the singleton, which is exactly what the comment at
`src/xrGame/xrRazom/net/xrr_net_manager_send.cpp:923` describes when it refuses to
drop peer condlist infos wholesale.

---

## 2. The model change

> Replace "the actor" with "the nearest player" in the eight `on_actor_*` switch
> conditions of `xr_logic.try_switch_to_another_section`.

All eight predicates are **exact negation pairs**, so they collapse to a single
substitution with correct polarity for free — no per-name judgement:

| predicate | intended co-op meaning | reduces to |
| --- | --- | --- |
| `on_actor_dist_le`, `on_actor_dist_le_nvis` | ANY player within N | `min_dist <= N` |
| `on_actor_dist_ge`, `on_actor_dist_ge_nvis` | ALL players beyond N | `min_dist > N` |
| `on_actor_in_zone`, `on_actor_inside` | ANY player inside | `players_inside > 0` |
| `on_actor_not_in_zone`, `on_actor_outside` | NO player inside | `players_inside == 0` |

**Every machine already knows every player's position** (§3.2), so every machine
derives the *same* answer. The info stops being machine-dependent and therefore
**stops needing to be synced at all**.

### Why not "derive host-side and sync the result"

Considered and rejected:

- Those sections run **non-info effects too** — `=play_sound`,
  `=set_visual_memory_enabled`, state switches. Host-side derivation means a peer
  standing next to the NPC never triggers them locally.
- Adds a round trip to every peer-triggered scheme switch.
- Keeps the names on the sync surface instead of removing them.
- Leaves doc-104's dullness bug unfixed.

---

## 3. Validated before writing

Everything below was checked against the code in this repo / the unpacked base
corpus. Items **not** verified are in §6.

### 3.1 `xr_logic.script` is not overridden

Checked repo-root `gamedata/scripts/`, `xrRazom/gamedata/scripts/`,
`3rd party mods/*/gamedata/scripts/`, and the live install's loose `gamedata/`.
**No override.** The base `db/configs/*.db0` copy is what runs, so
`C:\tmp\anomaly_unpacked\scripts\scripts\xr_logic.script` is authoritative.
No existing `xrr_patch_*.script` patches `try_switch_to_another_section`.

### 3.2 Every machine sees the complete player set — LOAD-BEARING

`register_player_dummy` is called on **both** sides: host at
`src/xrGame/xrRazom/player/xrr_peer_proxy.cpp:514`, peer via the mirror-spawn
drain at `src/xrGame/xrRazom/net/xrr_net_manager.cpp:837`.

Per `src/xrGame/xrRazom/net/xrr_net_script.cpp:249`:

> *"On a peer the host's dummy is registered with the host_id==0 sentinel; guests
> always carry a nonzero proxy id, and on the host's own screen no entry is the
> host (it lists guests only)."*

So `player_dummy_host_ids()` yields **guests** on the host and **host + other
guests** on a peer. Combined with local `db.actor`, both give the full set.
`alive_proxies()`' "host-side ids" comment refers to the id *space*, not to it
being host-only.

**This is the claim the whole plan rests on.** If it were false, the fallback is
host-side derivation (§2, rejected branch).

### 3.3 The primitive already exists

`xrRazom/gamedata/scripts/xrr_patch_meet.script` already provides:

- `nearest_player_dist_sqr(pos)` — module-level, already reused by
  `xrr_patch_anomalies`, `xrr_patch_quests:1348,1386`
- `nearest_player(pos)` — file-local
- `any_player_seen_or_near(npc, dist_sqr)` — file-local; **already the exact
  replacement** for `see_actor(npc) and distance_between(actor,npc) <= v1`

`XrrPlayers():NearestPlayerInRangeXZ` (C++) exists but is documented host-side
(warfare auto-capture); the Lua helper is the machine-agnostic one to build on.

**This is the fifth application of an established pattern, not a new mechanism.**
doc-104's verdict — *"established min-distance patterns cover it either way"* —
already anticipated this.

### 3.4 Helper semantics

- `see_actor(npc)` = `npc:alive() and npc:see(db.actor)` (`xr_logic.script:533`).
  Used by exactly two conditions: `on_actor_dist_le`, `on_actor_dist_ge`.
- `utils_obj.npc_in_zone(npc, zone)` = `zone:inside(npc:position())`
  (`utils_obj.script:663`) — a direct geometric test, trivially per-player.
- `db.actor_inside_zones` is a **name→zone table populated only for the local
  actor**: `bind_restrictor.script:124/130` filter on `obj:id() == AC_ID`.

---

## 4. Scope

### 4.1 In scope — the 8 switch conditions

Corpus sweep of base Anomaly (1,161 declared info portions, 3,047 referenced):

| family | count | verdict |
| --- | ---: | --- |
| written by dialog/task XML | 1,100 | must sync (unchanged) |
| **PURE-LTX** (ltx-condlist writers only) | 964 | ↓ |
| ├ P1 machine-independent inputs | 843 | already re-derivable; syncing is redundant |
| ├ **P2 actor-gated** | 97–121 | **this plan** |
| └ P3 `{~N}` random writers | 21 | separate fix (host-authoritative roll) |

P2 by gate (same-line attribution):

| gate | names | kind |
| --- | ---: | --- |
| `on_actor_inside` | 48 | geometry |
| `on_actor_in_zone` | 19 | geometry |
| `on_actor_not_in_zone` | 11 | geometry |
| `on_actor_dist_ge_nvis` | 8 | geometry |
| `on_actor_outside` | 8 | geometry |
| `on_actor_dist_le_nvis` | 6 | geometry |
| **geometry subtotal** | **95** | → machine-independent, **stop syncing** |
| `on_actor_dist_le` | 2 | needs `see_actor()` |
| `on_actor_dist_ge` | 0 | — |

The 97 vs 121 spread is same-line vs section-level attribution (section-level
over-counts effects merely sharing a section with an actor condition). The split
ratio is unaffected.

### 4.2 Explicitly OUT of scope

- **`xr_conditions` condlist conditions.** `pick_section_from_condlist(actor, npc, …)`
  passes the same singleton into condlist predicates; **83 of 298** `xr_conditions`
  functions reference `db.actor` / the actor param (e.g. `actor_inside_zone`,
  `xr_conditions.script:793`). That is a larger, separate slice and is **not**
  required for the P2 goal — P2 names are gated by *switch* conditions.
  **This slice owns quest give-in counters (noted 2026-07-28).**
  `xrr_patch_quests.script:1082-1099` already wraps `actor_has_item`,
  `actor_has_item_amount` and `actor_has_item_count` for a team view, plus
  `PASS_FUNCTORS` — three of the 298, patched by name, i.e. the same
  whack-a-mole this plan replaces for switch conditions. It was considered for
  the shared-id wave and correctly excluded: shared ids do nothing for an
  actor-singleton read. (The *item-movement* half of quest give-in **is** id
  work — `reanchor_task_item`, `xrr_patch_quests.script:224`, exists only
  because transfers respawn items under new ids, and dies with Wave 6's
  re-parent verb. Two halves, two subsystems.)
- **P3 `{~N}` randomness** (21 names, 2 files) — separate fix.
- **The per-tick info coalescer** — complementary, see §8.
- **GAMMA overlays** — corpus numbers are base Anomaly only.

---

## 5. Work breakdown

### Stage 1 — patch the 8 switch conditions (70 names)

Monkey-patch `xr_logic.try_switch_to_another_section` from a new
`xrr_patch_logic_gates.script`, substituting:

- `distance_between(actor, npc)` → nearest-player distance (4 conditions)
- `utils_obj.npc_in_zone(actor, npc)` → any-player-in-zone (2 conditions)
- `see_actor(npc)` → `any_player_seen_or_near`-style any-player visibility
  (2 conditions, host-only — see §6.2)

Guard on session-active so solo is byte-for-byte vanilla. Hoist the player list
once per call, not once per condition — this function runs for every scheme object
every tick.

### Stage 2 — per-player zone membership (30 names)

`on_actor_in_zone` / `on_actor_not_in_zone` read `db.actor_inside_zones`, which is
local-actor-only.

**Design decision: add a parallel table, do not change the existing one.**
`db.actor_inside_zones` is read by at least 8 other scripts (`actor_status`,
`gameplay_disguise`, `sr_psy_antenna`, `surge_manager`, `xr_conditions`,
`xrs_debug_tools`). Changing its value type would break them. Instead maintain
`_G.xrr_players_inside_zones[zone_name] = count`, written from a patched
`restrictor_binder:on_enter/on_exit` that also accepts player-dummy ids
(`IsPlayerDummy`, local-id form), and read only by the patched switch conditions.
Vanilla behaviour for every other reader is untouched.

### Stage 3 — retire the sync for the 95 geometry names

Only after Stages 1–2 are verified in-game. Mechanism TBD — a provenance filter is
preferable to a generated name list, since a static table breaks on GAMMA's
overlays. `xrr_suppress_condlist_info_sync` is the existing seam to generalize.

**Do not start Stage 3 before Stages 1–2 are log-verified.** Retiring the sync
while derivation is still divergent would silently lose world state.

---

## 6. Risks and open questions

1. **Threshold flicker.** Peer positions are interpolated/extrapolated per machine,
   so two machines can disagree for a frame near a boundary. Once the sync is
   retired (Stage 3) each machine self-corrects, and the coalescer makes a
   within-tick flip free — but **hysteresis on thresholds may be needed**. Unmeasured.
2. **`npc:see(mirror)` on a peer — UNVERIFIED.** `CAI_Stalker::shedule_Update` runs
   `Exec_Visibility()` and `memory().update()` at `ai_stalker.cpp:1377–1396`, i.e.
   *before* the mirror early-return at `:1402`, so mirrors appear to run vision. Not
   confirmed empirically. Affects only the 2 `on_actor_dist_le` names; if it fails,
   keep those host-derived and synced.
3. **Do mirrors/avatars fire `callback.zone_enter`? — UNVERIFIED.** Stage 2 assumes
   restrictor shapes emit enter/exit callbacks for network-driven player avatars.
   If they don't, Stage 2 needs polling instead of callbacks.
4. **Perf.** `try_switch_to_another_section` is hot. Player count is 2–4 so the loop
   is cheap, but this is a Lua monkey-patch on a per-tick-per-object function.
   Measure with `rs_stats` before/after.
5. **Semantics change is intentional and player-visible.** Noah's grudge would reset
   only when *every* player is ≥100 m and unseen. That is the desirable reading, but
   it *is* a behaviour change from today's per-machine derivation.
6. **Corpus numbers are regex-derived** from base Anomaly and approximate. They size
   the work; they are not a substitute for reading each site.

---

## 7. Test plan

- **Solo regression first.** Session-inactive must be byte-for-byte vanilla.
- **Noah / `zat_b18`** — the known case. Two players in Zaton: one beside Noah, one
  >100 m away. Expect the grudge **not** to reset; expect
  `INFO-PORTION OSCILLATION: zat_b18_reset_memory` to disappear from all logs.
- **Dullness counter-check (doc-104)** — peer alone approaches an NPC whose scheme is
  `on_actor_dist_le`-gated; the scheme should now wake with no host nearby.
- **Zone gates** — peer alone enters an `on_actor_in_zone` restrictor; verify the
  section switches on all machines.
- **`rs_stats`** NPC-think ms before/after.
- Re-run the log sweep and confirm the P2 names stop appearing as `send`/`recv`.

---

## 8. Relationship to the per-tick coalescer

Independent and complementary; **do the coalescer first** (smaller, guards every
family including dialog/task, unblocks the current session).

Measured on the 2026-07-27 logs, `zat_b18_reset_memory` local sends are **57–84%
same-tick `+`/`-` pairs** that net to zero, while `jup_b41_*_door_open` and
`jup_b16_sr_*` are **0%** — so coalescing annihilates the oscillator and is
invisible to every legitimate sync in the log.

This plan removes the *cause*; the coalescer bounds the *blast radius* of any
oscillator that remains, including in families this plan does not touch.
