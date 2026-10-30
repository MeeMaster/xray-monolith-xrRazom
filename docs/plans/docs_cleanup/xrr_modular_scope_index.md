# Ledger: docs/designs/peer-authority/xrr_modular_scope_index.md

Package I, target `docs/guides/item_sync.md` (§What an item carries; addon detach under §Peer actions).
Engine facts → `docs/engine/alife-objects-ids.md` §Items (one paragraph). `SN` =
`src/xrGame/xrRazom/sync/xrr_item_snapshot.cpp`.

## 1. Verdict

**FOLD → `guides/item_sync.md`** (confirmed), with a short engine paragraph in
`engine/alife-objects-ids.md` §Items (the vanilla roll, the CSE field, `SPAWN_VERSION` 129). Both
deliverables are built: the scope-index carrier and the peer-side engine detach route. The guide has only the
snapshot table row (`scope_index` under `INV_F_ADDON_STATE`); the zero rule, the apply order, the engine change
and the detach route are missing.

## 2. Facts to fold

### Engine (vanilla + the change)
- Vanilla: `CWeapon::m_cur_scope` is the index of the attached optic in a modular weapon's scope list
  (`m_scopes`, built from the scope group's `scopes` line in ltx order). It persisted only in the client save
  blob (`CWeapon::save` / `load`), and `CWeapon::net_Spawn` rolled `Random.randI(1, size)` whenever the scope
  bit was set and the index was still 0 after the blob — so a peer (no save blob) and every offline → online
  switch (`clear_client_data`) re-rolled. **[missing]** → engine doc.
- Change: `CSE_ALifeItemWeapon::m_cur_scope` (`xrServerEntities/xrServer_Objects_ALife_Items.{h,cpp}`),
  written last in `STATE_Write`, read in `STATE_Read` when `m_wVersion > 128` **and** the packet still has
  bytes (`r_elapsed() > 0` — `utils_stpk.set_weapon_data` feeds a script-built packet that ends at the grenade
  byte). `SPAWN_VERSION` 129 (`xrServer_Objects.h` version log). Not in `UPDATE_Write/Read` (no version gate
  there). **[missing]** → engine doc.
- `CWeapon::sync_cur_scope_to_server` (`Weapon.cpp`) copies the index onto the weapon's own server entity;
  called from `CWeaponMagazined::Attach` (scope branch), `DetachScope`, `CWeapon::set_cur_scope`, and at the
  end of `net_Spawn` for every modular weapon. `net_Spawn` now takes `E->m_cur_scope` when it is in range and
  rolls only otherwise. `set_cur_scope` drops `m_scopeItem` (rebuilt lazily). **[missing]** → engine doc.
- **Ungated single-player change** (decision D1): a modular weapon now keeps its optic across offline in solo;
  the save gains one byte per weapon. **[missing]**; also a row for the package-T "ungated edits that change
  single-player" list (`mt/decisions.md`).

### xrRazom carrier
- `scope_index` sits beside `addon_state` everywhere: `XrrItemSnapshot` (`SN` `from_item`; CSE-side capture in
  `sync/xrr_item_facts.cpp`), `PeerInventoryItem` (`player/xrr_peer_data.h`), the PeerDb record (sidecar v15,
  `XrrPeerDb::save` / load), the bakes (`XrrItemSnapshot::bake_into_cse`, `xrr_apply_item_refresh` in
  `sync/xrr_possession.cpp`, the link bake in `sync/xrr_item_facts_peer.cpp`). **[in-guide: The snapshot]** (table
  row only); sites **[missing]** (one sentence is enough).
- `INV_F_ADDON_STATE` carries two bytes, `u8 addon_state, u8 scope_index` (`xrr_read_inv_fields` /
  `xrr_write_inv_fields` / `xrr_merge_inv_fields`; `xrr_inv_fields_diff` flags an index change,
  `sync/xrr_possession.cpp`). The peer writer reads the index off the live weapon
  (`send_inv_item_mutate_addon_state`, `net/xrr_item_intent_send.cpp`). **[missing]**.
- **Live apply** (`XrrItemSnapshot::apply_to`, `SN`): an index past `m_scopes` keeps the local one; **zero rule**
  — on a modular weapon, 0 under a set scope bit is "unknown" (pre-129 CSE, pre-v15 record, captured before any
  seam wrote it) and `net_Spawn`'s roll stands; with the bit clear 0 is the truth. On a change, vanilla Attach's
  order: `set_cur_scope` → `SetAddonsState` → `LoadScopeKoeffs` → `UpdateAddonsVisibility` → `InitAddons`, and
  only on a real change (InitAddons re-registers geoms while the physics worker iterates). **[missing]**.
- The `randI` fallback survives for weapons that never had a truth (all.spawn, pre-129 saves, script loadouts
  that set the bit without an index): each rolls once, then sticks. **[missing]**.
- The mirror weapon needs nothing: the world model toggles one `wpn_scope` bone whatever the index, and a mirror
  never zooms. **[missing]** (one line, maybe `npc_mirror_sync.md`).

### Peer-side engine detach of a container-held weapon
- `CScriptGameObject::Weapon_AddonDetach` (`script_game_object_inventory_owner.cpp`) calls
  `xrr_route_container_addon_detach` (`sync/xrr_container_intent.cpp`, bridge in `core/xrr_engine_bridge.h`)
  before `CanDetach`: when the weapon's parent is a box or corpse and the weapon is host-owned
  (`xrr_is_host_owned_entity`), it maps the section to the type (silencer 1, launcher 2, scope 0 — only an
  attachable, attached addon of that name, the tests `CanDetach` makes), sends
  `xrr_send_container_detach_addon` and returns; anything else falls through. Log `[route] DETACH_ADDON
  intent: weapon=… addon=…`. **[in-guide: Peer actions]** lists `DETACH_ADDON` as an op only; the engine route
  **[missing]**.
- The Lua wrap of `utils_item.detach_addon` (`xrr_patch_client.script`) stays: it owns the section-swap class
  (`item_weapon.detach_scope` → clone), which never reaches the engine method; the host runs its own
  `utils_item.detach_addon` (`xrr_net_server.script`). Two layers, one verb. **[missing]**.

## 3. Decisions worth keeping

- **The truth lives on the server object, where vanilla keeps the other addon state** (`m_addon_flags`).
  Rejected: a deterministic roll (agrees, but loses the attached optic); packing the index into spare
  `addon_state` bits (assigned straight into `m_addon_flags`); applying after spawn via
  `Weapon_SetCurrentScope` (too late: `net_Spawn` already loaded the wrong `m_scopeItem`); carrying the CSE
  `STATE_Write` blob (a carrier redesign).
- **No new mask bit**: `INV_F_ADDON_STATE` grows to two bytes (same field domain).
- **D1 (taken as an assumption, never signed off)**: persist on the CSE, changing solo behaviour (optic kept
  across offline). The seam writes are co-op load-bearing either way: the host's CSE-side capture of an offline
  weapon reads the CSE.
- **D2**: hazard 2 is a general gap routed at the engine seam every caller passes, not a MAS patch.
- An index is meaningful across machines because the HELLO config fingerprint rejects a different merged
  `pSettings` (scope list order comes from ltx, MAS appends with DLTX).

## 4. Open items

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| A post-change save loaded in an older exe ("loads by reading of `get_object`; unverified") | not verifiable from code | unverified | drop (no supported downgrade) or ask |
| A weapon in the local actor's hands when an index change applies shows no scope model until re-drawn | yes (`set_cur_scope` drops `m_scopeItem`) | — | guide known gaps |
| MAS `drag_drop` onto a container-held rifle: detach routes, the local re-attach fails `CanAttach` until the host's fact lands; needs a second drag | by construction | — | guide known gaps (MAS) |
| D1–D3 never signed off | — | — | ask user (D1 is an SP behaviour change) |
| Gates G1–G9 (MAS packs 3+4) | — | never recorded as run | ask user |

## 5. Contradictions

- **ID15 status.** Doc: "implemented on `feature/modular-scope-index`, untested in-game", protocol 108 → 109,
  sidecar 14 → 15. Code: merged; sidecar is v19 now (`XRR_PEERS_VERSION`), the scope byte still read
  `version >= 15`. README: implemented †. Settled by code; test status → user.
- **ID16 `STATE_Read` gate.** Doc: `if (m_wVersion > 128) r_u8(m_cur_scope)`. Code adds `&&
  tNetPacket.r_elapsed() > 0` for `utils_stpk.set_weapon_data`'s short packets. Settled by code (a later fix).

## 6. In-game test status

- README row: `implemented †`.
- Doc: untested in-game; MAS is in no test install (`build.ps1 -Mod mas` path).
- Memory: no note records a MAS / scope run.
- Questions for the user: has a MAS modular rifle been carried across a reconnect / drop / box put (G1–G3) or a
  box-held detach (G8) been tried? If not, the guide section carries `†`. Do you sign off D1 (solo keeps the
  optic across offline)?

## 7. Drop list

- Status/rev header, issue link, every line-number anchor, §2 investigation narrative (keep the vanilla facts
  above), "where the issue is wrong" (GAMMA has no `modular_scope_group`: keep as one line in the guide only
  if useful), §5 change list and SP delta table (D1 covers it), §8 test environment, §9 gates, §10 references.
- `Weapon_SetCurrentScope` / `Weapon_GetCurrentScope` "registered nowhere" (not needed by the fix).

## 8. Code findings

(a) Wrong code comments:
- `INV_F_ADDON_STATE` in `net/xrr_net_rpc.h`: `// u8 addon_state (scope/silencer/GL bitfield)`. The payload is
  two bytes, `u8 addon_state, u8 scope_index` (`xrr_read_inv_fields` / `xrr_write_inv_fields`). The design
  itself asked for this comment update. Fix: `// u8 addon_state (scope/silencer/GL bits), u8 scope_index`.
  High confidence.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/xrr_sync_reference.md` ITEM_INTENT wire layout: check whether it lists `INV_F_ADDON_STATE` as one
  byte (grep found no `ADDON_STATE` there; nothing to fix unless the layout table spells field sizes).
- Package T (`mt/decisions.md`, ungated SP edits): add the `CSE_ALifeItemWeapon::m_cur_scope` STATE byte and the
  `net_Spawn` CSE read as an intended, ungated SP change (D1).
