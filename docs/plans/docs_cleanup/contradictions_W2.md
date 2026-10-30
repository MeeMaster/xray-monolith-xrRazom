# Contradictions: package W2 (world_sync_creatures)

Index of the per-source contradiction files, with the rows that need a decision or touch a living doc.
Detail and anchors: `contradictions_W2_{RA,RBO,W5a,W5b,SQ}.md` and the ledgers in this folder.

## Unsettled (asked the user)

| # | Doc says | Code does / records say | Answer |
|---|---|---|---|
| RA10 | §9 of the predicates design: host avatar throw/bolt/fire, thrower killed mid-fuse, same-level reload | in neither the memory's never-tested list nor a harness test | see closeout_W2 (h) |
| SR1 | squad rows header + README: scope A untested (†) | memory: five harness tests + two in-game recruits | see closeout_W2 (h) |
| R5 | coop_ui: relation checks use (squad, actor) | PDA-3 path in `XrrSquadSync::render` uses `factions_enemy_of(my_comm, fac)` (actor first, static relation); vanilla uses `get_squad_relation()` | see closeout_W2 (h) |

## Guide wrong (fixed in the rewrite)

| # | Guide said | Code does |
|---|---|---|
| RA4 | predicate users: RA = Bolt/Weapon/entity_alive/GameObject/InventoryOwner; `_or_corpse` = Missile/ShootingObject/Explosive | also `WeaponRG6.cpp`, `WeaponMagazinedWGrenade.cpp` (RA); `CEntityAlive::Die` (`_or_corpse`); `alife_trader_abstract.cpp` (`_or_corpse_se`); Explosive latches the initiator |
| SR5 | registry members past 255 "dropped" from an index | no peer member index: `apply_upsert` ignores `members` |
| SR6 | spot anchored on the commander's mirror | mirror only while online and live, else a beacon |
| SR7 | create order "claim, link, pin, register" | `create`: pin, claim, link, register |

## Stale claims in docs W2 does not own (→ closeout_W2 (f))

| # | Doc | Owner |
|---|---|---|
| RA1 | `docs/README.md` predicates rows: "§7 fixes are open" (all built) | governing session |
| RA9 | `gamma/HOOK_SURFACE.md`, `gamma/nito_pack_triage_2026-09-21.md` name `xrr_is_mirror_npc` (gone) | G |
| W5a-1 | `engine/alife-objects-ids.md`: the peer mints only for its own actor's items (task shadows and squad beacons mint too) | E |
| W5b-1 | `designs/architecture/xrr_gns_lane_separation.md` cites wave 5 lines 1459-1467 | governing session |
| R6 | `guides/lua_api.md` `xrr_squad_pda_shows`: monster squads passed as "monster" (never reach the registry) | M |
| R7 | `guides/world_sync_overview.md` file table: `xrr_squad_sync.*` = "the member index" | W1 |
| A4 | `gamma/SUPPORT_STATUS.md` #11: mirrors carry no squad identity | G |

## Settled by code, source-internal only

RA2, RA3, RA5–RA8, RBO1–RBO9, SR2–SR4, R1–R4, R8, A1–A3, W5b C2–C4: the designs describe mechanisms the code
replaced or never built that way. Nothing from them reached the guide.
