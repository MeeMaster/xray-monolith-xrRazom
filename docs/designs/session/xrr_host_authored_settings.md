# Host-authored settings — umbrella

Status: **skeleton, nothing designed and nothing implemented.** 2026-08-11, rev 0.
This file is the shared frame for three workstreams; each has its own doc. Sections
marked **TO FILL** are the work of the next sessions. Facts in §4 were verified against
the tree on 2026-08-11 and are safe to build on; everything else is a question.

Sub-docs:

- **A** — [xrr_settings_migration_from_mcm.md](xrr_settings_migration_from_mcm.md) — move
  xrRazom's own configuration out of MCM into the engine Settings (Options) tree.
- **B** — [xrr_main_menu_patch_not_replace.md](xrr_main_menu_patch_not_replace.md) — stop
  shipping whole-file main-menu overrides; patch the vanilla ones instead.
- **C** — [xrr_mcm_host_authority.md](xrr_mcm_host_authority.md) — MCM storage model, the
  host→peer config overlay, the opt-out hook, and the peer-side UI lock.

## 1. Goal

**TO FILL.** One paragraph. The ask, in the user's words: *"give host authorship over MCM
configuration of peers"*. Fill in what that means precisely — which settings the host
authors, what a peer keeps for itself, and what the player sees when the two disagree.

State explicitly what this is **not**: not a settings-sharing convenience feature, and not
a replacement for the HELLO config fingerprint (§4.5), which stays the gate for
*installed-content* mismatch.

## 2. Why — the class of failure this closes

**TO FILL.** Anchor on the already-recorded antecedent rather than re-arguing it:

- [xrr_dao_coop_support.md](../world/xrr_dao_coop_support.md) §10a, *"MCM parity — deferred pending
  a general mechanism"* — the config fingerprint covers `pSettings`, not MCM state, so
  divergent per-mod MCM settings are invisible; a per-mod sync was rejected as the
  per-mod treadmill triage exists to avoid. **This doc is the general mechanism that
  deferral was waiting for.**
- Concrete divergence examples, measured 2026-08-11 (survey in C §3.1 — 105 enabled mods
  carry MCM pages, ~1,868 settings; 29 world-affecting, 11 mixed, 65 local): DAO
  (`drx_da` anomaly density/cleanup — the known one), G.A.M.M.A. ZCP Balanced Spawns
  (`smr_*`, 8 pages of spawn/population chances), Weapon Parts Overhaul (`wpo`
  jam/degradation chances), Stealth Overhaul (`stealth` AI perception), Body Health
  System (`body_health_system` damage rules).
- The 65 local mods (HUD/shaders/sound/input — the majority) are exactly where host
  authority would be wrong, which is what fixes the default at peer-local (§3, C §3).

## 3. Ownership taxonomy — the one decision both A and C consume

**Filled 2026-08-11 by A.** The five buckets survived A's full inventory unchanged — each of
xrRazom's 16 options fell into exactly one, classified by *where the value is consumed*
(A §3). Both the migration (A) and the MCM overlay (C) consume this table; neither invents
its own.

| Class | Authority | Peer UI | Persisted on peer? | Example |
| --- | --- | --- | --- | --- |
| Local preference | peer | editable | yes | HUD marks, chat sound |
| Session rule | host | locked, shown | no (overlay only) | friendly fire, teleport radius |
| World-affecting mod setting | host | locked, shown | no (overlay only) | DAO anomaly density |
| Host-only / meaningless on a peer | host machine | hidden or inert on peer | n/a | listen port, Steam vs LAN, **max players** |
| Identity | peer, host-validated | editable | yes | player name (`PLAYER_NAME_CHANGE`) |

**Refinement A found, and it sizes C's wire.** *Session rule* subdivides by **evaluation
site**, and only one of the three sub-kinds strictly needs a host→peer push:

1. **Host-evaluated already** — the peer's copy is never read (`allow_peer_save_load` is
   gated on `is_host()` before the value is even fetched). Correct today; wants the lock for
   honesty, not a wire message.
2. **Carried per event** — the value travels inside the message the initiator sends and every
   machine honours the sender's number (`tag_duration`, `teleport_radius`). Consistent within
   an event already; host authority only changes *whose* number it is.
3. **Independently evaluated per machine** — no carriage, no gate: host and peer can hold
   different values and both act on them (`friendly_fire`, checked on each receiving machine
   in `xrr_rpc_npc_hit.cpp`). **The only sub-kind that silently diverges, and the only one
   that requires C's overlay to be correct.**

Classify a third-party MCM key the same way before assuming it needs the wire — for kinds 1
and 2 the cheapest correct fix is a lock, not a message.

**Resolved 2026-08-11 by C (policy recorded here, mechanism in C §3):** *world-affecting*
is not decidable by us for a third-party mod — evaluation site is invisible from outside
the mod — so it is **declared**: a curated xrRazom seed list plus a
`declare(prefix, "host"|"local")` hook, with undeclared keys defaulting to **peer-local**.
The default falls on that side because wrongly locking a local preference is an active
wrong under this table, while an unknown divergent key is the status quo and costs one
data line to fix once triage finds it. `key_bind` and console-`cmd`-backed options are
never authored, regardless of declaration.

## 4. What exists today — verified inventory

Facts checked on 2026-08-11. Line anchors are to the working tree and to the GAMMA
install; the MCM copy in `D:\GAMMA\mods\109- MCM …\` and the one in the test install are
**byte-identical** (MCM 1.7.1), so a single set of anchors serves both.

### 4.1 xrRazom's own configuration lives in MCM

> **Superseded 2026-08-11 by A, which shipped.** Every file and symbol named in this
> sub-section is gone: the 16 options are engine console variables
> (`src/xrGame/xrRazom/core/xrr_settings.h`) edited at *Options → xrRazom*. Kept as
> the record of what C's overlay was originally sized against — for third-party MCM
> keys, which is C's actual subject, §4.2 onward is still current.

[xrr_mcm.script](../../xrRazom/gamedata/scripts/xrr_mcm.script) declares one MCM tree
(`id = "xrrazom"`, 17 options): player name, hosting (3), session rules (3), visibility
(4), tag duration, chat (2), teleport (2).

Reads are centralised in
[xrr_core.script:92-114](../../../xrRazom/gamedata/scripts/xrr_core.script:92) (`_mcm()` →
`ui_mcm.get`) and re-read by `RestoreSettings()`
([:150-181](../../../xrRazom/gamedata/scripts/xrr_core.script:150)) on the `on_option_change`
callback, which then pushes each value into C++ (`SetMaxPlayers`, `SetFriendFire`,
`SetDrawPlayerMarks`, `SetTagDuration`, `SetChatSound`, `SetTeleportRadius`,
`SetHostAutoConfig`).

Three call sites bypass `ui_mcm.get` and read the backing store directly, because
`ui_mcm.get` asserts at the cold-start menu (`assert(not gathering, …)`, `ui_mcm.script:705`):
`_G.xrr_mcm_player_name` in [xrr_core.script:32](../../../xrRazom/gamedata/scripts/xrr_core.script:32),
and its two deliberate duplicates in
[ui_main_menu.script:14](../../xrRazom/gamedata/scripts/ui_main_menu.script:14) and
`xrr_ui_peer_faction.script`. The name is stored **quoted** so the LTX writer keeps its
spaces. Any migration (A) must carry all four sites.

### 4.2 MCM's storage model

- Backing store: `axr_main.config` (`gamedata\configs\axr_options.ltx` — `ini_file_ex`
  resolves the name under `$game_config$`, `_g.script:1598`; **not** `appdata\`, corrected
  2026-08-11), section **`"mcm"`**, key = the option's slash path
  (`"xrrazom/show_marks"`). Section name is fixed at `ui_mcm.script:122`.
- Read/write choke points: `ui_mcm.get(id)` at `ui_mcm.script:704` and `ui_mcm.set(id, v)`
  at `:758`. `get` falls back to the option's `def` (or a `curr` functor, or a console
  command) **and writes the default back to disk** when the key is missing.
- Apply path: `UI_MCM:On_Accept` at `:2393` — writes `opt_temp` into `axr_main.config`,
  runs each option's `functor`, then fires `on_option_change` (only when
  `level.present()`) and `mcm_option_change` (always, with a changed-key set).
- Callbacks MCM registers: `mcm_option_change`, `mcm_option_reset`,
  `mcm_option_restore_default`, `mcm_option_discard` (`:196-199`).
- Tree construction: `init_opt_base()` at `:202` rebuilds the whole tree; `gather_options()`
  at `:340` scans `$game_scripts$` root for `*mcm.script` files exporting `on_mcm_load`.
- Per-option gating already in MCM: `precondition` (hides the control), `postcondition`
  (gates the functor), and the 1.7 UI hooks `ui_hook_functor` / `on_selection_functor`.
- Enumeration of every stored key: `axr_main.config:collect_section("mcm")` (used by
  `dph_mcm_save_storage`, §4.4).

### 4.3 The engine Settings (Options) tree and its extension seam

- `ui_options.script` (vanilla; unpacked reference at
  `D:\Playground\anomaly_unpacked\scripts\ui_options.script`) stores in the same
  `gamedata\configs\axr_options.ltx` under section **`"options"`** (`:32`), plus console
  commands (`cmd = …`) persisted to `appdata\user.ltx` by `cfg_save`. Note `On_Accept`
  writes *both* stores unless the option declares a `curr` functor (`:2337`).
  In GAMMA the effective copy of this file is **G.A.M.M.A. UI's**, which leaves
  `init_opt_base` / `init_opt_coder` / `get` / `Reset_opt` / `On_Accept` unchanged
  (verified 2026-08-11; the other five copies in the modlist are disabled).
- Extension without forking the file: `on_xml_read` → wrap `ui_options.init_opt_base` and
  `table.insert(ui_options.options, …)` — see
  [ui_options_modded_exes.script](../../../gamedata/scripts/ui_options_modded_exes.script)
  and the smart-constructor API in
  [options_builder.script](../../../gamedata/scripts/options_builder.script)
  (`page`, `group`, `check`, `track`, `list`, `input`, `line`, `desc`, `import_into`).
  Both already live in this repo's root `gamedata/` (the modded-exes companion layer).
- **The lock pattern the user named** ("similar to how Gameplay settings are blocked"):
  a tree node carries `precondition = {level_present}` + `output = "ui_mm_warning_…"`;
  when the precondition fails, `Reset_opt` renders the `output` string in place of the
  controls (`ui_options.script:1301-1305`). Vanilla uses it for `gameplay_diff` and
  `economy_diff` (`:323`, `:346`).

### 4.4 Save-embedded MCM state (latent hazard)

`dph_mcm_save_storage.script` ships **with MCM** and moves registered MCM subtrees into
the save file: `save_state` reads every matching key via `ui_mcm.get`, `load_state` writes
them back via `ui_mcm.set` — i.e. **into `axr_options.ltx`**, on every load. No GAMMA mod
currently calls `register_module`, so it is inert today, but any mod that adopts it turns
save-load into a writer against the real store. C's "never persist received config" rule
has to survive that path.

### 4.5 What already does host-authored settings, per-domain

[xrr_patch_difficulty.script](../../../xrRazom/gamedata/scripts/xrr_patch_difficulty.script)
is the working precedent and the thing C should generalise: it wraps
`game_difficulties.set_game_factor` / `set_eco_factor` to drop peer-local writes, re-pushes
on host change (debounced, `JOIN_DIFFICULTY`), and locks the peer's UI by wrapping
`ui_options.UIOptions.Reset_opt` — injecting a `desc` note, stripping presets, and calling
`Enable(false)` over the control registries (`_Track`, `_Check`, `_List`, `_Input`,
`_Radio`). Its own comment records the gap: *"ui_options only — ui_mcm lacks these
groups."*

Adjacent, deliberately **not** the same thing: the HELLO config fingerprint
(`xrr_local_config_fingerprint()`,
[xrr_net_handshake.cpp:42](../../../src/xrGame/xrRazom/net/xrr_net_handshake.cpp:42), CRC32
over the merged `pSettings`, hard-rejects a mismatched peer at `:396`). It proves the two
installs ship the same LTX content; it says nothing about runtime MCM state.

## 5. Workstreams and sequencing

A, B and C are independent in mechanism (Q1, §7) — no forced order. What couples them:

- A and C both consume §3's taxonomy, and both need invariant 5's lock, which must be
  **one** implementation.
- B touched files A touched, and A landed first: `ui_main_menu.script`'s MCM player-name
  reader is gone (A §5), so B inherits a file with no settings coupling left in it. What B
  still shares with A is the *pattern* — A's `modxml_xrr_options.script` is the worked
  example B generalises (B §1).
- C is the only one that needs a wire format and a protocol slot.

Actual order, as it happened: **A → B → C** — A first because its inventory produced the
taxonomy and the lock module both others consume; B second as pure debt-repayment with no
coupling; C last because it is the only one with a wire surface and it inherits A's lock
and B's menu-time pump (`CMainMenu::OnFrame`), which C's join-time snapshot delivery
relies on.

## 6. Cross-cutting invariants

Constraints any of the three designs must satisfy. **Extend this list; do not relax it
without saying so in the doc that relaxes it.**

1. **Solo play is byte-for-byte unchanged.** No session → no overlay, no lock, no
   substitution, vanilla store only.
2. **MCM must remain optional.** MCM is a mod. Nothing xrRazom needs to boot, host, or
   join may hard-depend on `ui_mcm` being loaded (today `xrr_core._mcm` already degrades
   to defaults, `ui_main_menu` already `if ui_mcm then`).
3. **No per-mod wire cases.** One message class for the whole domain — sub-action byte or
   sentinel before a new `XrrMsgType`. Read the next free slot and
   `XRR_PROTOCOL_VERSION` at the source, never from a doc.
4. **Received config is never written to the peer's own store.** The peer's
   `axr_options.ltx` must read the same before and after a session, including across
   save/load and including the `dph_mcm_save_storage` path (§4.4).
5. **A locked control is visible and explained**, not hidden — the player must be able to
   see what the host chose. (Vanilla's `output` pattern hides the group and shows a
   reason string; xrr_patch_difficulty keeps the panel and greys it. Pick one in C and
   apply it everywhere.)
6. **Three locales.** Every new string ships eng + rus + **ukr**; rus/ukr are cp1251 —
   never edited with the Edit tool.
7. **Patch, don't replace** (B's rule, applied to all three): monkey-patch through
   `module.ClassName`, dxml `on_xml_read` injection, or an existing extension seam.

## 7. Open cross-cutting questions

**Q1 — RESOLVED (user, 2026-08-11): A is independent of C, and it is wanted on its own
merits.** A is *not* a prerequisite for C and must not be justified as one — C's overlay
would cover xrRazom's own options either way. A ships because leaving our configuration in
MCM is wrong on four counts, recorded in
[A §2](xrr_settings_migration_from_mcm.md#2-motivation): the hard MCM dependency; our
options being lost among ~100 other mods' pages in GAMMA; our tree not being purely local
configuration (it holds session rules, which want structure MCM's flat page can't give);
and the architectural inversion — **MCM exists so mods can have a settings page without
engine code, and we have the engine.** Detouring through Lua for our own configuration made
sense as early-dev speed; it doesn't now.

Sequencing consequence: A and C can proceed in either order or in parallel. They still
share §3's taxonomy and invariant 5's single lock implementation.

**Q2 — Where does the host's authority list come from?** Hand-maintained xrRazom list,
per-mod declaration, opt-out-by-default over the whole `mcm` section, or a hybrid.
Interacts directly with §3.

**Q3 — Snapshot or stream?** Does the host push its authored config once at join (a bulk,
alongside the other Phase-A snapshots) and then on change, or does the peer request per
key on read? The read path is `ui_mcm.get`, which is called from module load and from
per-frame code — a request/response per read is out.

**Q4 — What happens to a peer that joins with a *newer/older* mod set?** The fingerprint
already rejects installed-content mismatch, but MCM keys can exist on one side only. Define
the behaviour for unknown keys in both directions.

**Q5 — Does host authorship apply retroactively to a save?** Peer's own solo save later
loaded solo: values are the peer's own (invariant 4 guarantees it). Peer's *host-side*
save: n/a. Confirm there is no third case.

## 8. Wire / protocol sketch

**Class decision, 2026-08-11 (detail in C §5):** one slot with a sub-action byte —
`MCM_AUTHORITY` (0xB4 at design time; re-read the next-free slot at implementation),
host → peer only, sub-actions SNAPSHOT / DELTA / REMOVE. Keys are full string paths
(self-describing across mod-set drift; a realistic authored set is ~1 KB, so interning
buys nothing); values are tagged bool (u8) / number (f64) / string. No proto bump — 76 is
still unpublished and HELLO is untouched. `PEER_VAR` confirmed wrong on both axes
(peer→host, host-persisted). The snapshot rides the HELLO-accept path *before*
`SHOW_START`, not Phase A — it must be in the peer's C++ before the join VM exists (C
§4.2).

## 9. Test gates

**TO FILL.** Two-machine GAMMA runs by default. Each gate: setup, action, expected on
host, expected on peer, and the log line that proves it. Include at minimum: peer's
`axr_options.ltx` unchanged after a session (invariant 4), lock visible and Apply a no-op,
MCM absent on one side, and a mid-session host change reaching the peer.

## 10. Status log

- **2026-08-11** — skeleton created; §4 inventory verified against the tree. No design
  decisions taken.
- **2026-08-11** — Q1 resolved by the user: A is independent of C and ships on its own four
  reasons (A §2). §5 sequencing updated accordingly — no forced order.
- **2026-08-11** — A designed (rev 1). §3 taxonomy filled and validated against A's 16-option
  inventory, plus the evaluation-site refinement that tells C which session rules actually
  need a wire push. §4.2/§4.3 corrected: `axr_options.ltx` lives in `gamedata\configs\`, not
  `appdata\`; `On_Accept` writes both stores unless `curr` is declared; GAMMA's effective
  `ui_options.script` is G.A.M.M.A. UI's copy, unchanged in every function the seam uses.
  Two decisions A took that C inherits: **invariant 5's lock is one extracted module**
  (`xrr_ui_option_lock.script`, the `Reset_opt` wrap generalised from
  `xrr_patch_difficulty`) bound to both `ui_options.UIOptions` and `ui_mcm.UI_MCM`, which
  carry identical control registries — see A §7; and **C's overlay must never write a
  console variable** (`exec_console_cmd`), because `cfg_save` runs on every options Apply
  and on clean exit, so a cvar write is a persist to the peer's `user.ltx` and breaks
  invariant 4 — see A §4.0 Q4.
- **2026-08-11 — A implemented** (uncommitted, untested in-game; A §10 rev 2 has the
  detail and the deviations). Consequences for the other two: §4.1's inventory is
  historical, `dph_mcm_save_storage` (§4.4) can no longer reach any xrRazom value, and
  invariant 5's lock now exists as `xrr_ui_option_lock.install(ui_module, class_name,
  should_lock, note_key)` — bound to `ui_options.UIOptions` twice (the difficulty
  panels, and A's `xrrazom/xrr_session`), with the `ui_mcm.UI_MCM` binding left for C.
  B is untouched: `ui_main_menu.script` is still a whole-file override.
- **2026-08-11 — B designed (rev 1), nothing implemented.** A full collision scan sharpened
  invariant 7 from a principle into a measured debt: **7 of the 80 files xrRazom ships into
  GAMMA collide with an enabled mod (six distinct files), and `xrRazom Co-op` is the
  highest-priority mod in the list** — so every whole-file override we ship is deleting
  someone's work today, not
  merely at risk of it (B §3). Invariant 7 now reads as a hard rule for new work, with B §3's
  table as the standing list of existing debts; B designs the two menu files, the other four
  are named with a seam each. Nothing in B changes A's or C's surface: no wire message, no
  store, no lock.
- **2026-08-11 — C designed (rev 1), nothing implemented.** §3's open policy question and
  §8's wire class resolved above. The design's centre of gravity moved off `ui_mcm`
  entirely: the overlay is an instance-scoped wrap of `axr_main.config.r_value`/`w_value`
  (the store every MCM reader *and* writer funnels through — including a per-instance read
  cache in `ini_file_ex` that rev 0's `ui_mcm.get` candidate would have sat below), and
  the "mods cache at load time" constraint dissolved by delivering the snapshot into peer
  C++ before the join VM exists. §4.4's dph hazard is decided, not discovered: its writes
  to authored keys die at the same `w_value` gate as every other writer. Invariant 5's
  second binding (`ui_mcm.UI_MCM`) is consumed as designed by A; gate C-G9 closes its
  untested half.
- **2026-08-11 — B implemented.** Both menu files deleted and replaced by a dxml injection
  plus `main_menu_on_init` + class-method assignment; the menu-time network pump moved to
  `CMainMenu::OnFrame`. Invariant 7's debt list is down to the four in B §3.2. Two findings
  that outlive B and apply to whoever takes those four: dxml's `insertElementBefore` is
  broken (writes to `el.parent`, not `.kids`, so the node never serialises — B §4.2), and
  class-method assignment reaches only methods resolved by *name* at call time, never one
  the base's `InitCallBacks` already captured by value into the window callback registry
  (B §4.3a). The second cost an in-game cycle and fails silently.
