# Ledger: docs/designs/session/locale_sync_deferred.md

Package U, target `docs/guides/coop_ui.md` "Known gaps" (Locale bullet) — the guide's "Text in the
reader's language" section links to this doc and the link goes with the move. `NI` =
`src/xrGame/xrRazom/sync/xrr_news_i18n.cpp`; other C++ paths under `src/xrGame/xrRazom/`.

## 1. Verdict

**MOVE → `guides/coop_ui.md` Known gaps**, with corrections: one gap is closed and one is narrower
than the doc says (§5 L1–L3). Keep the closing designs only as one-line "how it could close" notes.

## 2. Facts to fold (state checked in the tree)

### Still open
- **Warfare circle hints on a peer have no population / resource / timer lines.** The peer rebuilds
  `circle_*` hints from data it holds: `_G.OnWarfareSpotApplied(id, spot_type)`
  (`xrr_net_client.script`), called from `apply_add_local` in `sync/xrr_pda_sterrain.cpp` for
  `circle_*` spots — smart name (`smart_terrain_warfare.translate_smart_name`), faction from the spot
  type, base/resource/territory/lair from `simulation_objects.get_props`. The host's hint arrives as
  the fallback. (Guide already has the `OnWarfareSpotApplied` fact.) Confirmed open: the STERRAIN
  delta and join entries carry only `spot type, id, i18n parts` (`send_sterrain_add`,
  `append_sterrain_to_join_bulk`) — no count struct.
  *How it could close:* add `{owning_faction, resource_count, defense_count, max_population,
  composer tag}` to the STERRAIN entries, stashed host-side by wrapping the four `get_*_info`
  composers in `smart_terrain_warfare.script`; the peer calls the installed composer on a stub smart.
  Payload change → proto bump.
- **Warfare circle hints on a peer refresh only on ownership change** (spot remove + add). The seam now
  exists (§5 L1), but `sterrain_host_hint` deliberately skips `circle_*` (and `primary_object`)
  because the peer rebuilds those itself — so nothing dynamic reaches it. *How it could close:* only
  together with the count struct above; then re-fire the peer rebuild on the hint seam, throttled per
  smart (vanilla calls `map_change_spot_hint` every warfare update).
- **News journal literal fallbacks** (`NI`): a part the journal (512-entry ring, `JOURNAL_SIZE`) and the
  reverse index both miss falls back to the host's rendered span:
  - a template with arguments translated once into a Lua local at script load (the journal only
    records while hosting; a template without arguments that equals a string-table entry is now
    caught by the reverse index — §5 L2);
  - text transformed after translation (upper-casing, truncation, substrings);
  - adjacent placeholders (`%s%s`) — rejected at candidate prep, never matched (confirmed: comment
    above the candidate prep and the "Reject middle empty chunks" check in `NI`).
  Guide's Known gaps bullet already lists the first two; add `%s%s`.
- **PDA ranking:** the entry `name` (vanilla ranking display name, partly generated) travels literal
  in `pack_ranking_response` (`xrr_patch_pda.script`). `rank_name` / `rep_name` are already ids and
  are translated on the reader (§5 L3).
- **`PDA_INFO`** (`pack_pda_info`, `xrr_patch_pda.script`): contact `name` and each message's
  `topic_title` are written as host-side strings. (Whether those fields are already string ids in
  the vanilla info table was not traced.)
- **Peer-deployed stash labels:** `PEER_STASH_DEPLOY` carries the label as a literal string
  (`XrrPdaSync::send_peer_stash_deploy`, `w_str(hint)`), so others see the deployer's language —
  player-label semantics (the guide already lists "labels a peer typed on a stash it deployed" as
  correctly literal; the auto "Stash of <nick>" label is the same path). *How it could close:* a
  peer-side journal and a parts payload on the deploy message.
- Correctly literal forever (already in guide): chat, nicknames, renames, save names /
  `HOST_GAME_SAVED`.

### Confirmed fixed (doc's "now" claims)
- Stash, smart-terrain and fast-travel hints travel as `xrr_news_i18n` parts: STERRAIN family includes
  `fast_travel` (`STERRAIN_SPOTS`, `sync/xrr_pda_sterrain.cpp`); stash meta `hint_parts` via
  `XrrNewsI18n::decompile` / `write_parts` (`sync/xrr_pda_stash.cpp`). In guide.
- Hint *edits* now travel too: `level.map_change_spot_hint` (`level_script.cpp`) calls
  `xrr_on_lua_spot_hint_changed` → `XrrPdaSync::on_lua_spot_hint_changed` (`sync/xrr_pda_sync.cpp`)
  → `sterrain_host_hint` / `stash_host_hint` → `MAP_SPOT_DELTA` sub-action `MAP_SPOT_HINT` (0x09,
  `send_spot_hint`, parts payload); peer `recv_delta_spot_hint`. Host-only, with peers, skips its own
  remote applies; unchanged raw text sends nothing. (a463b4fb2.) New for the guide.
- Warfare capture tip rebuilt from the smart's raw name on `xrr:warfare_capture_tip`
  (`xrr_patch_warfare.script`). In guide.
- Journal + reverse index as the guide describes: constants `JOURNAL_SIZE` 512 and `NAME_MAP_MAX`
  8192 and `ensure_reverse_index` over `CStringTable::getPData()` (glue split) confirmed in `NI`; the
  journal hook names (`xrr_note_translation`, `xrr_note_name_translation`) are the guide's, not
  re-grepped. In guide; consistent.

## 3. Decisions worth keeping

- **Lean over stale:** the peer's warfare hint drops live sim numbers rather than showing the host's
  add-time snapshot, which was stale minutes later anyway.
- **Mechanism history:** a tip-argument forwarding design (`GAME_TIP_ID`) was built and stripped before
  commit — pre-composed surge/dynamic news never reach a tip function as a bare id; the journal
  replaced it. One line in the guide's decisions, or drop (no code remains: `git grep GAME_TIP_ID`
  over `src` and `xrRazom` returns nothing).

## 4. Open items / known gaps

| Item | Code confirms open? | In-game | Home |
|---|---|---|---|
| Warfare circle hint: no live counts/timers on a peer | yes (`send_sterrain_add` payload) | — | guide known gaps |
| Warfare circle hint: no refresh between ownership changes | yes (`sterrain_host_hint` skips `circle_*`) | — | guide known gaps |
| Journal fallbacks: arg templates cached at load, post-translation transforms, `%s%s` | yes (`NI`) | — | guide known gaps |
| Ranking entry `name` literal | yes | — | guide known gaps |
| `PDA_INFO` contact name / topic titles literal | yes on the wire; source fields not traced | — | guide known gaps |
| Peer stash label literal | yes (`send_peer_stash_deploy`) | — | guide (already "correctly literal") |
| Hint-edit sync (a463b4fb2) | built | memory "Anomalous Stash + map-spot seams": "hint-edit sync unverified" | ask user |

## 5. Contradictions (also in `contradictions_U.md`)

- **L1 seam.** Doc: "`map_change_spot_hint` is not seamed (noted in `xrr_pda_sterrain.cpp`); only
  add/remove travel"; "To close: seam `level.map_change_spot_hint` in `level_script.cpp`". Code:
  seamed (`xrr_on_lua_spot_hint_changed` in `map_change_spot_hint`), sent as `MAP_SPOT_HINT`; no "not
  seamed" note remains in `xrr_pda_sterrain.cpp`. The warfare-circle refresh gap persists only because
  `sterrain_host_hint` skips `circle_*`.
- **L2 pre-session hints.** Doc: hints composed before the session started (join discovery sweep) "stay
  literal, since the journal didn't exist when they were composed". Code: `decompile`'s segment pass
  looks remaining literals up in the reverse string-table index (`ensure_reverse_index`), so an exact
  plain-id piece is recovered; only composed-with-arguments pieces stay literal. (Guide step 3 already
  says this.)
- **L3 ranking ids.** Doc: "`rank_name` / `rep_name` could be sent as string IDs cheaply next time that
  blob format is touched." Code: they already are ids (`ranks.get_obj_rank_name`, reputation name with
  `st_reputation_` stripped), translated on the reader in the `pda.coc_rankings_set_description`
  wrapper (`"st_rank_" .. rn`, `"st_reputation_" .. rpn`). Only `name` is literal.
- **L4 branch/proto refs.** Doc cites branch `feat/locale-independent-strings` and "proto 45"; drop.

## 6. Drop list

- Branch name, "proto 45", the stub-smart duck-typing detail and the
  `xrr_collect_warfare_squads` pattern pointer (keep only the one-line closing notes above).
- "Reference" section (the guide is the reference).
