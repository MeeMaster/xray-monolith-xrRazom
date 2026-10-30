# Ledger: docs/designs/peer-authority/xrr_item_mdata.md

Package I, target `docs/guides/item_sync.md` (§What an item carries → Lua item data). `IM` =
`xrRazom/gamedata/scripts/xrr_item_mdata.script`; `SE` = `src/xrGame/xrRazom/sync/xrr_item_se_data.cpp`.

## 1. Verdict

**FOLD → `guides/item_sync.md` §Lua item data** (confirmed). Built (rev 5 plus later changes: an apply now
writes straight into `m_data` instead of parking, `for_cut` captures, `apply_mdata=false` in the a-life build,
five more built-in keys). The guide's subsection already states the carrier, the three timing rules and the
Powered Exos cost; the mod-author contract is in `modding_guide.md` §5.7 and stays there. What the guide
lacks is the apply side (complete set = delete, write-before-prime + merge, baseline seed, undeclared-key
drop), the holder-states-it enforcement points, the peer-side snapshot hold and the poll's session-edge
rules. The doc's own status line ("awaiting re-test, G1–G17 all outstanding") contradicts its own "Open"
section (see §6, ID9).

## 2. Facts to fold

### The carrier (C++)
- One blob, `u16 count, [key][value]*` (`SE` header comment in `sync/xrr_item_se_data.h`). The se_object
  part: every string key of `se_object[id]` except `name`, values that are not function / userdata / thread,
  depth 6 (`xrr_write_item_se_data`). **[in-guide: Lua item data]**.
- The m_data part: one pair, reserved key `"m_data"`, value = the item's complete declared set
  (`write_item_mdata_pair`, `SE`), written with depth 9 so the set's values keep 8. Items only: the pair is
  added only when the a-life object is a `CSE_ALifeItem` (the world seed captures fixtures through the same
  writer). A missing `se_object[id]` does not skip it: an item can carry riders alone. **[in-guide]** for
  "one extra pair"; depth, item-only gate **[missing]**.
- `"m_data"` is reserved: an `se_object` key so named would route to the m_data apply (`is_mdata_key`,
  `SE`). Not free to rename — PeerDb sidecars store blobs opaque. **[missing]** (Decisions).
- Apply (`xrr_read_item_se_data`, `SE`): the reserved key → Lua `xrr_item_mdata_apply(id, set)`, every
  other key → `se_save_var(id, nil, key, value)`, all under `ApplyingGuard` (`xrr_se_apply_in_progress`),
  so the `se_save_var` dirty-mark wrap does not voice remote state back. `apply_mdata=false` drains the
  rider without applying it, so mod apply hooks never run inside the a-life build; `u16(-1)` drains
  everything. **[missing]**.
- `xrr_apply_se_blob_replace` (fixtures) clears `se_object[id]`'s data keys first; items never use it.
  **[missing]** (one line; mostly world_sync_objects territory).
- `for_cut`: a world cut (`xrr_world_rows.cpp`, `xrr_capture_item_se_blob(id, true)`) can run inside the
  host's save load, before the prime; the capture then reads the loaded `m_data` directly and returns nil
  for an item with no entries (`xrr_item_mdata_capture`, `IM`). **[missing]**.

### The Lua module
- Capture returns nil — no pair, which is no statement — when nothing is declared, outside a session, or
  before the prime (unless `for_cut`); otherwise a map of the entries the item has, possibly empty (an empty
  map deletes everything). **[missing]**.
- Apply walks the **manifest**, not the set: a declared key the sender omitted is written nil — the delete
  (`apply_set`, `IM`). `store` never mints a mod's table to hold a nil. Each declaration's `apply` hook runs
  after the store under `pcall` (`apply hook for … failed` on error). **[missing]**.
- **Apply writes straight into `m_data`, primed or not.** Before the prime the prime merges the inbound
  entries into whatever table the mod publishes at its `save_state` (`prime`, `IM`: `N pre-prime entries
  merged`). `xrr_item_mdata_ensure_tables` gives every declared key a table before the peer's `load_state`
  fire (called from `xrr_peer_mdata.script`), so each mod aliases a table the riders already reached.
  **[missing]**.
- An inbound key not declared here is dropped, one warning per key per session (`inbound key … is not
  declared here — dropped`). **[missing]** (§Logs).
- **Baseline seed:** every store records the entry's signature as "what the other side holds", for any
  item, in this inventory or not, so the poll never voices a received set back. **[missing]**.
- **Poll** (`actor_on_update`, `IM`): every 1000 ms in a session; the prime first if `get_state()` returned a
  new table (save load); on a host with no peers it only arms a silent rebuild and returns; else
  `iterate_inventory` on `db.actor`, content signature per declared key, on change
  `XrrWorld():MarkSeObjectDirty(id)` (→ the item drain, which re-checks ownership and voices
  `ITEM_STATE(SE_DATA)` / `MUTATE(SE_DATA)` with a fresh capture). The first pass after a prime is silent
  (re-seed, not voice). An item with no baseline is voiced (first sight = this machine's own creation).
  **[in-guide: rule 3]** for the poll; idle-host / silent rebuild / first-sight **[missing]**.
- `server_entity_on_unregister` clears the id's baseline (ids recycle; mods prune there bypassing setters).
  Session end (`xrr_register_cleanup(reset)`) clears the primed table, baseline, warned keys and the poll
  throttle. **[missing]**.
- Solo: capture, apply and poll need `XrrIsHosted() or XrrIsConnected()`; the key list is logged at the
  prime, so a solo game logs nothing. **[missing]** (one line).
- **Built-in declarations** (`declare_builtins`, `IM`, each behind its module global): `exo_devices`
  (Powered Exos), `mark_switch_current_marks` (Mark Switch / 3DSS), `scripted_canted_irons` and
  `magnifier_switch_bone_states` (3DSS 5.x), `expiration_table` (Meat Spoiling), `pouches`, `speed_loaders`
  (GAMMA Mags Reloaded), `saved_lasers_id` (BaS / GAMMA Laser Settings). Patches: `xrr_patch_mags_redux`
  declares `mags_storage` (hook: `magazine_binder.set_data`) and `carried_mags` (hook: reconcile target);
  `xrr_patch_toxic_air` declares `filters`, `tanks`, `tank_cond`, `suit_tanks`. **[in-guide]** names the
  module and the two patches; the key list **[missing]** (a short table is worth it: it is the answer to
  "is mod X's item state carried").

### The holds
- Host: CLIENT_READY waits for `xrr_item_mdata_ready()` (`dispatch_typed` → `held = "m_data prime pending"`,
  `net/xrr_net_rpc.cpp`; replay in `XrrNetManager::replay_deferred_client_ready`); ceiling 30 s
  (`MDATA_HOLD_MAX_MS`, `SE`), then `prime still pending after N ms — serving the join without riders`. A
  throwing predicate counts as ready. **[in-guide: rule 2]**.
- **Peer:** the full inventory snapshot (`PLAYER_INVENTORY`, `xrr_player_inventory_tick`,
  `player/xrr_player_sync.cpp`) also waits for the prime — the host replaces its whole record with it, and a
  pre-prime snapshot would carry no riders. **[missing]**.

### Holder-states-it, enforced
- `XrrItemSnapshot::matcher_of` (no blob) for the intents that name another machine's item: container
  detach / unload and trade BUY (`sync/xrr_container_sync.cpp`, `sync/xrr_trade_sync.cpp`). **[in-guide:
  The snapshot]**.
- The MUTATE relay forwards the peer's diff as received (`xrr_forward_item_state`). **[in-guide: The peer's
  own inventory, step 3]**; the reason (a re-read is the host's own complete set and would wipe the other
  peers) **[missing]**.
- An `ITEM_INTENT ADD` for an item the avatar already holds (a routed take) applies the peer's blob:
  `snap.apply_se_data_to_cse(item_id)` in the ITEM_INTENT handler's `case 0: // ADD`
  (`net/xrr_rpc_player_sync.cpp`), so host-side captures in between do not state a stale set. Otherwise a
  non-bolt ADD promotes (`xrr_promote_peer_item_into_avatar`). **[missing]**.

## 3. Decisions worth keeping

- **Declaration, not discovery**: `m_data` is full of id-keyed tables that are not per-item, so the carrier
  cannot find them itself.
- **One aggregate pair, complete set**: a missing key is a delete (the additive `se_object` path can never
  delete); 11 B per item against ~80–142 B for one pair per key.
- **Ownership per entry, not per key**: the world manifest (wholesale, host-written) would delete every entry
  for a peer's own items.
- **Content signature, not identity**: Powered Exos mutates the table it just stored. A whole-table walk was
  measured at ~1000× the cost.
- **The prime only from `actor_on_update`**: `save_state` bodies need a live world (surge manager, game
  objects iterator, inventory).
- **Undeclared inbound keys are dropped, not stored as orphans**: the config fingerprint makes them a bug.
- **Not declared, on purpose:** `device_condition` (the engine condition already carries it; would re-sign
  every drain) and `cond_t` (Artefacts Reinvention adopts the live condition). Optional mod patch: gate
  `cond_t`'s first-update roll to `parent == actor`.
- **The baseline advances at detection, not at send**: a dropped voice (MUTATE for an unknown pid) is restated
  by the ADD that follows, and other drift trips `REQUEST_INVENTORY`.

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| World seed leaves with `LOAD_LEVEL` before the host's prime on a save-load rejoin: seeded offline items ship without the pair until next served | not re-checked against the connect-spawn world rows (the seed is retired in favour of rows; `for_cut` now covers the cut) — likely moot or changed | — | ask W1 / re-check in phase 2; guide known gaps only if still true |
| Host player editing a declared entry of an item in a box a peer has open → stale on the peer until reopen | yes: the poll covers only `db.actor`'s inventory | — | guide known gaps |
| se-object half strips only `name`; other keys never vetted for machine-local ids, timestamps, runtime flags | yes (`item_se_strip_key`) | — | guide known gaps |
| G15 (host + 2 peers, relay wipe), G12 (delete), G17 (QuickLoad hold), G13/G14 (meat) | — | "final revision passed meat and Powered Exos across transitions and a host save load" | ask user |
| Mags Redux untested | — | see `memory_I_items.md` | memory |
| `carried_mags` | built (declared by the Mags Redux patch) | — | not open |

## 5. Contradictions

- **ID8 apply before the prime.** Doc §4.3 rev 3: until the prime, apply parks the set. Doc's own later
  paragraph and code: apply writes straight into `m_data`; the prime merges (`xrr_item_mdata_apply`, `prime`,
  `IM`). Settled by code.
- **ID9 status.** Doc header: "awaiting re-test … G1–G17 all outstanding", branch `feat/item-mdata` stacked
  on `fix/gamma-mags-redux`. Doc "Open": final revision passed meat and Powered Exos. README: implemented †.
  Code: merged. Settled by code for the branch; test status → ask user.
- **ID10 built-in set.** Doc: three built-ins plus Mags Reloaded's two; `carried_mags` out of scope. Code:
  eight built-ins (adds `scripted_canted_irons`, `magnifier_switch_bone_states`, `saved_lasers_id`); the Mags
  Redux patch declares `carried_mags`; Toxic Air declares four keys. Settled by code.
- (No ID11: the drain names `xrr_enqueue_parts_resync` / `xrr_tick_pending_parts_resync`,
  `net/xrr_item_intent_send.cpp`, declared in `player/xrr_player_sync.h`, match the doc.)

## 6. In-game test status

- README row: `implemented †`.
- Doc: contradictory (ID9). Rev 3 verified host + 1 peer on GAMMA (exo power/PSU, meat timers across reload and
  transition); "the final revision passed meat and Powered Exos across transitions and a host save load";
  Mags Redux not tested.
- Memory: `project-mags-redux-support.md` / `project-mags-redux-carried-rider-open-cases.md` (Mags Redux off in
  the GAMMA profile; see `memory_I_items.md`).
- Questions for the user: (1) has a host + 2 peers run exercised a peer's worn exo while another peer watched
  (G15)? (2) is the guide subsection verified (no `†`) on the strength of the exo/meat runs, with Mags Redux,
  the 3DSS / laser / Toxic Air keys as the untested remainder?

## 7. Drop list

- Rev 2–5 change logs, status header, issue link, branch plan, every line-number anchor.
- §2.1 per-mod winning-copy investigation (keep only the two "not declared" verdicts as a decision), §2.3
  benchmark table (keep "content signature, bounded to the inventory" as the decision).
- §4.7 mixed-build compatibility (the handshake rejects), §5 change list, §6 issue answers, §7 gate table.
- The Meat Spoiling row's link to the deleted pstor design.

## 8. Code findings

(a) Wrong code comments:
- `sync/xrr_item_se_data.h` file header: "Per-item Lua-side state carried across the respawn-under-a-new-id
  every cross-machine transfer performs". A transfer no longer respawns an item under a new id — an item has
  one host id for life (`xrr_possession.h` header, `item_sync.md` "In short"). Fix: "Per-item Lua-side state
  that travels with an item between machines: …". High confidence.

(b) Suspected defects:
- `xrr_patch_mags_redux.script` registers `peer_on_update` (the carried-target reconcile) on every machine,
  host included. On the host `carried_target` is filled only by the `carried_mags` apply hook, so a peer's
  rider landing on the host's copy of an avatar item would make the host call
  `magazine_binder.toggle_carried_mag(id)` for an item the host actor does not wear. This is case 1 of
  `project-mags-redux-carried-rider-open-cases.md` (already known, see `memory_I_items.md`); the code still has it.
  Medium confidence; untested (Mags Redux disabled in the GAMMA profile). Revalidate.

## 9. Stale claims in other docs

- `docs/guides/modding_guide.md` §5.7 agrees with the code (gate, `apply` hook, nil on delete, depth 8).
- `docs/gamma/mods/mags_redux.md` §5.2/§7 should already carry the "superseded by the carrier" note the design
  asked for (package G / I phase 2 to check).
