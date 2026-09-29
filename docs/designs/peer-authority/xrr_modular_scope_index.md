# Modular scope index: carry `m_cur_scope` on the server object, not the client blob

Design doc, rev 2 (2026-09-26; rev 1 2026-09-05). Status: **implemented on
`feature/modular-scope-index`, untested in-game.**
Closes [issue #53](https://github.com/Riabkov/xray-monolith-xrRazom/issues/53).

Two independent deliverables, each its own commit:

1. **Scope-index carrier** (§3–§5) — engine + xrRazom. Fixes the re-roll on every peer
   spawn, and with decision D1 also the single-player loss on offline. Protocol
   108 → 109, sidecar 14 → 15, `SPAWN_VERSION` 128 → 129.
2. **Peer-side engine detach of a container-held weapon** (§6) — the issue's "second
   hazard". Reclassified from mod patch to general gap: xrRazom already owns the verb
   for it (`ITEM_INTENT DETACH_ADDON`); only the interception sits one layer too high.

Rev 2 re-verified every site against the tree of 2026-09-26. Rev 1's three
hand-written `PeerInventoryItem` codecs are one `write_entry` / `read_entry` pair
now, and `xrr_world_items.cpp` split into `xrr_item_facts*.cpp`; the site list in
§4.2 is the current one. Decisions D1–D3 (§7) are taken as the recommended
answers and stated as assumptions — nobody has signed them off.

---

## 1. The gap, in one paragraph

`CWeapon::m_cur_scope` (`Weapon.h:1054`, public) is the index of the attached optic in
a modular weapon's scope list. It is written by attach/detach
(`WeaponMagazined.cpp:1435/1438/1504/1511`), persisted only in the client save blob
(`Weapon.cpp:1143/1154`), and exported on no wire. `CWeapon::net_Spawn`
(`Weapon.cpp:1007`) re-rolls it with `Random.randI(1, size)` whenever the scope bit is set
and the index is still 0 after the blob. A peer never loads a save, so every weapon it
spawns arrives with index 0 and rolls; the host's copy of the same weapon rolls
separately. Everything else about the weapon (`addon_state`, ammo, upgrades) already
replicates.

## 2. Investigation results

**Verified against the tree (rev 1, re-checked rev 2)**

- The re-roll branch, the blob-only persistence, the absence from `net_Export` /
  `net_Import`, and `keep_saved_data_anyway() == false` (`alife_object.cpp:211`) →
  `clear_client_data()` on offline (`alife_switch_manager.cpp:201`) all match the issue.
  The blob is applied inside `inherited::net_Spawn` (`GameObject.cpp:402` → `net_Load`),
  before the roll.
- `Weapon_SetCurrentScope` / `Weapon_GetCurrentScope` exist
  (`script_game_object_inventory_owner.cpp:2251–2274`) and are registered nowhere. Not
  needed by this fix.
- The scope list is built from the `modular_scope_group`'s `scopes` line in ltx order
  (`Weapon.cpp:766–780`); MAS appends its packs with DLTX `>scopes` lines, so the order
  depends on the merged config. The HELLO config fingerprint already rejects a peer whose
  merged `pSettings` differs, so an index is meaningful across machines exactly when the
  session is allowed at all.
- The **vanilla home for addon truth is the server object**: `CSE_ALifeItemWeapon::m_addon_flags`
  rides `STATE_Write/Read` (save + spawn) and `UPDATE_Write/Read` (live). `STATE_Read`
  gates new fields on `m_wVersion` (`a_elapsed_grenades`, `> 122`,
  `xrServer_Objects_ALife_Items.cpp:578`); the alife save stores one length-prefixed
  packet per object for spawn and for update (`alife_object_registry.cpp:96–133`), so a
  trailing byte an older reader does not consume is discarded, not misparsed.
- `UPDATE_Read` has no version gate of its own and every weapon subclass appends its own
  fields after the weapon block, so a version-gated byte there is unsound for objects
  loaded from an older save (they keep the save's `m_wVersion` while their live `M_UPDATE`
  packets are written by the current exe). The client → CSE hop for the index therefore
  goes through the seams that write it (§4.1), not through `UPDATE`.
- The mirror weapon path (`PLAYER_EQUIPPED` → `MirrorRegistry::ensure_weapon`,
  `mirror/xrr_mirror_weapon.cpp:163/353`) needs nothing: the world model toggles one
  `wpn_scope` bone whatever the index is, and a mirror never zooms. The per-scope model
  is the first-person `m_scopeItem` only.
- The world seed (`sync/xrr_world_seed.cpp:106`) ships raw `Spawn_Write` bytes host →
  peer, so the engine format change alone is already a wire change. The proto bump is
  owed regardless.
- The container PUT leaves from the C++ transfer seam (`xrr_notify_container_move`,
  `script_game_object_inventory_owner.cpp:664`, `UIActorMenuDeadBodySearch.cpp:36`),
  before any Lua `ActorMenu_on_item_after_move` callback runs. So a `DETACH_ADDON`
  sent from MAS's callback is always behind the PUT on the reliable stream (§6).

**Where the issue is wrong**

- "GAMMA's own attachment sets included" — no `modular_scope_group` exists under
  the GAMMA MO2 root. Current GAMMA is not affected. The fix is engine-generic and does
  not depend on this either way.
- "This one is a mod patch" (the second hazard) — see §6.

**Stated non-decision.** `GetScopeName()` indexes `m_scopes[m_cur_scope]` for non-modular
`scopes_sect` weapons too, so a vanilla multi-scope weapon loses its index on offline
the same way. The CSE read in `net_Spawn` stays inside the modular branch (minimal SP
delta, the roll only exists there); the xrRazom carrier applies the index to any
`CWeapon`, so the co-op copy of a `scopes_sect` weapon does follow the host.

**Confirmed not in scope:** the per-item `m_data` class (#42). MAS keeps no Lua state per
weapon for scopes; it reads `GetScopeName()` and writes through `weapon_addon_attach`.

## 3. Shape

Move the truth where vanilla keeps the rest of the addon state, then carry it
everywhere xrRazom already carries `addon_state`. One `u8 scope_index` beside every
`addon_state`, no new message, no new field-mask bit (`INV_F_ADDON_STATE` grows to two
bytes: same wire domain, same logical field).

```
CWeapon (client)               CSE_ALifeItemWeapon (server)       xrRazom carriers
m_flagsAddOnState ─ UPDATE ──► m_addon_flags  ── STATE (save) ──► addon_state
m_cur_scope ── seam write ───► m_cur_scope    ── STATE (save) ──► scope_index (same sites)
   ▲ Attach / DetachScope / net_Spawn
CWeapon::net_Spawn: m_cur_scope = blob ? blob : (E->m_cur_scope in range ? E->m_cur_scope : randI)
```

**Rejected alternatives**

- *Deterministic roll* (`1 + id % (size-1)`): both machines agree, but the optic the
  player attached is still lost. Band-aid.
- *Pack the index into spare `addon_state` bits*: that byte is assigned straight into
  `m_addon_flags`; the issue is right to refuse it.
- *Apply after spawn via `Weapon_SetCurrentScope`*: by then `net_Spawn` has rolled and
  loaded the wrong `m_scopeItem` and koeffs.
- *Carry the CSE `STATE_Write` blob instead of hand fields*: a redesign of the item
  carriers, not this fix.

## 4. Design

### 4.1 Engine: `m_cur_scope` on the server object

`src/xrServerEntities/xrServer_Objects_ALife_Items.{h,cpp}`, `CSE_ALifeItemWeapon`:

- `u8 m_cur_scope` beside `m_addon_flags`, zeroed in the ctor.
- `STATE_Write`: `w_u8(m_cur_scope)` last. `STATE_Read`: `if (m_wVersion > 128)
  r_u8(m_cur_scope);`. `SPAWN_VERSION` → 129. **This is the D1 hunk** — three lines,
  separable.
- `UPDATE_Write/Read` untouched (§2).

`src/xrGame/Weapon.{h,cpp}` / `WeaponMagazined.cpp`:

- `CWeapon::sync_cur_scope_to_server()`: the weapon's own CSE through
  `ai().get_alife()->objects().object(ID(), true)` → `cast_item_weapon()` →
  `m_cur_scope`; no-op without an alife. Same hop `xrr_apply_item_refresh` makes for
  `m_addon_flags`.
- Called where the index changes: the scope branch of `CWeaponMagazined::Attach`,
  `DetachScope`, and `net_Spawn` (below). **Not the D1 question**: the host's CSE-side
  capture (`xrr_item_facts.cpp:99`) reads the CSE for an offline weapon, so without
  these writes a stashed host rifle sends index 0 and every peer rolls.
- `net_Spawn`, inside the existing branch, replacing the roll:
  ```cpp
  m_cur_scope = (E->m_cur_scope > 0 && E->m_cur_scope < m_scopes.size())
      ? E->m_cur_scope : ::Random.randI(1, m_scopes.size());
  ```
  then `sync_cur_scope_to_server()` after the branch for every modular weapon, so a
  blob-restored index reaches the CSE too (a pre-129 save has 0 there). `E` is the
  client's throwaway spawn-packet copy (`Level_network_spawn.cpp:26`), built from the
  server's `Spawn_Write`, version 129, index included.

No `xrr_engine_bridge.h` gate: the read is inert whenever the CSE index is 0, and the
writes are the single-player fix D1 asks for.

### 4.2 xrRazom: `scope_index` beside `addon_state`

- `XrrItemSnapshot`: `u8 scope_index{0}`; wire `w_u8(scope_index)` right after
  `addon_state` (`sync/xrr_item_snapshot.cpp` `write`/`read`, layout comment in the
  header). `from_item` reads `wpn->m_cur_scope`; the CSE-side capture
  (`sync/xrr_item_facts.cpp:99`) reads `wpn->m_cur_scope` off the CSE.
- CSE bakes, next to every `m_addon_flags.assign(snap.addon_state)`:
  `player/xrr_pending_restore.cpp:106` (`bake_bundle_entry`),
  `sync/xrr_container_sync.cpp:638` (`xrr_spawn_item_with_snapshot`),
  `sync/xrr_possession.cpp:68` (`xrr_apply_item_refresh`),
  `sync/xrr_item_facts_peer.cpp:370` (the link bake) → `wpn->m_cur_scope = snap.scope_index`.
- Live apply, `XrrItemSnapshot::apply_to` (`:217`): widen the guard to
  `addon_state != … || m_cur_scope != scope_index` (index bounds-checked against
  `m_scopes`); in vanilla `Attach`'s order — index through `CWeapon::set_cur_scope`
  (drops `m_scopeItem` exactly as `Detach` does, `WeaponMagazined.cpp:1531`, so
  `on_a_hud_attach` `:683` rebuilds it lazily), then `SetAddonsState`, then
  `LoadScopeKoeffs()` (a no-op on a modular weapon until the bit is set), then
  `InitAddons` (reads the optic by index). Residual: a weapon in the local actor's
  hands at that moment shows no scope model until it is holstered and redrawn.
  **Zero rule:** on a modular weapon, `scope_index == 0`
  under a set scope bit is "unknown" (an offline pre-129 CSE, a v14 sidecar entry,
  captured before any seam wrote the truth), and the roll `net_Spawn` already made
  stands; `m_scopes[0]` is the placeholder there, never an optic. With the bit
  clear, 0 is the truth. Non-modular lists have a real entry at 0, so the rule is
  modular-only.
- `PeerInventoryItem`: `u8 scope_index{0}`; `xrr_peer_item_from_snapshot`,
  `write_entry` / `read_entry` (the PLAYER_INVENTORY + WORLD_CREATE entry form),
  `defer_bundle_props` (`xrr_pending_restore.cpp:130`), `snapshot_of`
  (`xrr_possession.cpp:1010`) each gain the byte after `addon_state`.
- `INV_F_ADDON_STATE`: payload `u8 addon_state, u8 scope_index`. `xrr_merge_inv_fields`,
  `xrr_read_inv_fields`, `xrr_write_inv_fields`, `xrr_inv_fields_diff`
  (`xrr_possession.cpp:1789–1899` — the diff must also flag an index change), the
  PeerDb merge (`xrr_peer_db.cpp:235`), and the peer writer
  `send_inv_item_mutate_addon_state` (`net/xrr_item_intent_send.cpp:141`), which reads
  the index off the live weapon by id rather than widening the bridge signature across
  six engine call sites. Update the bit's comment in `xrr_net_rpc.h:224`.
- PeerDb sidecar: v15. The byte goes inside the per-item record after `gl_grenades`
  (the record has no length prefix), so the read is `if (version >= 15)`;
  `XRR_PEERS_VERSION_MIN` stays 9.
- `XRR_PROTOCOL_VERSION` 108 → 109 ("scope_index beside addon_state; CSE weapon
  STATE +1").

### 4.3 Truth flow, end to end

- Peer attaches an optic → `Attach` sets `m_cur_scope` (and the peer's CSE via the seam)
  → `xrr_on_weapon_addon_attached` → `MUTATE(ADDON_STATE: bits, index)` → host PeerDb +
  `xrr_apply_item_refresh`, which bakes the avatar copy's CSE and live-applies the copy.
- Host saves → sidecar v15 carries it; the avatar copy's CSE carries it in the alife
  save.
- Peer rejoins → `bake_bundle_entry` bakes the CSE → host spawn reads it → snapshot
  from the live copy → peer bakes its CSE → peer `net_Spawn` reads it. No roll anywhere.
- Peer drops the weapon → destroy-and-respawn under host authority from the host's
  live copy → creation fact carries the snapshot → same index on every machine.
- Weapon goes offline on the host and returns → the CSE kept it (D1).

The `randI` fallback survives for weapons that never had a truth: all.spawn and
pre-129-save weapons with the scope bit, and script-spawned loadouts
(`xrs_rnd_npc_loadout`) that set the bit without an index. Each rolls once, then sticks.

## 5. Changes

Engine (6 files): `xrServer_Objects_ALife_Items.{h,cpp}`, `xrServer_Objects.h`
(`SPAWN_VERSION`), `Weapon.{h,cpp}` (helper, `net_Spawn`), `WeaponMagazined.cpp`
(`Attach`, `DetachScope`). xrRazom (11 files): the §4.2 list plus
`xrr_net_handshake.cpp`. No Lua, no new message, no `UPDATE` / `net_Export` change.

Vanilla-behaviour delta, stated for sign-off:

| Path | Today | After |
| --- | --- | --- |
| SP: modular weapon goes offline and returns | optic re-rolled | optic kept |
| SP: save format | — | +1 byte per weapon in STATE |
| SP: load a pre-change save | — | loads (STATE gated on `m_wVersion`) |
| SP: load a post-change save in an older exe | — | loads by reading of `get_object` (standalone length-prefixed packets); **unverified** |
| SP: attach / detach / spawn roll | client only | also writes the weapon's own CSE |
| SP: blob-restored carried weapon | unchanged | unchanged (branch condition untouched); the index now also reaches the CSE |

## 6. Peer-side engine detach of a container-held weapon (separate commit)

**Mechanism.** `mas_scope_detach.move` fires on `ActorMenu_on_item_after_move` when a
modular weapon leaves the actor bag in loot mode (`bag_from == 1`). The peer has already
moved the object locally and the C++ seam has sent `PUT`, so the weapon is box-held
when MAS calls `obj:weapon_addon_detach(GetScopeName(), true)`: the local bit clears
(the `xrr_on_weapon_addon_detached` report is dropped by the own-item gate, so the
host keeps its bit) and `CInventoryItemObject::Detach` asks for an optic spawn into
the box that the client alife-spawn gate refuses. Result: bare weapon on the peer,
scoped on the host, until the next snapshot corrects the peer. `drag_drop`
(`mas_scope_detach.script:33`) is the same exposure only if the target weapon lies in
the container list.

**Classification: general gap.** xrRazom already routes this verb —
`utils_item.detach_addon` is wrapped on the peer (`xrr_patch_client.script:437`) to send
`DETACH_ADDON` (`xrr_send_container_detach_addon`, `xrr_container_sync.cpp:1400`), and
the host executes it with its own `utils_item.detach_addon`
(`xrr_net_server.script:418`). MAS bypasses the wrap by calling the engine method the
wrap eventually calls. Every direct caller of `weapon_addon_detach` on a non-actor
weapon has the same hole.

**Fix.** Route at the seam every caller passes through:
`CScriptGameObject::Weapon_AddonDetach` gains one guarded line before `CanDetach`:

```cpp
if (xrr_route_container_addon_detach(weapon, item_section)) return;   // xrRazom
```

Bridge function, defined in `sync/xrr_container_sync.cpp` beside
`xrr_route_weapon_unload`: false unless the weapon is host-owned on this machine and
its `H_Parent()` is a box or corpse; otherwise it derives the type code from the
section, accepting only an addon that is attached (`IsSilencerAttached` + name → 1,
`IsGrenadeLauncherAttached` + name → 2, `IsScopeAttached` + `GetScopeName()` → 0 — the
tests `CanDetach` makes), calls `xrr_send_container_detach_addon`, and returns true.
Anything else falls through to `CanDetach`, which refuses it as today. The host resolves the optic from
*its* copy, so the spawned section is the truth even without §4.

The Lua wrap stays: it also owns the section-swap class
(`item_weapon.detach_scope` → `alife_clone_weapon`), which never reaches the engine
method. Two layers, one verb, no overlap — the wrap returns before the engine is called.

## 7. Decisions (taken as assumptions in rev 2)

- **D1 — persist on the CSE (STATE + `SPAWN_VERSION`), changing SP behaviour.**
  Assumed yes. The three-line hunk in §4.1 is the whole reversible part; the seam
  writes stay either way (co-op load-bearing, see §4.1).
- **D2 — hazard 2 as a seam route (general) vs a MAS-only inert patch.** Assumed seam
  route (§6).
- **D3 — order of landing.** §4 first (protocol bump), §6 second (no wire change).

## 8. Test environment

MAS 14 is in neither test install nor `3rd party mods`. It rides the `-Mod` db0 path
(`$XrrMods` row `mas`, `3rd party mods/MAS/gamedata`, `Bundle = 'None'` so no release
zip carries it; the two tier filters exclude that value). `.\build.ps1 -Mod mas` puts
`20_mas_gamedata.db0` in both Default installs; the deploy never prunes `db\mods`, so
it stays there until deleted by hand. Packs 1, 3 and 4 of the FOMOD
(Main, vanilla scopes, extra scopes) — the picatinny group needs pack 4 for a
re-roll to be visible. MAS's `item_weapon.script` is an older base than the
modded-exes copy (pre-demonized ammo aggregation) and overrides it from the higher
db0; that is what a MAS user runs, so it is packed as shipped.

## 9. Gates (host + 1 peer, plain Anomaly + MAS with packs 3 and 4)

- **G1 join:** peer holds a picatinny-group rifle with an optic across a reconnect; the
  optic name in the inventory tooltip and the ADS reticle match on both machines.
- **G2 drop / pick up:** peer drops it, host picks it up, and back; optic unchanged.
- **G3 container:** peer puts it in a box, host takes it out; and the reverse; optic
  unchanged. Then host attaches a different optic to a box-held rifle while the peer has
  the box open → the peer's live copy shows the new one (the `apply_to` path).
- **G4 transition:** both cross a level; optics unchanged.
- **G5 sidecar:** host saves, both quit, host loads, peer rejoins → G1 again.
- **G6 old save:** a pre-change host save loads on the new exe (SP is enough), and a
  post-change save loads on the previous exe — this is the unverified table row.
- **G7 SP offline (D1):** drop a scoped rifle, leave switch range, return → same optic.
- **G8 hazard 2:** peer stores a scoped MAS rifle in a box in loot mode → the optic
  appears in the box on both machines, once; the rifle is bare on both. This also
  confirms the PUT-before-callback ordering (§2), which is read off the C++ seam
  callers, not off the Tronex `ui_inventory` move function. Expected residual: MAS
  `drag_drop` onto a container-held rifle routes the detach, then its local
  `weapon_addon_attach` fails `CanAttach` (bit still set until the host's state
  fact lands) — consistent on both machines, the swap needs a second drag.
- **G9 regression:** non-modular scope/silencer/GL attach and detach on host and peer,
  in the bag and in a box, behave as before.

## 10. References

- Issue #53; `60d90fbe3` (GL byte, the carrier-site template); `2d12f2d6d` (#42, why
  `m_data` is not the class).
- Engine: `Weapon.cpp:1007`, `:1143/1154`; `WeaponMagazined.cpp:683`, `:1435–1511`,
  `:1531`; `xrServer_Objects_ALife_Items.cpp:493–590`; `xrServer_Objects.h:166`;
  `alife_object_registry.cpp:96–133`; `alife_switch_manager.cpp:201`;
  `Level_network_spawn.cpp:26`; `GameObject.cpp:402`;
  `script_game_object_inventory_owner.cpp:2233–2274`.
- xrRazom: the §4.2 site list; `xrr_container_sync.cpp:1400/1600`;
  `xrr_patch_client.script:437`; `xrr_net_server.script:418`; `xrr_world_seed.cpp:106`.
- MAS 14: `mas_scope_detach.script:12–61`, `mod_system_mas_base.ltx`,
  `mod_system_mas_scopes_{vanilla,extra}.ltx` (`>scopes` appends).
