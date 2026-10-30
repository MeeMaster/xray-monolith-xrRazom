# Package E — phase-2 write report (four small engine docs)

## Written

`docs/engine/vanilla-game-logic.md`
- Intro + Contents: condlist clause and bullet.
- New `## Condlists` (after Info portions): O1 grammar typing + `tonumber(p) or p`; `~N` = N % chance; O2 task condlists get `(db.actor, db.actor)` (the host's actor on a host); link to `actor-avatar-npc.md#meet-talk-and-conditions`.
- Goodwill limits and dead fields: sympathy bullet replaced with the row-6 corrected text (`set_squad_sympathy`, `sympathy = 1` squads).

`docs/engine/render-physics-anim.md`
- Visuals and attachments: hand props parented with `script_attachment::SetParentBone`, not a bone callback (`xrr_avatar_prop.cpp`, `xrr_avatar_detector.cpp`), extending the existing sentence.
- First-person camera and HUD: O4 `game.stop_hud_motion` / `stop_hud_anm` / `stop_all_hud_anms`; O5 `[hud_movement_layers]` global (one line); `custom_ui_func` first-person only. Contents bullet updated.

`docs/engine/ui-dxml-fonts.md`
- Where files live: `Xr_ini.cpp` → `src/xrCore/`, `core/` added.
- Script windows: O9 `Register_UI` / `Unregister_UI` registry.
- dxml and XML loading: O7 string tables (one table per language, debug-only duplicate check, last wins, `eng` first under `use_english_text_for_missing_translations`).
- New `## ltx and DLTX loading`: O6 (six forms incl. `!key`, `>`/`<` list edits, parent add/remove, fatal duplicate, `mod_<root>_*.ltx` root-file rule, wildcard `#include`). Contents bullet.
- The options store: settings are console vars, not MCM, because base Anomaly has no MCM (no count).
- Map spots: O8 server-only id tracks the se object.
- The PDA taskboard: sim task told by section-name prefix → `_G.xrr_task_sim_overrides` (was absent).

`docs/engine/threads-timing.md`
- Frame time during a join: kept "about 4 s" (the drain frame); added the 30.4 s / 11.3 s single frames, 2.4–3.9 s others, 15.7 s to the first mirror spawn, and the wall-clock-deadline implication with the `alife-objects-ids.md#deferred-and-id-keyed-queues` link. Contents bullet.

## Not written, and why
- **O3** (active section saved per object, `xr_logic.save_obj` / `load_obj`): it is a persistence trap, not condlist evaluation; its neighbour (`on_timer`) is in `lua-script-env.md` § Vanilla script state traps. Route to the lua-script-env writer.
- Hand-prop "so it survives a visual change" consequence: not in the ledger; mechanism only written.
- O10, O11, the two `alife-objects-ids.md` decisions: routed elsewhere by the ledger.
- `>key`/`<key` and `!![sec]` meanings were not spelled out in the ledger; confirmed from `CInifile::LTXLoad` / the `>`/`<` comment in `Xr_ini.cpp` before writing.

## contradictions_E sweep
Sections anomaly_modding_book_notes, §6 rows and deferred_state_timer_audit: the only row against these four files is E-S5 (sympathy), fixed. Nothing else in them stated wrongly.

## Close-out
- lua-script-env writer: take O3.
- `docs/gamma`/quest guide: the sim-task decision now lives in `ui-dxml-fonts.md` § The PDA taskboard; `guides/quest_task_sync.md` needs no copy.
