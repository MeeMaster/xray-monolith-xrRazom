# Ledger: docs/designs/peer-authority/xrr_peer_nearby_stash_reads.md

Package I, target `docs/guides/item_sync.md` ("Stash reads: the world m_data mirror"). `WM` =
`src/xrGame/xrRazom/sync/xrr_world_mdata.cpp`; `WL` = `xrRazom/gamedata/scripts/xrr_world_mdata.script`.

## 1. Verdict

**ABSORBED → `guides/item_sync.md`** (proposed FOLD). Design A (the `WORLD_MDATA` mirror, stages 1 and
3) is built; the contents half (root cause B, §3/§7) was withdrawn into
`xrr_peer_container_content_authority.md` (package W1). The guide's stash section plus
`modding_guide.md` §5.6 already describe the mirror correctly; the guide lacks a few host-side rules
(absent key, cap, peers-only rotation) and the stove-stash half of the manifest rule. The §13 open
items are container-open items for W1, not item_sync.

## 2. Facts to fold

- Manifest (`WL` `manifest`): `player_created_stashes`, `workshop_stashes`, `anomalous_hidden_stash`,
  `anomalous_stashes`, `multifetch_data`. **[in-guide: Stash reads]** (all five).
- Host rotation (`xrr_world_mdata_tick`, `WM`, called from `XrrNetManager` tick): only on the host with
  active peers; one key per 5 s (`REPORT_PERIOD_MS`), read straight from m_data
  (`xrr_mdata_push_state`, no `save_state` fire), byte-diffed against `s_cache`, sent with
  `send_rpc_all_incl_joining` (a peer between HELLO and CLIENT_READY is reached too). Arming reads the
  manifest once (`xrr_world_mdata_manifest`) and seeds the cache without sending. **[in: modding_guide
  §5.6]** (rotation, diff); "host only with peers", "incl. joining", "no save_state" **[missing]** in
  item_sync (one sentence).
- A key that went absent ships as `len == 0` and the peer nils it; an unreadable m_data (`KeyRead::Failed`)
  never folds into an absent. **[missing]**.
- Cap: a value over `XRR_PEER_PSTOR_TOTAL_MAX` is not sent (`… over cap — not sent`). **[in: modding_guide
  §5.6]** ("over 64 KB is dropped"); not in item_sync — fine.
- Touch (`XrrWorld():TouchWorldMData`, `net/xrr_net_script.cpp` → `xrr_world_mdata_touch`): host with
  peers only; refuses a key not on the manifest (`not on the manifest — ignored`); forced send when the
  touch itself armed the rotation (the seed would make the diff clean). Callers:
  `xrr_patch_hideout_furniture`, `xrr_patch_anomalous_stash`, `xrr_patch_quests` (multifetch).
  **[in-guide]** (named) + **[in: modding_guide §5.6]**.
- Join push (`xrr_world_mdata_send_join`, `WM`, from `XrrPlayerManager` at CLIENT_READY, Phase A,
  `player/xrr_player_manager.cpp`): every key, absent ones too (clears a rejoining peer's stale entry),
  `send_reliable` to that connection, cache untouched. **[in-guide: Stash reads]** (cache rule, after first
  update); "absent keys too" **[missing]**.
- Peer apply (`xrr_world_mdata_handle` → Lua `xrr_world_mdata_apply`): wholesale replace, depth 8 both
  sides (`VALUE_DEPTH` / `MAX_DEPTH`), then the key's `on_apply` hook. **[in: modding_guide §5.6]**.
- `stove_stashes` stays off the manifest: no whole-table reader, so nothing to buy;
  `xrr_patch_hf_expansion.script` handles it separately. **[missing]** (the guide states only the
  `harvester_stashes` half of the rule).
- The HF workbench link resolves on the peer through `xrr_use_intent.mdata_box_resolver("workshop_stashes")`
  (`xrr_patch_hideout_furniture.script`); the old `xrr_ws_stash_id` se_object bridge is gone (grep: no
  hits). **[missing]**; one clause, optional (peer_world_actions territory).

## 3. Decisions worth keeping

- **Mirror the host's actual table, not an inference from map spots.** HF's `init_stash` registers a
  furniture stash with no map spot, and every writer adds the spot *before* assigning the table entry,
  so a seam on the spot add would read nil. **[missing]** — the one *why* worth a sentence.
- **A separate host-authored channel, not a `PEER_PSTOR` sub-action**: that channel is peer-authored,
  per-peer and host-persisted; this one is world state broadcast to all.
- **Writer-agnostic**: reading m_data directly covers vanilla, xrRazom and every mod without modelling
  them (and without firing `save_state`, so nothing scales with online NPCs).
- **Choose by reader**: a key earns the manifest only when a peer-side whole-table reader exists and is
  safe to run (`harvester_stashes` unsafe, `stove_stashes` pointless). Guide has half.
- **If peer saving ever lands**, every manifest key must be excluded from it (host state on loan in the
  peer's m_data). **[missing]**; short.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Hash `CONTAINER_OPEN` so the host can reply "unchanged" (parked by the user; possibly moot since `CONTAINER_READY` carries no items) | not a stash-mirror item | parked | W1 (`world_sync_objects.md`) or memory; not item_sync |
| All-boxes join payload never measured | — | not measured | W1 |
| Container sweep uses `can_save()` as provenance | W1's to check | — | W1 |
| Registry size cost (whole-key push vs id-keyed deltas) | design risk only; whole-key push still | not measured | drop, or one line in known gaps |
| Peer-local write to a mirrored key (vanilla box-emptied cleanup) self-heals on the next rotation, no log line | yes (wholesale replace, no log) | — | drop (by design) |

## 5. Contradictions (prefix VB)

- **VB10 manifest.** Doc §6/§8/§10: one key, then `workshop_stashes`; `anomalous_stash` a non-goal.
  Code: five keys, incl. both Anomalous Stash keys and `multifetch_data`. Settled by code.
- **VB11 host encode and join push.** Doc §6: a Lua `xrr_world_mdata_live_key` encoder (exported
  `xrr_mdata_encode`), join push "chunked with `JoinBulkChunker`". Code: C++ reads m_data directly
  (`encode_live_key`, `pstor_write_mdata_value`); join push is one `send_reliable` per key, no chunker.
  Settled by code.
- **VB12 root cause B.** Doc §3: box contents reach a peer only on open. Its own correction and
  `xrr_peer_container_content_authority.md` superseded it (W1). Settled; drop.

## 6. In-game test status

- README row: `implemented` (no †).
- Doc §13: "Verified in GAMMA: G1, G3, G8 pass; G6 on GAMMA; G7 on base Anomaly." G2 (joining peer gets
  the full registry in Phase A) never exercised.
- Memory `project-anomalous-stash-and-map-spot-seams.md`: Anomalous Stash (uses `on_apply` + touch)
  verified in-game 2026-10-14.
- **Questions for the user:** none blocking; optionally, has a peer joined into a world with existing
  player stashes and used a workbench beside one right away (G2)?

## 7. Drop list

- Status header, proto 86→87, the `NPC_EDGE_BATCH` enum-tail note (slots have no wire value now), §1 mod
  walk with line numbers, §3 and §7 (contents, W1's), §5 GAMMA reader list (keep "a dozen readers" as
  the guide/modding_guide do), §8 staging, §9 deletes (done), §11 gates, §12 risks except the
  peer-saving rule.

## 8. Code findings

(a) Wrong code comments: none (`WM` and `WL` comments match; `xrr_player_manager.cpp`'s
"Sent in Phase A but dispatched only after the peer's first update" matches the row's join-flow 0).

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/designs/peer-authority/xrr_peer_workshop_release_forwarding.md` (package A): references
  `xrr_set_release_forwarding` / `_release_forwarding` as current (this source's §4 too); both are gone
  (`XrrNet():PeerChainWindow`).
- `docs/guides/modding_guide.md` §5.6 (M): "xrRazom reads the manifest once per session, when the first
  peer joins" — the arm happens at the first rotation tick with peers, a touch, or the first join push,
  whichever comes first (`ensure_armed`); practically the same. Agrees otherwise.
