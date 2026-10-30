# Ledger: docs/designs/session/xrr_host_authored_settings.md

Package S, target `docs/guides/session_lifecycle.md`, section "Host-authored rules". Contradiction
prefix `ST` (shared with the two sibling ledgers `xrr_mcm_host_authority.md` and
`xrr_settings_migration_from_mcm.md`; numbers are unique across the three). Paths: C++ under
`src/xrGame/xrRazom/`, bare `*.script` under `xrRazom/gamedata/scripts/`.

## 1. Verdict

**FOLD → `guides/session_lifecycle.md` "Host-authored rules"**, but only a small part. The doc is an
umbrella skeleton (its own header still says "nothing designed and nothing implemented"); §1, §2, §9
are TO FILL, §5/§7/§8/§10 are sequencing and history of the three sub-docs. What survives is the §3
taxonomy (corrected, see ST1) and the §6 invariants, which belong in the guide's Decisions. The
mechanisms it points at are folded through the two sibling ledgers.

## 2. Facts to fold

### The ownership taxonomy (§3), against the code
- Five classes: local preference, session rule, world-affecting mod setting, host-only, identity.
  The guide states none of them as a taxonomy **[missing]**. As the code stands, each xrRazom
  option's class is decided by where it is read (anchors below). Proposed guide table:

  | Class | Authority | Peer UI | Code |
  |---|---|---|---|
  | Local preference | peer | editable | `xrr_player` page, `modxml_xrr_options.script` `build_page` |
  | Session rule | host | locked, shown | `xrr_session` page, locked by `lock_session_panel` |
  | World-affecting mod setting | host, declared | locked, shown | `xrr_mcm_authority.script` `declare` seed list |
  | Host-only | host machine | editable on a peer (see ST13) | `xrr_hosting` page |
  | Identity | peer, host-validated | editable | `xrr_player_name`, `xrr_settings_on_player_name_changed` (`core/xrr_settings.cpp`) |

- **Session rules split by evaluation site** (§3 refinement) — still the useful rule, but the
  membership changed:
  1. *Host-evaluated* (peer copy never read): `xrr_allow_peer_save_load`
     (`check_peer_save_load_allowed`, `net/xrr_net_rpc.cpp`), `xrr_max_players`
     (`xrr_on_hello_received`, `net/xrr_net_handshake.cpp`; also `xrr_gear_reserve_floor`,
     `sync/xrr_possession.cpp`), `xrr_skip_mod_check` (handshake), and now **`xrr_friendly_fire`**:
     `xrr_handle_peer_actor_hit` returns on `mgr->is_host() && !xrr_friendly_fire()`, and
     `xrr_relay_npc_hit_to_peer` is host-only (`net/xrr_rpc_npc_hit.cpp`, commit 41623e596).
     **[guide-wrong: xrRazom's own settings]** — guide lists only three host-checked cvars; FF is the
     fourth. (See ST1 for the design side.)
  2. *Carried per event* (initiator's number travels in the message): `xrr_teleport_radius`
     (`XrrTeleportWire` in `xrr_teleport_send_all` / `xrr_teleport_send_request`,
     `sync/xrr_teleport_sync.cpp`), `xrr_tag_duration` (`sync/xrr_tag_sync.cpp`). `xrr_sync_teleport`
     is the initiator's local gate (`teleport_actor_wrapper`, `xrr_patch_teleport.script`;
     `xrr_patch_fasttravel.script`; `xrr_patch_nta.script`). **[missing]**
  3. *Read on each machine, so overlaid*: `xrr_rescue`, `xrr_rescue_medkit` (`session_rule`,
     `sync/xrr_wounded.cpp`), `xrr_party_fast_travel`, `xrr_gather_radius`
     (`xrr_group_action.script` `overlay`) — the peer reads the host's value from the overlay map at
     `options/xrrazom/xrr_session/<id>`, falling back to its own cvar. **[missing]** (detail in the
     migration ledger).
- **Third-party "world-affecting" is declared, not inferred; undeclared stays local; `key_bind` and
  `cmd`-backed MCM options are never authored** — `xrr_mcm_authority.script` `declare`, `resolve`,
  `collect`. **[in-guide: The MCM overlay]**.

### §4 inventory facts still true (one line each)
- MCM store = `axr_main.config` section `[mcm]`, key = slash path. **[in-guide: The MCM overlay]**
  (implicitly). The file is `gamedata\configs\axr_options.ltx` (`ini_file_ex` under `$game_config$`)
  **[missing]**; small, belongs in `engine/ui-dxml-fonts.md` "The options store" if anywhere.
- The difficulty patch is the precedent and uses the shared lock (`xrr_patch_difficulty.script`
  `on_game_start` → `xrr_ui_option_lock.install`). **[in-guide: Difficulty]**.
- The HELLO config fingerprint covers `pSettings`, not MCM state. **[in-guide: The MCM overlay]**.
- `dph_mcm_save_storage.script` (ships with MCM, `3rd party mods/MCM/gamedata/scripts/`) writes
  registered MCM subtrees back through `ui_mcm.set` on save load; on a peer its writes to authored
  keys die at the overlay's `w_value` gate. **[missing]** — one line under "Traps" would do. (No GAMMA
  mod registering a module: design claim from 2026-08-11, not re-checked.)

## 3. Decisions worth keeping (guide has no Decisions section yet)

- **Default for an undeclared key is peer-local.** Wrongly locking a local preference is an active
  wrong; an unknown divergent world key is the status quo and costs one `declare` line once triage
  finds it. Opt-out over the whole `[mcm]` section was rejected for blast radius (105 MCM mods,
  ~1,868 settings, 65 of them local in the 2026-08-11 survey).
- **Classify a key by its evaluation site before giving it a wire push** — host-evaluated and
  event-carried keys want at most the lock; only per-machine reads need the overlay.
- **Cross-cutting invariants** (§6) that still constrain any change here:
  1. Solo play is byte-for-byte unchanged (no overlay answer, no lock without a session).
  2. MCM stays optional: nothing needed to boot, host or join may require `ui_mcm`
     (`xrr_mcm_authority.apply` guards `if ui_mcm`; the store wrap needs only `axr_main`).
  3. One message class for the whole domain (`MCM_AUTHORITY` with a sub-action byte).
  4. Received config is never written to the peer's own store (`axr_options.ltx` or `user.ltx`).
  5. A locked control is visible and explained, not hidden (grey + note row).
  6. Three locales for every new string (already a CLAUDE.md rule; drop from the guide).
  7. Patch, don't replace (already a CLAUDE.md rule; drop from the guide).
  The guide states 4 only as a trap ("The overlay never calls `exec_console_cmd`"), not 1, 2, 3, 5.
- **The migration is independent of the overlay** (Q1): leaving xrRazom's own settings in MCM was
  wrong on its own (hard MCM dependency; lost among ~100 GAMMA pages; MCM's flat page can't hold the
  class split; "MCM exists so mods without engine code get a page, and we have the engine"). One
  sentence in Decisions; the rest is history.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Q4 unknown keys both directions | answered by C §8: a key in the snapshot the peer doesn't tree sits inert; a peer-only key is local. Matches `XrrMcmSync::handle` (no filtering) | not tested | guide (one line under the overlay) |
| Q5 retroactive save authority | answered: no third case, peers never load saves in session | — | drop (covered by "Saves") |
| §9 test gates | never filled here; real gates live in C §9 / A §9 | TO FILL | drop |
| Host-only page editable on a peer | yes (ST13) | — | guide known gaps or ask user |

## 5. Contradictions

- **ST1 friendly_fire evaluation site.** Doc §3 (sub-kind 3) and A §3: `friendly_fire` is "checked on
  each receiving machine in `xrr_rpc_npc_hit.cpp`", "the only sub-kind that silently diverges, and the
  only one that requires C's overlay". Code: host-only gate in `xrr_handle_peer_actor_hit` ("The host
  sits on every PvP path, so its cvar is the whole friendly-fire rule") and in the host-only
  `xrr_relay_npc_hit_to_peer`. FF is now sub-kind 1 and is not in the overlay at all. Code is the
  later, deliberate state (41623e596); the doc is stale.
- **ST2 status line.** Header: "skeleton, nothing designed and nothing implemented"; README:
  `implemented`; §10 itself records A, B, C implemented. Doc header stale.
- **ST3 §8 wire numbers.** "`MCM_AUTHORITY` (0xB4)", "76 is still unpublished". Code: slots have no
  wire value (`net/xrr_msg_table.h` row order); protocol long past 76. History, drop.

## 6. In-game test status (verbatim-ish)

- Header: "skeleton, nothing designed and nothing implemented" (2026-08-11, rev 0).
- §9: "TO FILL. Two-machine GAMMA runs by default…" — no gate ever filled in this doc.
- §10 2026-08-11: "A implemented (uncommitted, untested in-game…)".
- §10 2026-08-11 (C): "Invariant 5's second binding … gate C-G9 closes its untested half."
- README row: `implemented` (no †).

## 7. Drop list

- Status block, sub-doc list, §1 Goal (TO FILL), §2 (DAO §10a anchor and the mod survey — the
  survey numbers go only into the Decisions sentence above).
- §4.1 (marked superseded in the doc itself: `xrr_mcm.script`, `_mcm()`, `RestoreSettings`, the
  quoted name and four readers — all gone; `xrr_mcm.script` and `ui_main_menu.script` absent).
- §4.2 / §4.3 MCM line anchors (`ui_mcm.script:704/758/2393…`) — the guide cites function names; the
  `precondition` + `output` vanilla lock pattern is not used by xrRazom (§4.3 last bullet).
- §5 sequencing, §7 Q1–Q3 (resolved), §8 slot/proto numbers, §9, §10 status log (B's two findings —
  `insertElementBefore` broken and `InitCallBacks` captures by value — belong to the B ledger; the
  second is already in `engine/ui-dxml-fonts.md` "Script windows").

## 8. Code findings

(a) Wrong code comments: none found in the files this source names.

(b) Suspected defects: see ST13 / the migration ledger (locked session panel shows the peer's own
values for four of its rows; host-only page editable on a peer).

## 9. Stale claims in other docs

- `docs/README.md` row for this doc: "Umbrella for host-authored MCM settings: settings migration,
  menu patching, host overlay" with status `implemented` — fine as a description; disappears with the
  fold.
- `docs/gamma/SUPPORT_STATUS.md` (No NPC Friendly Fire row) already records that 41623e596's host FF
  gate is PvP only — consistent with the code; no change needed.
