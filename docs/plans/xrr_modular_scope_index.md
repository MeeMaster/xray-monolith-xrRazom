# Modular scope index: carry `m_cur_scope` on the server object, not the client blob

Design doc, rev 1 (2026-09-05). Status: **awaiting review, no code written.**
Closes [issue #53](https://github.com/Riabkov/xray-monolith-xrRazom/issues/53).

Two independent deliverables, each its own commit:

1. **Scope-index carrier** (§3–§5) — engine + xrRazom. Fixes the re-roll on every peer
   spawn, and with decision D1 also the single-player loss on offline. Protocol
   91 → 92, sidecar 12 → 13, `SPAWN_VERSION` 128 → 129.
2. **Peer-side engine detach of a container-held weapon** (§6) — the issue's "second
   hazard". Reclassified from mod patch to general gap: xrRazom already owns the verb
   for it (`ITEM_INTENT DETACH_ADDON`); only the interception sits one layer too high.

Canonical values read at source 2026-09-05: `XRR_PROTOCOL_VERSION = 91`
(`net/xrr_net_handshake.cpp:19`), `XRR_PEERS_VERSION = 12` (`player/xrr_peer_db.cpp:299`),
`SPAWN_VERSION = 128` (`src/xrServerEntities/xrServer_Objects.h:166`).

---

## 1. The gap, in one paragraph

`CWeapon::m_cur_scope` (`Weapon.h:1054`) is the index of the attached optic in a
modular weapon's scope list. It is written by attach/detach
(`WeaponMagazined.cpp:1435/1438/1504/1511`), persisted only in the client save blob
(`Weapon.cpp:1143/1154`), and exported on no wire. `CWeapon::net_Spawn`
(`Weapon.cpp:1007`) re-rolls it with `Random.randI(1, size)` whenever the scope bit is set
and the index is still 0 after the blob. A peer never loads a save, so every weapon it
spawns arrives with index 0 and rolls; the host's copy of the same weapon rolls
separately. Everything else about the weapon (`addon_state`, ammo, upgrades) already
replicates. The issue's analysis holds on every point I checked; the two things it
got wrong are in §2.

## 2. Investigation results

**Verified against the tree**

- The re-roll branch, the blob-only persistence, the absence from `net_Export` /
  `net_Import` (`Weapon.cpp:1067–1130`), and `keep_saved_data_anyway() == false`
  (`alife_object.cpp:211`) → `clear_client_data()` on offline
  (`alife_switch_manager.cpp:200`) all match the issue.
- `Weapon_SetCurrentScope` / `Weapon_GetCurrentScope` exist
  (`script_game_object_inventory_owner.cpp:2243–2266`) and are registered nowhere
  (`script_game_object_script*.cpp` has no `.def` for either). Not needed by this fix.
- The scope list is built from the `modular_scope_group`'s `scopes` line in ltx order
  (`Weapon.cpp:770–780`); MAS appends its packs with DLTX `>scopes` lines, so the order
  depends on the merged config. The HELLO config fingerprint already rejects a peer whose
  merged `pSettings` differs, so an index is meaningful across machines exactly when the
  session is allowed at all.
- The **vanilla home for addon truth is the server object**: `CSE_ALifeItemWeapon::m_addon_flags`
  rides `STATE_Write/Read` (save + spawn), `UPDATE_Write/Read` (live), and
  `CWeapon::net_Export/net_Import` (client ↔ server). The client→server half runs in
  single-player too: `CLevel::ClientSend` (`Level_network.cpp:229–240`) exports every
  `getLocal()` object as `M_UPDATE`, the loopback lands in `xrServer::Process_update`,
  which calls `UPDATE_Read` on the alife CSE. That is how `m_addon_flags` on an offline
  weapon is correct today, and it is the channel `m_cur_scope` never used.
- **Persisting on the CSE is idiomatic; keeping it fresh through `UPDATE` is not
  free.** `STATE_Read` gates new fields on `m_wVersion` (`a_elapsed_grenades`, `> 122`,
  `xrServer_Objects_ALife_Items.cpp:566`); the alife save stores one length-prefixed
  packet per object for spawn and for update (`alife_object_registry.cpp:100–134`), so a
  trailing byte an older reader does not consume is discarded, not misparsed. But the
  alife save also stores `UPDATE_Write` and loads it with `UPDATE_Read` (`:134`), which
  has no gate of its own. A version gate there is unsound on its own: an object loaded
  from an older save keeps that save's `m_wVersion` until the next save, while its live
  `M_UPDATE` packets are written by the current exe, and `Process_update` fatals on any
  size mismatch. The engine's `if (r_eof()) return;` idiom (`:265`, "in case spawn +
  update") does not transfer either: every weapon subclass appends its own update
  fields *after* the weapon block (`CSE_ALifeItemWeaponMagazined::UPDATE_Read:773`
  fire mode, `ShotGun:686` ammo list, `WGL:817` grenade mode ahead of it), so a byte at
  the end of the weapon block is never at the end of the packet. Consequence: the
  client → CSE hop for the index goes through the seams that write it (§4.1), not
  through `UPDATE`; the alternative and its cost are in §7 D1.
- xrRazom carries `addon_state` at **eleven** sites, not the three the issue names:
  `XrrItemSnapshot` wire (`sync/xrr_item_snapshot.cpp:39/64`) and capture/apply
  (`:121/:214`), the `INV_F_ADDON_STATE` codec pair + merge (`sync/xrr_possession.cpp:1640/1657/1687`)
  and its peer-side writer (`net/xrr_item_intent_send.cpp:141`), the CSE-side world capture
  (`sync/xrr_world_items.cpp:659`) and refresh (`:1597`), three hand-written
  `PeerInventoryItem` codecs (`net/xrr_rpc_join.cpp:504`, `net/xrr_net_send_level.cpp:144`,
  `net/xrr_rpc_player_sync.cpp:701`), the PeerDb sidecar (`player/xrr_peer_db.cpp:389/570`)
  and its merge (`:242`), the restore bake + deferred props (`player/xrr_pending_restore.cpp:100/123`),
  the container bake (`sync/xrr_container_sync.cpp:634`), and the refresh
  (`sync/xrr_possession.cpp:62`). This is the exact site list the underbarrel-GL byte
  went through in `60d90fbe3`; that commit is the template.
- The mirror weapon path (`PLAYER_EQUIPPED` → `MirrorRegistry::ensure_weapon`,
  `mirror/xrr_mirror_weapon.cpp:159/349`) needs nothing: the world model toggles one
  `wpn_scope` bone (`Weapon.cpp:2003–2040`) whatever the index is, and a mirror never
  zooms. The per-scope model is the first-person `m_scopeItem` only.
- The world seed (`sync/xrr_world_seed.cpp:103–110`) ships raw `Spawn_Write` +
  `UPDATE_Write` bytes host → peer, so the engine format change alone would already be
  a wire change. The proto bump is owed regardless.

**Where the issue is wrong**

- "GAMMA's own attachment sets included" — no `modular_scope_group` exists under
  `D:\GAMMA\mods` (`grep -rl` over every `.ltx`). Current GAMMA is not affected. The fix
  is engine-generic and does not depend on this either way.
- "This one is a mod patch" (the second hazard) — see §6. The vanilla loot-menu detach
  of a container-held weapon is already routed to the host by wrapping
  `utils_item.detach_addon` (`xrr_patch_client.script:435`), and MAS's
  `mas_scope_detach.move` calls the engine method `weapon_addon_detach` underneath that
  wrap. Any script doing the same is exposed identically; the fix is to intercept at the
  engine seam every caller passes through.

**Confirmed not in scope:** the per-item `m_data` class (#42). MAS keeps no Lua state per
weapon for scopes; it reads `GetScopeName()` and writes through `weapon_addon_attach`.

## 3. Shape

Move the truth where vanilla keeps the rest of the addon state, then carry it
everywhere xrRazom already carries `addon_state`. One `u8 scope_index` beside every
`addon_state`, no new message, no new field-mask bit (`INV_F_ADDON_STATE` grows to two
bytes: same wire domain, same logical field).

```
CWeapon (client)               CSE_ALifeItemWeapon (server)       xrRazom carriers
m_flagsAddOnState ─ UPDATE ──► m_addon_flags  ── STATE (save) ──► addon_state   (11 sites)
m_cur_scope ── seam write ───► m_cur_scope    ── STATE (save) ──► scope_index   (same 11)
   ▲ Attach / DetachScope / net_Spawn roll
CWeapon::net_Spawn: m_cur_scope = blob ? blob : (E->m_cur_scope ? E->m_cur_scope : randI)
```

**Rejected alternatives**

- *Deterministic roll* (`1 + id % (size-1)`): zero wire cost and both machines agree,
  but the optic the player attached is still lost; it hides the data loss instead of
  ending it. Band-aid.
- *Pack the index into spare `addon_state` bits*: that byte is assigned straight into
  `m_addon_flags`; the issue is right to refuse it.
- *Apply after spawn via `Weapon_SetCurrentScope`*: by then `net_Spawn` has rolled,
  loaded the wrong `m_scopeItem` and koeffs; xrRazom would re-implement the engine's
  attach body. The CSE field is one line in the branch that already exists.
- *Carry the CSE `STATE_Write` blob instead of hand fields* (the direction the
  mirror-spawn-blob design points at): would make this whole class of change one site,
  but it is a redesign of the item carriers, not this fix.

## 4. Design

### 4.1 Engine: `m_cur_scope` on the server object

`src/xrServerEntities/xrServer_Objects_ALife_Items.{h,cpp}`, `CSE_ALifeItemWeapon`:

- `u8 m_cur_scope` beside `m_addon_flags`, zeroed in the ctor (`:493`).
- `STATE_Write` (`:583`): `w_u8(m_cur_scope)` last. `STATE_Read` (`:566`):
  `if (m_wVersion > 128) r_u8(m_cur_scope);`. `SPAWN_VERSION` → 129.
- `UPDATE_Write/Read` untouched (§2, the "persisting on the CSE" bullet).

`src/xrGame/Weapon.cpp` / `WeaponMagazined.cpp`:

- One helper, `CWeapon::sync_cur_scope_to_server()`: look the weapon's own CSE up
  through `ai().get_alife()->objects().object(ID(), true)` → `cast_item_weapon()` and
  assign `m_cur_scope`; no-op without an alife (dormant pure-client MP). This is the
  hop `XrrItemSnapshot::apply_to` already makes for `m_upgrades` and
  `xrr_apply_item_refresh` for `m_addon_flags`; `WeaponMagazined.cpp` gains the three
  alife includes `sync/xrr_item_snapshot.cpp:12–14` uses.
- Call it at the three places the index changes: the scope branch of
  `CWeaponMagazined::Attach` (`:1436–1450`, after the index is found), in
  `DetachScope` (`:1504/1511`), and after the roll in `net_Spawn` (below). The `E` in
  `net_Spawn` is the client's throwaway spawn-packet copy
  (`Level_network_spawn.cpp:26`), so the write-back must go through the helper, not
  `E`.
- `net_Spawn` (`:1007`), inside the existing branch, replacing the roll:
  ```cpp
  m_cur_scope = (E->m_cur_scope > 0 && E->m_cur_scope < m_scopes.size())
      ? E->m_cur_scope : ::Random.randI(1, m_scopes.size());
  sync_cur_scope_to_server();
  ```
  The branch condition (`m_cur_scope == 0` after the blob) is unchanged, so a
  blob-restored weapon behaves exactly as today; a CSE-restored one gets the same
  `LoadScopeKoeffs` + `m_scopeItem` treatment the roll gets. The bounds check covers a
  save whose scope pack shrank. Reading from `E` is right: the copy was built from the
  server's `Spawn_Write`, version 129, index included.

No `xrr_engine_bridge.h` gate: the read is inert whenever the CSE index is 0, and the
writes are the single-player fix D1 asks for. `m_cur_scope` has exactly four writers
in the tree (`:1435/:1438/:1504/:1511`) plus the unregistered accessor, so three seams
cover it; if `Weapon_SetCurrentScope` is ever `.def`-registered it calls the helper too.

### 4.2 xrRazom: `scope_index` beside `addon_state`

- `XrrItemSnapshot`: `u8 scope_index{0}`; wire `w_u8(scope_index)` right after
  `addon_state` (update the layout comment in the header). `from_item` reads
  `wpn->m_cur_scope` (public member); the CSE-side capture in
  `xrr_world_items.cpp:655` reads `wpn->m_cur_scope`.
- CSE bakes, next to every `m_addon_flags.assign(snap.addon_state)`:
  `xrr_pending_restore.cpp:100`, `xrr_container_sync.cpp:634`, `xrr_possession.cpp:62`,
  `xrr_world_items.cpp:1597` → `wpn_se->m_cur_scope = snap.scope_index;`.
- Live apply, `XrrItemSnapshot::apply_to` (`:214`): widen the existing guard to
  `addon_state != … || wpn->m_cur_scope != scope_index`; inside, set `m_cur_scope`
  before `SetAddonsState` + `InitAddons` (`GetScopeName()` indexes by it), and for a
  `CWeaponMagazined` call `LoadScopeKoeffs()` and `xr_delete(m_scopeItem)` so
  `on_a_hud_attach` (`WeaponMagazined.cpp:675`) rebuilds it lazily — the blob path's own
  mechanism. This is the only path where a live copy changes index: the host's avatar
  copy when the peer re-scopes, and a peer's copy of a container-held weapon the host
  re-scopes. Neither is ever in hands at that moment.
- `PeerInventoryItem`: `u8 scope_index{0}`; `xrr_peer_item_from_snapshot`,
  `defer_bundle_props`, and the three hand-written codecs (`xrr_rpc_join.cpp:504`,
  `xrr_net_send_level.cpp:144`, `xrr_rpc_player_sync.cpp:701`) each gain the byte after
  `addon_state`.
- `INV_F_ADDON_STATE`: payload `u8 addon_state, u8 scope_index`. Three codec functions
  (`xrr_possession.cpp:1640/1657/1687`), the peer writer
  (`send_inv_item_mutate_addon_state`, `xrr_item_intent_send.cpp:141`, which needs the
  index from the weapon — extend `xrr_on_weapon_addon_attached/detached` to pass
  `m_cur_scope`, or read it from the object by id at the writer), and the PeerDb merge
  (`xrr_peer_db.cpp:242`). Update the bit's comment in `xrr_net_rpc.h:222`.
- PeerDb sidecar: v13. Write the byte after `addon_state` in the item record; read it
  under `if (version >= 13)`; `XRR_PEERS_VERSION_MIN` stays 9. Add the v13 line to the
  version history comment (`:279`).
- `XRR_PROTOCOL_VERSION` 91 → 92 ("92: scope_index beside addon_state; CSE weapon
  STATE +1").

### 4.3 Truth flow, end to end

- Peer attaches an optic → `Attach` sets `m_cur_scope` (and the peer's CSE via the seam)
  → `xrr_on_weapon_addon_attached` → `MUTATE(ADDON_STATE: bits, index)` → host PeerDb +
  `xrr_apply_item_refresh`, which bakes the avatar copy's CSE and live-applies the copy.
- Host saves → sidecar v13 carries it; the avatar copy's CSE carries it in the alife
  save.
- Peer rejoins → `bake_bundle_entry` bakes the CSE → host spawn reads it → snapshot
  from the live copy → peer bakes its CSE → peer `net_Spawn` reads it. No roll anywhere.
- Peer drops the weapon → destroy-and-respawn under host authority from the host's
  live copy → `WORLD_ITEMS` snapshot → same index on every machine.
- Weapon goes offline on the host (dropped, stashed, NPC-held) and returns → the CSE
  kept it (D1). Without D1 it rolls once on the host and every peer copies that roll —
  agreement without correctness.

The `randI` fallback survives for weapons that never had a truth: all.spawn and
pre-129-save weapons with the scope bit, and script-spawned loadouts
(`xrs_rnd_npc_loadout`) that set the bit without an index. Each rolls once, then sticks.

## 5. Changes

Engine (6 files): `xrServer_Objects_ALife_Items.{h,cpp}`, `xrServer_Objects.h`
(`SPAWN_VERSION`), `Weapon.{h,cpp}` (helper, `net_Spawn`), `WeaponMagazined.cpp`
(`Attach`, `DetachScope`, includes). xrRazom (11 files): the site list in §2, plus
`xrr_net_handshake.cpp`. No Lua, no new message, no `xrr_engine_bridge.h` entry, no
`UPDATE` / `net_Export` change.

Vanilla-behaviour delta, stated for sign-off:

| Path | Today | After |
| --- | --- | --- |
| SP: modular weapon goes offline and returns | optic re-rolled | optic kept |
| SP: save format | — | +1 byte per weapon in STATE |
| SP: load a pre-change save | — | loads (STATE gated on `m_wVersion`) |
| SP: load a post-change save in an older exe | — | loads by reading of `get_object` (standalone length-prefixed packets); **unverified** |
| SP: attach / detach / spawn roll | client only | also writes the weapon's own CSE |
| SP: blob-restored carried weapon | unchanged | unchanged (branch condition untouched) |

## 6. Peer-side engine detach of a container-held weapon (separate commit)

**Mechanism.** `mas_scope_detach.move` fires on `ActorMenu_on_item_after_move` when a
modular weapon leaves the actor bag in loot mode (`bag_from == 1`, the same test
`callbacks_gameobject.script:621` uses for "put in box"). The peer has already moved the
object locally and sent `PUT` (`xrr_notify_container_move`), so the weapon is box-held
when MAS calls `obj:weapon_addon_detach(GetScopeName(), true)`: the local bit clears
(the `xrr_on_weapon_addon_detached` report is dropped by the actor-owned gate, so the
host keeps its bit) and `CInventoryItemObject::Detach` spawns the optic into the box on
the peer — a peer-created entity the host never hears of. With §4 the *section* is now
right on both sides, so the residual hazard is exactly one thing: a peer mutating a
weapon it no longer owns, plus a local spawn. `drag_drop` (`mas_scope_detach.script:33`)
is the same exposure only if the target weapon lies in the container list; in the
actor's own bag it is the covered in-place class.

**Classification: general gap.** xrRazom already routes this verb —
`utils_item.detach_addon` is wrapped on the peer (`xrr_patch_client.script:435`) to send
`DETACH_ADDON` (`xrr_send_container_detach_addon`, `xrr_container_sync.cpp:1397`), and
the host executes it with its own `utils_item.detach_addon`
(`xrr_net_server.script:412`). MAS bypasses the wrap by calling the engine method the
wrap eventually calls. Every direct caller of `weapon_addon_detach` on a non-actor
weapon has the same hole; the modded-exes' own `item_weapon.script:217` calls the engine
method directly too (whether it can reach a container-held weapon is its own question).

**Fix.** Route at the seam every caller passes through:
`CScriptGameObject::Weapon_AddonDetach` (`script_game_object_inventory_owner.cpp:2227`)
gains one guarded line before `CanDetach`:

```cpp
if (xrr_route_container_addon_detach(weapon, item_section)) return;   // xrRazom
```

Bridge function, defined in `sync/xrr_container_sync.cpp`: returns false unless a
session is active, this machine is the peer, and the weapon's `H_Parent()` is a box or
corpse (the `classify_container` test the sender already runs). Otherwise it derives the
type code from the section (in `m_scopes` → 0, `m_sSilencerName` → 1,
`m_sGrenadeLauncherName` → 2), calls `xrr_send_container_detach_addon`, and returns
true. Reliable-stream ordering puts the `DETACH_ADDON` behind the `PUT` it follows, and
shared ids mean the host finds the weapon by the same id. The host resolves the optic
from *its* copy, so the spawned section is the truth even without §4.

The Lua wrap stays: it also owns the section-swap class
(`item_weapon.detach_scope` → `alife_clone_weapon`), which never reaches the engine
method. Two layers, one verb, no overlap — the wrap returns before the engine is called.

~25 lines of C++, one bridge declaration, no Lua, no wire change. Fallback if the seam
route is refused: `xrr_patch_mas.script` (own `on_game_start`, peer role only) that
makes MAS's body inert — `move` calls `detach(obj)` by bare name, so replacing
`mas_scope_detach.detach` with `function() return true end` short-circuits it without
touching the callback registry (the `gotcha-registered-callbacks-hold-function-value`
pattern). That loses MAS's auto-strip on peers; the seam route keeps it.

## 7. Decisions needed

- **D1 — persist on the CSE (STATE + seam writes), changing SP behaviour.**
  Recommended yes: it is the root cause the issue names as "layer 2", the CSE field is
  needed for layer 1 anyway, the persistence is one version-gated line, and the only
  SP-visible change is an upstream defect closing. Two alternatives, both rejected:
  - *Runtime-only CSE field* (no STATE line, no seam writes, no `SPAWN_VERSION` bump):
    peers agree with the host, but every offline round-trip still rolls, in co-op and
    SP alike.
  - *Freshness through `UPDATE_Write/Read` + `net_Export/Import`, the way
    `m_addon_flags` travels*: the vanilla mechanism, but it needs a `m_wVersion > 128`
    gate in `UPDATE_Read` **and** a normalisation `m_wVersion = SPAWN_VERSION` in
    `CALifeObjectRegistry::get_object` after the two reads, because objects loaded from
    a pre-129 save would otherwise mismatch their own live updates and fatal in
    `Process_update`. Every other live CSE already carries `SPAWN_VERSION`
    (`alife_simulator_base.cpp:203–210` copies through `Spawn_Write`), and every other
    `m_wVersion` consumer is read-time only (`alife_human_brain.cpp:84–110`), so the
    normalisation is sound — but it is six packet edits plus a loader line to explain,
    against three helper calls. Take it if a second CSE field ever needs per-tick
    freshness; not for this one.
- **D2 — hazard 2 as a seam route (general) vs a MAS-only inert patch.** Recommended
  seam route (§6).
- **D3 — order of landing.** §4 first (protocol bump, needs the tester build), §6 second
  (no wire change, can ship with anything).

## 8. Gates (host + 1 peer, plain Anomaly + MAS with packs 3 and 4 installed)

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
  appears in the box on both machines, once; the rifle is bare on both.
- **G9 regression:** non-modular scope/silencer/GL attach and detach on host and peer,
  in the bag and in a box, behave as before.

## 9. References

- Issue #53; `60d90fbe3` (GL byte, the carrier-site template); `2d12f2d6d` (#42, why
  `m_data` is not the class).
- Engine: `Weapon.cpp:1007`, `:1067–1130`, `:1143/1154`; `WeaponMagazined.cpp:675`,
  `:1435–1511`, `:1677`; `xrServer_Objects_ALife_Items.cpp:265`, `:493–590`, `:686`,
  `:773`, `:817`; `xrServer_Objects.h:166`; `alife_object_registry.cpp:100–134`;
  `alife_simulator_base.cpp:196–210`; `alife_switch_manager.cpp:200`;
  `Level_network.cpp:229–240`; `Level_network_spawn.cpp:26`;
  `xrServer_process_update.cpp`; `script_game_object_inventory_owner.cpp:2227–2266`.
- xrRazom: the §2 site list; `xrr_container_sync.cpp:1397`;
  `xrr_patch_client.script:435`; `xrr_net_server.script:412`; `xrr_world_seed.cpp:103`.
- MAS 14: `mas_scope_detach.script:12–61`, `mod_system_mas_base.ltx:37–56`,
  `mod_system_mas_scopes_{vanilla,extra}.ltx` (`>scopes` appends).
