# GAMMA support

How xrRazom co-op runs on the G.A.M.M.A. mod pack (~577 mods): what works, what was patched, and
how a mod problem is triaged. Start with [SUPPORT_STATUS.md](SUPPORT_STATUS.md).

Status: `in-progress`, `implemented` (patched or fixed), `superseded`, or `reference` (an
investigation or inventory, no lifecycle). **†** = not confirmed in-game. When a doc's state
changes, update its row here.

| Doc | Status | What it is |
|---|---|---|
| [SUPPORT_STATUS.md](SUPPORT_STATUS.md) | in-progress | Per-mod co-op support matrix, with status and open findings |
| [HOOK_SURFACE.md](HOOK_SURFACE.md) | reference | Every vanilla hook xrRazom touches, ordered by GAMMA collision risk |
| [INVESTIGATION_GUIDE.md](INVESTIGATION_GUIDE.md) | reference | Method and verdict vocabulary for investigating a mod |
| [PEER_PERSISTENCE.md](PEER_PERSISTENCE.md) | reference | Which GAMMA mods save per-player state and which save world state |
| [BLOCKER_PLAN.md](BLOCKER_PLAN.md) | implemented | The first GAMMA blockers B0–B4: MO2 deploy, file shadows, the peer release sweep |
| [nito_pack_triage_2026-09-21.md](nito_pack_triage_2026-09-21.md) | implemented | A third-party 18-package GAMMA fix collection: what to import or adapt |
| [INVESTIGATION_RESULTS.md](INVESTIGATION_RESULTS.md) | superseded | First-pass verdicts for all 577 mods |

## mods/

One note per mod that needed a look. A note says what the mod does in co-op and what, if
anything, patches it.

| Mod | Status | Co-op outcome |
|---|---|---|
| [3dss.md](mods/3dss.md) | implemented † | Sight and magnifier state travels with the weapon; magnifier untested, a peer reticle-pass crash unpinned |
| [body_health_system.md](mods/body_health_system.md) | implemented | Its lethal latch no longer re-downs a rescued player |
| [dark_signal_footsteps.md](mods/dark_signal_footsteps.md) | reference | Its scripted footstep layer is ported onto avatars |
| [dynamic_anomalies_overhaul.md](mods/dynamic_anomalies_overhaul.md) | implemented | The anomaly-zone lifecycle runs on the host only; peer pickups and moving artefacts reach it |
| [dynamic_reload_speeds.md](mods/dynamic_reload_speeds.md) | reference | No patch needed |
| [experience_framework.md](mods/experience_framework.md) | reference † | Player XP persists per player; NPC levels roll per machine (mod off in the profile) |
| [fair_autocomplete_tasks.md](mods/fair_autocomplete_tasks.md) | implemented † | Its task callback is no longer lost to a file-scope capture; untested, mod disabled |
| [fair_fast_travel.md](mods/fair_fast_travel.md) | implemented † | Travel and guide items on a map mark's menu, replacing PAW pin travel |
| [gamma_economy.md](mods/gamma_economy.md) | reference | Which co-op rank credit passes through its Lua scaling and which does not |
| [hideout_furniture.md](mods/hideout_furniture.md) | implemented | The co-op crashes it and its satellite mods caused, root-caused and fixed |
| [immersive_sleep.md](mods/immersive_sleep.md) | implemented | The tiredness veto is party-wide |
| [mags_redux.md](mods/mags_redux.md) | implemented † | Peer crash fixed, container verbs as use intents; never run in-game, five cases open |
| [mags_reloaded.md](mods/mags_reloaded.md) | implemented | Investigated as a fork of Mags Redux |
| [new_storylines.md](mods/new_storylines.md) | implemented † | Its story scanner no longer crashes a peer, and sees the party's inventory |
| [new_tasks_itheon.md](mods/new_tasks_itheon.md) | implemented | Its quest stages are party-aware, and a peer's kills count |
| [pda_taskboard.md](mods/pda_taskboard.md) | implemented | A peer's board shows the host's tasks for nearby NPCs |
| [perk_based_artefacts.md](mods/perk_based_artefacts.md) | implemented | Peer hit and death perks work; the Cell crash is open |
| [powered_exos.md](mods/powered_exos.md) | implemented | Recipe books unlock through the shared encyclopedia |
| [psy_rework.md](mods/psy_rework.md) | implemented | Its psy-health latch no longer re-downs a rescued player |
| [quick_action_wheel.md](mods/quick_action_wheel.md) | implemented | Wheel layout carried per player, ids checked at first update |
| [streamlined_upgrades.md](mods/streamlined_upgrades.md) | reference | Its upgrade-part releases replicate as item facts; no patch needed |
| [useful_idiots.md](mods/useful_idiots.md) | reference | NPCs now react to a peer's gunfire |
| [warfare.md](mods/warfare.md) | in-progress | Its second simulation is muted on a peer; its state is not replicated yet |
| [zcp.md](mods/zcp.md) | implemented | Box loot is generated on the host; no peer crash on opening a box |
