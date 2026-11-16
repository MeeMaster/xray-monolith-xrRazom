# Mirror story identity on a peer

Investigation only — no code changed. Evidence: peer log
`D:\Games\Anomaly GAMMA Peer\appdata\logs\xray_riabk.log` (session of 2026-09-22,
16:4x–17:08, still on disk at the time of writing).

## 1. Root cause: xrRazom's own task shadow claims the story id first

The stale binding is not a host/peer id divergence and not a leftover native CSE.
It is **our own shadow NPC**, spawned from the *same section* as the mirror.

Chain, in source:

1. `xrRazom/gamedata/scripts/xrr_net_client.script:547` —
   `xrr_create_shadow_npc` calls `sim:xrr_create_direct(section, …)` with the
   **host target's real section** (e.g. `jup_b19_freedom_yar`) to give a synced
   task's map spot something to anchor to when the target is not in peer alife.
   The id is a freshly minted peer id (29169, 29157, …).
2. base-game `se_stalker.script:75-78` — every alife
   create of a stalker (`xrr_create_direct` included; the gate it bypasses is the
   *spawn* gate, not the registration path) fires
   `SendScriptCallback("server_entity_on_register", self, "se_stalker")`.
3. `gamedata/scripts/axr_main.script:363-378` → `story_objects.check_spawn_ini_for_story_id(se_obj)`
   → the section's `story_id` field (`configs/creatures/spawn_sections_*.ltx`) →
   `story_objects.register(29169, "jup_b19_freedom_yar")`. The table is free at
   that moment (the previous mirror's release ran `unregister`), so **the shadow
   wins the binding**.
4. Moments later the mirror spawns at the host id —
   `src/xrGame/xrRazom/mirror/xrr_mirror_spawn.cpp:153-155`,
   `spawn_item(section, …, adopt)` with `adopt = xrr_adopt_host_id(...)`
   (`sync/xrr_mirror_map.cpp:79`) succeeding, i.e. client id == host id — and
   `story_objects.register` (`story_objects.script:6-13`) sees a **different**
   obj_id already holding the story id, printf's *"Multiple objects trying to use
   same story_id"* and returns **without writing `story_id_by_object_id[mirror]`**.
5. When the shadow is released (`release_shadow` → `server_entity_on_unregister`
   → `story_objects.unregister`, `axr_main.script:397`), the story id is removed
   from `object_id_by_story_id` as well. From then on **both directions are dead**:
   `get_object_story_id(mirror)` is nil and `get_story_object(sid)` is nil, for the
   rest of the session — nothing ever re-runs registration for a live CSE.

Log evidence (three independent confirmations, two positive and one negative):

| # | shadow created | mirror respawn | result |
| --- | --- | --- | --- |
| 1 | `17:03:34.088` id=29169 (L71082) | `17:03:34.321` host=20689 (L71373) | **refused** (L71372) |
| 2 | `17:05:56.799` id=29157 (L85343) | `17:05:57.067` host=19856 (L85625) | **refused** (L85624) |
| 3 | `17:01:23.505` id=29241 (L39764), **released `.685`** (L39984) | `17:01:23.770` host=19856 (L40068) | accepted — no refusal |

Row 3 is the control: the same two events in the same order, but with the shadow
gone before the mirror's claim, and the refusal does not happen. The window is
race-shaped, which is exactly why the symptom looked intermittent.

Consequence in the same log: the mod's dialog precondition prints
`sid: jup_b19_freedom_yar` at 17:00:28 / 17:00:29 (before any shadow existed) and
`sid: nil` from 17:03:45 onward — 17:03:45, 17:03:50, 17:03:56, 17:03:58, 17:06:29,
17:06:31, 17:08:03, 17:08:05, 17:08:13. Permanent, as described.

### Corrections to the brief's premise

- **Adoption is working.** `client=20689` equals `host=20689` in every mirror spawn
  for these NPCs; `xrr_adopt_host_id` never fell back, there is no
  `[idspace] taken locally` line for them, and the peer's native CSE was long gone
  (its id was free). The divergent id is a *third* entity we created ourselves.
- **`story_objects.unregister` is running correctly**, including for mirrors — that
  is precisely why the shadow can win the empty slot.
- **The header comment in `xrRazom/gamedata/scripts/mod_patches/xrr_patch_aysd.script:27-31`
  is slightly wrong** ("the peer still holds that id's old binding"). It is not a
  stale mirror binding; it is a live shadow's binding. That comment needs one
  line corrected when the fix lands.
- **Setting `m_story_id` on the mirror CSE (the brief's option b) would fix
  nothing visible.** That field feeds the *engine* story registry
  (`alife_story_registry`, reachable as `sim:story_object(sid)`), and every
  Anomaly-level consumer — `get_story_object`, `get_object_story_id`,
  `get_story_se_object`, `get_story_squad` (`_g.script:2678-2702`) — reads the
  **Lua** `story_objects` table instead. `get_story_squad` is literally
  `get_story_se_object`.

## 2. Blast radius

Counts in the flattened GAMMA merge (`D:\Games\Anomaly GAMMA Peer\gamedata\scripts`,
1103 scripts): `get_object_story_id` 48 hits / 31 files, `get_story_object` 174 / 24,
`get_story_squad` 70 / 13, `get_story_se_object` 30 / 9, direct `story_objects.*`
table reads 11 / 8.

Most of that is **not** peer-reachable: the bulk sits in NPC schemes
(`xr_meet`, `xr_combat_ignore`, `xr_danger`, `dynamic_news_manager`,
`sim_squad_scripted`), and a mirror's `shedule_Update` is gated in the engine
(see the comment at `src/xrGame/xrRazom/core/xrr_engine_bridge.h:44-51`), so the
mirror's Lua schemes never run on the peer. What *is* reachable runs on the
peer's own actor/UI side:

1. **Dialog preconditions and effects** — the machine showing the dialog is the
   peer. Proven case: 451-FreeStalkerLhan's `is_message_receiver`
   (`aysd.script:24`, `:94`), which is the whole reason "Ashot and Yar's Special
   Delivery" cannot be driven by a peer. Same shape:
   `xr_conditions.script:3320` (`is_story_object`, used from dialog XML) and
   `AGDD_voiced_actor.script:1256` (unique-NPC voice lines degrade to generic).
   (`xrr_patch_aysd.script:62` is *not* affected — it runs inside
   `xrr_use_intent.dispatch`, host-side, against the host's table.)
2. **PDA taskboard** — `pda_taskboard.script:155` `add_by_sid("esc_m_trader")` /
   `add_by_sid("red_tech_forester")`: Sidorovich and the Forester are added to the
   board's NPC list *only* by story id. On a peer they silently drop out of the
   taskboard.
3. **PDA contact/stats filters** — `pda.script:481`,
   `xrr_patch_pda.script:585` (our own code reads
   `story_objects.story_id_by_object_id[se.id]`).
4. **Task functors** — `task_functor.script` (6 `get_story_object`, 27
   `get_story_squad`), `xr_effects.script` (71 `get_story_object`),
   `xr_conditions.script` (26). These run on the peer through `check_task`; the
   target half is already shielded by `xrr_patch_task_guards` /
   `xrr_resolve_synced_target`, but title/descr/condition functors that resolve a
   *different* story NPC are not.
5. **The reverse direction is worse than nil.** While a shadow holds the binding,
   `get_story_se_object(sid)` returns the **shadow's** server object — pinned
   offline, empty, at a synthetic position — and `get_story_object(sid)` returns
   nil (the shadow never onlines, so `level.object_by_id` misses). An effect that
   creates an item into `get_story_se_object(sid).id`, or reads
   `:has_info()` off it, targets the dummy.
6. **Currently masked by the sibling gap:** `surge_manager.script:1332` (inside
   `kill_objects_at_pos`, reached from `end_surge` → `kill_all_unhided`, which the
   peer *does* run — `xrr_patch_weather.script:357-358` calls the original) and
   `psi_storm_manager.script:504` treat "no story id" as "killable". Both do not
   kill mirrors today only because the same loop then needs `se_npc.group_id` to
   resolve to a squad (`surge_manager.script:1337-1340`,
   `psi_storm_manager.script:509-511`), and a mirror's `group_id` is 65535 (§4).
   *No longer current:* with squad rows a mirror in a squad the peer holds carries
   the host squad id (`xrr_peer_link_members`), and the peer no longer runs either
   sweep while connected (`hold_npc_sweep`, `xrr_patch_weather.script`).

## 3. Fix

### Recommended: the shadow never owns a story identity (one line, our file)

In `xrr_create_shadow_npc` (`xrr_net_client.script:547-554`), immediately after
`xrr_create_direct` returns and beside the existing `XrrAlife():PinShadow(se.id)`:

```lua
    -- A shadow is a map-spot anchor, not the NPC. It spawns from the target's
    -- real section, so the base register (axr_main → story_objects) hands it the
    -- section's story id and the mirror's later claim is refused for good.
    story_objects.unregister(se.id)
```

Correct in both branches of `story_objects.unregister` (`story_objects.script:15-23`):

- the shadow's register **succeeded** → `story_id_by_object_id[shadow]` is set →
  branch 1 clears both maps, leaving the slot free for the mirror;
- the shadow's register was **refused** (a mirror already holds the id) →
  `story_id_by_object_id[shadow]` is nil, and branch 2 looks up
  `object_id_by_story_id[shadow_id]` with a *numeric* key, which can never match a
  story-id string key → **no-op**. The mirror's binding is not touched.

Why this one:

- **It states ownership, and it matches an existing xrRazom precedent.** The
  squad beacon (`sync/xrr_squad_sync.cpp:56`, `BEACON_SECTION = "xrr_squad_beacon"`)
  is a bespoke, identity-less section for exactly this job. The shadow is the same
  kind of object built the other way — reusing a real section — and therefore
  inherits an identity claim that belongs to the mirror. This restores parity.
- **Peer-only by construction.** Shadows exist only on peers; host and solo never
  execute this path, so baseline behaviour is byte-identical with no gate to write.
- **No patch file, no wiring.** It lives in xrRazom proper
  (`xrr_net_client.script`), so none of the three conventions in
  `reference-xrrazom-patch-wiring` apply.
- **Section-agnostic.** It fixes the whole class (any shadow section carrying a
  `story_id`, including squad sections — see §4), not the two NPCs observed.

Caveat, checked rather than assumed: this removes the accidental side effect where
`get_story_object` / `get_story_se_object` / `get_story_squad` could resolve to a
shadow. Nothing depends on it. Every xrRazom script read of the story table is
either host-side (`xrr_patch_aysd.script:70`) or about objects shadows are never
created for — `xrr_patch_common.script:690`/`:703` (bar arena boxes),
`xrr_patch_meet.script:200` — and
`xrr_patch_quest_story_dialogs.script:104`'s `get_story_squad` is already nil on a
peer for the separate reason in §4. The task-anchor path uses the id
`xrr_resolve_task_anchor` returns directly, never the story table.

### Rejected: make the mirror's claim authoritative (brief's option a)

Wrapping `story_objects.register` in a peer-gated patch so a mirror evicts the
incumbent (`unregister(old)` then `register`) also works, and the eviction *must*
be an `unregister` — plain assignment would leave
`story_id_by_object_id[shadow]` set, and the shadow's later release would then
wipe the mirror's binding. But it is strictly more machinery (new
`xrr_patch_story_objects.script`, a base-function override, a role gate) to repair
a state the recommended fix makes unreachable. Two mechanisms for one concept is
the smell [CONTRIBUTING.md names](../../CONTRIBUTING.md#before-you-change-something); keep one.

Keep it in the back pocket if a *second* non-mirror claimant ever appears that we
do not own — the only other peer-side `xrr_create_direct` callers are
`xrr_patch_client.script:343` (explicit-id restores and `level_changer` sections),
neither of which is a section-duplicating stand-in.

### Structural follow-up (option c): give the shadow its own section

The beacon precedent argues for more than the one-liner. A bespoke
`xrr_task_shadow` section in `configs/mod_system_xrr_proxy.ltx` (where
`xrr_squad_beacon` already lives) would make the shadow identity-less **by
construction**, closing every section-inherited side effect at once rather than
`story_id` specifically — today `se_stalker:on_register`
(`se_stalker.script:75-101`) also files the shadow into `db.offline_objects`,
calls `brain():can_choose_alife_tasks(false)` and, when the entity carries a
`logic/smart_terrain` spawn_ini, registers it with a smart terrain
(`on_unregister` then unregisters it). Those are inert for a section-spawned
shadow today — a `spawn_item` CSE has no spawn_ini, which is exactly why
`check_spawn_ini_for_story_id` falls through to the section's `story_id` field —
but they are the same class of borrowed identity, and it is the section that
carries them.

Cost: a new section, plus the two `se:section_name() == section` dedup compares
(`xrr_net_client.script:539`, `:665`) must move to a stored target section in
`xrr_shadow_dedup` instead of the spawned entity's own. Open question the section
would have to answer: whether the map spot's icon/name still renders correctly
for a generic visual, which is the reason the real section was used in the first
place — verify before committing to it.

Ship the one-liner now (it is minimal, peer-only and verified); keep (c) as the
structural pass, which the shadow-churn item in §5 points at from the other side.

### Rejected: C++ / CSE-side (brief's option b)

See §1 — wrong registry. Nothing in Anomaly's Lua reads it.

## 4. The squad gap (SUPPORT_STATUS follow-up #11): two problems, one ordering constraint

**Two problems.** Story identity is a *name collision* in a Lua table, caused by
an entity we create; the data exists on the peer and is simply claimed by the
wrong object. Squad identity is *missing data*: `group_id` is assigned nowhere
under `src/xrGame/xrRazom/` (grep: zero hits), `PendingMirrorSpawn` has no squad
field, and there is no `CSE_ALifeOnlineOfflineGroup` on the peer under the host's
squad id for `get_object_squad` (`_g.script:2455-2465`) to return. Neither fix
touches the other's mechanism.

They do share a theme — a mirror is a body without world-model bindings — and,
more usefully, an **ordering constraint**:

- Any future squad work that spawns a real squad CSE on the peer from the host's
  squad section will hit **this exact collision class**: squad sections carry
  `story_id` (confirmed: `story_id` appears in the `configs/misc/squad_descr/`
  set across ~29 level files) and `sim_squad_scripted:on_register` fires the same
  `server_entity_on_register` callback (`sim_squad_scripted.script:1006-1014`).
  So the story-identity guard is a prerequisite for the squad fix, not a parallel
  task.
- Conversely, **landing squad identity before story identity is actively
  dangerous**: `surge_manager.script:1305-1345` skips a mirror today only because
  `sim:object(65535)` is nil. Give mirrors a resolvable squad while their story id
  is still nil and the peer's own surge sweep becomes able to kill or zombify
  story NPCs' mirrors locally — a desync that the host will not agree with.
  *No longer current:* squad rows did give mirrors a resolvable squad, and the
  peer's sweep is now held instead (`hold_npc_sweep`), so this ordering hazard is
  gone; see [world_sync_creatures.md](../guides/world_sync_creatures.md).

- **The surge sweep is one instance of a class.** Anything a peer runs that asks
  a mirror about its squad takes the no-squad branch today, and some of it is
  safe only because of that. Second known instance (added 2026-09-24): G_FLAT's
  Individualy Recruitable Companions hides its recruit options behind
  `not_a_one_man_squad` → `utils_obj.get_squad_count`, which reads 1 for a
  mirror. Once a mirror has a squad, the options appear on the peer and it runs
  the mod's local `stalker_cloning_utility.clone_stalker`. The create gate
  refuses the squad spawn, `alife_create` returns nil, and `create_one_npc`
  indexes it inside a dialog action: a script error.

  So the squad pass must audit every squad-membership caller before landing,
  not only the known ones: `get_object_squad(`, `get_squad_count(` and
  `.group_id` hit ~113 lines in 47 loose scripts of the GAMMA merge and ~156
  lines in 46 base scripts. For each, decide what the peer should do once the
  squad resolves.

  For IRC the answer is a host path, not a new verb family. Route the peer's
  choice through the existing companion delegation (`__companion_add` over
  `SendQuestAccept` with the dialog's NPC-lock host id). The host clones the
  NPC, releases the original, then runs the same add path on the clone, so IRC
  follows whatever companion model vanilla recruiting has by then. The host
  re-checks the cap itself: the peer's `axr_companions` table is empty, so
  `is_room_for_one_in_actor_squad` always passes there. The paid variant has
  already taken the peer's money (`take_guard_money_N` runs before the recruit
  action), so a refusal needs a refund to that peer — its one host→peer
  message. Nito's package 09 host handler (checks, busy flag, refund) is the
  reference; see `docs/gamma/nito_pack_triage_2026-09-21.md` §4.9.

Recommended order: story identity first (one line, above), squad identity as its
own design pass afterwards. Note also that the squad fix cannot be satisfied by
pointing `group_id` at the existing beacon: callers do `squad:squad_members()`,
`:commander_id()`, `:get_squad_community()` (e.g. `utils_obj.get_squad_count`
at `utils_obj.script:364-374`), which an `xrr_squad_beacon` CSE does not have.

## 5. Follow-ups noticed, not chased

- **Shadow churn.** Shadows are created and released within the same tick, over
  and over: `created id=29241 … 17:01:23.505` → `released superseded id=29241
  host_id=19856 live=29240 … .685`; the same `live == created_id - 1` pattern
  recurs at 29197/29198, 29157/29158, 28920/28919, 29162/29161. Something
  resolves the anchor a second time immediately after creating a shadow and
  supersedes it with a different object. Each cycle is a collision window (and a
  wasted alife create + release); worth a look at the creation ordering in
  `xrr_resolve_task_anchor` / `xrr_resolve_synced_target` independently of this
  fix.
- `xrr_patch_aysd.script`'s header comment needs the one-line correction from §1.
- A task whose target is a **squad** would send a squad section, and the same
  `xrr_create_direct` call would then create a `sim_squad_scripted` that claims
  the squad's story id the same way (`sim_squad_scripted.script:1006-1014`). Not
  observed in this session; the recommended fix is id-based, so it covers it.

## 6. How to verify in-game (peer side)

1. Talk to Yar (or Ashot) right after joining — the mod's precondition logs
   `sid: jup_b19_freedom_yar`, and there is no refusal line yet.
2. Walk away until the peer log shows the mirror released, then wait for a
   `[xrRazom][shadow] created section=jup_b19_freedom_yar id=…` line, then walk back.
3. Acceptance: the `[xrRazom][Client] MirrorSpawn: host=20689 → client=20689` line
   has **no** `Story Objects | Multiple objects trying to use same story_id`
   immediately before it, and the next talk logs `sid: jup_b19_freedom_yar`
   instead of `sid: nil`.
4. Grep-able as: `grep -n "Multiple objects trying" <peer log>` returning nothing
   for the session.
