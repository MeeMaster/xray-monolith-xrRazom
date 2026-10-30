# Ledger: docs/designs/peer-authority/xrr_peer_hit_scale.md

Package N, target `docs/guides/npc_mirror_sync.md` (the hit section: "the hit-scale trailer" as a
general mechanism) + the PBA specifics, which arguably belong in `docs/gamma/mods/perk_based_artefacts.md`
(package G). Recommendation: the guide gets the trailer, the Lua API and the rule "measure on the peer,
re-apply at the consumer's own decline point"; the PBA/haru bodies, verbs and accepted edges go to the
PBA mod note (G) with a link from the guide. Writer to coordinate with G.

Paths: `NH` = `src/xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp`; `PBA` =
`xrRazom/gamedata/scripts/xrr_patch_pba.script`; `SK` = `xrr_patch_skills.script`; `NS` =
`src/xrGame/xrRazom/net/xrr_net_script.cpp`.

## 1. Verdict

**FOLD** (confirmed): both halves built (damage trailer, death half, `pba:bleed`, §13 changes).
Split target as above. §12 review record and §8 rollout are HISTORY. Not TRIM: nothing unbuilt left as
design (the R13 explode-before-online note is now closed by Living Fire Fix 3, see N13).

## 2. Facts to fold

### The trailer (general mechanism; guide)
- `PEER_NPC_HIT` payload ends with `HitScales` (`NH`): `u8 n`, then `n × {u32 key, f32 factor}`. `key` =
  `crc32` of the consumer's string key (`scale_key`), computed in C++ on both sides. Not part of
  `XrrHitWire` (heli, destroyable, `PEER_ACTOR_HIT`, `NPC_HIT_PEER` and the echo share that struct; the
  echo re-serialises the hit unchanged).
- Peer: `xrr_on_mirror_hit` makes a stack-local `HitScales` current (`s_declared`, previous restored)
  only across `raise_before_hit`, then writes it after the wire.
- `xrr_hit_scale_declare(key, factor)`: no-op when no buffer is current; a **repeat key multiplies**
  into its existing entry; a 5th distinct key is dropped with `![xrRazom] hit scale '<key>' dropped: 4
  consumers already declared`.
- Host: `xrr_handle_peer_npc_hit` reads the trailer with the wire, before any early return;
  `HitScales::read` silently drops non-finite or negative factors and entries beyond 4; a factor of 0
  is kept. `s_relayed` is current only across `target->Hit(&hit)` (outer restored).
  `xrr_hit_scale_relayed(key)` → the factor, or 1.0 when no buffer is current or the key is absent.
- Lua: `XrrPlayers():DeclareHitScale(key, factor)` and `XrrPlayers():RelayedHitScale(key)` (`NS`,
  `lua_players_declare_hit_scale` / `lua_players_relayed_hit_scale`).
- Rule for a consumer: peer branch measures `power` before/after the consumer's own body and declares
  `after/before` when `before > 0` and it changed; host branch (draftsman or `db.actor` is a player dummy)
  multiplies `power` by `RelayedHitScale(key)` at the same call site, instead of running the body.
- No upper cap on a factor (Dragon's Eye sets power to 1000).

### Consumers using it
- `SK` (key `"haru_skills"`): wraps `haru_skills.creature_on_before_hit` (re-registered on
  `npc_on_before_hit` and `monster_on_before_hit`). Host: draftsman is a player dummy → `power *=
  RelayedHitScale` and return (body declined). Peer (`XrrSessionActive and not XrrHosting`): run body,
  declare ratio. Else vanilla.
- `SK` also: verb `skills:scavenge` — peer runs `scavanger_effect` with scavenging skill 0 (XP only) and
  forwards its skill; host handler, for a dead NPC, runs the roll with the skill clamped 0..100. And
  `death_manager.create_release_item` wrapped to remove the `haruka_scavenger` time event when
  `xrr_looting_for_peer`. (**Not in the design doc**; belongs to the PBA/skills mod note or
  `peer_world_actions.md`'s verb list — writer to check whether package A already lists it.)
- `PBA` (key `"pba"`): `route_perk_dispatch` wraps `perk_based_artefacts.process_artefacts`:
  - host under a peer's identity (`XrrPeerCount > 0` and `IsPlayerDummy(db.actor:id())`): the two
    creature before-hit tables scale `s_hit.power` by `RelayedHitScale("pba")`; **every** table returns
    without running perks;
  - peer (once `install_peer_half` succeeded): before-hit tables → `peer_before_hit` (measure, declare,
    `note_hit`); npc/monster death tables → `peer_death`;
  - otherwise the original.
- `install_peer_half` requires the expected perk tables (Miser's Skull, Lucifer, Thistle `af_repei`,
  Sandstone, Dragon's Eye `on_death`, Claw `af_kogot.on_death`); otherwise logs `perk tables not as
  expected …` and leaves the peer half off.

### Death half (PBA; mod note)
- Per-victim `records[id]` on the peer: `seen_at`, `hit_type`, `hit_bone`, `de_roll`
  (`af_dragon_eye.dice_roll`), `claw_roll` (`af_kogot.dice_roll`), plus `kill_bone`; TTL 30 s
  (`RECORD_TTL_MS`), stale entries swept on a new record, cleared at death and at cleanup
  (`xrr_register_cleanup`).
- `note_kill_bone` on `npc_on_hit_callback` (peer, `who:id() == AC_ID`, numeric bone only): on a mirror
  that callback comes only from the host's echo, so the last one is the lethal hit (stalkers only:
  monster echoes skip lethal hits).
- Stalker death trigger: `raise_stalker_death` on `npc_on_death_callback` (peer, `who:id() == AC_ID`)
  dispatches `artefact_on_npc_death_functions`; registered only when `grok_bo.PBA_odc` exists (without
  GBO, PBA's own handler is live). Monster death: PBA's own `monster_on_death_callback`.
- Replaced bodies (Miser's Skull death fn, `af_dragon_eye.on_death`, `af_kogot.on_death`) act only
  while `corpse.open` (inside `peer_death`), else call the original; they read the record, keep local
  FX/sound and Lucifer changes, and append to a pending request. `peer_death` sends one
  `pba:corpse` request after all perks: `obj_id` = victim, `state` = `F_EXPLODE(1) + F_RELEASE(2)`,
  `args` = `sec|sec|…`; nothing sent when no sections and no flags.
- Host `host_corpse`: `creature(id)` (`id ~= AC_ID`, `id < 65535`, stalker or monster); refuses (log
  `[xrRazom][pba] corpse request on … refused: not that peer's fresh kill`) unless dead,
  `db.storage[id].death_by_id == requester avatar id`, and not yet `xrr_pba_served`; sets served; spawns
  up to `MAX_SECTIONS` (25) sections only if in `money_items` (fountain force once online) or
  `monster_to_meat` values; then `EXPLODE` → `explode_corpse` (spawn `ied_new_blow`; once online,
  release the corpse via `xrr_release_entity` and `ied:explode(0)`), else `RELEASE` → release corpse.
- Thistle: `forward_thistle_bleed` hooks `momopate_pba_tweaks.s_event` (swallows the timed effect
  scheduled during Thistle's `on_before_hit` on a peer) and sends `pba:bleed` `args = amount|effect_time`
  with `amount = power * (-g_bleed[min(count,5)] * 0.75)`, skipped unless `amount < 0`. Without momopate:
  logs `momopate_pba_tweaks missing …` and keeps Thistle out of the factor.
- Host `host_bleed`: refuses (logged) on bad args, no creature/avatar, or `victim:invulnerable() and
  victim:relation(avatar) ~= enemy`; clamps amount ≥ −1 and duration ≤ 10 s (`MAX_BLEED_S`); 10 Hz
  `add_simple_timed_effect` re-resolving the NPC each cycle, `change_health(amount)` while alive.
- `guard_thistle_hud`: in a session, Thistle's `on_hit` HUD refresh re-resolves the victim by id each
  cycle (mod holds a game object that a released mirror invalidates).
- `keep_out_of_factor(props.af_sandstone)` when base Sandstone has `on_before_hit`.
- Verbs registered by `install_peer_half` (`xrr_use_intent.register`); dispatch runs on the host only.

## 3. Decisions worth keeping
- Per-consumer factors, re-applied at the consumer's own chain position: GBO recomputes a stalker's
  damage from weapon stats and applies it itself, so one combined factor is wrong for one pipeline or
  the other, and two consumers applying a combined factor double it.
- Measured inside the consumer, not around `raise_before_hit` (GBO ends the chain at `power = 0.0001`).
- Rejected: one combined factor pre-multiplied into the wire power (lost on GBO stalkers); relaying the
  mutated hit (doubles world mutations); sending the peer's belt/skills for the host to evaluate (perks
  keep rolls/stacks/cooldowns in module singletons — mixes players); redirecting `alife_create_item` to
  a verb during the death dispatch (bodies poll the returned id); death intents in the hit trailer
  (hitter half must run on the peer anyway; echo already gives the lethal bone); lethal bone on
  `NPC_DIED` (payload change the echo makes unnecessary; held in reserve).
- Rolls recorded as values, not a pass/fail latch (Dragon's Eye death gate has no pellet divisor).
- `pba:corpse` checks the killer and serves once; sections are whitelisted — the verb cannot mint
  anything else.
- `pba:bleed` applies the relayed-hit invulnerability rule; otherwise taken on the requester's word
  (a peer can bleed any NPC it could also have shot) — accepted.
- Verbs keep the per-mod prefix (`pba:`); rename if a second mod wants them.

## 4. Open items / known gaps
- (mod note) Rolls are those of the peer's last hit on that victim, not necessarily the lethal one.
- (mod note) Echo-before-death ordering is read from code, not observed (check 6 unrun).
- (mod note) A mutant's record has no lethal bone (no mutant death perk reads one).
- (mod note) An offline/queued mirror at `NPC_DIED` raises no death perks.
- (guide) A host consumer that issues a second avatar-drafted hit inside the relayed `Hit()` reads the
  same factor again; none known.
- (guide) Factors are multiplicative; a flat-add consumer is approximated. A player-owned veto is not
  carried.
- (guide) A consumer that declares nothing keeps the old "lands nowhere" behaviour.
- (mod note) haru melee on a stalker stays worth nothing, as in single player (GBO leaves 0.0001).
- (mod note) A poltergeist released in its own death callback has no `death_by_id`: refused.
- (mod note) Claw's Lucifer proc plays PBA's gibs, not momopate's.
- (memory / code_issues) `xrr_use_intent.dispatch` has no `obj_id` bound — already a row in
  `code_issues_to_revalidate.md` and a known gap in `peer_world_actions.md`; the doc's wording of the
  mechanism is wrong (N12).

## 5. Contradictions
- **N12** Doc §13: "`WORLD_USE_INTENT` carries `obj_id` as a `u32` and `level.object_by_id` truncates
  it, so `65536` aliases the host's actor". Code: the Lua binding `lua_world_send_use_intent` (`NS`)
  takes `u16 obj_id`, so the wrap happens on the peer at the binding (package A's MEM1 / the
  `peer_world_actions.md` known gap say the same). The handlers' own bound (`creature`: `id < 65535`,
  `~= AC_ID`) is right either way. Settled by code.
- **N13** Memory `project-perk-based-artefacts-investigation` open item 1: "Revisit the host's Dragon's
  Eye explosion once Living Fire Fix 3 lands … the call in `explode_corpse` must go with it." Doc §13:
  "Fix 3 is implemented: the tag, its binding and the call in `explode_corpse` are gone". Code: no
  `MarkPlantedExplosive` anywhere in `src/xrGame/xrRazom` or the scripts; `explode_corpse` has no such
  call. `docs/designs/world/xrr_living_fire_fixes.md` gate G15 (host Dragon's Eye, peer sees both
  explosions) recorded **pass**. Memory item stale.
- **N14** Doc §5 "`hit_type[id] = s_hit.type`, `de_roll[id]`…" as separate tables. Code: one record per
  victim with fields (`records[id].hit_type` …) and also `hit_bone`. Settled by code; cosmetic.
- **N15** Doc §6b: "`FOUNTAIN` flag" in the table. Code: no `FOUNTAIN`; §13 already says so. Settled.
- Not a contradiction: `SK`'s `skills:scavenge` verb is absent from the doc (added later).

## 6. Test status
- Doc status: first GAMMA run 2026-10-02 (host + 1 peer); seen: §11 checks 1–5 and 9, Dragon's Eye
  one-shots (8) and corpse explosions, `pba:bleed` accepted (part of 10); not shown 6, 7, 11, 12; "two
  faults from that run are fixed in §13 and not yet re-run".
- Memory: same list (Miser's Skull, Claw meat, Beacon, peer Dragon's Eye explosion + one-shots, nothing
  from host's belt, `pba:bleed` accepted); not shown: lethal-bone ordering, second peer's refused corpse
  request, haru strength, "no-factor unchanged"; Thistle HUD guard and zero-amount bleed skip "written
  after that run, not deployed or run". Records agree.
- `xrr_living_fire_fixes.md` G15 pass covers the host-side Dragon's Eye explosion seen by the peer.
- **Ask the user:** have the Thistle HUD guard and the zero-amount bleed skip been run since? Any run of
  checks 6, 7, 11, 12? Was `skills:scavenge` ever exercised? → decides the † on the section.

## 7. Suspected code defects (list only)
- `PBA` `host_bleed` invulnerability test uses `victim:relation(avatar) ~= game_object.enemy`, while
  the C++ relayed-hit rule uses `CEntityAlive::is_relation_enemy`. Possibly different predicates
  (Lua relation vs engine goodwill/community enemy test). Low confidence; same intent.
- `PBA` `route_perk_dispatch` host branch declines **every** table (incl. on-hit, death) under a peer's
  identity, and scales only the two creature before-hit tables. Intended per doc. None.
- `SK` `skills:scavenge` handler uses `level.object_by_id(obj_id)` without the `< 65535` / `~= AC_ID`
  bound the PBA handlers apply; `npc:alive()` refusal makes the host actor (alive) safe. Low; no defect.

## 8. Wrong code comments
- None found in `NH` hit-scale code, `PBA`, `SK`.
