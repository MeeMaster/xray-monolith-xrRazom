# Review: package N (`docs/guides/npc_mirror_sync.md` + comment hunks)

Independent review against the code. Scope: the new Hits, Player-owned hit perks, Companions, Decisions
that stand, the new Log lines and Known gaps blocks, the intro / Contents / Shells / Effects edits, and the
comment hunks in `WeaponRG6.cpp`, `WeaponSSRS.cpp`, `WeaponMagazinedWGrenade.cpp` and
`xrr_patch_companions.script`.

Checked and found right (no finding): every function, file, slot and log string named in the new
sections exists; the `PEER_NPC_HIT`, `PEER_NPC_HIT_ECHO`, `NPC_HIT_PEER`, `NPC_INFO_PORTION` and
`HitScales` field orders and types; the send gates of `xrr_on_mirror_hit` and
`xrr_relay_npc_hit_to_peer`; the host-apply order in `xrr_handle_peer_npc_hit` (trailer read first, no
avatar → log + drop, corpse shove returns, invulnerable non-enemy monster returns, both before
`xrr_request_relation_sync`); the echo's `applied` test; the monster-vs-stalker `eHit` rules (and the
stalker `100 × power` / world-direction claim against `CAI_Stalker::Hit` → `CHitMemoryManager::add`);
`xrr_apply_monster_hit_fx`; `xrr_script_health_write_refused` and its three callers; the identity swap
and the `enemy_callback` wrap in `xrr_patch_common.script`; `xrr_patch_skills` (incl. `skills:scavenge`);
almost all of `xrr_patch_pba` (records, TTL, `host_corpse` gates and whitelist, `explode_corpse`,
`host_bleed` clamps and the 10 Hz rate — PBA's `actor_on_update_timer = 0.1`, Thistle's 3.5 s from
momopate's `af_repei`); `xrr_use_intent.dispatch` host-only; the whole companion op table, the `on_order`
check order, the peer wrappers, Useful Idiots both halves, IRC, the leader storage / swap / triggers /
rename; `XrrNpcInfoSync` send / snapshot / handle / spawn / forget / reset and the three roster readers;
`disg_eval_proxy`; `companion_item_hook` in `xrr_host_process_buy` / `_sell` and the refusal log;
`host_voices_item`; the RG6 and SSRS comments. All links in the guide resolve (`#hits`,
`#invulnerability-and-relayed-hits`, `#callbacks-past-the-binder-gate`, `#facing`,
`peer_world_actions.md#use-intent-verbs`, `world_sync_creatures.md#squads`,
`gamma/mods/perk_based_artefacts.md`, the in-page anchors). None of the Known gaps is closed in code.

## Findings

1. **ERROR — the Living Fire row says "Host only" and credits the wrong code for the invulnerable pass.**
   Code: `xrr_patch_nta.script` `install_living_fire` wraps `tasks_the_living_fire.npc_on_before_hit`
   with `skip(shit)`: on a peer (`XrrIsClient()`) it skips only in the finale, so before the finale the
   peer runs the mod's revenge on its own raise (`prometheus_kill_actor`, also replaced, kills the peer's
   own actor); on the host it skips every peer-drafted hit before the finale (the revenge's time event
   would burn the host) and, in the finale, runs it only when the peer's weapon resolves
   (`printf "![xrRazom][nta] living fire: peer weapon %s unresolved"` otherwise). The finale's gauss head
   shot (release, explosions, `give_info`) is thus host-only; the revenge is the hitter's. The fact that an
   invulnerable stalker's relayed hit still reaches its listeners is C++ — `xrr_handle_peer_npc_hit` lets a
   non-enemy invulnerable `CAI_Stalker` through `Hit()` — not `xrr_patch_nta`. The mod's body
   (`403- New Tasks - iTheon`): `power = 0`, `set_health_ex(1)`, then for `draftsman:id() == AC_ID` and
   `not hit_already` the revenge before the finale, the gauss head-shot release in it.
   Replace the row with:
   `| Living Fire (`tasks_the_living_fire`, New Tasks) | on Prometheus: `power = 0`, `set_health_ex(1)`; a player's first hit kills that player (revenge); in the finale a gauss head shot releases him | `xrr_patch_nta`: the revenge runs on the hitter's own machine (the host skips it for a peer's hit), the finale only on the host (the peer skips it, and the host needs the peer's weapon to resolve). Prometheus is an invulnerable stalker, so the relayed hit still reaches his listeners ([invulnerability and relayed hits](../engine/actor-avatar-npc.md#invulnerability-and-relayed-hits)) |`

2. **ERROR — why `note_kill_bone` sees stalkers only.** Guide (The death half): "That holds for stalkers
   only, because a monster's echo skips a lethal hit." Code: `note_kill_bone` is registered on
   `npc_on_hit_callback`, which vanilla raises only from `xr_motivator.script` (stalkers);
   `bind_monster.script` raises `monster_on_hit_callback`. A monster never reaches `note_kill_bone` at
   all, lethal hit or not. (The ledger carries the same reasoning.) Replace the bullet's last sentence with:
   "`npc_on_hit_callback` is a stalker callback (`xr_motivator`), so a monster's record never gets a
   `kill_bone`."

3. **NIT — the eHit-to-callback chain in the PBA known gap.** "A mutant's record has no lethal bone; no
   mutant death perk reads one." True; after finding 2 it reads cleanly. No change needed beyond 2.

4. **NIT — `xrr_patch_skills` host branch is not host-gated.** Guide: "Host, drafted by a player dummy:
   it scales the power and returns without running the body." Code (`on_game_start` `wrapped`): the dummy
   test runs first on any machine; it can only be true on the host because a peer's own hits are drafted
   by id 0. Fine as written; optionally "Drafted by a player dummy (only on the host)".

5. **NIT — `skills:scavenge` forwards only a positive skill.** Code (`install_scavenge`): the request
   goes only `if skill > 0`. Replace "and forwards its skill" with "and, when its skill is above 0,
   forwards it".

6. **NIT — Thistle sentence attributes the swallow to the wrong thing.** "`forward_thistle_bleed` hooks
   `momopate_pba_tweaks.s_event`, which swallows the timed effect…" — `s_event` is momopate's scheduler;
   the hook is what swallows. Replace with: "`forward_thistle_bleed` wraps `momopate_pba_tweaks.s_event`
   so that, inside Thistle's `on_before_hit` on a peer, the timed bleed is swallowed instead of scheduled.
   It then sends `pba:bleed` …". Also "skipped unless `amount < 0`" → "only when the swallow fired and
   `amount < 0`" (`if not fired then return end`).

7. **NIT — `host_register_contract` sets seconds, not days.** Code: `contract.guard_period = days * 24 *
   60 * 60`. Replace "sets the squad's `guard_period` to the days" with "sets the squad contract's
   `guard_period` to that many days (in seconds)".

8. **NIT — "so solo installs nothing" is slightly over-stated.** Code: `xrr_patch_companions.apply()`
   registers the `__companion_*`, `__paid_companion:*` and `__companion_dlg:*` handlers in
   `_G.xrr_story_quest_handlers` before the `XrrIsHost()` check, and IRC's `on_game_start` registers its
   handlers and wraps its two functions unconditionally (they fall through to the original when not
   `XrrIsConnected()`). All of it is inert solo. Replace with: "…so solo changes no behaviour (the
   quest-accept handlers are registered but never called)."

9. **NIT — "The leader changes only on an order" omits the recruit.** `host_recruit` also writes
   `leaders[id] = nick` for every member (the guide says so two subsections earlier). Replace the bullet
   head with: "**After the recruit, the leader changes only on an order** (`install_follow_tracking`)."

10. **NIT — a host-player hit on a peer arrives as "no attacker".** `xrr_relay_npc_hit_to_peer` writes
    `hit.who->ID()`; the host's actor is id 0, which the wire also uses for "none", so a friendly-fire hit
    from the host player lands on the peer with the actor itself as attacker (no cascade). Also
    `resolve_obj` (`MirrorRegistry::resolve_obj`) accepts a mirror, its corpse or an avatar, not only a
    mirror. Suggested addition to "Peer, apply": "The host player's own hit (friendly fire) also arrives
    as id 0, since the host actor's id is 0."

11. **NIT — the leader swap's condlist reads.** The deleted companions design noted that under the swap
    actor-scope `+info` checks read `db.actor:has_info`, which the avatar forwards to the host actor
    (`CXrrPeerAvatar::HasInfo`). The ledger dropped it; `engine/actor-avatar-npc.md` "Info portions"
    holds the mechanism. Suggested one line under "The swap": "Condlists under the swap read infos
    through the avatar, which forwards `HasInfo` to the host actor
    ([info portions](../engine/actor-avatar-npc.md#info-portions))."

12. **LOSS (minor) — accepted edges from `xrr_peer_hit_scale.md` §7/§10 not carried.** Not in the ledger
    either: "a bleed kill is credited the way `change_health` credits it on the host, as in single
    player"; "shotguns relay one hit per pellet, each with its own factor"; "gibs and kill sounds play on
    the killer's machine only"; and the IRC note "on the peer the dialog closes with the released
    original" (`xrr_coop_companions.md` §C). Suggested additions to Known gaps → Hit perks (PBA):
    "- A Thistle bleed kill is credited as `change_health` credits it on the host, as in single player."
    and under the IRC bullet: "On the peer the dialog closes with the released original."

13. **NIT — the rewrite path.** "Rewrite `xrr_rewrites/xrr_silent_kills.ltx`" — the file is
    `xrRazom/gamedata/configs/xrr_rewrites/xrr_silent_kills.ltx`. Use `configs/xrr_rewrites/…`.

14. **NIT — `player_sync.md` link could be anchored.** "How damage lands on the peer's actor
    (owner-applied health) is in [player_sync.md](player_sync.md)." → `player_sync.md#health-and-vitals`.

15. **NIT — `CWeaponMagazinedWGrenade::RefillMagazineForMirror` comment omits grenade mode.** The code
    spawns only `if (iAmmoElapsed && !getRocketCount() && m_bGrenadeMode)`, exactly like
    `ReloadMagazine`'s tail. The new comment ("when the refill leaves none attached, as ReloadMagazine's
    tail does") is true via "as ReloadMagazine's tail does", but a reader may miss the mode gate.
    Optional: `// xrRazom: a mirror never runs the GL reload, so in grenade mode re-attach the underbarrel`
    / `// rocket here when the refill leaves none attached, as ReloadMagazine's tail does.`

16. **NIT — `tasks_guide` stub comment drops its other reason.** New comment: "A guide squad is the
    host's task, so a mirror is never one." True on the peer (no guide task runs there). The guide's
    Companions known gap still cites these stubs as the fix for the squadless-mirror crash
    (`tasks_guide.is_guider_companion` indexes `get_object_squad(...).id` unguarded). Both reasons hold;
    optional: `-- A guide squad is the host's task, so a mirror is never one; the originals also index a`
    / `-- squad a parked or dropped row leaves nil.`

17. **NIT (out of package hunks, for `code_issues_to_revalidate.md`) — a wrong code comment in
    `xrr_handle_peer_npc_hit`.** "An invulnerable stalker stamps its hit memory and then refuses the hit."
    `CAI_Stalker::Hit` passes `damage_factor = invulnerable() ? 0.f : 100.f`, and
    `CHitMemoryManager::add` stamps `m_last_hit_time` only `if (who && !fis_zero(amount))`, so an
    invulnerable stalker does not stamp. The `refused` term is harmless (redundant); the guide's text is
    right. Comment fix only.

18. **NIT — RG6 comment wording.** "the gate stays open until the async spawn attaches, so a batch here
    could repeat": accurate (`!getCurrentRocket()` stays true until `GE_OWNERSHIP_TAKE`); note it is
    also why even the single spawn can repeat across refills before the attach. No change needed.

## Counts

ERROR 2, LOSS 1, NIT 15.
