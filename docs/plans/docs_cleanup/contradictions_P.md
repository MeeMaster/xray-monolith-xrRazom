# Contradictions: package P

Phase 1 ran as three check agents on disjoint source clusters; each kept its own file:

- [contradictions_P_1.md](contradictions_P_1.md): avatar pivot, literal zero, vitals (PA1–PA17, all settled: code right).
- [contradictions_P_2.md](contradictions_P_2.md): goodwill, rep/rank, PR 26 review, record memory notes (PR1–PR13).
- [contradictions_P_3.md](contradictions_P_3.md): wounded rescue, rescue ×3, loot gesture, rescue memory notes (PW1–PW22).

Unsettled from code, put to the user:
- **PR5** Disguise exposure: `XrrDisguiseExposePenalty` likely errors at `change_factions_community_num`
  (faction name passed where an int id is expected), so the peer's reputation hit may be 0. Inferred
  from luabind behaviour; no log evidence.
- **PW5** Bar arena: the guide's Decisions and `quest_task_sync.md` say the arena keeps vanilla death;
  `armed()` in `sync/xrr_wounded.cpp` has no arena test, so with two players a lethal arena hit downs.

Guide errors found (fixed in the rewrite): PR1 (`RELATION_SYNC` carries no rank/reputation), PR6 (drift
applies through `CInventoryOwner::ChangeRank` / `ChangeReputation`, not `game_statistics`), PR7 (vanilla
writes the trader CSE rank on every change; the "refreshed only on save" rationale is wrong), PR8 (the
arena drift gap does not exist), PA8 (third-person render not in the engine doc), PA9 (~34
`ParentIsLocalActor` sites, not ~50), the `PEER_CONDITION` row (also radiation, wounds, boosters), and
the kneeling gesture's start (at hold arm, not after the grant).
