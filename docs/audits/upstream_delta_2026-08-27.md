# Upstream delta review — through tag 2026.8.17 (written 2026-08-27)

Upstream: `themrdemonized/xray-monolith`, branches `all-in-one-vs2022-wpo` (ST) and
`all-in-one-vs2022-wpo-mt` (MT). Our merge base: `78d398f05` (2026-06-28, at tag
`2026.6.28`). Delta: ST +74 non-merge commits, MT tip is a same-day merge of ST
plus its own post-window commits. Nothing merged yet — this doc is the verdict.

Every diff in the take list was read first-hand; three subagent angles
(adversarial verify with `git apply --check` on every item, GAMMA mod-compat,
2026.5.15-pack cross-reference) are folded in, their load-bearing claims
spot-checked directly.

**Framing that matters:** of the recommended fixes, only the DXML pair is on the
ST branch — the rest are MT-branch-only commits whose bugs are not MT-specific.
This is a cherry-pick *from MT onto develop*; say so in the commit messages so a
later ST merge doesn't mistake them for duplicates.

## Take — recommended round, in order

1. **`676edc74e` — `CPatrolPoint::load_from_config` use-after-free.** Applies
   clean. Five-fold UAF verbatim in our `patrol_point.cpp:106-122`:
   `FormatString(...).c_str()` binds `LPCSTR` to a temporary `xr_string`
   (by-value return, `xrCore/log.h:27`) that dies at end of statement; every
   later use reads freed memory. Survives today only via MSVC's small-string
   buffer; any layout change turns it into a spurious "Missing key in patrol
   point" fatal on valid configs. Reached on every level load. Arguably the
   strongest single fix in the delta; surfaced by the adversarial pass.

2. **`f5e8df40e` — `CALifeSimulatorBase::unregister_object`: unconditional
   `scheduled().remove(object, true)`.** Applies clean. Mechanism verified end
   to end: every offline creature registers into the schedule registry;
   `add_online(obj, false)` (the normal squad-member online path,
   `alife_online_offline_group.cpp:295`) returns before `scheduled().remove` —
   so *online* members still sit in the registry, and releasing one left a
   dangling `CSE_ALifeSchedulable*` for `scheduled().update()` to walk. Online
   release is our main path (`xrr_release_entity` / GE_DESTROY) — the most
   xrRazom-relevant fix in the delta. Cosmetic option: pass
   `object->m_bOnline` instead of a hard `true` to keep the old DEBUG assert on
   the offline branch.

3. **`07aeb7466` + `68f29ced8` — visual/hit/sound memory null checks, one
   commit.** Both apply clean. `VERIFY` is a no-op in shipping builds, and null
   is reachable non-exotically (`unregister_in_group_senses` nulls all three
   pointers; `unregister_in_agent_manager` deletes the backing vectors;
   `reinit` nulls too). `07aeb7466` guards `remove_links` (fires on every
   GE_DESTROY via `CCustomMonster::net_Relcase`); `68f29ced8` guards the same
   family's *per-tick* member, `CVisualMemoryManager::update`
   (`visual_memory_manager.cpp:702`) — taking one without the other closes the
   cold path and leaves the hot one open. Still unguarded anywhere upstream:
   `visible_object()` at `visual_memory_manager.cpp:676`.

4. **`fedfc5f89` — burer tele-attack dangling `selected_object`.** Applies
   clean, and the new guard lands *above* our `xrr_tele_on_fire_t(...)` line —
   the fire RPC is correctly suppressed for a destroyed object instead of
   broadcasting a throw the peer can't reproduce. Reachable:
   `CBurer::net_Relcase` → `CTelekinesis::remove_links`. We destroy online
   objects on demand *and* sync telekinesis — this is our crash class. Upstream
   nit worth fixing while taking it: `selected_object ==
   smart_cast<...>(object)` matches when both are null; write the guard as
   `selected_object && selected_object == ...`.

5. **`e8b56364c` — `_SPAWN_ID(-1)` guard in spawn graph traversal.** Applies
   clean. Data-driven defect: shipped `game.spawn` leaves carry the -1 sentinel
   (only assigned when `m_wVersion > 79`). Correction from the first-pass
   verdict: this is the **new-game** path, not surges — `fill_new_spawns` is
   reached only from `CALifeUpdateManager::new_game`. Vanilla's own
   `fill_spawned_objects` already guards the identical case
   (`alife_surge_manager.cpp:60`); these two call sites just forgot. The
   traversal rolls global RNG, so "ST avoids it by sequence luck" is exactly
   right — anything of ours that consumes randoms before world creation flips
   the dice.

6. **`2180e9839` + `b07fff623` — DXML fixes, as one script-only commit.** Apply
   as the pair-diff (`git diff 2180e9839^ b07fff623 -- gamedata/scripts/...`,
   three script files, drop upstream's README hunk) — the revert only makes
   sense on top of the fix. Net: real DOM repairs (`insertBefore`/`insertAfter`
   parent tracking, `"+"` sibling selector phantom result, `removeElement`
   nil-parent guard), malformed-closing-tag strictness fully reverted (it broke
   sloppy mod XML). Zero divergence in those files on our side. Two riders:
   `insertFromXMLString` **changes its return type** (node+pos → pos only) —
   all eight callers in our tree discard the return, but a GAMMA dxml mod using
   the node would notice; and our workaround comment at
   `modxml_xrr_main_menu.script:37-39` becomes a false claim about the engine
   once the bug is fixed — clean it in the same commit (the workaround itself
   stays valid).

7. **`48fb2b417` — collision-damage hit callback resolved live — last, alone,
   with a retest.** Does **not** apply clean: one hunk in
   `PHSimpleCharacterInline.h` collides with upstream prerequisites we don't
   carry; the adaptation is one line — delete the
   `m_collision_damage_info.m_hit_callback = ...` assignment at `:134` (we
   already carry the `obj &&` guard above it). Two of my first-pass premises
   corrected by the adversarial pass: the per-`Calculate` `net_Find` cost is
   negligible (`Reinit()` clears `m_obj_id` every frame, so the lookup runs
   only on frames with an actual object contact, and `DamageInitiatorID()`
   already does the identical pattern), and the "only ctObject resolves"
   behavior change is itself a bug fix — today a static contact can fire a
   stale *object* callback with static-collision data. This commit is also the
   structural version of our own band-aid `53c875c4c` (manual
   `CollisionDamageInfo()->Reinit()` before `Calculate` in `UpdateObjectBox`).
   Retest: fall damage + burer/poltergeist throws against the actor, host and
   peer avatar.

Optional, own commits, lower confidence:

- **`92789218e`** — `CAI_Stalker::process_enemies` null guard, same
  visual-memory family. Applies textually but **will not compile**: it calls
  `objectsPtr()`, which doesn't exist in our tree — needs the one-line accessor
  added. Don't cherry-pick blind.
- **`460c3db38`** — `FS_Path` hardening in xrCore. Our `_set` concatenates a
  potentially-null `m_Root` and indexes `temp[len-1]` on an empty result;
  `_set_root` tests the *old* root's trailing separator. `_set` is the
  level-change path, our hottest co-op seam — but no concrete trigger was
  constructed from our data. Cheap, generic; take on the next convenient round.

## Do not take

- **`a3d8fc1b7` — `move_to_slot` activation control.** Skip stands, but on
  value, not the trap I first claimed: the "2-arg Lua call passes stack garbage
  as bool" theory is **refuted** — luabind's bool converter is
  `lua_toboolean(L, index) == 1` (`policy.hpp:270`), and Lua 5.1 reads an
  out-of-range index as nil → `false`, i.e. exactly today's behavior. All
  in-engine `GEG_PLAYER_ITEM2SLOT` producers are patched by the commit and
  xrRazom mints none, so the wire stays consistent too. What remains true: a
  feature with no consumer here, churning the actor event wire and a luabind
  signature for nothing. On a full merge, still audit `GEG_PLAYER_ITEM2SLOT`
  senders (ours included, should we ever add one).
- **`99b800551` — NLTP visibility-source-of-truth refactor** (+ its follow-up
  crash fix `2ce03162e`, which exists because the refactor shipped broken).
  Fails to apply in three files; largest `Actor.cpp/.h` conflict surface; adds
  per-actor state that would run on every peer avatar. Script-side it is *not*
  a break — `get_actor_ui_luminosity` stays as an alias.
- **Font atlas / crisp framelines / tab-icon UI wave** (~15 commits). Big
  surface, zero co-op value.
- **Per-NPC AI lever batch** (`set_hit_redirect`, `set_visible_enemy_bias`,
  `make_enemy_visible`, aim/vision setters, fire gates, vetoes, reload
  callbacks). No consumer on our side today; see "Watch" and the tip bug below.
  If a lever is ever wanted, take its standalone commit, not the tip file.
- **MT-only renderer work** (texture eviction + race fix, SSS bloom).
  `develop-mt` territory if ever wanted.

## Bug found in the merge candidate (report upstream)

At the ST tip, `CEnemyManager`'s ctor no longer initializes
`m_hit_redirect_max` / `m_hit_redirect_falloff` — a merge resolution displaced
the pair into `set_visible_enemy_bias()` (tip `enemy_manager.cpp:56-62`), while
`evaluate()` reads `m_hit_redirect_max >= 0.f` unguarded for every NPC. Both
source commits (`e578ee9a6`, `e8627039f`) are individually clean; the breakage
is purely their merge. Verified independently by the adversarial pass.
Consequences: cherry-picking a lever commit alone does *not* carry the bug —
only a full merge or taking the tip file does; and the upstream report is a
two-line fix (move the inits back to the ctor).

## Watch

- **`set_visible_enemy_bias`** parameterizes the hardcoded 900-actor/300-NPC
  "player magnet" bias in `CEnemyManager::evaluate`. If host NPCs classify peer
  avatars on the NPC side of that check (unverified), NPCs systematically
  prefer shooting the host over peers — this lever is the clean knob to
  equalize. Check when tuning combat against avatars.
- **`08ab22f9b`** — anomaly-restrictor rework; see the pack cross-reference
  below (it is the one genuine pack fix, and wants re-deriving, not copying).
- **`c602437d6`** — `on_loading_screen_dismissed` fix when
  `keypress_on_start 0`. Does not apply (our `GamePersistent.cpp` diverged);
  mod-compat only; also moves `resetMouseState` into the load path. Low
  priority.
- Already present in our tree via earlier routes (do not re-raise):
  `6acffef76` (`CSE_ALifeOnlineOfflineGroup::update` null checks), `49ef19d25`
  (`getDestroy()` guards in danger/item manager), and `25c89953c` is
  superseded by our broader `46937320f` best-item-cache clear in `OnItemDrop`.

## GAMMA 2026.5.15-pack cross-reference

GAMMA's stock engine is built from tag `2026.5.15` (`6a08e0905`; released as
"MT-TEST_2026.5.15" — upstream has no MT-TEST tag names). Our engine carries the
134-commit pack `2026.5.15..78d398f05` that GAMMA's stock engine predates — so
post-merge-base fixes *for that pack* are bugs we ship and GAMMA proper doesn't.

(Method: every removed line of every post-merge-base fix-shaped commit was
blame-attributed to its originating commit and intersected with the 134 pack
hashes; pure-addition fixes hand-reviewed. Key claims spot-checked directly.)

**Answer: exactly one post-merge-base commit fixes a pack-introduced defect —
and it's perf, not a crash.**

- **`08ab22f9b`** replaces the pack's anomaly-evasion `level.iterate_nearest`
  path (`f5c0303eb` + 3 follow-ups, 2026-05-26 — the pack author's own message
  on the original: "Too laggy") with a pre-filtered monster registry. Verified:
  our vendored `aaaa_script_fixes_mp.script` still carries the slow version
  (`anomaly_restrictor_iterate_func` line 868, `iterate_nearest` line 924), it
  ships to both host and peer, and GAMMA's stock engine has none of this system
  — the cost is 100% ours. ⚠ Don't cherry-pick verbatim: the replacement keeps
  live `game_object` refs in an id-keyed Lua table via
  `game_object_on_net_spawn/_on_net_destroy` — exactly the deferred
  id-keyed-queue shape that bites us on mirror churn and id recycling.
  Re-derive the registry with our lifecycle in mind.

Every other fix-shaped commit repairs either **vanilla-era code** (2019 Anomaly
import or pre-pack demonized commits — so GAMMA's stock engine has those bugs
too: the whole take list is in this class, including `fedfc5f89`, whose
defective burer caching landed 2026-05-11 and IS in stock 2026.5.15) or
**post-merge-base features we never shipped** (PDA spot menu, font atlas,
framelines, NLTP visibility, MT texture eviction). Net effect on priorities:
none of the take list is GAMMA-asymmetric — we and GAMMA stock crash the same
way until the fixes are taken.

**Unfixed pack risk found in passing:** `6992a1bca` "fix busyhands"
(2026-05-31, in our tree) deletes the non-savable-children filter in
`CALifeSwitchManager::remove_online` *and* the `--i; --n;` iteration
compensation after `alife().release(child)` in `add_offline_impl`
(`alife_trader_abstract.cpp`) — hunks verified. That sits squarely in the
offline-transition path we lean on, has no upstream fix, and GAMMA stock
predates it. Needs its own investigation (does `release` still mutate the
iterated vector → skipped children?). Task chip spawned 2026-08-27.

## GAMMA mod-compat angle

(Subagent pass over the delta's companion-gamedata and luabind surface; drift
claim verified directly.)

**Baseline:** our vendored repo-root `gamedata/` is byte-identical to the merge
base — zero local edits since the fork point. Every companion-script commit
below currently applies as a clean file copy. That won't stay true forever;
`aaaa_script_fixes_mp.script` is the file most likely to develop real conflicts
(four separate delta commits touch it).

Worth syncing on the next companion pass (beyond the DXML pair already in the
take list):

- **`08ab22f9b`** — see the pack cross-reference above; re-derive, don't copy.
- **`da8c1deac`** — clears stale `ui_debug_launcher` object refs on
  `net_destroy` ("busy hands" fix); same dangling-ref class as our deferred
  id-keyed-queues gotcha.
- **PDA multi-spot context menu + `pda_dynamic_tabs.script`** — new mod surface
  (mods register PDA tabs without owning `pda_16.xml`). The Lua side is
  backward-compatible (trailing callback arg); the C++ side is ~1400 lines
  across new `UITabButton`/`UITabScrollArrows`/`UITabControl` files — a real
  merge job, not a drop-in. Take only when a mod needs it.
- **`5b705ce45`** — scopes-via-upgrades, monkey-patches `item_weapon.*` — the
  exact functions GAMMA attachment mods also re-patch. Wrap order decides who
  wins; verify against a scope mod before shipping it.

Dangers found:

- **`ddd53796f`** — new root-scope DLTX `![ammo_base] k_ap = 0.0` override.
  Root-file `![section]` scope collides head-on with any GAMMA ballistics mod
  declaring the same override; MO2 priority silently decides armor penetration
  for every round. Do not carry this file into GAMMA without a scope check.
- The new `npc:*` AI binds, scroll hooks, and `AttachChildKeepOwner` are pure
  additions — no existing binding renamed or re-arity'd; safe whenever wanted.
