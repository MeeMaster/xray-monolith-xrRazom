# Ledger: docs/audits/peer_squad_identity_analysis_2026-10-12.md

Package W2, target `guides/world_sync_creatures.md` §Squads (Decisions). Code anchors as in the squad-rows ledger.

## 1. Verdict

**SUPERSEDED → `world_sync_creatures.md` Decisions** (confirmed). Its verdict ("not now") was overturned: its
Tier A is what squad rows scope A built, its Tier B is scope B, and every §5 risk it listed was answered by a
gate in scope A. What still matters is one finding (§2, a squad record alone does not replace the map
registry) and one rejection (Tier C). Everything else is history.

## 2. Facts to fold

- **A squad record alone gives map spots nothing**: vanilla `show()` anchors the spot to the commander's CSE, and
  an off-bubble commander has no record on the peer, so the registry's beacon stays under scope A. Still true
  (scope A keeps `SQUAD_REGISTRY`; scope B is what would retire beacons, by giving offline members records fed by
  MOVE). **[missing]** → Decisions, one sentence beside "registry stays".
- The §5 risks, now each a built gate (no new text needed; for the writer's check only):
  - 5.1 `alife_release` squad branch bypassing the ownership check → hoisted (`_G.alife_release`, `xrr_core.script`). **[covered by squad-rows ledger L1]**
  - 5.2 online/offline unit mismatch → `register_member`, `switch_online`, `switch_offline` return on a peer
    (`alife_online_offline_group.cpp`); `try_switch_offline` returns at `!can_switch_offline()` (pinned);
    `update` stub offline-silent. **[in-guide]**
  - 5.3 dead mirrors stay listed → a host death's `unregister_member` fires the seam and the refresh unlinks it;
    `NPC_DIED` still calls `Die()` directly. **[in-guide via the refresh]**
  - 5.4 "`group_id` must never be written directly; only `register_member` may set it" → **superseded**: the link
    writes it directly and keeps the invariant that it names exactly the listing squad. `flCanSave = FALSE` ✓.
  - 5.6 nil branches (G_FLAT, paid companions, fanat) → L5 delegates; story-id effects → story ids unregistered.
  - 5.7 registration side effects → `on_register` runs only the C++ base for host squads.
- "Not risks", still true: surge / psi-storm kill sweeps are held on the peer (`hold_npc_sweep`,
  `xrr_patch_weather.script`); agent machinery keys on `s_team/s_squad/s_group`, not `m_group_id`. Neither
  needs a guide line beyond what exists.

## 3. Decisions worth keeping

1. **Tier C rejected: the peer runs none of the host's world simulation**, so `sim_squad_scripted` logic never
   runs on a peer squad (the stubs and the `update` override). Matches the existing "SIMBOARD.squads stays
   empty" decision; fold as its reason. **[missing]**
2. **Rejected alternative, "cheapest partial"**: a peer-side `get_object_squad` answering from the registry.
   Raw `sim:object(se.group_id)` paths would still take their nil branch, and it needed the squad section and
   members on the wire anyway. The real record answers both. **[missing]** (one line, optional; pairs with
   squad-rows Decision 1)

## 4. Open items

| Item | Still open? | Home |
|---|---|---|
| §6 "whether peer squad CSEs survive a level transition or a host save/load" | settled by code: records are `flCanSave = FALSE`; `xrr::squadrows::clear` runs at a peer's world begin and at host save load; the next world rebuilds from the join bulk | none (drop) |
| §6 "whether the squad registry and the Lua mirror bulk share one in-order channel at join" | moot: creatures no longer ride a Lua bulk (rows from `xrr_proxy_emit_join_sync_to` at CLIENT_READY); the registry's `emit_join_bulk` goes in the join's phase B (`xrr_player_manager.cpp`), same reliable lane, and no peer reads membership from it any more | none (drop) |
| §7 stale-doc notes (`xrr_squad_registry_sync.md` header; journey §4 surge warning) | registry header handled by its own ledger; `journeys/xrr_mirror_story_identity.md` still exists — not checked here | journey: outside W2; mention to governing session |

## 5. Contradictions

| # | Doc says | Code does | Settled? |
|---|---|---|---|
| A1 | Verdict "not now"; no peer squad CSE | Scope A built (`sync/xrr_squad_rows.cpp`) | code |
| A2 | Registry wire has "no member list, no squad section" | UPSERT now carries the member list (unused); squad section rides the squad rows instead | code |
| A3 | "`group_id` must never be written directly" | `xrr_peer_link_members` writes it directly, under the link invariant | code (design changed) |
| A4 | `docs/gamma/SUPPORT_STATUS.md` follow-up #11: mirrors carry no squad identity, `get_object_squad(mirror)` is nil on a peer, G_FLAT's recruit is never offered on a peer; "Analysed 2026-10-12, deferred" | Scope A: a peer holds a squad while it holds a member; `group_id` set; G_FLAT recruit is offered and forwarded (`xrr_patch_individually_recruitable_companions.script`) | code; SUPPORT_STATUS stale (package G) |

**What SUPPORT_STATUS #11 should say now** (package G owns the edit):

> 11. **Mirror squad identity: built for squads with a held member.** A peer holds the host's squad as a record
> whenever it holds one of its members ([squads](../guides/world_sync_creatures.md#squads)): `get_object_squad(mirror)`
> answers and `group_id` is set, so mods that read a mirror's squad take their real branch. The recruit-family
> dialogs that this made reachable run on the host (fanat, `rescue_hostage`, Tronex paid companions, G_FLAT
> Individually Recruitable Companions). A squad none of whose members the peer holds still has no record
> (scope B, [xrr_squad_rows.md](../designs/world/xrr_squad_rows.md)); squad story ids stay unregistered.

## 6. Test status

- Analysis only; no tests. Scope A's test status is in the squad-rows ledger §6.

## 7. Suspected code defects

- None.

## 8. Wrong code comments

- None found from this source.

## 9. Drop list

- Everything else: §1 inventory with line numbers, §3 tier table, §4 enable list (now the squad-rows "fixed
  natively" line), the per-row file:line citations, §7.
