# Ledger: docs/designs/peer-authority/xrr_peer_hit_callback_seam.md

Package N, target `docs/guides/npc_mirror_sync.md` (a "Hits on mirrors" section that **links** to
`docs/engine/actor-avatar-npc.md` "Hits" for the mechanism, plus Decisions and known gaps).

Paths: `NH` = `src/xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp`; `EB` = `core/xrr_engine_bridge.h`; `AAN` =
`docs/engine/actor-avatar-npc.md`. GAMMA MO2 root `D:\GAMMA` (from `build.local.ps1`), profile
`G.A.M.M.A`.

## 1. Verdict

**FOLD → `guides/npc_mirror_sync.md`**, but most of the mechanism is already in `AAN` "Hits" (steps 1–6,
draftsman on the peer, GBO, invulnerability, hit/death order — see `guide_check_N.md` §2). So in practice
**ABSORBED → AAN for the mechanism, FOLD → guide for the accepted misses, decisions and the GAMMA
consumer classification**. Phases 1, 2 (rev 3) and the echo (rev 2) are all built. Nothing unbuilt
remains as design. The body text (pre-rev-2 "Task", "Files to change", "Template", "Acceptance") is
HISTORY: overridden by revisions 2/3 and by the code.

`AAN` links this doc for "the accepted misses" (`AAN` "Before-hit callbacks run on both machines"); that
link must be repointed to the guide's new section at close-out.

## 2. Facts to fold (as the code does them)

### Peer send (`xrr_on_mirror_hit`, `NH`)
- Engine sites: `CAI_Stalker::Hit` (`ai/stalker/ai_stalker_fire.cpp`) and `CBaseMonster::Hit`
  (`ai/monsters/basemonster/base_monster.cpp`) call `xrr_on_mirror_hit(this, *pHDS)` and **return** when
  `xrr_peer_world()` — first thing in `Hit`, ahead of the invulnerability gate, for live and dead
  victims. (Gate is `xrr_peer_world()`, not a mirror-set test.)
- `xrr_on_mirror_hit` returns unless: manager exists, not host, session active, `xrr_is_npc_mirror(victim)`
  (true for corpses too), and `hit.who == Level().CurrentEntity()` (the local actor). A hit by anything
  else (NPC, explosion, zone) on a peer is dropped: nothing is relayed and nothing is applied locally.
- Then `raise_before_hit(victim, hit)` under a fresh `HitScales` buffer (`s_declared`, outer pointer
  saved/restored for re-entrancy), then writes `PEER_NPC_HIT` = `u64 my_snetid, u16 victim id,
  XrrHitWire(hit), HitScales trailer` and `send_to_host_reliable`. The wire carries the **original**
  hit (the `CScriptHit` mutations are discarded).
- `raise_before_hit`: only for a live `CCustomMonster`; requires `hit.who` to be a `CGameObject`;
  picks `_G.CAI_Stalker__BeforeHitCallback` for a stalker, else `_G.CBaseMonster__BeforeHitCallback`;
  calls it with `(victim, &CScriptHit(&hit), hit.boneID)`; return value ignored. **No invulnerable
  gate, no smart-cover gate, no corpse raise**, power is the relayed (unscaled) value.

### Host apply (`xrr_handle_peer_npc_hit`, `NH`; dispatched from `xrr_rpc_alife.cpp` `PEER_NPC_HIT`)
- Reads wire + trailer; short read → return. Attacker = the sender's avatar (`dummies().host_id(netid)`);
  0 → `![xrRazom] PEER_NPC_HIT: no proxy for peer … (pre-CLIENT_READY?)` and return. Target id 0
  ignored; non-`CEntityAlive` ignored.
- Dead target: if its physics shell is active, `applyHit(zero, dir, impulse, bone or 0, Strike)` (the
  ragdoll shove); return. No damage, no echo.
- Live: rebuild `SHit` with `who` = avatar. Invulnerability: `host_invuln && !is_relation_enemy(avatar)`
  → a **monster's** hit returns at once; a **stalker's** still goes through `Hit()` (its before-hit
  listeners run ahead of its own invulnerable gate). `host_invuln && enemy` → `set_invulnerable_direct
  (false)` for the one `Hit()`, restored if the target survived.
- `s_relayed = &scales` across `target->Hit()` (outer restored).
- **Echo only for an applied hit:** `applied = !(host_invuln && !bypass) && (health dropped ||
  (stalker && memory().hit().last_hit_time() changed))`. Then `PEER_NPC_HIT_ECHO` via `send_rpc_to
  (sender_netid)` (reliable: `XrrNetManager::send_rpc_to` → `m_rpc.send_reliable`; logs and drops when
  the peer is not connected) = `u16 id, f32 health_after, f32 max(GetHealthLost(), 0),
  XrrHitWire(original)`.
- Always ends with `xrr_request_relation_sync(avatar id)` (coalesced), whether applied or not.
- Host before-hit runs under the identity swap: `patch_before_hit_identity_swap`
  (`xrRazom/gamedata/scripts/xrr_patch_common.script`) wraps both `_G` functors; when
  `shit.draftsman` is a player dummy it calls the original under `call_with_player_identity` (`db.actor`
  and `AC_ID` → avatar). Install-failed line `[xrRazom][common] INSTALL FAILED: _G.<name> missing`.

### Peer echo (`xrr_handle_peer_npc_hit_echo`, `NH`; dispatched in `xrr_net_rpc.cpp`)
- Drops unless the target is `xrr_is_npc_mirror`, a live `CCustomMonster`, and `CurrentEntity` is a
  `CGameObject`.
- Health: `SetfHealth(max(health, EPS))` only if lower than the mirror's current (stream may be newer;
  `NPC_DIED` delivers death).
- eHit: monster — skipped for `bone == BI_NONE` or `health <= 0`; amount = `lost`; direction = hit dir
  into the victim's frame, inverted (as `CEntity::Hit`). Stalker — raised **also on a lethal or
  boneless hit** (vanilla stalker raises from hit memory before `inherited::Hit`); amount = `100 *
  wire.power`; world direction. `who` = the local actor's game object.

### Prerequisite guards (structural, in the tree)
- Script health writes refused on a remote-authored object or its corpse: `xrr_script_health_write_refused`
  (`mirror/xrr_mirror_registry.cpp`, logs `[xrRazom] script health write on <id> refused: …` at most
  1/s), used by `CScriptGameObject::SetHealth`/`ChangeHealth` (`xrr_health_writable`,
  `script_game_object.cpp`) and `SetHealthEx` (`script_game_object4.cpp`). Covers avatars too.
- Peer-side alife guards: `xrr_client_alife_create_blocked` (`alife_simulator_script.cpp` create /
  spawn paths) and `xrr_peer_release_blocked` (`EB`). Owned by another package; name only.

### Hit-scale trailer (see `xrr_peer_hit_scale.md` ledger)
- `PEER_NPC_HIT`'s last field is the `HitScales` trailer; documented in that ledger.

## 3. Decisions worth keeping
- **The raise is the host's echo, not a local raise** (rev 2): vanilla never applies a bullet on the
  shooter — the server applies it and broadcasts `GE_HIT`, and clients raise `eHit` on receipt. The
  local raise was one shot behind and read the host's `AI_INVULN` verdict.
- **Echo goes to the shooter only.** Vanilla broadcasts to every client; no mirror raises `eHit` for the
  host's own hits either. Widening both is an open question (known gap).
- **Before-hit at fire time on the peer, `eHit` on the echo** — vanilla's order.
- **Run the whole before-hit chain on a copy on the peer, discard it, relay the original.** Relaying the
  mutated hit would double every world mutation on the host (GBO's `set_health_ex`, invincibles).
  Fused mods (`haru_skills`, GBO, PBA, living fire) split cleanly: mutation half host, observation half
  hitter, host-side declines (`xrr_patch_skills`, `xrr_patch_pba`, `xrr_patch_npe_tutorial`,
  `xrr_patch_rostok_peace_zone`, `xrr_patch_nta`) drop the player-owned half on the host.
- **No invulnerable gate on the peer raise** (the mirror flag is the host's verdict against its own
  player); **no corpse raise** (a corpse shot is a ragdoll shove); **relayed power**, not rank/armour
  scaled; **no smart-cover gate** (peer can't see the host's cover state; over-grant accepted).
- **Health guard is structural** (one guard for every mod that writes victim health from a hit
  listener), never a per-mod patch (no `xrr_patch_arszi_bleeding`).
- **Helicopters get no peer `eHelicopterOnHit`**: a mirror heli's health is never synced
  (`HELI_STATE` = pose + flags), so the bar would be static. (The doc's second reason, "the heli binder
  ticks on a mirror", is stale — see contradiction N7.)

## 4. Open items / known gaps (→ guide known gaps)
- Accepted misses of the echo: a second stalker hit inside one tick whose loss armour absorbs (stamp is
  `dwTimeGlobal`); a `can_be_harmed = false` monster (health never moves). Vanilla raises for both.
- A before-hit veto or zeroed power on the host produces no echo, so no bar on the peer (intended).
- Peer raise over-grants before-hit procs to a stalker in a smart cover.
- Echo/`eHit` reach only the shooter; no mirror raises `eHit` for the host's or another peer's hits.
- Player-owned *mutation* half (haru melee multiplier, PBA damage perks) — now carried by the hit-scale
  trailer for consumers that declare it (see hit-scale ledger); undeclared consumers stay lost.
- `xr_combat_ignore` bribe cancel keys `who:id() == AC_ID`: true on the peer, false on the host → may
  disagree. Doc says "confirm in-game"; no record it was. → guide known gap, untested.
- Experience Framework NPC levels diverge (peer rolls `GetBaseNPCLevel` per mirror); persistence via
  `xrr_peer_mdata.register("experience_framework_savedata", {XP, skills_savedata, traits_savedata,
  tasks_manager, potion_xp_buff})` (`xrr_patch_experience_framework.script`) — belongs to
  session_lifecycle / gamma mod notes, not this guide; flag for the G/S owners.
- Heli health bar would need a health float in `HELI_STATE`.

## 5. Contradictions
- **N5** Doc body: "no new wire message", "No new `XrrMsgType`", local raise in `xrr_on_mirror_hit` with
  an `invulnerable()` gate, "bar lags one hit behind by design". Code: `PEER_NPC_HIT_ECHO` slot exists
  (`net/xrr_msg_table.h`); `eHit` raised only in `xrr_handle_peer_npc_hit_echo`; no invulnerable gate.
  Rev 2 already says so. Settled by code.
- **N6** Doc gates: `mgr->mirrors().is_mirror_or_corpse(id)` and `dummies().is_dummy_local(id)`, sites
  call it behind a mirror test with `ID()`. Code: engine sites gate on `xrr_peer_world()`, and
  `xrr_on_mirror_hit` tests `xrr_is_npc_mirror(victim)` (no dummy test; an avatar is not a
  `CCustomMonster`). Settled by code.
- **N7** Doc (Out of scope, heli reason 2): "the heli's Lua binder ticks on a mirror … `st.hit` can be
  live". Code: `CHelicopter::Hit` returns early on a peer after forwarding (`xrr_is_mirror_heli`), so
  `heli_binder:on_hit` never runs there; `patch_peer_heli_binder` (`xrr_patch_common.script`) marks a
  peer heli `initialized`/`is_story_heli`/`immortal`, so its xr_logic does not set up. Reason 2 stale;
  reason 1 (no health on `HELI_STATE`) holds.
- **N8** Doc "What actually runs": "`xr_logic` never sets up schemes on a mirror", `st.active_scheme` etc.
  nil. `AAN` "Callbacks past the binder gate": "A mirror's `net_Spawn` still runs `xr_logic` setup".
  **Settled by code: `AAN` is right, the design is wrong.** Vanilla `motivator_binder:net_spawn`
  (`xr_motivator.script`) calls `smart_terrain.setup_gulag_and_logic_on_spawn`, which falls through to
  `xr_logic.initialize_obj` when the smart has no `npc_info` for the NPC; on a peer
  `se_smart_terrain:register_npc` is a no-op (`xrr_patch_client.script`), so every mirror takes that
  path. `xrr_patch_client.script`'s own comment above its `try_switch_to_another_section` wrap says the
  same ("A mirror sets up its [logic] at net_spawn but never ticks it alive"), and that wrap refuses
  section switches for stalker/mobile storage on a peer. Consequence: the design's "pure notification"
  argument (every `issue_event` branch skipped) does not hold — see §8.
- **N9** Doc rev 2: eHit "skipped for a boneless or killing hit". Code: only for a monster; a stalker
  raises on both (matches vanilla stalker order). Settled by code.
- **N10** Doc gaps: `gameplay_silent_kills` and `grok_killing_friends_reduces_goodwill` "never count a
  peer's hit" (literal `id() == 0` on the host). Code: silent kills fixed by
  `configs/xrr_rewrites/xrr_silent_kills.ltx` (`XrrIsPlayerId` in both `gameplay_silent_kills` and Catspaw's
  `stealth_kill_detection`) + `xrr_patch_silent_kills.script` (peer `feature_enabled` → false; only the
  host judges) + `xrr_patch_stealth_kill_detection.script`. Killing friends: the mod's
  `npc_on_before_hit` still tests `id() == 0` (GAMMA copy), but the peer's own before-hit raise now
  records the aggression and `xrr_patch_killing_friends.script` runs `relation_kill_check` in the
  own-goodwill scope on both sides. Both gaps closed differently from the doc's "one rewrite entry
  each". Settled by code.
- **N11** `xrr_patch_silent_kills.script` header says the peer "raises the before-hit evaluator locally
  … so stealth_kill_detection would credit a silent kill on a mirror the host never killed", while
  `xrr_silent_kills.ltx` says "the credit goes to it (xrr_patch_stealth_kill_detection)". Consistent
  (peer doesn't judge; host judges and credits the peer). No contradiction; noted for the writer.

## 6. GAMMA consumer audit — checked against `D:\GAMMA` (profile `G.A.M.M.A`)
- Verified: `grok_bo` winning copy is `G.A.M.M.A. Close Quarter Combat` (enabled); its
  `npc_on_before_hit` calls `PBA_obh`, `set_health_ex(npc.health - life_remove)` / `set_health_ex(0)`,
  `PBA_odc`, `PBA_ohc`, then `shit.power = 0.0001`. ✔
- Verified: `55- Mutants Bleeding - Arszi` disabled; `G.A.M.M.A. Arzsi's Mutants Bleeding Fixes` is
  enabled and ships an **empty** `arszi_mutant_bleeding.script` (1 line), so bleeding is off. ✔
- Verified: `tasks_the_living_fire.script` (`403- New Tasks - iTheon`, enabled) `npc_on_before_hit` sets
  `shit.power = 0` and `npc:set_health_ex(1)`. ✔
- Verified: PBA winning copy `G.A.M.M.A. Artefacts Reinvention` (enabled, outranks mod 52); registers
  `monster_on_before_hit` `enable_enemy_on_hit`; post-hit `who:id() == AC_ID` present. ✔
- Verified: `grok_killing_friends_reduces_goodwill` `npc_on_before_hit` tests `shit.draftsman:id() == 0
  or has_info("npcx_is_companion")`. ✔
- Changed: `492- Fair Autocomplete Tasks Enhanced` is now **disabled** (doc lists its kill tracker as an
  enabled post-hit consumer).
- Present but not re-read: `haru_skills` (Skill System Balance copy), `xcv_phantoms`, Stealth Overhaul,
  Hit Effects (Wepl), Voiced Actor, Body Health System, AI Rework, `half_damage`,
  `hxf_tough_important_npcs`, `grok_additional_storyline_npc_invincible`, `grok_no_npc_friendly_fire`,
  `npe_gamma_tutorial_ammo_mcm`, `wepl_hit_effect`, `visual_memory_manager`,
  `grok_sin_allied_to_mutants`, `gameplay_peace_zone`, `tasks_brain_game`, `tasks_gambling_with_life`,
  `tasks_mystery_of_the_swamps`, `drx_da_main`, `momo_multihit_fix`. **Unverified** classifications.
- Recommendation: fold the classification as a short table in the guide's Decisions (or a gamma note),
  marked "as of the 2026-10 profile; re-run the sweep when GAMMA moves".

## 7. Test status
- Rev 2: "The local raise … committed (616b18ad7) and worked in-game". The echo model itself: no test
  statement in the doc.
- Rev 3 (before-hit on the peer): no test statement in the doc. Memory
  `project-perk-based-artefacts-investigation`: first GAMMA run 2026-10-02 saw a peer's PBA perks
  (Miser's Skull, Claw, Beacon, Dragon's Eye, one-shots) — which needs the peer before-hit raise; "the
  lethal-bone ordering (no log line records the echo)" not shown.
- Memory `project-living-fire-…`: gate for "stalker invulnerability gate (1b)" passed (the stalker
  branch in `xrr_handle_peer_npc_hit`).
- README: implemented. Doc acceptance items (enemy health bar, corpse raises nothing, invulnerable
  mirror shows no bar, bribe asymmetry, mirror AI unaffected) have no recorded run.
- **Ask the user:** was the echo model (Show Enemy Health bar current per shot, invulnerable story NPC
  shows no bar) checked in-game? Was the bribe asymmetry ever checked?

## 8. Suspected code defects (list only)
- `xrr_handle_peer_npc_hit` (`NH`): none found (the corpse and invulnerable-monster branches return
  before the relation sync; the echo gate matches its comment).
- Echo-raised `eHit` on a mirror runs `motivator_binder:hit_callback` with the mirror's set-up logic
  (N8), so `xr_logic.issue_event(..., "hit_callback", ...)` reaches the active scheme, `st.combat_ignore`
  and `st.hit` on the peer. Section switches are refused on a peer (`xrr_patch_client.script`
  `try_switch_to_another_section` wrap), and `AAN` already states hit callbacks run past the binder gate;
  whether any scheme's hit handler has another peer-side side effect is **not checked**. Low confidence;
  candidate row for `code_issues_to_revalidate.md`.
- `xrr_on_mirror_hit` drops every non-local-actor hit on a peer world creature, including a peer's own
  thrown grenade/explosive whose `who` may be the explosive object rather than the actor. Whether
  explosives' hits carry `who = actor` is outside this check; **unverified**, low confidence. Living
  Fire's runtime-explosives work (other package) owns it.

## 9. Wrong code comments
- `EB` declaration of `xrr_on_mirror_hit`: "For a mirror NPC or mirror corpse; the caller then returns
  without its own hit body." Accurate. None wrong found in `NH`.
