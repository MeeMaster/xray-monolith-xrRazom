# Unported Scripts Inventory

Reference catalog of the Lua scripts in `C:\Users\riabk\Desktop\prison\Enemy mod\gamedata\scripts\`
that are **not** ported into xrRazom. Each entry explains what the file does, its
provenance, why it was left out of the current port, and the path forward if we
decide to include it later.

Produced 2026-04-17. Companion to [script_port_audit.md](script_port_audit.md) — that
audit identified the four scripts that **needed** porting; this doc covers the rest.

For every file in this doc, the decision is currently **not ship** unless otherwise
noted. All touch zero STogether API surface except where explicitly called out.

---

## Task-content scripts (16 files)

These define new quest types added to Anomaly by the STogether distribution. All
are single-player Anomaly addon code — none call `SteamGameManager`, `OnICustomScriptAction`,
or any other closed-DLL API. They would run identically in singleplayer Anomaly
and in xrRazom co-op, provided the corresponding task `.ltx` configs are also
shipped.

These quests are Anomaly community content (primarily Tronex + SadBlackFox) that
STogether bundles. Shipping them with xrRazom is a **content decision**, not a
technical requirement. If skipped, Anomaly's default task set still works.

| File | Lines | Author(s) | What it does |
| --- | --- | --- | --- |
| `tasks_anomaly_scanner.script` | 158 | Tronex (community) | Scan-anomaly task type. Translates between zone cfg names and display names; registers task functors. |
| `tasks_assault.script` | 485 | Tronex (2019) | Squad-assault task framework with pre-info-before-accepting support. |
| `tasks_bounty.script` | 250 | Tronex (community) | Kill-target bounty tasks for the 12 standard factions. |
| `tasks_chimera_scan.script` | 254 | Tronex (community) | Sakharov's chimera-scan quest (`yan_stalker_sakharov_task_chimera_scan`). Dedicated stage/status machine. |
| `tasks_clear_map.script` | 94 | Tronex (community) | Adds `xr_conditions.task_stage_is` — generic task-stage precondition usable from config. |
| `tasks_dominance.script` | 369 | Tronex (2019) | Eliminate all squads of specified factions in a specified level. Pre-info support. |
| `tasks_fate.script` | 394 | (author unknown) | "Fate" quest chain — dead squad spawn management within 200m radius of the actor. |
| `tasks_fetch.script` | 723 | (author unknown) | Fetch-quest dialog/inventory machinery. 18 faction-to-faction-patch reward tables. |
| `tasks_guide.script` | 677 | SadBlackFox | Guide/courier task framework. Escort or lead NPC targets around levels. |
| `tasks_measure.script` | 562 | Tronex (2019) | Anomaly-measurement task type — scan anomalies with a detector. Uses scan modes 1–5. |
| `tasks_multifetch.script` | 396 | (author unknown) | Bulk fetch-multiple-items task type with `multifetch_*_functor` suite. |
| `tasks_pump_station_defense.script` | 489 | (author unknown) | Jupiter pump station defense mission — wave-based squad attacks. **✅ Shipped** — promoted into `xrRazom/gamedata/scripts/` (host-guarded override of the vanilla script). |
| `tasks_recover_item_on_corpse.script` | 189 | (author unknown) | Loot-corpse task type. Utility helpers for number/string splits on cache strings. |
| `tasks_recover_mutant_data.script` | 90 | (author unknown) | Monster-data collection task. Scans mutants, filters out night/zombied/special variants. |
| `tasks_stash.script` | 142 | Tronex (2019) | Stash-hunt task with pre-accept location info and `drx_sl_quest_stash_bonus` pick. **✅ Shipped** — promoted into `xrRazom/gamedata/scripts/` (host-guarded override of the vanilla script). |
| `tasks_veh_destroy.script` | 148 | (author unknown) | Vehicle-destruction task with pos + dir spawn via `veh_destroy_sf/tf/df` functors. |

**Decision:** 14 of these 16 are currently skipped — revisit as a content-inclusion
bundle during Phase 3 (product / polish); shipping requires also including the matching
`task_manager.ltx` definitions, NPC dialogs, and localization strings from the Enemy mod,
not just the scripts. **Exceptions — already shipped:** `tasks_pump_station_defense.script`
and `tasks_stash.script` were promoted into `xrRazom/gamedata/scripts/` (they override the
vanilla task scripts) and carry host-only (`XrrIsHost()`) guards — they are live, not skipped.

---

## Utility / ecosystem scripts (7 files)

These are third-party helpers bundled with the Enemy mod distribution. Most are
standard Anomaly ecosystem and are likely already present in a user's Anomaly install.
Re-shipping them in xrRazom risks version drift; safer to rely on the user's base
install.

### `ui_mcm.script` (3314 lines)

- **Author:** RavenAscendant (2021)
- **Purpose:** The Anomaly Mod Configuration Menu framework. Large, widely-used
  ecosystem script that xrRazom (via `xrr_mcm.script`) and nearly every other
  Anomaly mod depends on.
- **MP API:** none.
- **Decision:** do **not** ship. Users must have Anomaly with MCM installed; this
  is standard. Shipping our own copy would create a maintenance burden and risk
  overriding a newer version the user has.

### `mcm_log.script` (233 lines)

- **Author:** RavenAscendant (2021)
- **Purpose:** MCM logging utility. Creates per-script log files under
  `appdata/logs/mcm/`, channel-based verbosity.
- **MP API:** none.
- **Decision:** do not ship. Optional MCM dependency — not used by our current
  `xrr_mcm.script`.

### `dph_mcm_save_storage.script` (84 lines)

- **Author:** dph-hcl (2021, MIT-style license)
- **Purpose:** Savefile-specific persistent MCM configuration storage. Lets mods
  store MCM settings per-save rather than globally.
- **MP API:** none.
- **Decision:** do not ship. Not used by `xrr_mcm.script`. Re-audit if we later
  add per-save settings.

### `modxml_mcm_rus.script` (15 lines)

- **Author:** (Enemy mod bundle)
- **Purpose:** Removes Russian-language MCM menu strings from `text/rus/*.xml` at
  load time when a specific MCM flag (`mcm/mcm_about/dxml`) is set.
- **MP API:** none.
- **Decision:** do **not** ship. Russian-language cleanup utility — irrelevant to
  xrRazom (Ukrainian project). Also not used by default.

### `radmp_multiplayer_mcm.script` (19 lines)

- **Author:** Werasik2aa (STogether)
- **Purpose:** STogether's MCM settings definitions — max players, friendly fire,
  resurrect, chat bind, etc.
- **MP API:** none (declarative MCM schema).
- **Decision:** **already ported** as [`xrr_mcm.script`](../gamedata/scripts/xrr_mcm.script).
  Listed here for reference only.

### `rf_client.script` (43 lines)

- **Author:** Werasik2aa (STogether)
- **Purpose:** Radio-frequency direction finder for quest targets with
  `freq` / `target_position` / `map` fields. On the client, plays a beep whose
  volume rises as the actor approaches the target (within 250m, on-level only).
  Self-unregisters on host.
- **MP API:** uses `IIsHost()` but does not call the DLL beyond that.
- **Decision:** skip for now. Not called by any xrRazom script. Depends on
  `item_radio.is_in_range` and `item_radio.get_vol_range` which are Anomaly
  base-game APIs. If we later add frequency-based quests (like STogether's
  delivery with radio beacons), port this file directly — it's 43 lines and
  STogether-authored, no licensing concern.

### `item_tent.script` (209 lines)

- **Author:** O.Faustle (Call of Misery 1.0c), adapted by STogether's bundler
- **Purpose:** Deployable-tent item behavior. Manages placed-in-world tent
  entities with radius / sections / sleepbag variants.
- **MP API:** none.
- **Decision:** do not ship. Content feature, single-player-oriented. Shipping
  would require the matching item configs, mesh, and texture files — out of
  scope for xrRazom's MP layer. Revisit as a content decision in Phase 3.

---

## Summary table

| Category | Count | xrRazom action |
| --- | --- | --- |
| Task-content (single-player quest types) | 16 | 14 skipped (content decision); 2 shipped (pump-station defense, stash) |
| MCM framework / helpers | 3 | Skipped; rely on user's base install |
| Russian-language-specific | 1 | Skipped permanently |
| STogether radio finder | 1 | Skipped; revisit if frequency quests are added |
| STogether tent item | 1 | Skipped; content decision |
| STogether MCM schema | 1 | Already ported as `xrr_mcm.script` |

**Total not-shipped:** 20 files from Enemy mod's `gamedata/scripts/` are intentionally
absent from xrRazom (the 2 promoted task scripts — pump-station defense and stash — are
shipped). None of them gate the MP layer. All are either content bundles
(quests, items), ecosystem helpers the user already has, or minor utilities whose
absence is harmless.

---

## Companion docs

- [script_port_audit.md](script_port_audit.md) — the MP-layer gap analysis (what had
  to be ported).
- [overview.md](overview.md) — high-level project layout.
