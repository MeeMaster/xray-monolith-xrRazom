# Ledger: docs/designs/features/xrr_wounded_rescue.md

Package P, cluster 3. Target `docs/guides/player_sync.md`, section "Wounded and rescue". `W` =
`src/xrGame/xrRazom/sync/xrr_wounded.cpp`; `WH` = `sync/xrr_wounded.h`; `WS` =
`xrRazom/gamedata/scripts/xrr_wounded.script`; bare `*.script` = `xrRazom/gamedata/scripts/`; a bare
engine file is in `src/xrGame/`.

## 1. Verdict

**FOLD → `guides/player_sync.md` (Wounded and rescue).** Stages 1–3 are built (`W`, `WH`,
`ui/xrr_wounded_render.cpp`, `WS`); the replication model was later rebuilt (the wounded flag rides
`XRR_MSTATE_WOUNDED` in `PLAYER_STATE`, ENTER/EXIT are news only), so the design's §5 wire table and
join-seed are **superseded** by the tree, and its §6 rescuer "no special animation" by
`xrr_rescue_animation.md` → `xrr_rescue_first_person.md`. Stage 4 polish (transition clips,
vignette/heartbeat, world marker over downed players, MCM sliders for the tunables, NPC
deprioritization) is not built and nobody has asked for it: a known-gaps line at most, no proposed doc.
The guide's existing section already holds the five-step flow; what this source adds is the numbers,
the arming rule, and the entry/exit details below.

## 2. Facts to fold

### State and arming
- **Owner-authoritative.** Each machine owns its own actor's wounded state and the rescue grant;
  everything remote is presentation (`WH` header; `W` `s_wounded`). **[in-guide: Wounded and rescue]**
  (implicit in steps 1/4); one explicit sentence is **[missing]**.
- **Armed** (`W` `armed()`): `xrr_wounded_debug` gate on → armed; else needs an active session and
  rule `xrr_rescue`; the host additionally needs `xrr_has_active_peers()`; a connected peer is always
  armed (host + itself ≥ 2). **[in-guide: Decisions that stand]** states "at least 2 connected
  players" as a decision; the mechanism (host-only peer check, debug override, rule) is **[missing]**.
- **Tunables, all in `W`'s constants block** — **[missing]** except the three marked:
  `XRR_WND_ENTER_T 0.10` (entry), `XRR_WND_FLOOR_HP 0.10` (lethal-clamp landing),
  `XRR_WND_EXIT_T 0.20` (self-recovery exit, hysteresis), `XRR_WND_REVIVE_HP 0.30`,
  `XRR_WND_REVIVE_RAD 0.30` (radiation ceiling after a rescue), `XRR_WND_DMG_SCALE 0.12`,
  `XRR_WND_INVUL_S 2.0`, `XRR_WND_BLEED_OUT_S 60` **[in-guide]**, `XRR_WND_MOVE_SCALE 0.35`,
  `XRR_RESCUE_HOLD_MS 3000` **[in-guide]**, `XRR_RESCUE_DIST 2.5` **[in-guide]**,
  `XRR_RESCUE_REPLY_TIMEOUT_MS 5000`, `XRR_RESCUE_PICK_GRACE_MS 400`, `XRR_RESCUE_HOLD_SLACK 0.5`.

### Entry (owner)
- **Lethal clamp = the engine's dormant last-chance mechanism.** `xrr_wounded_on_condition_update`
  (`W`, called around `inherited::UpdateCondition()` in `CActorCondition::UpdateCondition`) re-asserts
  `CEntityCondition::xrr_set_last_chance(ENTER_T, FLOOR_HP, INVUL_S)` every tick while armed and not
  wounded, and all zeros otherwise, so a wounded (or unarmed) player dies as in vanilla. **[missing]**
  (guide step 1 says "clamps health to a floor"; the engine-side clamp itself is in
  `actor-avatar-npc.md` "last-chance clamp" — link, don't repeat).
- **Two entry causes.** A falling edge across `ENTER_T` (`prev > 0.10 ≥ new > 0`) enters as well as the
  clamp; cause byte `XRR_WCAUSE_LETHAL_CLAMP` when `new ≈ FLOOR_HP`, else `XRR_WCAUSE_THRESHOLD`
  (`W` `xrr_wounded_on_condition_update`). The cause is news/log flavour only (`WH`). **[missing]**
  (guide step 1 names only the lethal drop).
- **Script health writes** go through `xrr_wounded_on_external_health` at the top of
  `CActorCondition::UpdateCondition` (`s_pipeline_hp` baseline, `s_hit_credit` from
  `xrr_wounded_note_hit` in `CActor::Hit`). **[in-engine-doc: actor-avatar-npc.md "scripted health
  writes and the wounded seam"]** — guide should link, not repeat.
- **Save/load keeps a downed player down.** `xrr_wounded_on_local_actor_spawn` sets
  `s_entry_check_pending`; the first condition tick with HP > 0 enters wounded if HP ≤ `ENTER_T` and
  armed; the check is held, not consumed, while unarmed (peers reconnecting after a load) and dropped
  once HP is above `ENTER_T` (`W`). **[missing]** in the guide; `actor-avatar-npc.md` has it only as the
  known gap "a save made while downed loads downed". Contradicts the design (PW1).
- **`enter_wounded` (`W`) order:** set `CActor::m_xrr_wounded` → `use_HolderEx(nullptr, true)` (eject from
  car seat / mounted gun before the weapon block, so the block holsters what the exit restores) →
  `cam_Set(eacLookAt)` → `xrr_arm_invulnerable(INV_S)` (every entry, not only the clamp) →
  `SetWeaponHideState(INV_STATE_BLOCK_ALL, true)` **only** when alive and the current control entity,
  recorded in `s_weapons_blocked` (an unmatched unblock wraps the u8 slot refcount and locks every
  slot) → own netid into `s_wounded_netids` → `ENTER` edge → `xrr_wounded.on_wounded_enter`. **[missing]**
  except: seat eject / attach refusal **[in vehicle_sync.md]** (link only); "fully disarmed"
  **[in-guide: Decisions]**.
- **Wounded presentation, own machine:** third-person `eacLookAt`; input swallow list in `WS`
  `BLOCKED` (`kINVENTORY kARTEFACT kNEXT_SLOT kPREV_SLOT kUSE kDROP kACTIVE_JOBS kCAM_1..3 kWPN_1..6
  kQUICK_USE_1..4`) via `on_before_key_press` / `on_before_key_hold`; movement, mouse-look, torch and NV
  stay live; `on_wounded_enter` closes inventory, PDA and any dialogue. Engine gates on
  `m_xrr_wounded`: `XRR_WND_MOVE_SCALE` in the accel block (`Actor_Movement.cpp`
  `CActor::g_cl_CheckControls` block, beside `m_fCrouchFactor`), `CActor::CanAccelerate` and
  `CActor::CanJump` return false. Own-screen hint `st_xrr_wounded_hint` (`xrr_render_wounded`,
  `ui/xrr_wounded_render.cpp`). **[missing]** (guide covers none of the own-machine presentation).
- **Damage while wounded:** `xrr_wounded_scale_staged_hit` (`W`, wrapping `inherited::ConditionHit` in
  `CActorCondition::ConditionHit`) scales the staged `m_fDeltaHealth` increment by `DMG_SCALE`, never a
  heal and never the config-shared `m_fHealthHitPart`; `xrr_wounded_clamp_bleed` (`W`, from
  `CEntityCondition::UpdateHealth` — the `bleeding_speed` site) scales bleeding by the same factor, then
  caps it at `FLOOR_HP / BLEED_OUT_S` per **real** second (divides out `GetGameTimeFactor`). **[in-guide]**
  for the 60 s cap only; the damage scale is **[in-engine-doc]** (actor-avatar-npc.md) for script writes,
  **[missing]** for ordinary hits.

### Exit (owner)
- **Exit reasons** (`WH` `XrrWoundedReason`): `RESCUED 0`, `SELF 1` (HP ≥ `EXIT_T`, e.g. boosters or
  outfit regen — no plumbing, `ChangeHealth` heals while wounded), `DIED 2` (`xrr_wounded_notify_death`,
  from `sync/xrr_alife_send.cpp`; camera/weapon left to the death flow), `GATE 3` (unarmed: session
  below two players, rule switched off; `xrr_wounded_session_reset` on session end). Exit zeroes the
  clamp, restores `eacFirstEye` and undoes the weapon block only if `enter_wounded` issued it. **[missing]**
  (guide Decisions has "exits at current health when the session drops below that").
- **Local actor recreated** (`xrr_wounded_on_local_actor_spawn`): state is forgotten, not undone (no
  unblock on the fresh actor), no news edge, `xrr_wounded.on_wounded_exit(GATE)`, then the entry check
  above re-derives it. **[missing]**.
- **Lua side of exit** (`WS` `on_wounded_exit`): reasons 0/1 raise `xrr_on_actor_revived(reason,
  medkit_section)` for mods with their own health model (`xrr_patch_bhs.script`,
  `xrr_patch_arszi_psy.script` subscribe). **[in lua_api.md / modding_guide.md]**; guide should
  cross-link — **[missing]** link.

### Replication
- **The wounded flag is state on `PLAYER_STATE`:** `XRR_MSTATE_WOUNDED` = bit 31 of the movement word
  (`ai/xrr_ai_flags.h`), set by `derive_player_mstate` (`player/xrr_player_sync.cpp`, used by both
  writers, delta and `send_full`), read by `xrr_wounded_observe` in `handle_player_state`
  (`net/xrr_rpc_player_sync.cpp`) — the only writer of the remote set — and by
  `xrr_wounded_full_body_clip` for the crawl. **[in-guide: Wounded and rescue step 2]** (bit name, absolute
  on every packet, assigned not toggled). Bit number and `derive_player_mstate` as the shared writer are
  **[missing]** (one line).
- **`WOUNDED_STATE`** (`xrr_msg_table.h`, one row; reliable, `send_up_or_fanout`), leading sub byte
  (`WH` `XrrWoundedSub`): `ENTER 0` = `u64 snetid, u8 cause`; `EXIT 1` = `u64 snetid, u8 reason, u64
  rescuer (0 = none)`; `RESCUE_REQUEST 2` = `u64 rescuer, u64 target, str medkit_section`;
  `RESCUE_RESULT 3` = `u64 target, u64 rescuer, u8 granted, str medkit_section`. **[in-guide]** only as
  slot names; payloads **[missing]**; design table is wrong (PW2).
- **Routing** (`W` `xrr_wounded_handle_msg`): host relays ENTER/EXIT to everyone but the sender
  (`relay_raw_reliable_except`); REQUEST/RESULT are directed — a peer sends up, the host forwards to the
  addressee's netid (`send_rpc_to`, payload = raw minus the type byte) unless it is the addressee
  itself. **[in-guide]** ("routed through the host"); the forwarding detail is **[missing]**.
- **ENTER/EXIT are news only:** per-machine toasts `st_xrr_news_down` / `_rescued` / `_recovered`
  through `news_manager.send_tip` (`WS` `on_peer_wounded` / `on_peer_recovered`; a died exit is left to
  the death news). Echo-guarded on the sender's own netid. A lost edge costs a toast, never state.
  **[missing]**; design says GAME_NEWS (PW3).
- **Party panel:** `XrrPlayers():IsPeerWoundedAt(i)` (`net/xrr_net_script.cpp`) → `xrr_peer_hud.script`
  tints portrait `255,80,80` and name `255,90,90` (dead wins). **[in-guide]** ("tints that player's
  portrait and name red").
- **Peer leaves:** `xrr_wounded_on_peer_left` (from `xrr_net_manager.cpp`) drops the netid. **[missing]**
  (one line).
- **Not persisted** in PeerDb (runtime only; re-derived from HP on load, above). **[missing]**.

### Rescue (rescuer side)
- **Target pick** (`W` `pick_rescue_target`): `HUD().GetPick()` (the same pick as
  `level.get_target_obj`), range ≤ 2.5 m, object is a local avatar (`dummies().is_dummy_local`), its
  netid is in `s_wounded_netids`, alive. A 400 ms grace rides out a momentary pick miss before arming.
  **[in-guide]** (2.5 m); grace **[missing]**.
- **F intercept:** `WS` `on_before_key_press` on `kUSE` calls `XrrPlayers():RescueKeyDown()`; true
  (a valid target, medkit or not) swallows F so `ActorUse` doesn't search the body under the teammate;
  release → `RescueKeyUp()` (clears `s_key_held` only; the next frame tears down). **[in-guide]** (held
  F); the swallow-without-medkit reason is **[missing]**.
- **Medkit pick:** `cheapest_medkit()` — cheapest `cost` among `medkit`, `medkit_army`,
  `medkit_scientic` in the inventory (`XRR_RESCUE_MEDKITS`); with `xrr_rescue_medkit` off the hold uses
  `""`. **[missing]** (the guide says only "its medkit").
- **Prompt and ring** (`ui/xrr_wounded_render.cpp` `xrr_render_wounded`, called from
  `CHUDManager::RenderUI`): `st_xrr_rescue_hold` with the bound use key's name, or
  `st_xrr_rescue_need_medkit`; a procedural ring (triangle fan on `hud\crosshair`, Sutherland–Hodgman
  clip at a water line) fills bottom-to-top with hold progress; radius is a fraction of screen height
  so it stays round off 4:3. **[missing]** in player_sync and in `coop_ui.md` (which holds only the
  party-panel tint, grep-checked), so it goes here; design describes a DDS texture crop (PW4).
- **Hold → request:** at `HOLD_MS` it sends `RESCUE_REQUEST`, sets `s_request_pending` with a 5 s
  reply timeout (no answer → a new hold is allowed), one request per hold. Any break (key up, no target,
  no medkit, request pending, rescuer downed) resets progress and cancels the gesture. **[in-guide]**
  partly; timeout **[missing]**.
- **Owner grant** (`W` `owner_handle_rescue_request`): granted iff `s_wounded` and
  `!AlreadyDie()` (not `g_Alive()`: a mod's absolute write can leave HP below zero until the next tick).
  On grant: HP raised to `REVIVE_HP` if lower, `ClearWounds()` (else the bleed eats the revive),
  radiation capped at `REVIVE_RAD`, `CActorCondition::ApplyItemEffects(sect)` when the section is
  non-empty, then `exit_wounded(RESCUED, rescuer, sect)`. **[in-guide]** (first request wins, flat HP,
  `ApplyItemEffects`); wound clear, radiation cap, `AlreadyDie` are **[missing]**.
- **Rescuer on result** (`W` `rescuer_handle_result`): only a grant with a non-empty section calls
  `xrr_wounded.on_rescue_granted(sect)` (`WS`), which removes that section, or falls back to any rescue
  medkit, via `itms_manager.relocate_item_from_actor`, logging if none is left. **[in-guide]** ("consumes
  its medkit only on a grant"); the fallback is **[missing]**.
- **Debug:** `xrr_wounded_debug <on|off|enter|exit>` (`console_commands.cpp` `CCC_XrrWoundedDebug` →
  `xrr_wounded_debug_cmd`) arms the feature solo and forces entry/exit. **[missing]**.
- **Log lines** (`W`): `ENTER cause=… hp=… rad=…`, `EXIT reason=…`, `RESCUE_REQUEST -> …`,
  `RESCUE_REQUEST from … -> granted|denied`, `REVIVE hp=… rad … -> …`, `RESCUE_RESULT …`,
  `peer … is DOWN|UP`. **[in-guide: Log lines]** for four; `REVIVE`, `RESCUE_RESULT`, `peer … is
  DOWN/UP` are **[missing]**.

### Crawl clips
- **`xrr_wounded.omf`** (`xrRazom/gamedata/meshes/actors/modded_stalker_animations/`) carries five clips
  renamed `xrr_wounded_idle`, `_walk_fwd`, `_walk_back`, `_walk_l`, `_walk_r`, picked by
  `xrr_wounded_full_body_clip` from `mcFwd/mcBack/mcLStrafe/mcRStrafe` (`W`), applied in
  `CActor::g_SetAnimation` (`ActorAnimation.cpp`) only when `xrr_full_body_motion()` gave nothing (a
  `PEER_ANIM` gesture is checked first), resolved with `ID_Cycle_Safe`, so a visual lacking them keeps
  vanilla. Local actor → `s_wounded`; any other actor → the mstate bit. **[missing]** in player_sync.
  Why curated: xrMPE's unprefixed copies sit only in `soldier_animation.omf` (military visuals) and
  `stalker_animation_new.omf` (referenced by nothing), so no actor visual resolved them — first run kept
  both bodies standing. **[missing-engine]** for `render-physics-anim.md` (neither engine doc mentions
  the `modded_stalker_animations\*.omf` wildcard, grep-checked): a visual whose motion refs include
  `stalker_animation.omf` loads every OMF in `actors\modded_stalker_animations\` right after it
  (`CKinematicsAnimated::Load`, `Layers/xrRender/SkeletonAnimated.cpp`), and an OMF
  outside it loads only for a visual whose motion refs name it. The guide's Gestures paragraph says
  "loads after every other bank" for `xrr_proxy_player.omf` only.

## 3. Decisions worth keeping

Already in the guide's "Decisions that stand" (**[in-guide]**): no give-up action; no one-shot deaths;
≥ 2 players, exit at current HP when dropping below; vanilla NPC targeting; rescue on held F; flat revive
not scaled by medkit tier; fully disarmed; no PvP/FF rules; bleed-out is the only failure clock; Bar
arena keeps vanilla death (**but see PW5: not implemented**).

**[missing]**, worth one line each:
- **Engine clamp, not a hand-rolled death veto.** The wounded entry drives
  `killing_hit_treshold` / `last_chance_health` / `invulnerable_time` (all 0 in Anomaly's `actor.ltx`) at
  runtime; zeroing them restores vanilla exactly. Damage is staged and applied on the condition tick, so
  that one seam sees the lethal delta before it commits.
- **Wounded is state, not an event.** It rides the movement word that picks the crawl, so state and
  pose arrive in one packet; ENTER/EXIT edges were demoted to news after an edge-plus-join-seed model
  lost races against avatar spawn. Do not reintroduce a join seed.
- **Owner grants, first request wins; the rescuer spends the medkit only on a grant.** No lock state
  to leak on disconnect, no double burn.
- **Bleed-out cap in real seconds:** the window is a teammate's run, so `time_factor` must not shrink
  it.
- **Torch and NV stay usable while wounded; crouch is not blocked** (the crawl override hides it).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Stage 4 polish: enter/exit transition clips (`idle_to_wounded_*` are the vanilla lying set, pose compatibility unverified), heartbeat/vignette, world marker over downed players, MCM sliders, NPC deprioritization | yes (none in tree) | — | guide known gaps, one line, or drop (user) |
| Bar arena "death is vanilla, no revive" not enforced: no arena test in `armed()` | yes (PW5) | — | UNSETTLED → ask user; §8b |
| Late-join sees an already-downed player crawling; two-rescuer race; hold-break resets; downed during level transition; death-while-wounded flow; no-medkit prompt | code exists | design header + journey §2: "still pending" / "not yet exercised"; journey §6 "everything in §5 and §6 not yet re-tested" after the mstate rework | §6 questions; if unconfirmed → guide † on those sub-points |
| ENTER cause is a heuristic (`fsimilar(new, FLOOR_HP)`) | yes | — | drop (news flavour only) |

The design's pending list (late-join marker, two-rescuer race, hold-break resets) is **duplicated** in
`docs/journeys/xrr_wounded_rescue_impl_results.md` §2 and §3.3 (out of scope; not folded).

## 5. Contradictions (prefix PW)

- **PW1 save/load re-entry.** Doc §3: "Spawning / loading / level-transitioning with low HP does NOT
  re-enter wounded". Code: `xrr_wounded_on_local_actor_spawn` sets `s_entry_check_pending`, and the first
  armed condition tick at HP ≤ 0.10 enters wounded (`xrr_wounded_on_condition_update`). Doc stale; code
  deliberate (journey §6.1). `actor-avatar-npc.md` agrees with code. **Settled: code.**
- **PW2 rescue payloads.** Doc §5: REQUEST = `u64 target_snetid, char[] medkit_section`; RESULT =
  `u64 target_snetid, u8 granted`. Code (`WH`, `W` `send_rescue_request` / `owner_handle_rescue_request`):
  REQUEST = `u64 rescuer, u64 target, str medkit`; RESULT = `u64 target, u64 rescuer, u8 granted, str
  medkit`. **Settled: code.**
- **PW3 replication model.** Doc §5: host keeps a wounded-set beside the dummy registry and seeds ENTER
  edges in Phase A; ENTER sets the avatar flag; GAME_NEWS wire. Code: no wounded-set on the host, no join
  seed; the flag is `XRR_MSTATE_WOUNDED` on `PLAYER_STATE`; ENTER/EXIT are local `news_manager.send_tip`
  toasts. **Settled: code** (guide already right).
- **PW4 progress ring.** Doc §6: `CUIStaticItem::SetTextureRect` crop of a DDS ring asset. Code:
  procedural triangle-fan ring clipped at a water line (`draw_ring`, `ui/xrr_wounded_render.cpp`), no
  texture asset. **Settled: code.**
- **PW5 Bar arena exception.** Guide Decisions: "The Bar arena keeps vanilla death"; `quest_task_sync.md`
  Bar arena: "death is vanilla: die and reload, no revive". Code: `armed()` (`W`) has no arena test and
  nothing in `xrr_patch_common.script` / `WS` disables the clamp in the arena, so with ≥ 2 players a
  lethal arena hit downs the player and a teammate can revive them. Doc §7 only *recommended* the
  exception. **UNSETTLED**: either the decision was never built (code defect, §8b) or the guide states a
  decision that does not hold. Ask the user.
- **PW6 thresholds (internal).** Doc §1/§7: wounded at "~20%", "lethal hit from > 20%". Doc §3 and code:
  ENTER 0.10 / EXIT 0.20. Journey doc still says "exit 0.30 > enter 0.20" (§9). **Settled: code.**
- **PW7 clip delivery (internal).** Doc §2 / Stage 0: curated `xrr_wounded.omf`; doc §9 drift check:
  "Delivery = bundled mod, no extraction". Tree: `xrr_wounded.omf` shipped, clips prefixed. **Settled:
  code** (§9 predates the failed run).
- **PW8 `m_xrr_wounded` on avatars.** Doc §4 / Stage 2: a flag on `CActor` set on avatars too. Code: set
  only by `enter_wounded` / `exit_wounded` on the local actor; avatars use the mstate bit. The `Actor.h`
  comment still says otherwise (§8a). **Settled: code.**

## 6. In-game test status (verbatim-ish)

- Header: "Stages 1–3 IMPLEMENTED 2026-08-01 … First host+peer run 2026-08-01 PASSED: wounded enter/exit
  both sides, healing, 3rd-person + input blocks, medkit consumption, PDA news, damage reduction + slow,
  one-shot protection. FAILED: crawl animations … fixed by shipping the curated `xrr_wounded.omf`;
  animation re-test + the remaining §8 details (late-join marker, two-rescuer race, hold-break resets)
  still pending."
- Journey §2: crawl "confirmed working after rebuild (user, same day)"; §6: 3-machine run, "#2 (live
  wounded broadcast) passed"; "Not yet re-tested in-game: everything in §5 and §6" (the mstate-bit
  rework and save-keeps-you-down).
- Questions for the user:
  1. Since the wounded flag moved onto `PLAYER_STATE`, has a player joining while someone is down seen
     them crawling (not standing) with the red party-panel tint?
  2. Has a two-rescuer race been run (one medkit spent, the other rescuer denied and keeping theirs)?
  3. Does a save taken while downed load downed (and not loop)?
  4. Does a host-side `xrr_rescue` off stand a downed peer up at low HP? (also in the options ledger)
  5. In the Bar arena with two players, does a lethal hit kill or down the player (PW5)?

## 7. Drop list

- §2 line anchors (`xrr_peer_avatar.cpp:961-966`, `EntityCondition.cpp:314-324`, …) and all of §9 + the
  drift check: line numbers, superseded slot values (`0xAA`, `0x9B`, proto 67/68).
- §1 requirement list (20 % numbers wrong), §2 bundle-delivery narrative beyond the one-line why.
- §4 presentation table rows already restated in §2 above; Stage-1–3 checklists; §5 join-seed and
  "AI_FLAGS byte is full" note (superseded); §6 DDS ring and `xrr_patch_wounded.script` consume
  precedent (that file is the NPC help-wounded dialog patch, unrelated); branch name
  `feature/wounded-rescue` off `develop`.
- §8 Stage 4 "Decouple from the xrMPE bundle — DONE early".

## 8. Code findings

(a) Wrong code comments:
- **The doc-reference sweep is already done.** The brief lists nine files citing
  `xrr_wounded_rescue.md` (`ActorCameras.cpp`, `ActorInput.cpp`, `Actor_Movement.cpp`,
  `core/xrr_engine_bridge.h`, `net/xrr_net_script.cpp`, `sync/xrr_wounded.cpp`, `sync/xrr_wounded.h`,
  `sync/xrr_wounded_view.cpp`, `ui/xrr_wounded_render.cpp`). `git grep -n "\.md\b\|docs/"` over those
  files (plus `ActorCondition.cpp`, `EntityCondition.*`, `ActorAnimation.cpp`, `xrr_wounded.script`,
  `xrr_loot_gesture.script`) returns **nothing**. The hits behind the brief are function names that
  contain `xrr_wounded_rescue_` (`xrr_wounded_rescue_hud_fov`, `_locks_input`, `_key_down/up`,
  `_hud`). No replacement needed at any of those sites. (`git log -S xrr_wounded_rescue.md -- src`:
  last removals in f9f299377 and c61513f02.)
- `Actor.h`, above `bool m_xrr_wounded`: "set by sync/xrr_wounded.cpp on the LOCAL actor (enter/exit) and
  on peer avatars (WOUNDED_STATE apply). Drives the g_SetAnimation crawl override, the movement clamp and
  the sprint/jump gates. Always false solo, so every branch on it is vanilla-inert." Wrong twice: avatars
  never carry it, and the crawl seam reads `s_wounded` / `XRR_MSTATE_WOUNDED`, not this flag; it also
  gates vehicle attach/exit now; "always false solo" ignores `xrr_wounded_debug`. Proposed:
  `// xrRazom: the local actor is downed (sync/xrr_wounded.cpp); avatars carry XRR_MSTATE_WOUNDED`
  `// instead. Gates the crawl speed, CanAccelerate/CanJump and vehicle attach/exit. False outside a`
  `// session unless xrr_wounded_debug forces it.`
- `core/xrr_engine_bridge.h`, block header "Wounded / rescue-teammate / Every seam below is inert unless
  the feature is armed (≥ 2 connected players, or xrr_wounded_debug)." Two problems: "armed" also needs
  the `xrr_rescue` rule, and the block now also declares `xrr_local_full_body_motion` and
  `xrr_on_outfit_worn_changed` (gestures — the outfit one runs solo too), `xrr_goto_cmd` and
  `xrr_peer_keeps_row_client_data`, none of which is wounded. Proposed: keep the header as
  `// Wounded / rescue-teammate: inert unless armed (a session with ≥ 2 players and the xrr_rescue rule
  on, or xrr_wounded_debug).` and give the two gesture declarations a `// Full-body gestures` banner of
  their own (the other two are misplaced too; a writer may move them to their own groups).
- `ActorAnimation.cpp`, `CActor::g_SetAnimation`, above the `xrr_wounded_full_body_clip` call:
  "wounded co-op crawl / rescuer gesture — the same full-body preset mechanism, for the local player's
  third-person body and peer avatars alike". The rescuer gesture reaches this seam only for the local
  body; avatars get it from `xrr_full_body_motion()` above. Minor; proposed: `// xrRazom: the wounded
  crawl (any actor) and the local rescuer's own kneel; a visual whose OMF set lacks the clip keeps the
  vanilla selection.`

(b) Suspected defects:
- **Bar arena not exempt** (PW5): `armed()` (`W`). Sure about the code (read + grep); whether it is a
  defect depends on the user's answer.
- **Rescue routing trusts payload netids:** the host forwards REQUEST/RESULT to the `target` / `rescuer`
  netid read from the payload, and the owner answers the `rescuer` field, not the sender connection
  (`W` `xrr_wounded_handle_msg`). Same shape as the save-gate ledger's finding; a forged request could
  only revive a downed player. Low.
- **`volatile bool s_hold_was_valid`** (`W`): the comment asserts an LTCG miscompile that was never
  root-caused; the memory note says the fix that worked was either `volatile` or the forced clean
  rebuild, unknown which, and the project has a known stale-obj trap. The `volatile` may be masking a
  build artefact rather than a compiler bug. Medium; revalidate with a clean build without `volatile`.

## 9. Stale claims in other docs

- `docs/journeys/xrr_wounded_rescue_impl_results.md` (out of scope): "Hysteresis (exit 0.30 > enter
  0.20)" (§6.1) vs code 0.20 / 0.10; §4 "A wounded player that … rides a save load arrives fresh … no
  re-entry" contradicted by its own §6.1; header links `xrr_wounded_rescue.md` (closeout_P (c) already
  lists it).
- `docs/engine/actor-avatar-npc.md` "Known gap: co-op lets a save carry the downed state" — this is the
  intended behaviour per journey §6.1 (quicksaving out of being downed was the bug). Package E should
  reword it from "gap" to fact, or the user decides.
- `docs/guides/player_sync.md` itself links `xrr_wounded_rescue.md` and `xrr_rescue_first_person.md`
  and `xrr_rescue_options.md` in "Wounded and rescue" — repoint/remove at phase 3.
- `docs/guides/quest_task_sync.md` "The Bar arena": "death is vanilla … no revive" — see PW5.
