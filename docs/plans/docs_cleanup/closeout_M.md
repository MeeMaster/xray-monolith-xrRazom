# Close-out: package M (modding_guide.md + lua_api.md)

Status: phases 1–4 done; all 16 review findings applied (i). Shared edits below are proposals for the
governing session. No user decision is open.

## (a) Files changed and deleted

Changed:
- `docs/guides/modding_guide.md`. Rewritten or widened:
  - §3, rules 5 and 6: where to put the "is the mod installed?" check, and when to capture the original
    (both from E's handoff M1/M2, linked to `engine/lua-script-env.md`).
  - §4.2: `xrr_patch_paw.script` dropped from the `XrrAvatarAwareCall` users; never NOP a registered
    field (M5).
  - §4.4 table: the create row (`create(spawn_id)`, `create_on_level`), the release row's real scope
    (`host_owns`), a new `teleport_object` row, the ammo row, and a refused live-NPC unload.
  - §5.1: the pstor goes to PeerDb every 5 s and to disk only at a host save; the log line; key-name and
    count caps.
  - §5.2: the restore runs once at world create; the item-id rule's real reason; `save_state` fires when
    the channel arms; depth 7; `register` after arm; no `load_state` on a first join.
  - §5.4: now "No pstor key is machine-local" (user decision D1).
  - §5.6: when the manifest is read (`ensure_armed`).
  - §5.7: the per-player-manifest reason; the container gap the right way round.
  - §6.4: dedup only with `resolve`; the solo bridge-key trap; the `open_box_when_online` timeout.
  - §7: the per-sender refusal table; host-stamped sender; `register` overwrite; no load step; the
    `OnScriptEvent` warning; handler pcall; `SCRIPT_EVT`; shipped users; a closing "Why it is shaped
    this way" paragraph (the source's decisions).
  - §8: the time-skip limits and that `xrr_on_time_advanced` fires only for peer-forwarded jumps;
    `RequestContainerContents`; map-spot defaults; `map_marks.add` refusals; the squad-marker paragraph.
  - **New §10 "Anomaly scripting facts that bite patches"**, from E's handoff (M3, M4, M6–M22).
  - §11 Testing (was §10): `clear_log`, the config-check scope, LuaPanda, and a † paragraph on
    `-overlaypath` (user decision D3).
  - §12 (was §11): unchanged.
- `docs/guides/lua_api.md`:
  - Rows changed: `Connect`, `SetGameLoaded`, the option count (20 of 21 in the menu), `OverlayTag`,
    `AnyPeerBeyond` / `NearestPlayerInRangeXZ` ("living or not"), the PeerVar cap, the pstor paragraph
    (5 s to PeerDb, disk at a host save, no `xrr_local_` namespace), `SendScriptEvent`'s `false` cases,
    `xrr_squad_pda_shows`, `dump_sends`, `xrr_release_entity`, and the engine-class create gate (plus new
    `release` and `teleport_object` rows).
  - New rows: `PeerNickByNetid`, `PeerNickByConn`, a `XrrMirrors()` method table (`CompanionCount`,
    `CompanionIdAt`, `CompanionKnownCount`), `GatherPartyItems`, `PeerRecordHolds`.
  - New paragraph: vanilla callbacks re-raised on a peer.
- Code comments only: see (g).

Created (ledger, deleted with the scope doc): `docs/plans/docs_cleanup/xrr_script_event_channel.md`,
`guide_check_M_modding_1.md`, `guide_check_M_modding_2.md`, `guide_check_M_lua_api.md`,
`contradictions_M.md` (index) + `contradictions_M_{SE,MG1,MG2,API}.md`, `review_M.md`, this file.
Consumed: `E_to_M_modding_book.md` (E's handoff; it was present before phase 2). It goes with the ledger
folder.

Deleted (plain `rm`): `docs/designs/architecture/xrr_script_event_channel.md`.

Verdict after the check: **ABSORBED** (was FOLD). Both guides already described the channel. The fold
fixed three wrong statements in §7, added four missing facts and the decisions.

## (b) README edits

Remove the row `designs/architecture/` `xrr_script_event_channel.md` (≈49).

Change the two guide rows (≈142, ≈143) to:

`| [lua_api.md](guides/lua_api.md) | reference | Reference for every Lua-callable accessor, global, engine-class addition and script callback xrRazom exports, with each one's gates and limits; changes since 1.3 |`

`| [modding_guide.md](guides/modding_guide.md) | reference | Guide for mod authors on making their Anomaly mod work in xrRazom co-op: which machine runs what, peer-aware patching, saving per-player / world / per-item data, use-intent and script events (with their contract and decisions), smaller tools, plain-Anomaly scripting traps, testing |`

## (c) Inbound links to the deleted source

`git grep xrr_script_event_channel` outside the ledger folder: only `docs/README.md` (row above) and
`docs/plans/docs_cleanup_scope.md` §2 (inventory, the governing session's call). No guide, engine doc,
`.claude/` file, tool or code links it. `closeout_A.md` mentions it (ledger, no action).

Changed headings in `modding_guide.md`: §5.4 (now `#54-no-pstor-key-is-machine-local`), §10 → §11
Testing, §11 → §12. `git grep "modding_guide.md#"` shows no inbound link to any of them (links point at
§4, §4.6–§4.9, §5.2, §5.6, §7, all unchanged).

## (d) Memory edits

None needed. The only note citing these guides,
`project-anomalous-stash-and-map-spot-seams.md` ("`modding_guide.md` §5.6 (`on_apply`)"), still holds.
No memory note cites the deleted source.

## (e) Code-issue rows (for `code_issues_to_revalidate.md`, found by M)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A later `xrr_use_intent.request` for the same verb+object drops its `on_ready`: the in-flight key ignores it. In hf_expansion a stash click before the host's answer is swallowed by the earlier warm-up request (`peer_warm_stash`), so the box never opens. A repeat call whose `resolve` already answers also leaves the first poll armed, so `on_ready` can run twice | `xrr_use_intent.script` `request`; `xrr_patch_hf_expansion.script` `peer_warm_stash` / `peer_access_inventory`; same shape `xrr_patch_hideout_furniture.script` `peer_use_workshop` / `peer_access_stash` | read in code, not reproduced; high confidence in the mechanism | M |
| A peer pstor key past the 256-key cap or over 64 B of name is not kept from the baseline (only the 4 KB value branch is), so `report` sends a DELETE for a key the host held; `lua_next` order decides which keys fall past 256. Contradicts `session_lifecycle.md`'s "an over-cap key keeps its previous baseline" | `sync/xrr_peer_pstor.cpp` `snapshot_capturable`, `report` | read in code; needs > 256 own actor-pstor keys; medium | M |
| The peer's pstor capture does not mirror the host's 64 KB total cap: `xrr_pstor_store_delta_entries` drops the key with a host-only "over bucket cap" log, while the peer's baseline records it as sent, so it is not retried until the value changes (the m_data sweep guards this case) | `sync/xrr_peer_pstor.cpp` `snapshot_capturable`, `xrr_pstor_store_delta_entries` | both sides read in code; medium | M |
| `weapon_addon_detach` on a live NPC's weapon is not routed on a peer (`xrr_route_container_addon_detach` returns false for a parent that is not a container), so the vanilla detach runs locally on the host's weapon. Unload on the same weapon is refused | `sync/xrr_container_intent.cpp` `xrr_route_container_addon_detach` vs `xrr_route_weapon_unload` | read in code, not run; suspected desync | M |
| No machine-local actor-pstor namespace: `snapshot_capturable` never tests the `xrr_local_` prefix (only `pstor_strip_key` does, for the NPC dialog-lock blob). The user chose 2026-10-30 that the docs describe this; a row only in case a skip is ever wanted. Edge: an `xrr_local_*_target_id` key is host-owned and would go host → peer | `sync/xrr_peer_pstor.cpp` `snapshot_capturable`; `sync/xrr_pstor_serialize.cpp` `pstor_strip_key`; `sync/xrr_pstor_essentials.cpp` `is_essential` | by design per the user; close unless a skip is wanted | M |
| A peer's local PeerVar store has no count cap: the host drops the 33rd var, the peer keeps reading it until rejoin | `net/xrr_net_script.cpp` `lua_players_set_peer_var`, `xrr_local_peer_var_store` | confirmed in code; low impact (documented in both guides) | M |
| `NearestPlayerInRangeXZ` counts dead players (no alive check on the host actor or avatars, unlike `visit_alive_players`), so a dead player on a base can sustain a warfare capture | `net/xrr_net_script.cpp` `lua_players_nearest_in_range_xz` | confirmed in code; impact depends on warfare; medium | M |
| A throwing `xrr_squad_pda_shows` logs every 500 ms with no rate limit | `sync/xrr_squad_sync.cpp` `lua_pda_rule_shows` | confirmed in code; low | M |
| `XrrNet():Connect(nil)` crashes: `strchr` on the NULL luabind passes | `net/xrr_net_manager.cpp` `XrrNetManager::connect` | confirmed in code; the only caller never passes nil; low | M |
| A live NPC's weapon unload logs `UNLOAD intent: weapon=… (script thunk)` but sends nothing | `sync/xrr_container_intent.cpp` `xrr_route_weapon_unload` | confirmed in code; log only | M |
| The `faction ~= "monster"` clause is dead (the registry holds no monster squads); kept, and its comment now says why | `xrr_patch_milspec_pda.script` `on_game_start` | cleanup only; delete the clause or withdraw | M |

(The save-refusal netid routing the SE ledger found is already row S "A save refusal is routed to the
netid in the payload". Left out on purpose: if `_G.OnScriptEvent` were absent, `xrr_lua_call_safe` would
drop an event with no log. Not reachable: the module auto-loads at `on_game_start` and dispatch runs only
under `game_live`.)

## (f) Stale claims in docs other packages own

- `docs/gamma/nito_pack_triage_2026-09-21.md`: "15 uses of `xrr_script_event.send`". The tree holds 2
  sends and 2 registers; the 15 probably counts a NITO patch set that is not in the tree. Low confidence
  (package G or the structure step).
- `docs/guides/session_lifecycle.md`: "an over-cap key keeps its previous baseline instead of reading as
  a delete" holds only for the 4 KB value cap (see the second row in (e)). Package S is closed, so this
  is for the structure step.
- `docs/gamma/PEER_PERSISTENCE.md`, Body Health System row: recommends "the `XrrIsConnected() ?
  SetPeerVar/GetPeerVar : xrr_local_ pstor` pattern" and cites `xrr_patch_common.script ~line 520`. The
  pattern works, but the `xrr_local_` half is a plain host key (user decision D1), and the line ref is
  stale (package G).
- `docs/plans/docs_cleanup_scope.md` §6: the four M rows (PeerVar paragraph, `xrr_squad_pda_shows`, §5.2
  m_data order, §5.6 manifest read) are settled and applied.

## (g) Code comments fixed

- `xrRazom/gamedata/scripts/xrr_patch_milspec_pda.script` `on_game_start`: "the registry folds them into
  'monster'" → "Milspec's own show() skips monster squads; kept should the registry ever carry them."
- `xrRazom/gamedata/scripts/xrr_patch_common.script`, `patch_arena_gear_ownership`: "The host's copy is
  xrr_local_ pstor, which never crosses the wire" → "The host's copy is an actor pstor key outside the
  host-owned families, so no peer receives it."
- `xrRazom/gamedata/scripts/xrr_script_event.script`, above `send`: the return contract (an empty or
  oversized name, oversized args, a target the sender can reject; a peer's targeted send is checked by the
  host).
- `src/xrGame/alife_simulator_script.cpp`, above `xrr_gated_create`: the 7-line header cut to 3 lines,
  covering every gated create and register (incl. `create_on_level`), the actor-parent exemption and the
  two escapes.

## (h) User decisions (2026-10-30)

- D1 `xrr_local_`: the guides describe the code (no machine-local actor-pstor namespace).
- D2 script events: the user confirmed every leg works in-game (peer-originated, peer → peer,
  `xrr:save_refused`), so there is no † on §7.
- D3 `-overlaypath`: mention it in Testing, marked †.

## (i) Phase 4 review

`review_M.md`: an independent Opus pass that read the code behind every changed sentence. 16 findings, all
applied:
- **Errors (3).** F1: the `teleport_object` rows (it routes world fixtures only; a mirror NPC or squad is
  refused). F2: time-event delays are in seconds, not milliseconds. F3: the vanilla-callbacks paragraph
  (`npc_on_fighting_actor` and `npc_on_death_callback` fire on the host for a peer's avatar;
  `actor_on_interaction` is one call).
- **Imprecise (11).** F4: only unload is refused on a live NPC's weapon; detach went to (e). F5: ammo row
  scope, rate-limited log, ground exception. F6–F9: the four code comments, including the 3-line cap on the
  `alife_simulator_script.cpp` block. F10: `GatherPartyItems` can overshoot. F11: `CompanionKnownCount`
  excludes dead mirrors. F12: the 64 KB total drop. F15: the mod-check waiver covers configs and rewrites
  only. F16: `clear_log` flushes the file.
- **Losses (2).** F13: "no acks, no chunking" added to §7's why. F14: the `PEER_PERSISTENCE.md` stale
  claim, added to (f).

Everything else the reviewer verified against the code; its list is under "Verified true" in `review_M.md`.
