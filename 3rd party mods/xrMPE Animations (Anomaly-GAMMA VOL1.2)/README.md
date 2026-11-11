# xrMPE Animations — Anomaly-GAMMA VOL1.2

> **Superseded by `../xAGNA` (1.05)** — no longer bundled. Kept for rollback
> and for the analysis below.

Third-party **cosmetic** mod: a third-person actor + NPC animation overhaul for
S.T.A.L.K.E.R. Anomaly / GAMMA, derived from the xrMPE (X-Ray Multiplayer
Extension) animation set. Pure visual content — OMF motion banks + a few tuning
LTX files. No scripts, no engine code.

- **Author:** xrMPE Team / Chemzs
- **Source:** https://www.moddb.com/mods/stalker-anomaly/addons/xrmpe-npc-animations-anomaly-gamma
  — returned 404 on 2026-11-10; the author's current page is xAGNA's.
- **Package:** `xrMPE_Animations_ANOMALY-GAMMA_VOL1.2.rar` (FOMOD installer)
- **Version:** VOL1.2 (`fomod/info.xml` → `v1`)

## Why it's here / licensing

The xrMPE team **explicitly permitted xrRazom to use their animations** and
pointed us at *this* package as the redistributable, Anomaly-targeted form of
their work. A team member's note (paraphrased): *"this is not the current anim
set, and it won't be exactly like xrMPE out of the box — but it's already not
vanilla."* The comparison below confirms that precisely: it's a **GAMMA-adapted
derivative** of xrMPE, not upstream xrMPE and not vanilla.

## ⚠️ Payload is not tracked in git

The OMF banks (~95 MB) are **gitignored** — another author's redistributable
content (same policy as `FDDA/`). This README is the only tracked file. To
restore the payload, extract the FOMOD's `Animations\gamedata` into
`gamedata/` here and `fomod/` alongside it.

## Deployment (evaluation switch)

Optional, off by default. Packs the **whole package** (`gamedata/` — anim banks
**and** the `mod_system_*` LTX) into `db/mods/12_xrmpe_anims_gamedata.db0` in both
installs, behind `-XrMPE` (mirrors FDDA's `-FDDA`):

```powershell
.\build.ps1 -SkipBuild -XrMPE   # assets-only (this mod touches no C++)
.\build.ps1 -XrMPE              # full build + deploy incl. xrMPE
.\build.ps1 -Zip -XrMPE         # also fold into the release zip
```

⚠️ This is the **global** path, for *seeing how the anims look in-game* — it
overrides base stalker/NPC animation for the **real player and every NPC** (the
engine still globs `modded_stalker_animations\*.omf` on top), and the bundled LTX
retunes movement/weapon-pos game-wide. It also shifts the co-op config fingerprint,
so it must be deployed to **both** installs — which the switch does. This is *not*
the curated-proxy approach below; it's the fast way to evaluate before curating.

## ⚠️ Local patch: slot-4 (RPG) torso clips reverted to vanilla

**Fixed + verified in-game 2026-07-10.** The pack re-authors the 58
`(dmg_)norm/cr_torso_4_*` clips (animation_slot 4 = RPG-7), holding the launcher
at chest height like a rifle instead of shouldered — and its `_wpn_pos.ltx`
doesn't cover the RPG (the FOMOD flags weapon positions as "not yet optimized").
Why the weapon follows the hands at all: `CWeapon::UpdateXForm` pins the weapon
to `bip01_r_finger1` and aims it along the right→left finger axis
(`weapon_bone0/1/2` in m_stalker.ltx / actor.ltx) — an OMF carries no attachment
data, so wrong hand poses = wrong weapon placement, and no IK exists to snap
hands back onto the grips.

Our `stalker_animation.omf` was therefore patched in-place with
`patch_xrmpe_rpg_slot4.py` (kept outside this repo; needs its sibling
`extract_omf.py`; vanilla donor bank at
`C:\tmp\stock_omf\meshes\actors\stalker_animation.omf`): all 58 slot-4 clips
replaced by the vanilla versions (byte-identical graft; bone partitions of both
banks are identical). `stalker_animation_new.omf` also carries reworked torso_4
clips but **no stalker/hero visual references that bank** (checked all extracted
actor OGFs + engine source), so it is untouched.

- Pre-patch original: `stalker_animation.omf.orig-prepatch` (mod root, kept out
  of `gamedata/` so `Pack-OptionalMod` doesn't bundle it).
- **If you ever re-extract the FOMOD payload, re-run the patch script**, then
  repack with `.\build.ps1 -SkipBuild -XrMPE`.

## What's in the package

`gamedata/meshes/actors/` — third-person 47-bone stalker-skeleton motion banks:

| File | Motions | Role |
| --- | --- | --- |
| `stalker_animation.omf`        | 1079 | base stalker locomotion + idle/scene/item |
| `stalker_animation_new.omf`    | 1278 | the "new" reworked bank (torso overlays, aims) |
| `stalker_scripts_animation.omf`| 587  | scripted/sequence anims |
| `stalker_smart_cover_animation.omf` | 539 | smart-cover anims |
| `stalker_scenario_animation.omf`| 442 | scenario/cutscene anims |
| `soldier_animation.omf`        | 466  | military faction NPCs |
| `bandits_animation.omf`        | 131  | bandit faction NPCs |
| `zombied_animation.omf`        | 254  | zombified NPCs |
| `monolith_animation.omf`       | 6    | monolith faction (tiny overlay) |
| `critical_hit_grup_1..7.omf`   | —    | death/critical-hit reactions |

`gamedata/configs/mod_system_zzzzzzzzzzzzzz_xrmpe_chemzs_*.ltx` — tuning that
makes the anims *look right on a moving body*:
- `_actor.ltx` — actor movement/stamina params (run/sprint/walk coefs, limping)
- `_m_stalker.ltx` — `stalker_step_manager`, `stalker_movement_speeds`, `stalker`
- `_wpn_pos.ltx` — third-person weapon hold position/orientation for **4 weapons
  only** (ak74u, bm16, mp5, toz34). The FOMOD itself flags vanilla weapon
  positions as "not yet optimized."

Every bank is the **same skeleton as our proxy**: 3 bone-parts / **47 bones**,
params version 3–4. → everything here is graft-compatible with
`xrRazom/.../modded_stalker_animations/xrr_proxy_player.omf` (also 47 bones).

## Comparison — vanilla vs real xrMPE vs this GAMMA package vs our proxy

Measured with `xRazom-anims/extract_omf.py` (motion-name sets + per-motion data
chunk byte sizes). "real xrMPE" = `c:\tmp\xrmpe_unpacked\meshes_actors_anims`.

### `stalker_animation.omf`

| Source | Motions | vs vanilla |
| --- | --- | --- |
| vanilla      | 1075 | — |
| real xrMPE   |  983 | dropped 96 vanilla motions, added 4 |
| **GAMMA**    | 1079 | **keeps ALL 1075 vanilla + the 4 xrMPE additions** |

GAMMA is a **strict superset of both vanilla and real xrMPE** (only-vanilla = 0,
only-xrMPE = 0). The 96 motions real-xrMPE dropped (campfire/idle/scene flavor:
`drink_idle` ×24, `stoya_kurit` ×12, `animpoin_sit` ×9, `item_3/5` draws,
`bar_0_stakan`…) are **retained** here — so the engine never asks for a motion
that's missing (no T-pose risk).

**Keyframe provenance** (979 motions shared by all three, compared by data size):
- **498** GAMMA motions are byte-identical to **xrMPE-reworked** data (≠ vanilla)
- **0** fall back to vanilla where xrMPE had reworked them
- **362** differ from *both* — Chemzs **further re-animated** them, usually much
  richer (e.g. `norm_idle_0`: vanilla 7.5 KB → xrMPE 8.0 KB → **GAMMA 19.5 KB**;
  `norm_torso_1_aim_0`: 7.4 → 7.7 → **20.0 KB**)
- 119 ambiguous (identical size in all three)

→ GAMMA = xrMPE-reworked keyframes where xrMPE reworked them, Chemzs' own richer
re-animations on top, **every vanilla motion retained** as a safety net. This is
exactly "not vanilla, but not upstream-xrMPE either."

### `stalker_animation_new.omf`

| Source | Motions |
| --- | --- |
| real xrMPE | 1116 (v4) |
| **GAMMA**  | 1278 (v3) — superset, **+162** |

The 162 GAMMA-only motions are dominated by **`norm_torso` ×65 + `cr_torso` ×8**
(upper-body weapon/aim/item torso overlays), idle variants, and `binoculars_*`
draw/hide. These torso overlays are the **most proxy-relevant** content in the
whole package (our proxy syncs torso aim / lean / item-use).

### `stalker_scripts_animation.omf` / `stalker_smart_cover_animation.omf`

- smart_cover: GAMMA == real xrMPE (539 motions, byte-identical 9.4 MB). No decision.
- scripts: same 587 names; GAMMA carries more data (19.8 vs 18.0 MB) → reworked.

### NPC faction banks (`soldier`, `bandits`, `zombied`, `monolith`, `scenario`)

Not present in our xrMPE unpacked reference at all — these are GAMMA's
faction-split adaptation. Relevant only to a **game-wide NPC cosmetic overhaul**,
not to the co-op layer.

### Our proxy — `xrr_proxy_player.omf`

134 motions, v4, 47 bones — a hand-built graft. Skeleton-identical to every bank
above, so any GAMMA motion can be grafted in with the existing
`xRazom-anims/graft_*.py` tooling.

## How proxy animations are actually loaded (read before deciding)

The proxy does **not** reference a private OMF. The engine globs the whole folder:
[`SkeletonAnimated.cpp:838-851`] — whenever a visual's `motion_refs` contains
`stalker_animation.omf`, it additionally loads **every**
`actors\modded_stalker_animations\*.omf` into that visual's motion set. Two
consequences that drive everything below:

- **Not proxy-scoped.** That condition fires for *every* visual referencing
  `stalker_animation` — the real player's 3rd-person body and **all stalker NPCs**,
  not just the proxy. Whatever lands in the folder is offered to all of them.
- **Last-wins on name collision.** Motion lookup (`LL_MotionID` /
  `ID_Cycle_Safe`) walks slots **high→low, breaks on first match**; our folder
  loads *after* the base bank → higher slot → **our motion overrides vanilla for
  every stalker** when names collide. New (non-colliding) names are inert unless
  something requests them — only the proxy code requests the proxy-specific ones.

→ The real design lever is **not** file packaging (graft into `xrr_proxy_player.omf`
vs. ship a second OMF beside it — that's bookkeeping). It's **which motion *names*
we let into the folder**, because every colliding name silently re-animates all
NPCs + the real player. `xrr_proxy_player.omf` today is curated to ~4 collisions
with the vanilla base bank; dumping GAMMA `stalker_animation_new.omf` whole (1278)
would collide on **370** vanilla names = a game-wide animation change.

## Migration recommendation — what to take

1. **Proxy avatar (recommended, in-scope).** Build a **curated GAMMA-derived OMF**
   and drop it into `modded_stalker_animations/` (a second file is fine — no need
   to merge into `xrr_proxy_player.omf`). Include only: (a) the GAMMA-only *new*
   names we want the proxy to play (`norm_torso`/`cr_torso` overlays, `binoculars_*`
   — ~162 candidates, low-risk because NPCs never request them), plus (b) any
   existing-name overrides we *deliberately* choose. Source = GAMMA (richest
   keyframes, 47-bone compatible, keeps vanilla fallbacks). Curation is the point:
   it's what separates "nicer proxy" from "accidentally reskinned every NPC."
2. **Global NPC/actor overhaul (optional, out-of-scope for co-op).** If we ever
   want the whole game to look xMPE, deploy the package as a packed `db/mods`
   archive behind a build switch (mirror FDDA's `-FDDA` / `10_fdda_gamedata.db0`
   pattern). Flag clearly that this **changes single-player visuals** — it is a
   product choice, not a networking requirement. Not wired up yet.
3. **Config LTX — do NOT drop in globally.** `_actor.ltx` / `_m_stalker.ltx`
   retune player movement/stamina and NPC step/speed *game-wide*; `_wpn_pos.ltx`
   covers only 4 weapons. Migrating these as `mod_system_*` would alter
   single-player feel. If correct third-person weapon hold on the *proxy* is
   wanted, solve it in proxy-specific config, not a global override.

**Per-file verdict (if/when installed): always take the GAMMA version** — for
every file it is a superset (or equal) of both vanilla and real xrMPE, with the
richest keyframes and no dropped motions.
