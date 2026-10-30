# Contradictions: W2 squads (squad rows, squad registry, squad identity analysis)

| # | Source | Doc says | Code does (anchor) | Settled? |
|---|---|---|---|---|
| SR1 | xrr_squad_rows.md header; README | Scope A "untested in-game" (†) | Memory `project-peer-real-squads-feasibility`: harness tests `squad_rows` (vanilla + GAMMA), `squad_task_giver`, `irc_preconditions`, `smoke`, `mirror_lifecycle` verified; in-game Lazarus + G_FLAT recruit from the peer | test status → ask user |
| SR2 | xrr_squad_rows.md, Create | Pin after the link (step 4) | `create` (`sync/xrr_squad_rows.cpp`) pins first, then claims, links, registers | code; harmless |
| SR3 | xrr_squad_rows.md, Create | "`m_level` is always set. The code asserts it." | No assert: `apply` (`sync/xrr_squad_rows.cpp`) logs `squad row id=… arrived with no level — dropped` | code |
| SR4 | xrr_squad_rows.md, Refresh | "A different section → release, create" | Via a failed `xrr_host_row_read_in_place` in `refresh`; an unreadable fresh row leaves the held squad empty, wanted list dropped (`apply`) | code |
| SR5 | world_sync_creatures.md Known gaps (current guide) | Registry-skipped squads "are never indexed … its members past 255 are dropped" | No peer member index exists: `apply_upsert` (`sync/xrr_squad_sync.cpp`) ignores `members`; a member's squad is its `group_id` | code; guide wrong |
| SR6 | world_sync_creatures.md Squads (current guide) | "The peer anchors the spot on the commander's mirror" | Mirror only while online and live (`commander_mirror_here`), else a beacon (`ensure_beacon`) | code; guide incomplete |
| SR7 | world_sync_creatures.md Squads (current guide) | Create order "claim, link, pin, register" | `create`: pin, claim, link, register | code; guide wording |
| R1 | xrr_squad_registry_sync.md | "Status: design, not implemented" | Built incl. Phase 2 (`XrrSquadSync::anchor_for_host_id`, `XrrAlife():SquadAnchor`) | code |
| R2 | xrr_squad_registry_sync.md | Wire entry `{squad, comm, fac, gvid, pos}` | + flags byte (warfare) + `u8 n × u16` members (`SquadEntry::write_upsert`) | code |
| R3 | xrr_squad_registry_sync.md | `JOIN_FACTION_SPOTS` repurposed; transition re-bulk replaces registry wholesale | `JOIN_SQUAD_REGISTRY`, first join only; re-join gets catch-up deltas by per-peer tick (`emit_join_bulk`); peer keeps registry, drops anchors (`invalidate_local_anchors`) | code |
| R4 | xrr_squad_registry_sync.md | Beacon released after a hidden grace period | Released at once when hidden unless task-referenced within 12 s (`render`, `TASK_REF_GRACE_MS`) | code |
| R5 | coop_ui.md §Squad and stash marks | "Relation checks use the (squad, actor) argument order" | `warfare_visible`: yes; PDA-3 path in `render`: `factions_enemy_of(my_comm, fac)` (actor first, static community relation only). Vanilla PDA-3 `get_squad_relation()`: members' personal goodwill, else actor `community_goodwill` + `get_factions_community(squad, actor)` | **unsettled** — intended approximation? ask user |
| R6 | lua_api.md `xrr_squad_pda_shows` | "every monster squad passed as `\"monster\"`" | Monster squads never enter the registry (`classify_squad`): the hook is never asked about them | code; lua_api wrong (pkg M) |
| R7 | world_sync_overview.md file table | `sync/xrr_squad_sync.*` = "`SQUAD_REGISTRY` and the member index" | No member index (retired in `71e29e212`) | code; overview wrong (pkg W1) |
| R8 | xrr_squad_registry_sync.md | Writer in `xrr_net_manager_send.cpp` | All in `sync/xrr_squad_sync.cpp` | code |
| A1 | peer_squad_identity_analysis | Verdict "not now", no peer squad CSE | Scope A built (`sync/xrr_squad_rows.cpp`) | code |
| A2 | peer_squad_identity_analysis | Registry wire has no member list | UPSERT carries members (unused by peers) | code |
| A3 | peer_squad_identity_analysis | "`group_id` must never be written directly; only `register_member` may set it" | `xrr_peer_link_members` (`alife_online_offline_group.cpp`) writes it under the link invariant | code (design changed) |
| A4 | gamma/SUPPORT_STATUS.md #11 | Mirrors carry no squad identity; `get_object_squad(mirror)` nil; G_FLAT recruit never offered on a peer; "Analysed 2026-10-12, deferred" | Scope A gives held squads records, `group_id` set; G_FLAT recruit offered and forwarded (`xrr_patch_individually_recruitable_companions.script`) | code; SUPPORT_STATUS stale (pkg G); replacement text in the identity-analysis ledger §5 |
| C1 | code comment, `CSE_ALifeOnlineOfflineGroup::try_switch_online` | "never let the peer's own native squads bring members online" | A peer has no native squads; every squad (host's) is blocked | wrong comment (not edited) |
