# GAMMA compatibility — broad investigation guide

Purpose: drive the (future) broad investigation of what G.A.M.M.A. brings and how much attention
each mod needs for xrRazom co-op. This file is the brief; `HOOK_SURFACE.md` (same folder) is the
ground truth of what xrRazom hooks — every subagent must read both before scanning mods.

## Inputs the investigation session needs

- This repo (mounted).
- GAMMA install, mounted read-only:
  - `D:\GAMMA\.Grok's Modpack Installer\G.A.M.M.A` — modpack definition, MO2 `mods/` tree,
    modlist/load order.
  - `D:\GAMMA\.Grok's Modpack Installer\G.A.M.M.A\modpack_patches` — GAMMA's own patches
    (these override the mods they patch; always check here after checking a mod).
- Unpacked vanilla configs for diffing: `C:\tmp\anomaly_unpacked\configs\`.

Do NOT deep-read mod content up front. Work from the modlist: name → category → risk tier first;
open files only for mods that land in a tier that requires it.

## Verdict vocabulary (use exactly these)

- **SAFE** — asset/data-only, no script or engine surface. No action.
- **VERIFY** — expected safe, but confirm one specific thing in-game or by one targeted file check
  (state the thing).
- **REVIEW** — touches a Tier 1–4 hook target or a sync-domain assumption; needs a per-mod
  compat note before GAMMA support ships.
- **BLOCKER-CANDIDATE** — replaces a Tier 0–1 surface, needs engine features we lack, runs
  scripted logic on NPCs/actor that would execute on mirrors/proxies, or introduces stateful
  mechanics outside our sync domains that materially desync gameplay.

## Category → default tier + what to check

| Category | Default | Check |
| --- | --- | --- |
| Textures / graphics / shaders / weather visuals | SAFE | Shader mods only: engine-feature dependency (Tier 0) |
| Sounds, voice lines, music | SAFE | Non-vanilla *sound activators* (scripts triggering sounds outside `xr_sound.set_sound_play`) → VERIFY; we patch `set_sound_play` ordering |
| Texts / translations / descriptions | SAFE | Nothing (fingerprint covers config-text divergence) |
| Animations (weapon/actor OMF, HUD anims) | VERIFY | In-game only: proxy stalker uses `modded_stalker_animations` OMFs — confirm GAMMA anim sets don't break proxy/mirror animation playback or add scripted anim controllers |
| Items (new weapons/consumables/outfits) | SAFE→VERIFY | Item = config + assets → safe (both sides have it, fingerprint enforces). Scripted *use effects* (`actor_on_item_use` handlers, custom use functors) → VERIFY the effect is host-side-meaningful or actor-local |
| UI/UX (inventory rework, HUD, PDA) | VERIFY→REVIEW | REVIEW if it ships/rewrites `ui_main_menu`, `ui_inventory`, `utils_ui`, `ui_workshop`, `item_repair`, `pda` — all monkey-patch targets (HOOK_SURFACE Tiers 1–2) |
| Quests / questlines (DRX, storyline additions) | REVIEW | Do they flow through `axr_task_manager`/`task_manager`/`dialogs` functors we patch? Custom task types → quest_serialize coverage. Custom `xr_effects`/`xr_conditions` that spawn/teleport/give items → host-authority question |
| Custom mechanics (repair/crafting economy, BHS-style body health, radiation, sleep, fast travel…) | REVIEW | GAMMA's repair/parts/crafting rework is a *direct* Tier 2 collision (item_parts, inventory_upgrades, item_repair, ui_workshop). Stateful mechanics outside sync domains (HOOK_SURFACE Tier 6) → desync assessment: is state actor-local (fine) or world/NPC-shared (problem)? |
| AI (combat overhauls, schemes, NPC looting/behaviour) | REVIEW (close) | Mirror-brain leak: does any logic activate per-NPC on the *peer*? Does it hook binders/schemes outside our mirror suppression? Host-side-only logic is fine — outcome is synced. Also `xr_combat_ignore` chain order |
| Mutants (new monsters, abilities) | REVIEW | New monster classes → mirror spawn/apply support; scripted abilities → `MONSTER_ABILITY_EFFECT`-style replication coverage |
| Warfare / faction sim changes | REVIEW | We patch warfare + relations + squad spawning; host-authoritative already, check peer-side observers |
| Engine-feature mods (need modded exes: shader APIs, LTX extensions, script exports) | BLOCKER-CANDIDATE until proven | Diff required exports vs our fork (`README-modded-exes.md`, DXML.md) |

## Subagent brief template

Each investigation subagent gets a slice of the modlist and returns one table row per mod:

```
| Mod | Category | Verdict | Colliding files/functions | One-line rationale / follow-up |
```

Instructions to embed in every subagent prompt:

1. Read `docs/gamma/HOOK_SURFACE.md` and this guide first.
2. For each mod: classify by category, apply the default tier, then *escalate only on evidence*:
   - `ls` the mod's `gamedata/scripts/` — no scripts and no configs → SAFE, done.
   - Scripts present → grep them for: the Tier 1 filenames; the Tier 2–4 monkey-patch targets
     (module.function names from HOOK_SURFACE); `RegisterScriptCallback` on NPC-side callbacks;
     `pick_section_from_condlist` wraps.
   - Same-name file as any Tier 1 override → BLOCKER-CANDIDATE, flag for deployment-order test.
3. Check `modpack_patches` for a same-named patch — GAMMA's patch supersedes the mod's own files.
4. Never propose fixes; this pass is inventory + verdict only. Uncertain → REVIEW with the open
   question stated, don't guess SAFE.
5. Report exact file paths for every non-SAFE finding.

## Cross-cutting questions the investigation must answer (once, not per mod)

1. **Deployment model:** how do xrRazom's loose `gamedata/` files interact with GAMMA's MO2 VFS?
   Who wins on filename collision? (Determines whether Tier 1 overrides are shadowed.)
2. **Engine parity:** full diff of GAMMA's modded-exes script exports / engine features vs our
   fork. Produces the definitive BLOCKER list.
3. **Fingerprint viability:** does a synced GAMMA install pair actually produce identical
   `pSettings` CRC32? Any machine-generated ltx?
4. **Mirror scheme suppression audit:** enumerate the exact mechanism that keeps Lua schemes off
   mirror NPCs and player dummies, so AI-mod findings can be judged against it precisely.
5. **DRX version drift:** GAMMA's DRX task scripts vs the functions `xrr_patch_quest_drx.script`
   expects.
