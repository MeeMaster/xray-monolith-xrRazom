# Mirror spawn from the CSE blob — retiring the hand-rolled baseline

Status: **design, rev 1, unreviewed**, nothing implemented. 2026-08-27.
Builds on [`xrr_mirror_register_before_online.md`](xrr_mirror_register_before_online.md):
once that split lands, this refactor replaces only the body of `register_mirror`
(§4.3's drain steps run at dispatch instead). Shipping inventory children in the
online message (#89) was considered and dropped there, §3.
Origin: the CSE-alignment assessment (how vanilla splits state between the server
entity and its online part) plus a byte-level measurement of real stalker
`Spawn_Write` blobs parsed out of current saves (§6). Everything below is code
reading and offline measurement; **nothing observed in-game**. §8 lists what to
verify first.

## 1. Problem

`ALIFE_ENTITY_ONLINE` ships a hand-built ~20-field message
([`rpc_alife_entity_online`](../../../src/xrGame/xrRazom/sync/xrr_alife_send.cpp:48)),
and the peer builds the mirror from **section defaults** —
[`spawn_item`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:147) mints a
fresh CSE, then hand-patches yaw, visual, character name, community, and
`flCanSave`. Every host-CSE field the message does not carry is defaulted on the
peer, and the divergences surface one at a time as bugs, each fixed by adding
field #N+1 or another corrective follow-up:

| Divergence | Fix that shipped |
| --- | --- |
| Fresh-online NPC unarmed on peer (spawn msg vs baseline race) | scheduled kind=npc snapshot + goodwill push riders ([`xrr_alife_send.cpp:452`](../../../src/xrGame/xrRazom/sync/xrr_alife_send.cpp:452)) |
| Faction swap invisible on peer (agent-rescue spy stayed enemy-tinted) | `community` field added + CSE pre-seed |
| Mirrors facing world-default until first AI bulk | `yaw` field + double-negation seeding ([`xrr_mirror_spawn.cpp:154`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:154)) |
| `TranslateName("")` clobbering a name-only assignment | write both `m_character_name_str` and `m_character_name` |
| Peer rolls a **random** specific character (empty `m_SpecificCharacter`) → rank / reputation / money silently diverge per peer | unfixed — invisible until something reads them |

This is the "yet another patch layered on a hand-rolled engine substitute" smell
(CLAUDE.md, architecture principle). The engine already has a complete,
versioned, both-sides-identical serialization of exactly this state — the spawn
packet vanilla itself sends at every online switch — and the world/container
channels already ship it (§3). NPCs are the last spawn baseline still
hand-rolled.

## 2. What vanilla does

The CSE/online split has a boundary contract this design reuses:

- **Online switch (CSE leads).** [`add_online`](../../../src/xrGame/alife_switch_manager.cpp:48)
  → `Process_spawn` sends `Spawn_Write(TRUE)` (= full `STATE_Write`, the same
  serialization as savegames — complete by contract) plus `UPDATE_Write`
  ([`xrServer_process_spawn.cpp:161`](../../../src/xrGame/xrServer_process_spawn.cpp:161)).
  The client parses that into a **temporary CSE** and `net_Spawn` consumes it
  ([`Level_network_spawn.cpp:22`](../../../src/xrGame/Level_network_spawn.cpp:22)):
  the online object is initialized entirely from CSE state.
- **While online (online part leads).** Every frame the client object
  `net_Export`s a thin ~40–70 B trailing update into the CSE
  ([`Level_network.cpp:229`](../../../src/xrGame/Level_network.cpp:229)). No
  animation, planner, or weapon state — that lives only online. Our
  `ALIFE_NPC_STATE_BULK` replaces this channel and is **not** touched here.
- Children (inventory) are never inside the blob — vanilla spawns them as
  separate entities with `ID_Parent` set. Our kind=npc `CONTAINER_SNAPSHOT`
  is already at that layer and is **not** touched here.

## 3. What xrRazom does today, and the precedent

Today's entry (runtime edge and the join bulk share the shape via
`OnlineBulkAccumulator`): id, section, position, yaw, gvid/lvid, alive,
weapon section + slot, visual, char name, body/mental/movement, flags,
planner_state, invulnerable, owner_netid, community, npc_flags. Peer side:
adopt id → `spawn_item` → hand-patch five fields → queue correctives.

The world seed already does what this design proposes, for every non-creature
class, with zero per-class code:
[`write_seed_entry`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:107)
ships the exact `CALifeObjectRegistry::save` pair (`u16 spawn_len` +
`Spawn_Write(TRUE)`, `u16 upd_len` + `UPDATE_Write`), and the peer apply
([`xrr_world_seed.cpp:628`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.cpp:628))
runs the vanilla clone-from-CSE path: section off the packet head,
`F_entity_Create` → `Spawn_Read` → `UPDATE_Read` → `PerformIDgen` →
`register_object`. Container item shipping uses the same serializer on a temp
CSE ([`xrr_container_sync.cpp:641`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:641)).
"The two sides agree by construction" ([`xrr_world_seed.h:19`](../../../src/xrGame/xrRazom/sync/xrr_world_seed.h:19))
is exactly the property the NPC baseline lacks.

## 4. Design

### 4.1 Wire shape

`ALIFE_ENTITY_ONLINE` keeps its slot; the payload becomes:

```
u32 host_id
-- envelope: live-online state that is NOT CSE state --
u64 owner_netid            (player-dummy entries only, else 0)
u8  planner_state          (254 = dummy marker, as today)
str weapon_section         (active item — online-inventory state)
u8  active_slot
u8  body_state, mental_state, movement_type
u8  flags                  (monster melee / bloodsucker visibility)
u8  invulnerable
u8  npc_flags              (talkable/trader capability bits, as today)
-- the engine pair, host CSE serialized after the §5 trim --
u16 spawn_len + Spawn_Write(TRUE) blob     (section, position, angle,
u16 upd_len   + UPDATE_Write blob           gvid/lvid, alive-via-health,
                                            visual, names, community, rank,
                                            reputation, money, killer/death,
                                            deadbody flags, story ids, …)
```

Dropped from the envelope because the blob now carries them: section, x/y/z,
yaw, gvid, lvid, alive, visual_name, character_name, community. The envelope
keeps only what the CSE genuinely does not know. Payload change on an existing
slot → **`XRR_PROTOCOL_VERSION` bump** (value read at the source, per
CLAUDE.md). Join bulk and runtime edge use the same entry builder, as today.

### 4.2 Host side — trim by writing empty values, never by cutting fields

The whole win is that both ends use the stock engine serializer, so the trim
must keep the byte stream parseable by unmodified `STATE_Read`: a dropped
string is written as `""` (still costs its NUL), a dropped vector as count 0.
**No filtered wire format, no parallel parser.** Mechanism: on the live CSE,
save the §5 fields, blank them, `Spawn_Write`, restore — main-tick
single-threaded, same shape as the container sync's temp-CSE bake. `s_flags`
gets `M_SPAWN_UPDATE` cleared the way `add_online` toggles it, and the writer
asserts the blob fits the `u16` length field.

### 4.3 Peer side — the seed apply path, then mirror bookkeeping

`PendingMirrorSpawn` stores the two blobs instead of the field bag. The drain
(precache gate, re-online short-circuit, and dummy pinning all unchanged —
[`xrr_mirror_spawn.cpp:100`](../../../src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:100))
replaces `spawn_item` + hand patches with the world-seed mechanism:
`xrr_adopt_host_id` probe → `F_entity_Create(section from packet head)` →
`Spawn_Read` → `UPDATE_Read` → `PerformIDgen` → `register_object` → bring
online. After `Spawn_Read`, four mirror-specific writes remain (down from the
open-ended patch list):

- `flCanSave = FALSE` — mirrors never persist into peer saves (as today);
- clear `M_SPAWN_OBJECT_LOCAL`-adjacent server flags as the seed apply does;
- the §5 peer-side neutralizations that cannot be host-side blanks (none known
  yet — placeholder in case review finds one);
- dummy entries: owner_netid registration + DISGUISE_MIRROR ownership of
  community, unchanged.

The yaw double-negation seeding **disappears**: `o_Angle`/`o_torso` arrive in
the blob already in the engine's own convention, because the host CSE trails
the live body every frame (§2). Same for the char-name double-write —
`STATE_Read` populates both fields the way `CInventoryOwner::load` expects.

### 4.4 Explicitly unchanged

`ALIFE_NPC_STATE_BULK` and the edge messages (live overlay), kind=npc
`CONTAINER_SNAPSHOT` (inventory children), `ensure_weapon` off the envelope's
weapon field, `NPC_FLAGS` edges, `ENTITY_OFFLINE`/`ENTITY_RELEASED`
lifecycle, corpse-pose streaming, and the re-online-in-place path for already
registered mirrors. This is a **baseline** refactor only.

## 5. Field disposition — what the host blanks before writing

Framing that makes the triage safe: today's mirrors already run with the
default value for every field except the five hand-patched ones, so per field
the question is "is the default a known divergence (keep — this is the
payload)" or "is it host-only machinery proven dead on peers for months
(blank — shipping it would be *new* risk)".

**Blanked (host-only, and blanking is protective):**

| Field | Why |
| --- | --- |
| `ini_string` | xr_logic / combat schemes run on the host only, and spawn ini is also where `[spawn]` supplies live — peer-side supply generation is exactly what the client spawn gate exists to refuse. Mirrors have shipped with an empty ini since day one. GAMMA bakes a 756 B scheme block into every NPC (§6) — this is the whole GAMMA size delta. |
| `client_data` | the online object's `net_Save` dump; vanilla itself clears it on the online switch (`try_switch_online` → `clear_client_data`). |
| PHSkeleton `flSavedData` (+ bones) | pose comes from the live stream. |
| `smart_terrain_id`, `flUseSmartTerrains` | correctness, not size: the peer's smart-terrain server objects update locally, and a mirror claiming membership invites peer-side smart logic to fight host authority. Write 0xFFFF / clear. |
| dynamic + space restrictors | peer runs no stalker planner; empty. |

**Kept (the payload — fields whose defaults caused §1):** the full trader
block (`specific_character`, `character_profile`, community, rank, reputation,
money, `character_name`, deadbody can_take/closed — the last two gate loot-UI
permission), visual + flags, team/squad/group, health, position/angle/graph/
node, `killer_id` + `game_death_time` (corpse identity; the peer-progress
death-anchor design reads exactly these), `story_id`/`spawn_story_id` (lean
keep — 4 B, makes `get_story_object` work for peer-local dialog/UI Lua; §7
gates the registry side).

**Indifferent (fixed format, harmless):** brain preference vectors (17 B),
`startup_animation` (`'$editor'`), the generic header.

## 6. Measured sizes

Method: two current host saves decompressed (LZO1X) and every object record
field-parsed with a strict must-consume-exactly check against the
`CSE_ALifeHumanStalker` STATE chain (order: **Trader → ALifeObject → Visual →
Creature → Monster → HumanBrain → PHSkeleton** —
[`xrServer_Objects_ALife_Monsters.h:474`](../../../src/xrServerEntities/xrServer_Objects_ALife_Monsters.h:474):
trader is `inherited1`). Save records are the identical `Spawn_Write(TRUE)`
serialization this design ships.

| | Vanilla Anomaly (n=94) | GAMMA (n=667) |
| --- | --- | --- |
| Full `Spawn_Write` blob | median 649 B (626–976) | median 1153 B (552–1707) |
| — STATE part | ~332 B | ~1054 B (ini_string 756 B) |
| — client_data | ~207 B | usually 0 |
| `UPDATE_Write` blob | 67 B (55–95) | 67 B (55–113) |
| Inventory children (separate records, unchanged by this design) | median ~425 B, mean 1.7 KB | median ~562 B, mean 2.4 KB, max 138 KB (trader stock) |

After the §5 trim both flavors converge on **≈ 330–360 B per NPC** (GAMMA's
excess was entirely `ini_string`). Against today's ~120 B envelope that is
~3× per entry on the reliable channel: 30–50 online NPCs ≈ 15–20 KB at join,
~1.2 KB per later online edge. Non-issue. Format-version coupling is already
enforced twice over: the HELLO config fingerprint guarantees identical
configs, and the blob itself carries `SPAWN_VERSION` + script version in its
generic header, so a mismatched peer fails loudly in `Spawn_Read`, not
silently.

## 7. Costs and open questions

1. **Story registry double-registration.** Collision should be impossible —
   peer creatures exist only as mirrors (the client spawn gate suppresses the
   peer's own NPC population) — but verify the registry *replaces or asserts*
   on a duplicate before keeping `story_id`. If it asserts, blank the field
   and note the loss (peer-local `get_story_object` misses NPCs).
2. **`se_stalker.on_register` side effects.** The stalker server class is a
   Lua script object; `register_object` on the peer runs its `on_register`.
   The empirical STATE parse (§6: 761 records, exact-consume) proves it adds
   no serialized fields, but its *registration-time* behaviour (squad/smart
   hooks) must be read before building — a kept field could still trigger
   host-only machinery there. Smart-terrain blanking (§5) closes the known
   channel; read for others.
3. **Non-stalker entries.** Monsters (`CSE_ALifeMonsterBase` chain) and crows
   ride the same generic pair with zero extra code — that is the point of the
   engine serializer. Player dummies are stalker-CSE-backed and keep their
   envelope semantics. The apply must stay class-agnostic (no stalker casts
   outside the existing dummy branch).
4. **Corpse onlining improves for free**: `killer_id`, `game_death_time`,
   deadbody flags, and health arrive exact, where today `alive=0` is the only
   bit shipped.
5. **Trim list is host-side policy.** Because dropping = writing empty values
   (§4.2), a future "actually the peer needs X" is a one-line host change with
   no wire-format or reader impact — the failure mode of §1 (add field #21 to
   a bespoke format) is structurally gone.

## 8. Verify before building, then gates

Pre-build (code reading + one cheap session):

1. Read the peer's story-registry duplicate behaviour (§7.1) and
   `se_stalker.on_register` (§7.2).
2. Confirm the join bulk and runtime edge share one entry writer today, so the
   change lands in one builder.
3. One host+peer session on current code: pick one live NPC, dump host CSE
   trader block vs peer mirror CSE (rank/rep/money/spec-char) — documents the
   silent divergence §1 claims, so gate 3 below has a before/after.

Post-build gates (host + 1 peer, per default scale):

1. Fresh online edge: NPC walks into range armed, correctly faced, correct
   community/name — with the snapshot rider *delayed artificially* to prove
   the baseline no longer depends on it racing.
2. Join with 30+ online NPCs: all mirrors up, join time not visibly worse.
3. Divergence probe from pre-build item 3 re-run: host and peer CSE trader
   blocks byte-identical for the same NPC.
4. Faction-swap NPC (agent rescue) and a renamed/story NPC: correct on peer
   at spawn, no seeding correctives in the log.
5. Corpse onlines near peer: lootable per deadbody flags, killer/death intact.
6. GAMMA session: mirror spawns carry no scheme execution on the peer (empty
   ini honored), no smart-terrain claims in the peer log, sizes in the §6
   envelope.
7. Monster + crow onlining: unchanged behaviour (class-agnostic apply).
8. Dummy avatar spawn on a third machine: owner mapping and DISGUISE intact
   (3-player if available; else the 2-player dummy path).
9. Save/load on the peer after mirrors spawned: no mirror resurrects
   (`flCanSave` still cleared post-`Spawn_Read`).
