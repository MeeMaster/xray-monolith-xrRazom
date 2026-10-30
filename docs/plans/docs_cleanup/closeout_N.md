# Close-out: package N (NPC mirror sync)

Status: phases 1–4 done; all review findings applied (i). Shared edits below are proposals for the
governing session. No user decision pending.

## (a) Files changed and deleted

Changed:
- `docs/guides/npc_mirror_sync.md` (544 → ~1070 lines). New sections: Hits (a peer's hit on a mirror,
  the host's hits on a peer, GAMMA before-hit consumers), Player-owned hit perks (the trailer, consumers
  today: `xrr_patch_skills`, `xrr_patch_pba` and the death half), Companions (install, `NPC_INFO_PORTION`,
  the peer's roster, the `xrr_comp` orders, recruit / dismiss / special dialogs / paid / IRC, the leader,
  map spot / defence / goodwill / inventory), Decisions that stand. Extended: intro, Contents, Shells
  (the damage link now points at the new section, `ACTOR_SHOTS` seam, the 255-shell cap), Effects on the
  peer's actor (wording: claw marks, camera effector, movement lock), Log lines, Known gaps (Hits, Hit
  perks, Companions). † on the IRC recruit and on companion goodwill toward an undisguised peer.
- Code comments only: see (g).

Created (ledger, deleted with the scope doc): `docs/plans/docs_cleanup/{xrr_coop_companions,
xrr_peer_hit_callback_seam, xrr_peer_hit_scale, memory_N_notes, guide_check_N, contradictions_N,
review_N, closeout_N}.md`.

Deleted (plain `rm`):
- `docs/designs/features/xrr_coop_companions.md`
- `docs/designs/peer-authority/xrr_peer_hit_callback_seam.md`
- `docs/designs/peer-authority/xrr_peer_hit_scale.md`

Verdicts after the check: all three FOLD. The hit seam's mechanism was already in
`engine/actor-avatar-npc.md` "Hits", so the guide links there and holds only what the engine doc lacks.
The PBA and haru specifics went into the guide too, not the PBA mod note: package G has not run, and
the reviewer has to be able to check them in the deliverable. No TRIM remainder.

## (b) README edits

Remove these rows (sources deleted):
- `designs/features/xrr_coop_companions.md`, both rows (≈34 in the top index, ≈71 in `designs/features/`).
- `designs/peer-authority/xrr_peer_hit_callback_seam.md` (≈92), `xrr_peer_hit_scale.md` (≈93).

Change the `npc_mirror_sync.md` row (≈175) to:

`| [npc_mirror_sync.md](guides/npc_mirror_sync.md) | reference | Mirror NPCs once they exist: the per-peer NPC stream and view LOD, the sim bubble and scope tier, fire and reload replay, hits both ways (the peer's relayed hit and the host's echo, the host's hits on a peer, GAMMA before-hit consumers), player-owned hit perks (the hit-scale trailer, haru skills, PBA death perks), monster abilities, telekinesis, helis, meet/talk/wounded dialog, co-op companions (shared roster, orders, leader, inventory), teardown, decisions and known gaps |`

## (c) Inbound links to deleted sources (outside files package N may edit)

| File | Link to | Replace with | Owner |
|---|---|---|---|
| `docs/engine/actor-avatar-npc.md` "Before-hit callbacks run on both machines" ("The accepted misses of the peer-side seam are listed in …") | `xrr_peer_hit_callback_seam.md` | `[npc_mirror_sync.md](../guides/npc_mirror_sync.md#known-gaps)` (the Hits block) | E (or governing session; W2 also edits this file) |
| `docs/gamma/mods/perk_based_artefacts.md` §4a ("Both halves are the gap `xrr_peer_hit_callback_seam.md` (Answers §2) …", "Both halves have a design: `…xrr_peer_hit_scale.md`") | both | "Both halves are built: [player-owned hit perks](../../guides/npc_mirror_sync.md#player-owned-hit-perks)." | G |
| `docs/gamma/mods/perk_based_artefacts.md` status table (two rows) | `xrr_peer_hit_scale.md`, "untested in-game" | the guide section; the user confirmed every check run (h), so drop "untested in-game" on both rows and on the `process_artefacts` row | G |
| `docs/gamma/nito_pack_triage_2026-09-21.md` (silent kills paragraph) | `xrr_peer_hit_callback_seam.md:462` | drop the cite; the fix is in `npc_mirror_sync.md#gamma-before-hit-consumers` | G |
| `docs/designs/world/xrr_living_fire_fixes.md` (three cites: phase-2 audit row, "Relation to …hit_scale", G15 row) | both | G's TRIM of that doc; point at `../../guides/npc_mirror_sync.md#hits` / `#player-owned-hit-perks` or drop (the "correct that row when this lands" note is moot: the audit table is gone) | G |
| `docs/plans/docs_cleanup_scope.md` §2 rows | all three | inventory, governing session's call | — |

Proposed for package P's (closed) `player_sync.md`: one line linking
`npc_mirror_sync.md#the-hosts-hits-on-a-peer` from "Health is the owner's", since the `NPC_HIT_PEER`
send/receive gates are documented only there now.

`git grep` found no hits in `.claude/`, `tools/` or code.

## (d) Memory edits

**`project-coop-companions.md`.** New body:

> Shared host-owned co-op companions, PR 96 (`fbf687401`, 2026-10-17). Mechanism, decisions and gaps:
> `docs/guides/npc_mirror_sync.md` "Companions". Verified in-game, host + 1 peer, base Anomaly and
> GAMMA (Useful Idiots), including paid escort, special-squad dialogs and the 30 kg cap; the IRC recruit
> and companion goodwill toward an undisguised hostile peer are untested. User decisions (shared roster,
> per-mod roster patch over mirror squad identity, every player loses reputation on a shared
> companion's death) are in the guide's Decisions.

Description: "Co-op companions shipped PR 96 (fbf687401), verified host + 1 peer; mechanism and gaps in
npc_mirror_sync.md; IRC recruit and undisguised-peer goodwill untested". Drop both durable facts: the
squad one is stale (N3: since squad rows a mirror lacks its squad only while the row is parked or
dropped; now a guide known gap), the `npcx_` write block is in the guide.

**`project-perk-based-artefacts-investigation.md`.** Replace the "A peer's own perks" paragraph and the
run paragraph with:

> A peer's own perks are built and merged (hit-scale trailer on `PEER_NPC_HIT`, `xrr_patch_pba`,
> `xrr_patch_skills`, verbs `pba:corpse` / `pba:bleed` / `skills:scavenge`); mechanism in
> `docs/guides/npc_mirror_sync.md` "Player-owned hit perks". All in-game checks have been run (user,
> 2026-10-30), including the Thistle HUD guard, the zero-amount bleed skip, the lethal-bone order, a
> second peer's refused corpse request, haru strength scaling, and `skills:scavenge`.

Drop open item 1 (stale, N13: `MarkPlantedExplosive` is gone and Living Fire gate G15 passed) and open
item 2 (already a `peer_world_actions.md` known gap and a code-issue row; the wrap is at the `u16` Lua
binding, N12). Keep items 3 (Cell crash) and 4 (Scar re-down), the PBA file facts and "Things that cost
time" until package G folds them into the mod note. Drop "proto 115" and the "not deployed or run"
sentence. Description: drop "first GAMMA run mostly verified; host's own Dragon's Eye explosion waits on
Living Fire Fix 3" → "all checks run; open: Cell crash, Scar re-down".

**`project-living-fire-peer-shot-and-explosions.md`.** Related line: replace
`docs/designs/peer-authority/xrr_peer_hit_callback_seam.md` with `docs/guides/npc_mirror_sync.md` (Hits).

**`project-wire-shape-refactor-steps-1-2.md`.** All its facts are about the mirror spawn record and
creation, so they belong to `world_sync_creatures.md` (package W2), none to this guide. Hand to W2 / the
governing session; N changed nothing.

**`memory-index-project-history.md`** line 10 ("How these work: `docs/guides/npc_mirror_sync.md` (…)"):
add "hits both ways, player-owned hit perks, co-op companions" to the parenthesis.

**`MEMORY.md`** "Co-op companions" line: "— shared host roster, per-player follow; PR 96 merged
fbf687401 (2026-10-17); mechanism + gaps in npc_mirror_sync.md." "Perk-Based Artefacts investigation"
line: "— peer hit + death perks merged, all checks run; open: Cell crash, Scar re-down."

## (e) Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| An echo-raised `eHit` on a mirror runs `motivator_binder:hit_callback` with the mirror's set-up `xr_logic`, so `issue_event(…, "hit_callback")` reaches the active scheme, `st.combat_ignore` and `st.hit` on the peer. Section switches are refused there; other side effects of a scheme hit handler are unchecked | `net/xrr_rpc_npc_hit.cpp` `xrr_handle_peer_npc_hit_echo`; `xr_motivator.script`; `xrr_patch_client.script` `try_switch_to_another_section` wrap | low; path certain, harm unknown | N |
| `xrr_on_mirror_hit` drops every peer-world hit whose `who` is not the local actor. If a peer's own grenade or explosive carries the explosive object as `who`, that damage never reaches the host | `net/xrr_rpc_npc_hit.cpp` `xrr_on_mirror_hit` | unverified; Living Fire's runtime-explosives work (G) owns it | N |
| `host_bleed` judges invulnerability with Lua `victim:relation(avatar) ~= enemy`, while the C++ relayed-hit rule uses `CEntityAlive::is_relation_enemy`; possibly different predicates | `xrr_patch_pba.script` `host_bleed`; `net/xrr_rpc_npc_hit.cpp` `xrr_handle_peer_npc_hit` | low | N |
| `install_peer_orders`' `get_mode(nil)` with an empty roster falls to `orig_get(nil)`, which reads the peer's stale `_current_states` (already a guide gap, harmless) | `xrr_patch_companions.script` `install_peer_orders` | low, cosmetic | N |

## (f) Stale claims in docs other packages own

| Doc | Stale claim | What the code does | Owner |
|---|---|---|---|
| `gamma/mods/perk_based_artefacts.md` §4a and status table | Peer perks "have a design", "untested in-game" | Built, all checks run (user, 2026-10-30) | G |
| `designs/world/xrr_living_fire_fixes.md` | "Correct that row [phase-2 audit table, `tasks_the_living_fire`] when this lands" | The audit table is gone; the guide's consumer table carries the Living Fire row | G |
| `gamma/` (wherever Fair Autocomplete Tasks Enhanced is listed as active) | `492- Fair Autocomplete Tasks Enhanced` enabled, a post-hit kill-tracker consumer | Disabled in the current `G.A.M.M.A` profile | G |
| `session_lifecycle.md` / a gamma note | — | Experience Framework (tester mod, not in the profile): NPC levels diverge (the peer rolls `GetBaseNPCLevel` per mirror); persistence via `xrr_peer_mdata.register("experience_framework_savedata", {XP, skills_savedata, traits_savedata, tasks_manager, potion_xp_buff})` (`xrr_patch_experience_framework.script`) | S / G |
| `guides/world_sync_creatures.md` "Squads" | — | Companion consequence of a parked or dropped squad row: a mod dialog precondition indexing `get_object_squad(npc)` past `is_actor_companion` crashes the peer (now an `npc_mirror_sync.md` known gap); W2 may link it | W2 |
| `engine/actor-avatar-npc.md` "Hits" | Mechanism right (N8 confirms "Callbacks past the binder gate") | Only the dead link in (c) | E |

## (g) Code comments fixed

Comment-only (`git status` checked before editing; no other session had touched these files).

| File | Site | Was | Now |
|---|---|---|---|
| `src/xrGame/WeaponRG6.cpp` | above `CWeaponRG6::RefillMagazineForMirror` | "re-attach … whenever the magazine is empty. Spawn at most ONE — multiple synchronous SpawnRocket calls … exhaust the peer mini-server's ID block pool (R_ASSERT2 "Not enough IDs" at id_generator.h:100)" | "a mirror never reloads, so chamber a rocket here when none is attached. One is all FireStart needs (it chambers the next after each launch); each is a real entity, and the gate stays open until the async spawn attaches, so a batch here could repeat." |
| `src/xrGame/WeaponSSRS.cpp` | above `CWeaponSSRS::RefillMagazineForMirror` | "see the matching RG6 override for the rationale (peer mini-server ID-pool exhaustion …)" | standalone: "chamber one rocket here when none is attached: firing needs only one, and this refill runs on every replayed burst." (SSRS has no mirror re-chamber on launch, so it must not borrow RG6's reason) |
| `src/xrGame/WeaponMagazinedWGrenade.cpp` | above `CWeaponMagazinedWGrenade::RefillMagazineForMirror` | "… Mirrors mirror of ReloadMagazine's tail rocket-respawn …" (garbled) | "a mirror never runs the GL reload, so in grenade mode re-attach the underbarrel rocket here when the refill leaves none attached, as ReloadMagazine's tail does." |
| `xrRazom/gamedata/scripts/xrr_patch_companions.script` | above the `tasks_guide` stubs in `apply` | "…; a squadless mirror would index nil." | "…; the originals also index a squad that a parked or dropped row leaves nil." (since squad rows a mirror normally has its squad) |
| `src/xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp` | `xrr_handle_peer_npc_hit`, above `refused` / `applied` | "An invulnerable stalker stamps its hit memory and then refuses the hit." (false: `CAI_Stalker::Hit` passes damage factor 0, and `CHitMemoryManager::add` does not stamp a zero amount) | "A hit the invulnerability rule refused is never echoed." |

RG6 verdict (package I's note): "Not enough IDs" (`CID_Generator::tfGetID`) fires only when every block
is empty, and a peer's spawn draws from the host lease with a local fallback, so a few spawns in one
frame cannot trigger it; the line reference had rotted. Comment fix, not a defect.

## (h) User's answers about in-game status

Asked 2026-10-30 in one batch.
- Companion goodwill toward an undisguised peer of a hostile faction (N2): **don't know** → written as
  the code does it (forced ally only while disguised, `disg_eval_proxy`), † in the guide.
- Companions: paid escort, special-squad dialogs, the 30 kg cap **tested**; the IRC recruit **not** → †.
- Hit echo: the health bar is current per shot, and an invulnerable story NPC shows no bar: **tested**.
  The bribe asymmetry (`xr_combat_ignore`, `who:id() == AC_ID`): not tested → known gap, "Untested".
- Hit perks: the Thistle HUD guard, the zero-amount bleed skip, checks 6/7/11/12 and `skills:scavenge`
  all **run** → no † on the perk sections. The ledger's "echo-before-death order read from code, not
  observed" gap is therefore dropped.

## (i) Review (phase 4)

`review_N.md`: 2 errors, 1 loss, 15 nits, from an independent Opus pass that read the code. **All
applied** (18). Both errors came from my wording or the ledger, not the sources:
- R1: the Living Fire consumer row said "host only" and credited `xrr_patch_nta` with the invulnerable
  pass-through. In fact the revenge runs on the hitter's machine, the finale on the host, and the
  pass-through is C++ (`xrr_handle_peer_npc_hit`'s stalker branch).
- R2: `note_kill_bone` misses monsters because it hooks `npc_on_hit_callback`, a stalker-only callback
  (`xr_motivator`), not because a monster's echo skips lethal hits. The ledger had the same wrong reason.
- The loss: four accepted edges (bleed-kill credit, per-pellet factors, gibs and sounds on the killer
  only, the IRC dialog closing on the peer) are now in the guide.
- R17 (a wrong comment outside the package hunks) is fixed in (g).

The ledgers are left as they are (deleted with the folder). Every anchor was grepped by the reviewer,
and every link resolves.

## (j) Shared files

`git diff -- src/ xrRazom/` also shows other packages' hunks (W2: `alife_*`, `entity_alive.cpp`,
`mirror/*`, `xrr_corpse_sync.cpp`). Package N's hunks are exactly the five files in (g).
`docs/engine/actor-avatar-npc.md` carries W2's edits only; N did not touch it.
