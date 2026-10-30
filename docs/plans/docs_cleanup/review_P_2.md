# Review P, part 2 — player_sync.md: PDA ranking onward, faction/goodwill/disguise, engine-doc edits

Independent phase-4 review. Scope: "The PDA ranking", "Statistics", "Faction, goodwill and disguise",
the Equipment head-torch paragraph, and the `docs/engine/actor-avatar-npc.md` /
`docs/engine/render-physics-anim.md` edits. R1–R7 are in `review_P.md`.

**R20 — error (minor).** The player's record → Statistics, first paragraph.
- Doc says: the peer's own death callbacks "count a kill by its player (`patch_motivator_death_dispatch`)".
- Code does: the peer's own kill is credited because the host's `send_npc_died`
  (`sync/xrr_alife_send.cpp`) sends the killing peer `XRR_ITEM_DEST_SELF`, which the peer's
  `NPC_DIED` reader (`net/xrr_rpc_alife.cpp`) decodes to `Level().CurrentEntity()`; vanilla
  `death_callback` then dispatches normally. `patch_motivator_death_dispatch`
  (`xrr_patch_common.script`) does something else: it fires `npc_on_death_callback` when the killer is
  an *avatar* (`IsPlayerDummy(who:id())`), which vanilla's `IsStalker` gate drops, so listeners that
  credit a peer see the kill.
- Suggested fix: "`NPC_DIED` carries the host's killer, and the killing peer gets its own actor as the
  killer (`XRR_ITEM_DEST_SELF`), so the peer's own death callbacks (`xr_motivator` →
  `game_statistics`, `bind_monster`) count the kill as in solo. When the killer is an avatar,
  `patch_motivator_death_dispatch` re-raises `npc_on_death_callback`, which vanilla gates on
  `IsStalker`, and `game_relations.online_npc_on_death` runs under the `IsStalker` swap
  (`patch_game_relations_avatar_killer`, `xrr_patch_common.script`)."
  (Note: the doc also says the swap applies "when the killer is an avatar on the host"; the wrapper is
  installed on every machine, not host-only. Drop "on the host".)

**R21 — style (dangling sentence).** The player's record → The PDA ranking, second paragraph.
- Doc says: "Vanilla `SetRank` / `SetReputation` already write the trader CSE on every change."
- Code does: true (`CInventoryOwner::SetRank` / `SetReputation`, `InventoryOwner.cpp`, write
  `trader->m_rank` / `m_reputation`), but the sentence connects to nothing in the new text; its only
  purpose was to retire the old "a peer never refreshes the CSE rank" claim. The rankings read avatars
  and the peer's own rank from client objects anyway.
- Suggested fix: name the vanilla anchor and say what it rules out, or cut: "The CSE rank is not the
  cause: `CInventoryOwner::SetRank` / `SetReputation` write the trader CSE on every change; the row
  froze only because it renders once."

**R22 — cut (duplicate).** Goodwill and relations, "An avatar inherits the actor's personal goodwill,
rebased" vs Decisions that stand.
- Doc says: section — "The community-to-community term is deliberately not compensated: a peer of
  another faction keeps its own faction's standing." Decisions — "The cross-faction community term is
  not compensated in the goodwill fallback."
- Code does: `xrr_proxy_goodwill_fallback` (`sync/xrr_relation_sync.cpp`) swaps only the
  community-goodwill term; matches both.
- Suggested fix: keep the reason in one place. Either drop the Decisions bullet, or shorten the section
  sentence to "(the community-to-community term is not compensated, see Decisions)". Same applies to
  "The avatar is the only source of truth for a peer's goodwill" (section opener) if Decisions carries
  it too — it does not today, so keep that one.

**R23 — error (minor).** Faction, goodwill and disguise → Disguise, step 1.
- Doc says: "once a second (`peer_report`), it reports its disguise community (`PEER_DISGUISE`) and its
  half of the suspicion formula (`PEER_DISGUISE_INPUT`)".
- Code does: `peer_report` (`xrr_patch_disguise.script`) polls at 1 Hz, but `ReportDisguise`
  (`PEER_DISGUISE`) is sent only when `character_community(db.actor)` changes, and
  `ReportDisguiseInput` (`PEER_DISGUISE_INPUT`) only while `gameplay_disguise.is_actor_disguised()`.
  The same poll also sends the true-faction change (`PEER_FACTION_CHANGE`). It runs only once the
  reporter is armed (`disguise_update_impl`).
- Suggested fix: "**Peer:** a 1 Hz poll (`peer_report`, armed by the restore) reports a community change
  (`PEER_DISGUISE`) and, while disguised, its half of the suspicion formula (`PEER_DISGUISE_INPUT`): the
  item factor and the spike, from its own MCM weights."

**R24 — error (minor).** Disguise, step 3.
- Doc says: `XrrDisguiseExposePenalty` "runs vanilla's `expose_actor` faction lines
  (`game_relations.change_factions_community_num`) and returns the reputation hit".
- Code does: `XrrDisguiseExposePenalty` (`xrr_patch_disguise.script`) returns 0 at once for an enemy
  catch or when the catching community is the true faction; otherwise it runs
  `game_relations.change_faction_relations(comm, true_faction, relation_hit)` (only under
  `alife/general/dynamic_relations` and the unaffected-faction checks) and then
  `change_factions_community_num(..., goodwill_hit)`, and returns `reputation_hit`. The doc names only
  the second line — the one already listed as suspect in Known gaps — and omits the relation hit.
  (The rep-hit question itself is the user's open decision; not re-raised here.)
- Suggested fix: "…which runs vanilla's `expose_actor` lines (the faction-relation hit under dynamic
  relations, `change_faction_relations`, and the goodwill hit, `change_factions_community_num`) and
  returns the reputation hit; an enemy catch, or one by the true faction, returns 0 and changes nothing."

**R25 — error (minor).** Disguise, paragraph after the numbered list.
- Doc says: "Companions are left out of suspicion and pinned friendly toward a disguised avatar
  (`ForceSetGoodwill`, `XRR_DISGUISE_ALLY_GW`); `disg_unpin_allies` undoes it on revert."
- Code does: `disg_eval_proxy` (`sync/xrr_disguise_sync.cpp`) also pins the **host's actor** toward the
  avatar (`ForceSetGoodwill(Actor()->ID(), proxy_id, XRR_DISGUISE_ALLY_GW)`), before any expose return;
  companions (`npcx_is_companion`) are pinned even without line of sight. `disg_unpin_allies` sets
  those entries to **0**, not back to their earlier value, and runs from `disg_cool_and_expire` as well
  as on revert.
- Suggested fix: "Companions and the host's actor are left out of suspicion and pinned friendly toward a
  disguised avatar (`ForceSetGoodwill`, `XRR_DISGUISE_ALLY_GW`); `disg_unpin_allies` resets those
  entries to 0 once the disguise cools or reverts."

**R26 — style + cut.** How the avatar applies state → Equipment, "A lit head torch comes back after a
gear restore; night vision does not."
- Doc says: the bold lead claims night vision does not come back; the body explains only the torch,
  then ends with "Bolt items follow [item_sync.md](item_sync.md#bolts)."
- Code does: torch half verified — `xrr_actor_lights` (`player/xrr_player_sync.cpp`) sets
  `XRR_LIGHT_HEAD_TORCH` in `PLAYER_EQUIPPED`, the avatar reads it into `m_xrr_want_torch_lit`
  (`xrr_peer_avatar.cpp`), and `XrrPendingRestore` (`player/xrr_pending_restore.cpp`) calls
  `xrr_restore_head_torch` when the holster pass ends (`m_holster_frames == 0`), which calls
  `item_device.toggle_torch` only if the slot-10 torch is not already active. Night vision: no code
  anywhere in `src/xrGame/xrRazom` or `xrRazom/gamedata/scripts` (no NV bit in the lights mask, no
  restore), so the claim is a true negative but a gap, stated only in a bold lead. The lights mask also
  carries `XRR_LIGHT_HAND_LIGHT` (slot-8 flashlight), unmentioned.
- Suggested fix: lead "**A lit head torch comes back after a gear restore.**"; move "Night vision is
  not restored after a gear restore (the lights mask has no NV bit)" to Known gaps → equipment if it
  is a gap the user wants tracked. Move the bolt cross-link out of this paragraph (it has nothing to do
  with lights) to the end of the Equipment section or the Weapons and throws section.

**R27 — style (imprecise wording).** `docs/engine/actor-avatar-npc.md`, "xrRazom: the relaxed stance
applies to every actor, solo included." (The paragraph's own "Crouch and climb keep the vanilla sets"
already limits the stance; what is missing is the relaxed-legs exclusions.)
- Doc says: `xrr_relaxed` "holds for a normal standing stance with no active item, …".
- Code does: `CActor::g_SetAnimation` (`ActorAnimation.cpp`) sets `xrr_relaxed` when
  `ST == &m_anims->m_normal` — the normal stance set (not crouch, not climb), moving or not — and
  the relaxed legs (`xrr_relaxed_legs_motion`) are taken only for flat locomotion: skipped on landing,
  turn, fall, jump and sprint, and while a full-body motion is set. "Standing" reads as "not moving",
  which would make the relaxed-legs clause contradictory.
- Suggested fix: "`xrr_relaxed` … holds in the normal stance (not crouch or climb) with no active item,
  …. It picks relaxed walk and run legs (`xrr_relaxed_legs_motion`; not on a landing, turn, fall, jump or
  sprint) and a lowered-arm torso …"
  The guide's Flags and stance paragraph ("for a normal standing stance") carries the same wording;
  fix both.

**R28 — error (minor).** `docs/engine/actor-avatar-npc.md`, "xrRazom: a full-body gesture presets the
whole body."
- Doc says: `CActor::xrr_full_body_motion()` "is consulted at the top of `CActor::g_SetAnimation`".
- Code does: it is read after the stance set, the strapped / binocular / relaxed flags and the moving
  index are computed, just before the legs selection (`MotionID M_full = xrr_full_body_motion();`,
  `ActorAnimation.cpp`). The same block also sets `m_xrr_gesture_playing` and ends an expired torso
  overlay (`xrr_stop_torso_overlay`), which the next paragraph relies on.
- Suggested fix: "is consulted before the per-part selection in `CActor::g_SetAnimation`".

**R29 — error (minor).** Goodwill and relations, "Every community-goodwill write is seen at the engine
setter."
- Doc says: "`s_change_depth` (a counter, because the host's apply calls `Change` inside the hook)".
- Code does: `RELATION_REGISTRY::ChangeCommunityGoodwill` (`relation_registry.cpp`) closes its
  `XrrCommunityGoodwillChangeScope` block *before* it calls `xrr_on_community_goodwill_written`, so the
  host's share (`share_with_peers` → `apply_to_peer` → `write_community_goodwill` → `Change(avatar)`)
  runs with `s_change_depth == 0` and opens a fresh, non-nested scope. The only code inside a change
  scope is the inner `Set`'s hook, which returns on its first line (`!is_delta && s_change_depth > 0`).
  No path nests the scope today; the "counter, not a flag" reason is the deleted design's (the ledger
  copied it, `xrr_peer_faction_goodwill.md` §2 "Why a depth counter"), and does not match the current
  ordering. A counter is still harmless.
- Suggested fix: drop the parenthesis: "Depth counters stop double reports: `s_change_depth` (the inner
  `Set` of a `Change`), `s_own_depth` and `s_apply_depth` (…)". If the user wants the reason kept,
  verify a nesting path first.

**R30 — error (minor).** `docs/engine/actor-avatar-npc.md`, monster abilities, `MONSTER_ABILITY_EFFECT`
bullet.
- Doc says: "`MonsterEffectType` …: gravi prepare, hit, end and wave; …".
- Code does: `MonsterEffectType` (`core/xrr_engine_bridge.h`) has `ME_GRAVI_PREPARE`,
  `ME_GRAVI_PREPARE_END`, `ME_GRAVI_HIT`, `ME_GRAVI_WAVE` — the "end" is the end of the prepare phase,
  there is no gravi end. The rest of the list matches (psy, vampire, stomp, polter flame / death /
  detect, `ME_CONTROL_HIT` from `CController::control_hit`, `ME_CONTROL_POWER_HIT` with
  `param1 = m_stamina_hit`). Note `ME_CONTROL_POWER_HIT` is sent from `CController::HitEntity`, not
  `control_hit`; the doc's wording ("and its power hit") does not say where, which is fine.
- Suggested fix: "gravi prepare start and end, hit, and wave (`ME_GRAVI_WAVE` goes to every peer)".

**R31 — cut (duplicate, two framings).** Goodwill and relations, "On the host, a write toward the
host's actor is shared …" vs Known gaps → Goodwill.
- Doc says: section — "A disconnected peer's row is left alone: a player not in the session gets no
  reward for a story it was not part of." (a rule). Known gaps — "goodwill gained while a peer is fully
  disconnected never reaches it." (a gap).
- Code does: `share_with_peers` (`sync/xrr_relation_sync.cpp`) iterates `peers()` only (comment:
  "Connected peers only: a disconnected peer's saved row is left alone"); by design.
- Suggested fix: keep it once, as the rule (section); delete the first sentence of the Known gaps
  Goodwill bullet, keeping "A peer-side writer outside a condlist that the host also runs would apply
  twice; …".

**R32 — error (incomplete mechanism).** `docs/engine/actor-avatar-npc.md`, "xrRazom: the avatar has a
deliberate no-op binder and is never saved."
- Doc says: "The host clears `flCanSave` on the avatar's CSE (`player/xrr_peer_proxy.cpp`), as on its
  items."
- Code does: `pin_proxy_online` (`player/xrr_peer_proxy.cpp`) clears `flCanSave` after
  `switch_online`, but on its own that does nothing for an actor-class CSE: vanilla
  `CSE_ALifeCreatureActor::can_save()` returns a hard `true`. It is xrRazom's engine edit in
  `src/xrServerEntities/xrServer_Objects_ALife_Monsters.h` (defer to `CSE_ALifeObject::can_save()`)
  that makes the flag count. `guides/session_lifecycle.md` ("Avatars never enter a save") states this;
  the engine doc, the home for engine facts, does not. The items' `flCanSave` is owned by
  `sync/xrr_possession.cpp` (`xrr_materialize_avatar_inventory`, transfer), not by the proxy file.
- Suggested fix: "…is never saved. `CSE_ALifeCreatureActor::can_save()` (`xrServer_Objects_ALife_Monsters.h`)
  defers to `flCanSave` instead of vanilla's hard `true` (identical for the real actor, whose flag is
  never cleared), and the host clears `flCanSave` on the avatar's CSE after `switch_online`
  (`pin_proxy_online`, `player/xrr_peer_proxy.cpp`), as `xrr_possession.cpp` does on its items." Then
  `session_lifecycle.md` can link here instead of restating.

**R33 — loss (question for the user).** Faction, goodwill and disguise; Known gaps; Decisions.
Items from `xrr_peer_faction_goodwill.md` (ledger) that are neither in the guide nor marked dropped:
- `in_condlist_replay` reads a global (`lua_getglobal`) at write time; it is not a call into Lua, so
  not a DLL → Lua → DLL loop (ledger §2, "one clause").
- Both own-scope wraps (`patch_reset_goodwill_own`, `xrr_patch_killing_friends.script`) are inert
  outside a session (`XrrIsClient() or XrrIsHosted()`) — verified in code.
- "Drift from before the fix is not repaired (a save at 750 vs 650 stays)" (ledger §4: "one line, or
  drop" — user's call, not a drop).
- Decision "Disguise `goodwill_hit` stays dead: making it work would turn it into a shared write"
  (ledger §3) — distinct from the unverified rep-hit question; the guide's Decisions do not carry it.
- Suggested fix: add the first two as clauses in Goodwill and relations; ask the user on the last two.
