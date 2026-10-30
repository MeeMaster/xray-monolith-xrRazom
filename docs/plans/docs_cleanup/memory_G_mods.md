# Package G (mods): memory notes → `docs/gamma/mods/`

Phase-1 check. Sources: the memory notes named per section, checked against `xrRazom/gamedata/scripts/`,
the GAMMA MO2 mods under `D:\GAMMA\mods\` and the `G.A.M.M.A` profile's `modlist.txt` (`+` enabled,
`-` disabled; modlist line numbers are cited only for profile status and drift between profile edits).
Anchors are file + function. `†` = no record of in-game testing.

## 1. `project-perk-based-artefacts-investigation.md` → `docs/gamma/mods/perk_based_artefacts.md`

### Facts checked

| Memory fact | Check | Verdict |
|---|---|---|
| The live `perk_based_artefacts.script` is G.A.M.M.A. Artefacts Reinvention's, not mod 52's | Profile: `+G.A.M.M.A. Artefacts Reinvention` outranks `+52- Perk-Based Artefacts - Demonized` (highest priority first). Reinvention copy is 4842 lines, mod 52's 4620. The `af_ball` `use_kick` / `update` wrappers are inside a `--[[ ]]` block in the Reinvention copy; `on_before_level_changing` exists only in mod 52's | confirmed. The mod note already says this; its modlist line numbers have drifted (379 → 381, 761 → 763) |
| `momopate_pba_tweaks` replaces whole perk tables at file scope (`af_repei`, `af_sandstone`, Claw's two bodies) and calls its own `s_event` global | `G.A.M.M.A. Actor Damage Balancer\…\momopate_pba_tweaks.script`: `s_event = perk_based_artefacts.add_simple_timed_effect`; 15 file-scope assignments: whole `artefact_props.af_sandstone` and `.af_repei`, `af_kogot.on_before_hit` / `.on_death`, `af_lighthouse.on_death`, and dispatch entries `artefact_on_before_hit_functions.af_lucifer` / `.af_black_angel` / `.af_sandstone` / `.af_elektron`, `artefact_on_hit_functions.af_black_angel` / `.af_sandstone`, Sandstone's weapon-fired, drag-drop, npc-death and monster-death entries | confirmed; the mod note's "replaces ~10 perk bodies" undercounts and does not name them |
| `grok_bo` stubs PBA's three stalker callbacks and dispatches `PBA_obh / PBA_ohc / PBA_odc`; `grok_actor_damage_balancer` does the same for the actor's | Winning `grok_bo.script` is `G.A.M.M.A. Close Quarter Combat`'s (outranks `181- Ballistics Overhaul (GBOOBS)`): file-scope `function perk_based_artefacts.npc_on_before_hit … end` (×3 empty) and `PBA_obh` / `PBA_ohc` / `PBA_odc` call `process_artefacts`. `grok_actor_damage_balancer.script`: the same for `actor_on_before_hit` / `actor_on_hit_callback` / `actor_on_before_death`, with `PBA_a_obh` / `PBA_a_ohc` / `PBA_a_obd` | confirmed |
| `process_artefacts` is the one chokepoint; `xrr_patch_pba` wraps it | `xrr_patch_pba.script` `route_perk_dispatch` replaces `perk_based_artefacts.process_artefacts`; under a player dummy's identity it returns (before-hit tables: scales `s_hit.power` by `RelayedHitScale("pba")` first) | confirmed |
| Scar's psy kill is the mod's design; co-op turns it into a down via `arszi_psy` → lethal clamp | Already §3 of the note. `xrr_patch_arszi_psy.script` `on_revived` (on `xrr_on_actor_revived`): psy ≤ `PSY_LETHAL` (0.001) → `PSY_REVIVE_FLOOR` (0.3) | confirmed; nothing to add |
| Things that cost time (1): the motivator's death callback raises a synthetic hit callback with bone `"from_death_callback"` just before `npc_on_death_callback` | Vanilla `xr_motivator.script` `motivator_binder:death_callback` calls `self:hit_callback(victim, 1, VEC_ZERO, who, "from_death_callback")`, which sends `npc_on_hit_callback`; `npc_on_death_callback` is sent later in the same function. Repo-root `gamedata/scripts/bind_monster.script` does the same for monsters. `xrr_patch_pba` `note_kill_bone` skips a non-number `bone_index` | confirmed → fold |
| Things that cost time (2): GBO's per-hit damage `printf` writes nothing in this install, so a relayed factor leaves no log trace | GBO's `printf("Barrel condition: %s, GBO output damage: %s", …)` and the "Stalker Hit registered" lines are unconditional (no debug flag around them). The mods that replace `printf` (`No logs`, `Log spam remover` via `_g.script`; `380- Anomaly Subtitles` via `_G.printf =` in `ag_logging.script`) are all disabled in the profile | **not settled from source** — stays in memory as an observation, not folded |
| Things that cost time (3): Thistle's `on_hit` effect holds the victim's game object for 3.5 s (mod bug, also single player), errors when a mirror is released under it | `momopate_pba_tweaks.script` `af_repei.on_hit`: `s_event(self.effect_time, …)` with `effect_time = 3.5`, the closure captures `npc` and calls `npc:alive()` / `ui_enemy_health.on_hit(npc, …)`. Guarded in `xrr_patch_pba` `guard_thistle_hud` (in a session the closure looks the id up again each cycle via `creature(id)`) | confirmed → fold |

Open items:
- **Cell crash** — stays where it is: mod note §5 (no grenade/throw path in this GAMMA; needs tester steps,
  mod-list delta, `.log` + `.bkp` + `.mdmp`). Nothing in code. Memory keeps a one-line pointer.
- **Scar re-down after rescue** — stays in mod note §3 / §7 ("none until the tester answers once or
  repeatedly"); the only xrRazom-owned part is `xrr_patch_arszi_psy` `PSY_REVIVE_FLOOR`. Memory keeps a
  one-line pointer.

### Proposed mod-note changes (`docs/gamma/mods/perk_based_artefacts.md`)

**§1 table, first row, "Winning mod" cell.** Was: `**G.A.M.M.A. Artefacts Reinvention** (line 379; beats
\`52- Perk-Based Artefacts\` at 761)`. Proposed: `**G.A.M.M.A. Artefacts Reinvention** (outranks
\`52- Perk-Based Artefacts\` in \`modlist.txt\`)`.

**§1 table, second row, "Role" cell.** Was: `replaces ~10 perk bodies by field assignment`. Proposed:
`replaces perks at file scope: the whole \`af_sandstone\` and \`af_repei\` tables, Claw's \`on_before_hit\` /
\`on_death\`, Lighthouse's \`on_death\`, and dispatch entries for Lucifer, Black Angel, Sandstone and
Elektron. Its timed effects go through its own \`s_event\` global (\`= perk_based_artefacts.add_simple_timed_effect\`)`.

**§1, after the table, new sentence** (before "The Reinvention copy differs…"): `A perk's live body is
whichever of the two files assigns it last; read both before trusting either.`

**§2 "The GBO takeover" paragraph.** Was: `\`grok_bo.script:215-217\` overwrites`. Proposed: `\`grok_bo.script\`
(G.A.M.M.A. Close Quarter Combat's copy) overwrites`.

**§4b heading.** Was: `### 4b. The host's perks fire for the peer's hits (mod-patch class — fixed, untested in-game)`.
Proposed: `### 4b. The host's perks fire for the peer's hits (mod-patch class — fixed)` — only if the user
confirms the §4b check is among "all checks run" (Ask the user, A1). Then also delete the paragraph
`Check in-game: host wears Dragon's Eye or Miser's Skull, …`.

**§4b first paragraph.** Was: `Up to v1.3, \`xrr_patch_pba\` declined peer hits by wrapping …`. Proposed
(history out, the trap kept): `Wrapping \`perk_based_artefacts.npc_on_before_hit\` / \`monster_on_before_hit\`
at \`on_game_start\` does not decline peer hits on stalkers: \`grok_bo\` loads before any \`xrr_patch_*\`, so the
stalker wrap lands on GBO's empty stub while the live path, \`PBA_obh\` / \`PBA_ohc\` / \`PBA_odc\`, runs unwrapped.`

**§4c, replace the whole section** with:

> ### 4c. Dragon's Eye on a peer's monster kill
>
> The mod's `af_dragon_eye.on_death` spawns `ied_new_blow` with `alife_create_item` and indexes the
> result; a world spawn returns nil on a peer, and a Lua error is fatal in a release build. On a peer,
> `xrr_patch_pba` `dragon_eye_on_death` replaces that body inside a peer's own death dispatch
> (`peer_death`): it plays the gib effect, records `corpse.explode`, and `pba:corpse` asks the host,
> whose `host_corpse` → `explode_corpse` spawns and detonates the IED. Claw's meat and Miser's money go
> the same way (`claw_on_death`, `skull_miser_on_death`).

**New §8 at the end, "Traps when reading this mod":**

> ## 8. Traps when reading this mod
>
> - A stalker's death raises a synthetic hit first: `xr_motivator.script` `death_callback` calls
>   `hit_callback(…, "from_death_callback")`, so `npc_on_hit_callback` fires with a string for a bone just
>   before `npc_on_death_callback` (repo-root `bind_monster.script` does the same for monsters). Any
>   hit-callback listener that reads the bone must skip it (`xrr_patch_pba` `note_kill_bone`).
> - Thistle's `on_hit` (`momopate_pba_tweaks`, `af_repei`) holds the victim's game object in a 3.5 s timed
>   effect and errors if the object is gone before it ends; single player has the same bug. In a session a
>   mirror can be released under it, so `xrr_patch_pba` `guard_thistle_hud` looks the id up each cycle.

### Proposed memory body (`project-perk-based-artefacts-investigation.md`)

Description: `"PBA on GAMMA — a peer's own hit and death perks built and merged; mod facts in docs/gamma/mods/perk_based_artefacts.md; open: Cell crash, Scar re-down"`

> Perk-Based Artefacts on GAMMA: mod facts, live files, traps and open items in
> `docs/gamma/mods/perk_based_artefacts.md`; a peer's own perks (hit-scale trailer, `xrr_patch_pba`,
> `xrr_patch_skills`, verbs `pba:corpse` / `pba:bleed` / `skills:scavenge`) in
> `docs/guides/npc_mirror_sync.md` "Player-owned hit perks". All in-game checks run (user, 2026-10-30).
>
> **Why:** testers reported Dragon's Eye / Miser's Skull host-only, Scar killing peers, and a Cell "grenade" crash.
>
> **How to apply — open follow-ups** (both in the mod note):
> 1. Cell crash (§5): needs tester steps and dumps.
> 2. Scar re-down after rescue (§3): ask the tester before touching the 0.3 psy revive floor in [[xrr-patch-arszi-psy]].
>
> Unexplained observation: GBO's per-hit damage `printf` wrote nothing in the GAMMA install although no
> enabled mod stubs `printf`, so a relayed factor leaves no log trace there.

MEMORY.md line: `- [Perk-Based Artefacts investigation](project-perk-based-artefacts-investigation.md) — peer hit + death perks merged, all checks run; mod facts in gamma/mods/perk_based_artefacts.md; open: Cell crash, Scar re-down.`

(The note's `[[gotcha-worktree-build-needs-local-config-and-submodule]]` and Related line can stay.)

## 2. `project-mags-redux-carried-rider-open-cases.md` + `project-mags-redux-support.md` → `docs/gamma/mods/mags_redux.md`

### Profile status

Every magazine-overhaul folder is **disabled** in `D:\GAMMA\profiles\G.A.M.M.A\modlist.txt`:
`-207- Anomaly Magazines (Disable G.A.M.M.A. Unjam Reload) - RavenAscendant` (line 58),
`-207- Mags Redux (Disable G.A.M.M.A. Unjam Reload) - RavenAscendant` (line 116),
`-Anomaly Magazines Redux (need to disable GAMMA unjam reload same key)` (line 164),
`-GAMMA.Mags.Reloaded-1.05` (line 21), `-ATHI's Mags Redux Mod Madness 19.1.2025+` (line 163). No enabled mod
ships `magazine_binder.script`. `+452- Interaction Dot Marks - Catspaw` is enabled (line 608).
Memory names one folder `Mags Redux`; its real name is `Anomaly Magazines Redux (need to disable GAMMA
unjam reload same key)` (the mod note §header has it right).

### Facts checked (patch `xrr_patch_mags_redux.script`, `xrr_item_mdata.script`, mod `207- Mags Redux …\magazine_binder.script` / `magazines.script`)

| Memory fact | Check | Verdict |
|---|---|---|
| `carried_mags` is an `xrr_item_mdata` rider, not `xrr_peer_mdata` | `install`: `xrr_item_mdata.declare("carried_mags", { apply = … carried_target[id] = { want = v ~= nil } })`, after `declare("mags_storage", { apply = magazine_binder.set_data })` | confirmed |
| 500 ms reconcile retrying `toggle_carried_mag` until the wanted state holds 10 s | `RECONCILE_MS = 500`, `CARRIED_RETRY_MS = 10000`; `peer_on_update` → `reconcile_carried_targets` | confirmed |
| Case 1 — host contamination | `xrr_item_mdata` `store` writes `m[key][id] = value` into primed m_data, which after the prime **is** the mod's `carried_mags` (`magazine_binder` `save_state` publishes `mdata.carried_mags = carried_mags`). `peer_on_update` is registered on every machine in `on_game_start`; its gate `not (XrrIsConnected() and XrrNet():JoinSettling())` is true on the host (`XrrIsConnected` is peer-only). Mod: `find_magazine` reads `get_carried_mags` (all ids), `room_in_pouch` purges every `carried_mags` entry not in `db.actor`'s inventory | confirmed in code; already row in `code_issues_to_revalidate.md` |
| Case 2 — peer vests a foreign mag | `reconcile_carried_targets` never checks the id is in `db.actor`'s inventory | confirmed in code |
| Case 3 — an unroomed target retries forever | `carried_target[id] = nil` only under `if matches and tg > expires`; never-matching target logs `carried target stuck` once and stays | confirmed in code |
| Case 4 — manual un-vest within 10 s reverted | `target.achieved` + "regressed after landing — reasserting" path | confirmed in code |
| Case 5 — peer's carried entry is a decoded copy, not aliased to `mags_storage[id]` | `apply_set` stores each declared key separately from its own decode; mod `set_data` aliases `carried_mags[id] = data` only on its next write | plausible; the in-place mutation that would make the copies diverge is not traced in the mod |
| Proposed fix: xrRazom-owned rider key the mod never aliases; peer mirrors `is_carried_mag(id)` for its own inventory; reconcile peer-only and own-inventory-only; host stores, never acts | not implemented | → mod note known gaps |
| Never run in-game (all folders disabled) | profile above | confirmed † |
| support note: patch carries riders, ground eject, starter mags, the `print_err` shim | `install`: verbs `mags:eject` / `mags:unload` / `mags:drop` / `mags:eject_ground` (Dot Marks `ui_hud_dotmarks.eject_mag_from_ground`), `host_starter_mags` on `xrr_on_peer_new_character` (`mags_patches.default_mags` under `XrrPlayerIdentityCall`), `mags_patches.print_err = magazines.print_err` | confirmed |

### Stale names in `mags_redux.md` (for the item-6 list too)

| Section | Was | Now |
|---|---|---|
| §4 item 1 | `xrr_rpc_join.cpp:420-455`, `xrr_override_actor_level` | gone; the join handler's `fresh_rejoin` (`xrr_rpc_join.cpp`) — a peer's save reload is a fresh new game |
| §5.1 | host calls `XrrWorld():BroadcastContainerContents(cont_id, kind)` | gone; `host_settle`: `XrrWorld():MarkSeObjectDirty(id)` per touched item, plus `XrrAlife():SetAmmoCount` for a loose ammo box |
| §5.1 | "the deferred `timer_eject_magazine` write reaches it one flush later" | `with_eject_timer_inline` runs `timer_eject_magazine` inline during the host's eject |
| §5.2 (superseded block) | `rpc_inv_item_mutate_se`, `xrr_item_se_data.cpp:145` | `rpc_inv_item_mutate_se` gone; the block is history — proposed deleted below |
| §7 "Containers the host has offline" | `xrr_send_container_snapshot` (`xrr_container_sync.cpp:1846-1852`) | gone; `xrr_send_container_ready` (`CONTAINER_READY`) still serves a box the host holds offline from its server entity, so `host_resolve` still refuses there — the row stays true |
| §7 "Lazy mint-on-look" | `xrr_mint_parts_on_look` "at snapshot-serve time" (`:1957`) | runs from `xrr_send_container_ready` |
| §7 `actor_stash_patch` row | `xrr_patch_client.script:844`, `:870` | no line numbers: `xrr_patch_client.script` replaces `item_backpack.UICreateStash:OnAccept` and registers its own `actor_on_item_use` |
| §8 | `xrr_item_mdata_bridge.script` | never existed under that name; built as `xrr_item_mdata.script` (the paragraph already says "Done") |
| §9 item 5 | `peer_check_loadout` | gone from the tree; drop the item |

### §9 open review findings, re-checked

| # | Finding | State now |
|---|---|---|
| 1 | `fire_peer_new_character` fires too early | **closed**: it now runs from the host's `PEER_LIVE` arm, and the peer sends `PEER_LIVE` only once its gear restore has settled (`XrrNetManager::send_peer_live_if_settled`: returns while `m_pending_restore.has_pending()` and the actor is alive; msg-table comment "gear restore settled"). Only a dead actor sends it with the restore skipped → drop the item |
| 2 | `s_mdata_hold_since` never reset after the ceiling | confirmed: `xrr_item_mdata_ready` (C++, `xrr_item_se_data.cpp`) resets it only on `ready` |
| 3 | Dot Marks folded into this patch | confirmed (`install`, `ui_hud_dotmarks`) |
| 4 | ground eject with `retain_round` leaves peers at 0 | `SetAmmoElapsed` (`script_game_object.cpp`) calls `xrr_on_item_ammo_set`; still "test it" † |
| 5 | `peer_check_loadout` | gone — drop |
| 6 | `carried_mags` ships full round stacks (32 KB per-key cap) | `carried_mags[id]` is the mod's magazine table, `loaded` stack included. The only 32 KB cap found is `XRR_PEER_MDATA_VALUE_MAX` (`sync/xrr_peer_mdata.h`, peer mdata); no item-rider bound found in `xrr_item_se_data.cpp` → unconfirmed |
| 7 | failed host ground eject skips `MarkSeObjectDirty` | confirmed (`host_ground_eject` returns before it) |
| 8 | world-item rider writes voiced per call site | unchanged |

### Proposed mod-note changes (`docs/gamma/mods/mags_redux.md`)

**Header paragraph.** Add after the first sentence: `As of the current profile every magazine-overhaul folder
(the three above, \`GAMMA.Mags.Reloaded-1.05\`, \`ATHI's Mags Redux Mod Madness\`) is disabled: the patch has
never run in-game †. Enable one on both machines before testing.`

**§4 item 1.** Was: `(\`xrr_rpc_join.cpp:420-455\`: "After engine restart … StartGame → fresh new game →
\`xrr_override_actor_level\`")`. Proposed: `(the join handler's \`fresh_rejoin\`, \`xrr_rpc_join.cpp\`)`.

**§5.1 verb table.** Add a row: `| \`mags:eject_ground\` | weapon id | 1 | — | Interaction Dot Marks' eject from a weapon on the ground (\`ui_hud_dotmarks.eject_mag_from_ground\`); the host runs it under the requester's identity (\`XrrPlayerIdentityCall\`) so the magazine mints into that avatar |`.

**§5.1 last sentence of the "host handler" paragraph.** Was: `then calls \`XrrWorld():BroadcastContainerContents(cont_id, kind)\`.`
Proposed: `then marks every item it touched dirty (\`host_settle\`: \`MarkSeObjectDirty\`, plus \`SetAmmoCount\` for a loose ammo box).`

**§5.1 "The results reach the peer…" paragraph.** Was: `…, the deferred \`timer_eject_magazine\` write reaches it one
flush later over \`ITEM_STATE(SE_DATA)\`, and the explicit broadcast covers the weapon's \`ammo_elapsed\` and any merged
ammo box, neither of which fires an engine event of its own.` Proposed: `…; the mod's 0-delay \`timer_eject_magazine\`
runs inline in the host's eject (\`with_eject_timer_inline\`), because the magazine's creation would otherwise reach
the peers before its rounds; and \`host_settle\` voices the weapon's and any merged ammo box's state, neither of which
fires an engine event of its own.`

**New §5.3 "Starter magazines".** `A peer never runs \`new_game_equippment\`, where the mod grants its default mags.
The host runs \`mags_patches.default_mags\` under the new peer's identity from \`xrr_on_peer_new_character\`
(\`host_starter_mags\`), so they mint into that avatar. The same file also gives \`mags_patches\` the
\`print_err\` that Mags Reloaded's tooltip calls and the mod never imports.`

**§5.2.** Replace the superseded block **and** the reasoning under it (to "exactly what the manifest comment warns
about") with: `Magazine contents (\`mags_storage\`) and the vest loadout (\`carried_mags\`) are declared keys on the per-item
\`m_data\` carrier, in \`install\`: \`mags_storage\` applies through the mod's own \`magazine_binder.set_data\` (which
re-aliases \`carried_mags[id]\`), \`carried_mags\` through a reconcile loop (§9). How the carrier works:
[item_sync.md](../../guides/item_sync.md#lua-item-data-se-data-and-m_data-riders). \`mags_storage\` must not go in
\`xrr_peer_mdata\`'s manifest: that blob applies last and would beat the live per-item channel.`
(Optional — if the reviewer prefers to keep the motivation, keep only the §8 "class" paragraph, which already says it.)

**§7, replace the `carried_mags` row** (`**\`carried_mags\` (vest loadout) is lost on a peer reload.** …`) with:

> - **`carried_mags` rider: five suspected cases, from code reading only †.** The rider is declared and a peer
>   reconciles its vest from it (`reconcile_carried_targets`, every 500 ms, holding a target 10 s after it matches).
>   1. *Host contamination (likely blocking).* `xrr_item_mdata` stores an inbound rider into primed `m_data`, which is
>      the mod's own `carried_mags`, so a peer's vested mags enter the host's vest table: the host's `find_magazine`
>      can reload from a magazine in a peer avatar, its HUD and `validate_loadout` count them, and any host vest
>      toggle runs `room_in_pouch`'s purge, deleting the peer entries — the peer's next rejoin restores an empty
>      vest. The reconcile loop's gate also passes on the host, so the host re-asserts peer ids into its own vest.
>   2. *A peer vests a foreign magazine.* The mod does not clear the entry when a vested magazine leaves the
>      inventory; a container capture carries the rider and the receiving peer vests a magazine it does not hold.
>      The reconcile loop never checks that the item is in `db.actor`'s inventory.
>   3. *An unroomed target retries every 500 ms forever*: a target expires only after it has matched.
>   4. *A manual un-vest within 10 s of an inbound rider is reverted* as a regression.
>   5. *The peer's vest entry is a decoded copy*, not aliased to `mags_storage[id]`, until the mod's next
>      `set_data`; `find_magazine` reads `.loaded` from it.
>
>   Proposed fix (not built): an xrRazom-owned rider key the mod never aliases; the peer mirrors
>   `is_carried_mag(id)` for its own inventory into it; reconcile runs on the peer only and only for items in its
>   inventory; the host stores it and never acts on it. Test: host + peer with the mod enabled on both, host
>   reloads while the peer holds vested mags, toggle a host vest mag, rejoin the peer, check its vest; grep
>   `[xrRazom][mags] carried target`. Case 1 is also a row in `docs/plans/code_issues_to_revalidate.md`.

**§7 "Containers the host has offline".** Was: `…but \`xrr_send_container_snapshot\` deliberately serves a peer a box the
host has offline and calls that routine (\`xrr_container_sync.cpp:1846-1852\`).` Proposed: `…but
\`xrr_send_container_ready\` (\`CONTAINER_READY\`) serves a peer a box the host holds offline, from its server entity.`

**§7 "Lazy mint-on-look".** Was: `…needs the host to mint at snapshot-serve time, which is exactly what
\`xrr_mint_parts_on_look\` (\`xrr_container_sync.cpp:1957\`) does for parts`. Proposed: `…needs the host to mint when it
serves a container, which is what \`xrr_mint_parts_on_look\` does for parts from \`xrr_send_container_ready\``.

**§7 `actor_stash_patch` row.** Replace `\`xrr_patch_client.script:844\`` with `\`xrr_patch_client.script\`` and
`\`xrr_patch_client:870\`` with `\`xrr_patch_client\``.

**§8 second bullet.** Was: `When a second mod needs the same bridge, lift §5.2 into \`xrr_item_mdata_bridge.script\`
parameterised by (key, get, set aliases) and let both patches register against it — the four parts above are the ones
that were individually easy to get wrong here, so they are the ones worth centralising. **Done**, and better than
parameterising the wraps: \`xrr_item_mdata.script\` carries…` Proposed: `\`xrr_item_mdata.script\` carries…` (drop the
plan sentence; keep from "carries the whole bridge" on).

**§9.** Delete item 1 (closed: `fire_peer_new_character` runs on `PEER_LIVE`, which the peer sends after its gear
restore settles) and item 5 (`peer_check_loadout` is gone from the tree and the mod). Renumbering after the two
deletions: old 2 → 1 (confirmed), old 3 → 2 (confirmed), old 4 → 3 (test it), old 6 → 4
(unconfirmed: no item-rider size bound found; the 32 KB cap is `XRR_PEER_MDATA_VALUE_MAX`, peer mdata), old 7 → 5
(confirmed), old 8 → 6 (unconfirmed). So the intro reads: `Items 1, 2 and 5 are confirmed in the current code; 3, 4
and 6 are unconfirmed or untested.` (replacing `Items 1–3 are confirmed in the current code; 4–8 are unconfirmed.`)

### Proposed memory bodies

These supersede `closeout_I.md`'s proposed texts for both notes (that package left the cases to G).

**`project-mags-redux-carried-rider-open-cases.md`** — delete the note; its content is the §7 row above. If the user
wants a stub instead:

Description: `"Mags Redux carried_mags rider (user-contributed, untested): five suspected cases + own-key fix in docs/gamma/mods/mags_redux.md §7"`

> The `carried_mags` rider's five suspected cases, the proposed own-key fix and the test are in
> `docs/gamma/mods/mags_redux.md` §7; case 1 is also a row in `docs/plans/code_issues_to_revalidate.md`.
> **Why:** the fix shipped untested on the user's request. **How to apply:** run the §7 test once Mags Redux is
> enabled on both machines.

**`project-mags-redux-support.md`:**

Description: `"Mags Redux co-op patch shipped in v1.4; never run in-game (all magazine mods disabled in the GAMMA profile); open cases in mags_redux.md §7/§9"`

> Mags Redux co-op support: patch `xrRazom/gamedata/scripts/xrr_patch_mags_redux.script`; mod note, open cases and
> review findings `docs/gamma/mods/mags_redux.md`; item-state mechanism `docs/guides/item_sync.md` (Lua item data).
> **Never run in-game**: every magazine-overhaul folder is disabled in the `G.A.M.M.A` MO2 profile; enable one on
> both machines before testing.

MEMORY.md: merge the two lines into one:
`- [Mags Redux support](project-mags-redux-support.md) — patch in v1.4; never run in-game (disabled in the GAMMA profile); open cases in gamma/mods/mags_redux.md.`
(Drop the "Mags Redux carried rider open cases" line if the note is deleted.)

## 3. `project-ua-localization-shadows-gamma-profiles.md`

### State of the patch in the repo

- Source of the add-on: `3rd party mods/UA localization/gamedata/configs/gameplay/` — 29 `character_desc_*.xml`
  plus `gamedata/scripts/mob_sound.script` and `ui_options.script`.
- **The patch is not in the repo.** `character_desc_general_renegade.xml` holds no `sim_default_renegade_3_*` /
  `_4_*` profile; `character_desc_general_ecolog.xml` stops at `sim_default_ecolog_4_default_7` (no `_8`, `_9`).
  No commit on any branch contains `sim_default_renegade_4_default_0` (`git log --all -S`), the working tree has no
  change under that folder, no stash or worktree touches it. The deployed MO2 copy
  (`D:\GAMMA\mods\xrRazom UA Localization\…\character_desc_general_renegade.xml`) is the same file, same size.
  So "written, not deployed" is wrong as to the tree: either the edit was lost or it lives outside this
  checkout. → Ask the user (A2).
- The hole is still real: `29- Dux's Innemurable Characters Kit - DuxFortis` (enabled, modlist line 784)
  defines `sim_default_renegade_4_default_0` in `character_desc_general_renegade.xml` /
  `character_desc_general_renegade_dux.xml`, and the UA copy shadows those files.
- Profile: `-xrRazom UA Localization` (line 6) — currently **disabled** in `G.A.M.M.A`, so the GAMMA host is not
  affected today. `build_gamma.ps1 -Mod ua` force-enables it, and the GAMMA release readme the script writes lists
  it as an optional add-on ("xrRazom UA Localization (Ukrainian text)"), so a player who enables it gets the
  22-profile hole and a hard crash on any save that holds one of those NPCs.
- The memory's side note ("build_gamma.ps1's `-UA` docs wrongly claim additive text tables only") is stale: there
  is no `-UA` switch any more (`-Mod ua`), and the "additive text tables only" text is gone. The readme line
  "(Ukrainian text)" still understates it: the add-on also overrides 29 NPC profile files and two scripts.
- The add-on's `ui_options.script` outranks `G.A.M.M.A. UI`'s `ui_options.script` when both are enabled (the UA
  add-on sits above it in priority) — not re-checked beyond the file's presence in both mods.

### Where it belongs

A gamma doc, yes — it is an xrRazom-shipped add-on breaking a GAMMA mod, and it reaches players through the
release zip. Not a mod note of its own (there is no third-party mod to investigate). Proposed home:
`docs/gamma/SUPPORT_STATUS.md`, `29- Dux's Innemurable Characters Kit - DuxFortis` row, plus a code-issue row (below).

**`SUPPORT_STATUS.md`, Dux row, notes cell.** Was: `Adds new NPC character model variants — cosmetic asset
addition.` Proposed: `Adds new NPC character model variants — cosmetic asset addition. **Conflict with our own
UA add-on:** "xrRazom UA Localization" ships 29 \`character_desc_*.xml\` forked from vanilla Anomaly (only change:
\`<snd_config>\` → \`characters_voice/human_ukr/\`) that shadow this kit's files, so 22 profiles vanish
(\`sim_default_renegade_3_default_0..9\`, \`sim_default_renegade_4_default_0..9\`, \`sim_default_ecolog_4_default_8\`,
\`_9\`); a save holding one of those NPCs crashes in \`CXML_IdToIndex<CSpecificCharacter>::GetById\` on spawn. Fix:
add the 22 blocks to the UA copies, mapping to \`human_ukr\` only where a Ukrainian voice set ships (none for
\`bandit_4\`). Not fixed in the repo.`

Code-issue row (for `code_issues_to_revalidate.md`, see the defects table at the end).

### Proposed memory body

Description: `"xrRazom UA Localization add-on shadows 22 Dux GAMMA NPC profiles; the 2026-08-23 patch is not in the repo; recorded in gamma/SUPPORT_STATUS.md"`

> The "xrRazom UA Localization" MO2 add-on (`3rd party mods/UA localization/`) shadows
> `29- Dux's Innemurable Characters Kit` and drops 22 NPC profiles; a save holding one crashes on spawn. Recorded in
> `docs/gamma/SUPPORT_STATUS.md` (Dux row) and `docs/plans/code_issues_to_revalidate.md`.
> **Why:** a 2026-08-22 crash loading a late-game GAMMA save. Every other faction has ranks 0–4; renegade
> stopping at 2 is the tell, and the engine dumps the known-profile list right before the assert.
> **How to apply:** the patch said to have been written on 2026-08-23 is not in this checkout (no commit, no
> working-tree change) — redo it before shipping the UA add-on to GAMMA. Gotcha: MSYS `sed` strips CR from these
> CRLF files; use head/tail plus perl.

MEMORY.md: replace the "UA localization shadows GAMMA profiles" line with
`- [UA add-on shadows Dux profiles](project-ua-localization-shadows-gamma-profiles.md) — 22 GAMMA NPC profiles dropped, crash on spawn; patch not in the repo; recorded in SUPPORT_STATUS.`

## 4. `docs/gamma/mods/useful_idiots.md` §3

**Verdict: already correct; no change.** §3 "Our patch" item 1 names
`xrRazom/gamedata/configs/xrr_rewrites/xrr_useful_idiots.ltx` (section `[illish.patches.xr_danger]`) and the
engine mechanism `core/xrr_script_rewrite.cpp`; no Lua-side searcher is named anywhere in `docs/gamma/`.

Checked:
- The ltx exists with `from_1 = "dangerObject:id() == 0"` → `XrrIsPlayerId(dangerObject:id())` and
  `from_2 = "dangerObject:id() ~= 0"` → `not XrrIsPlayerId(dangerObject:id())`; both strings occur in
  `450- Useful Idiots - bellyillish\gamedata\scripts\illish\patches\xr_danger.lua` (`is_danger`).
- The require-path loader is the engine's `xrr_install_lua_rewrite_searcher` (`xrr_script_rewrite.cpp`), inserted
  second in `package.loaders`; documented in `engine/lua-script-env.md` "Rewriting a script at load". The earlier
  Lua-side searcher was a script (commit 77dee930d) replaced by the engine one (584df2e8b); the note was written after.
- `xrr_patch_common.script` wraps `xr_danger.evaluator_danger` (part 2). Anchors `lua-script-env.md#rewriting-a-script-at-load`
  and `player_sync.md#literal-player-ids` resolve.
- Only nit: §3 says both parts are "in the general mechanism rather than a per-mod script"; part 1 is a per-mod
  config row in the general mechanism. Proposed: `Two parts, each riding a general mechanism (a per-mod rewrite row,
  not a per-mod script):` — optional.

The scope row (§6, `useful_idiots.md` §3, package P) can be closed as moot. (P's separate proposal to reword the
ltx header's "Upstream one-token fix requested" is already applied: the header now reads "If the mod changes the
compare to == AC_ID, both rewrites stop matching (INSTALL FAILED); then delete this file.")

## 5. Proposals only: 3DSS crash note, Anomalous Stash / Milspec note

### 5a. `project-3dss-reticle-shader-uaf-crash.md` vs `docs/gamma/mods/3dss.md`

`3dss.md` covers only the per-weapon m_data keys (canted irons, magnifier). The crash note is an engine render /
MT finding with 3DSS as the trigger surface; the names it cites exist (`CRenderTarget::phase_3DSSReticle`,
`r__3Dfakescope`, `CResourceManager::_CreateElement`, `dxRender_Visual::SetShaderTexture` / `ResetShaderTexture`;
3DSS has `actor_on_changed_slot` subscribers in `magnifier_switch`, `scripted_canted_irons`, `z_3dss_*`). Not re-traced.

| Fact | Home |
|---|---|
| Draw-list items hold raw `ShaderElement*` from capture to draw; `model_Delete` is deferred while `g_bRendering`, a shader swap (`SetShaderTexture` / `ResetShaderTexture`, from Lua `set_shader` / `reset_shader` and the pool) is not | `docs/engine/render-physics-anim.md` (render facts) |
| With `mt_Scheduler` on, non-RT `shedule_Update` (NPC / mirror / item binders, NPC `CInventory::Update` → `_G.CActor_OnChangedSlot` → `actor_on_changed_slot`) runs on the worker during `Render()`; the actor is RT | `docs/engine/threads-timing.md` (what runs on which thread) — check it is not already there |
| `_CreateElement` / `_CreateShader` / `_CreatePass` return a registered entry under the lock without checking its refcount (resurrection race); the case-3 branch in `r__dsgraph_build.cpp` has no `fl_hud` check | suspected upstream defects → `code_issues_to_revalidate.md` (rows below) and `docs/engine/` upstream-defects list, not a gamma doc |
| GAMMA 3DSS: 7 `actor_on_changed_slot` subscribers swap shaders; only `magnifier_switch` filters NPC emissions; `z_3dss_shader_switcher` `normalize_marker_shaders` calls `HudItemData()` on NPC weapons (builds a HUD model on the worker) | `docs/gamma/mods/3dss.md`, new short section "Shader swaps from NPC slot changes" + an Open bullet "Peer CTD in the 3DSS reticle pass (freed `ShaderElement`), trigger not pinned; candidate mechanisms in `engine/…`; needs a repro" |
| Crash specifics (date, tester, exe timestamp, dump archive path), the options offered | history → stays in memory |

Proposed memory body after the move: keep the crash identity (date, exe, archive path), "nothing fixed, trigger
not pinned", the three options, and pointers to the engine docs + `3dss.md`. MEMORY.md line unchanged except
"mechanisms in docs/engine; nothing fixed".

### 5b. `project-anomalous-stash-and-map-spot-seams.md`

Gamma coverage today: no gamma doc mentions The Anomalous Stash; `modding_guide.md` uses both patches as shipped
examples (`xrr_world_mdata.on_apply`, `XrrPda():RegisterMapSpot("anombp", "stash")`, `_G.xrr_squad_pda_shows`),
`item_sync.md` lists `anomalous_stashes` on the manifest. Code checked: `xrr_patch_milspec_pda.script` `on_game_start`
sets `_G.xrr_squad_pda_shows` (excludes `"monster"`, asks `item_milpda.actor_pda_can_see_mapspot`), read by
`sync/xrr_squad_sync.cpp` (`PDA_RULE_FN`); `RegisterMapSpot` in `xrr_net_script.cpp`.

Profile: `-The_Anomalous_Stash_v` (line 3) is **disabled** in `G.A.M.M.A` today; it was not in the 577-mod
inventory, so `SUPPORT_STATUS.md` has no row. `+413- Milspec PDA - Catspaw` is enabled (line 455).

| Fact | Home |
|---|---|
| Anomalous Stash is supported (open / place / pickup verified in-game) via `xrr_patch_anomalous_stash` | no gamma doc needed — it is outside the profile; the mechanism is in `item_sync.md` + `modding_guide.md` §5.6. Optional: one line in `SUPPORT_STATUS.md` under a "tested add-ons outside the profile" note, if that list exists or is wanted |
| Milspec PDA: a peer's squad markers follow Milspec's per-faction rule (`xrr_patch_milspec_pda`), verified in-game | `SUPPORT_STATUS.md` `413- Milspec PDA` row: add "A peer's squad map markers follow Milspec's faction rule (`xrr_patch_milspec_pda`), verified in-game." The row's other open questions (`use_view` chain with `xrr_patch_pda`, kill-count doubling) are not settled by this note |
| Open: GAMMA Quick Release `treasure_player` markers on the peer + pickup cleanup unverified † | `SUPPORT_STATUS.md` `G.A.M.M.A. Better Quick Release System` row (append the test) — or the coop_ui owner's known gaps |
| Open: `map_remove_all_object_spots` unhooked | already a fact in `coop_ui.md` (point spots, `0xFFFF`); as an open item → coop_ui known gaps (package U's doc) |
| Open: New Storylines Hidden Threat `red_location` / `green_location` spots and Milspec `squadmate_*_spot` need triage | `new_storylines.md` Open and the Milspec row respectively (gamma); `coop_ui.md:436` already defers per-faction squadmate spots |
| Commit range, "committed 2026-10-14", proto 127 | history → memory only (or drop) |

Proposed memory body after the move: "Anomalous Stash + Milspec squad-marker support verified in-game; mechanism in
`item_sync.md`, `modding_guide.md` §5.6 / map spots; open items moved to `SUPPORT_STATUS.md` (Quick Release, Milspec),
`new_storylines.md` (Hidden Threat spots) and `coop_ui.md` (`map_remove_all_object_spots`)." MEMORY.md: "— verified;
open items in SUPPORT_STATUS / coop_ui."

## 6. Stale xrRazom names in the other `docs/gamma/mods/*.md`

Method: every `xrr_*` / `Xrr*` / `XRR_*` token, every CamelCase or snake_case token inside backticks, and every
ALL-CAPS slot-like token in each note, `git grep -w` over `src`, `xrRazom`, `gamedata` plus the script/config file
list; misses read in context to drop mod-side names and deliberate proposals. Relative links checked for existence.

| Note | Cited | State | Replacement |
|---|---|---|---|
| `hideout_furniture.md` §4 table | `JOIN_WORLD_SEED` "0xB1", `JOIN_OBJECTS_AUTH` | both slots gone; table rows carry no wire value, so every hex value is stale | the world cut on `WORLD_ROWS` (`docs/guides/world_sync_objects.md`, `session_lifecycle.md`); `WORLD_OBJECT_SPAWN` exists but its "0x61" is stale. The §4 "two channels" table describes the old model — needs a re-read by the world-sync owner (W1), not a rename |
| `hideout_furniture.md` evidence paragraph | log tag `WorldObjectAuth: host=… identity_links=…` | no such log line in `src` | history (old run); drop or mark as old evidence |
| `hideout_furniture.md` (3 links) | `../../../src/…/xrr_world_objects.cpp:44`, `:225`, `xrr_world_seed.cpp:23` | links are broken (`:NN` is part of the path) and line numbers | link the file only, name the function: `xrr_is_world_object_se`, `spawn_world_object`, `xrr_is_static_world_seed_se` (all exist) |
| `zcp.md` | link `../../designs/avatar/xrr_draftsman_identity_swap.md` | file exists today, verdict ABSORBED → `engine/actor-avatar-npc.md` (identity swap) | repoint to `../../engine/actor-avatar-npc.md` when that package lands |
| `zcp.md` | `xrr_patch_soulslike` | does not exist — the note says one would be needed | fine as written (a proposal) |
| `mags_reloaded.md` | `xrr_on_ammo_count_set(id, count)` | never built under that name; the next paragraph says `AmmoSetCount` now calls `xrr_on_item_ammo_set` | optional: cut the "Fix shape" paragraph to the built name and what is still missing |
| `mags_redux.md` | `xrr_send_container_snapshot`, `XrrWorld():BroadcastContainerContents`, `xrr_override_actor_level`, `rpc_inv_item_mutate_se`, `peer_check_loadout`, `xrr_item_mdata_bridge.script` | gone / never built | see §2 of this file |
| `perk_based_artefacts.md` | `grok_bo.script:215-217`, modlist "line 379" / "761" | line numbers (drifted) | see §1 |
| `fair_autocomplete_tasks.md` | `xrr_patch_*.script` (glob) | fine | — |

Every other `xrr_*` name in `body_health_system.md`, `dark_signal_footsteps.md`, `dynamic_reload_speeds.md`,
`gamma_economy.md`, `immersive_sleep.md`, `new_storylines.md`, `new_tasks_itheon.md`, `psy_rework.md`,
`quick_action_wheel.md`, `useful_idiots.md`, `warfare.md`, `3dss.md` resolves in the tree.

## Suspected code defects (rows for `code_issues_to_revalidate.md`)

| Issue | Where | Status | Found by |
|---|---|---|---|
| Mags Redux `carried_mags` case 2: the peer's reconcile vests a magazine that is not in its inventory (an entry the mod left behind arrives with a container capture) | `xrr_patch_mags_redux.script` `reconcile_carried_targets` | suspected, code reading; Mags Redux never run † | G |
| Mags Redux `carried_mags` case 3: a target that never matches (no room in the vest) is retried every 500 ms forever | `xrr_patch_mags_redux.script` `reconcile_carried_targets` | confirmed in code; harm = a toggle call per 500 ms | G |
| Mags Redux `carried_mags` case 4: a manual un-vest within 10 s of an inbound rider is reverted | `xrr_patch_mags_redux.script` `reconcile_carried_targets` (`achieved` / "regressed after landing") | confirmed in code; harm untested † | G |
| `s_mdata_hold_since` is not reset when the 30 s ceiling releases a join, so every later hold is skipped until a `ready` | `sync/xrr_item_se_data.cpp` `xrr_item_mdata_ready` | confirmed in code (was `mags_redux.md` §9 item 2) | G |
| A failed host ground eject skips `MarkSeObjectDirty` on the weapon | `xrr_patch_mags_redux.script` `host_ground_eject` | confirmed in code (was §9 item 7) | G |
| "xrRazom UA Localization" add-on shadows `29- Dux's Innemurable Characters Kit`'s `character_desc_*.xml`: 22 NPC profiles missing, a save holding one crashes on spawn; ships as an optional add-on in the GAMMA zip | `3rd party mods/UA localization/gamedata/configs/gameplay/character_desc_general_renegade.xml`, `…_general_ecolog.xml` (and the other 27 forks) | confirmed (ids absent, Dux defines them); fix said written 2026-08-23 is not in the repo | G |
| Shader registry resurrection race: `_CreateElement` / `_CreateShader` / `_CreatePass` return a registered entry under the lock without checking its refcount against a concurrent last `_dec` (upstream/MT) | `Layers/xrRender/ResourceManager.cpp` | suspected, from the 3DSS crash note; not re-traced | G |
| A shader swap frees the old `Shader` at once even while `g_bRendering` (draw lists hold raw `ShaderElement*`) — candidate for the 3DSS reticle-pass UAF | `Layers/xrRender/FBasicVisual.cpp` `dxRender_Visual::SetShaderTexture` / `ResetShaderTexture` | suspected; trigger not pinned | G |

(Case 1 of the carried rider is already a row; case 5 is too uncertain for a row — it stays in the mod note.)

## Wrong code comments

None found. (`xrr_patch_mags_redux.script`'s header says it "keeps a peer's carried loadout synced"; the reconcile
also runs on the host, but that is defect case 1, not a wrong comment. `xrr_patch_pba.script` `creature`'s "a u32 that
level.object_by_id would truncate" is right for the host-side handler.)

## Ask the user

- **A1** (PBA §4b): the record "all in-game checks run (2026-10-30)" lists the peer-perk checks; does it include
  §4b's check (host wears Dragon's Eye / Miser's Skull, the peer's stalker kills must not explode or drop money)?
  The mod note still says "untested in-game" for 4b.
- **A2** (UA localization): memory says the 22-profile patch was written into the two UA source files on
  2026-08-23. Neither file has it, no commit or stash has it. Was it lost, or does it live in another checkout?
- **A3** (Mags Redux): memory says the carried-rider fix was "committed without in-game test" and Mags Redux has
  "never been run in-game"; the patch header and the mod note's §9 "Not yet tested in-game: … the WPO gate fix"
  agree. Confirm nothing magazine-related has been run since (all five magazine folders are disabled today).
- **A4** (Anomalous Stash): verified in-game 2026-10-14, but `-The_Anomalous_Stash_v` is disabled in the
  `G.A.M.M.A` profile now. Was it tested from a different profile, and should `SUPPORT_STATUS.md` list it at all?
