# Package E, phase 2: write report for `engine/actor-avatar-npc.md`

Headings `### Class tests` and `### The identity swap` unchanged. No code, no other doc edited.

## Changes per section

- **Class tests, vanilla paragraph**: one factory registration backs object + CSE (`object_factory_register.cpp`), so CSE `IsStalker` sweeps reject the avatar too; `IsStalker` is the only actor-naming `Is*` helper (isstalker fact 1, 6 last bullet).
- **Class tests, fix list**: `character_community` patch falls back to vanilla when empty (E-IS6), `actor_<faction>` value and the plain-faction-key lesson cross-linked to Meet (facts 7, 8); "no global `IsStalker` patch" reason added (decision).
- **Class tests, new paragraph**: read avatar state through the client object, not the CSE; kill tracker wraps only `safename` (fact 2, marked seen once).
- **Class tests, new paragraph**: where an avatar meets an `IsStalker` gate + host/peer asymmetry (facts 3, 4), linking The peer avatar instead of repeating binder/`can_save`.
- **Class tests, keep-excluding list**: + corpse detection, motivator hit-side gate, `bind_heli`/`bind_physic_object` (heli credit via `patch_heli_kill_attribution`), `xrs_facer` (fact 6). No E-IS5 reason.
- **Class tests, patched gates**: paragraph turned into a list: death dispatch (+`death_time`, after the original; E-IS7), `patch_game_relations_avatar_killer`, `patch_dynamic_news_avatar`, `is_enemy` bypass, PDA rankings (incl. the CSE-sweep constraint), GAMMA target-ID mods (kill tracker †, stealth) (fact 5, decisions).
- **Class tests, known gaps (new)**: rank name from the monster table (vanilla-substitution M9), `xr_camper` / `mob_camp` low-confidence sites, `factionID_hud_mcm` left unhandled.
- **The identity swap, intro**: why all three globals, nests (saves current values), `(ok, result)` / no second `pcall` (facts 2, 3, decision 1).
- **The identity swap, new paragraphs**: engine looks the dispatcher up by name per hit + false/nil discards (fact 1); install timing, `IsPlayerDummy`-only test, not peer-count gated, at the dispatcher not in the handler, only two dispatchers wrapped with the `CActor` / `CPseudoGigant` reasons, install log lines (facts 1, 4, 5, 8, decisions 2, 3); blanket swap with declines, fixes gates not effect destinations, cross-link to npc_mirror_sync `#player-owned-hit-perks`, re-audit rule (fact 7, decisions 4, 5).
- **The identity swap, known gaps (new)**: post-hit binder dispatch not swapped; stored-id deferred-read (Soulslike) unreachable.
- **The identity swap, `XrrIsPlayerId`**: literal `id() == 0` is out of the swap's reach; `xrr_silent_kills.ltx` example (fact 6).
- **Hits, weaponID**: E-DS4 reworded: id 0 resolves to the actor, so a handler takes the actor for the weapon; "returns when nil" removed; `to_shit` sets `h.weaponID` (fact 9). The old symptom sentence (raw main-health damage, no BHS limb damage) kept as "an id that does not resolve to a weapon"; its mechanism is not stated.
- **Mirror NPCs, "on top of the C++ cut"**: E-VS1 fixed: peer `is_enemy` is relation-only, not "return false"; it overwrites `xrr_patch_common`'s avatar wrapper, which runs only on the host.
- **Meet, talk and conditions**: known gap `eva_evaluate` drops PBA's Phantom Pacifist while the host has peers (vanilla-substitution M8).

† usage per `E_user_answers.md`: only the kill-tracker patch carries †; identity swap and the other class-test gates unmarked.

## Ledger facts deliberately not written

- E-IS5 reason ("peer counter credited from C++ `xrr_rpc_npc_hit.cpp`"): contradicted by code; told not to import.
- Isstalker per-site counts, lens method, GAMMA profile statistics: audit history.
- Faction-ID card postmortem (three failed attempts): one known-gap line only, no postmortem.
- PAW reticle note: `coop_ui.md` owns PAW; ledger routes it to nothing.
- Milspec kill log community "The Zone" / `ktyp` 0, and the transient `IsPlayerDummy` false: code_issues rows (below).
- Identity-swap "solo pays one `IsPlayerDummy` call per drafted hit": kept only as "not gated on `XrrPeerCount > 0`"; the cost remark is an observation, dropped.
- `momo_multihit_fix` hit-id dedupe vs relayed hits: npc_mirror_sync.md known gaps or code_issues (low).
- PBA `on_enemy_eval` moh-invisibility identity gate: package N/G (npc_mirror_sync / perk_based_artefacts).
- `grok_additional_storyline_npc_invincible` row-2 test note: target does not name the mod; drop or package G.
- `arti_jamming` (E-DS3): dead in the winning copy, not in the target; `gamma/INVESTIGATION_RESULTS.md` WPO row is package G's.
- Identity-swap source's "peer-side self-dispatch rejected" (C5/E-DS5): no longer a standing decision.
- Vanilla-substitution facts for `engine/alife-objects-ids.md` (`_ALIFE_UNREGISTER`) and the `lua-script-env.md` "wrapper that skips the original" sentence: other engine docs.
- Vanilla-substitution H2/H3/H6/H7/M2 guide known gaps and all nine code_issues rows: guides / code_issues.

## For the close-out

- code_issues rows to add (from the ledgers): Milspec kill log community/type for a peer killer; transient `IsPlayerDummy` false (low); vanilla-substitution rows 1–9, incl. 6 (`eva_evaluate`) and 7 (rank name), which this doc now names as known gaps.
- Inbound link: `docs/gamma/mods/zcp.md` → repoint to `../../engine/actor-avatar-npc.md#the-identity-swap`.
- E-DS4: the old weaponID symptom's mechanism is unsettled; the doc no longer states one. Ask the user only if it matters.
- The "seen once" CSE-method fact (alive/rank/character_name nil) is not re-checked at runtime.
