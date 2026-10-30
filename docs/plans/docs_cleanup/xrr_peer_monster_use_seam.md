# Ledger: docs/designs/peer-authority/xrr_peer_monster_use_seam.md

Package A, target `docs/guides/peer_world_actions.md` (new short section, e.g. "Using a live
monster (the rat kick)"; or a paragraph next to Use-intent verbs). The guide has nothing on it today.

Paths: `NU` = `src/xrGame/xrRazom/sync/xrr_npc_use.{h,cpp}`; engine files relative to
`src/xrGame/`. Vanilla reference: `D:\Playground\anomaly_unpacked\scripts\bind_monster.script`.

## 1. Verdict

**FOLD → `guides/peer_world_actions.md`** (confirmed). The status line "design only, nothing
implemented" is stale: built in afa9e3fbd ("A peer's F on a live mirrored monster runs that
monster's use callback", 2026-09-13). As built matches the design except the mirror predicate
(MU1) and the binder-skip predicate (MU2). Nothing unbuilt; the eHit gap is an accepted known gap.

## 2. Facts to fold (all **[missing]** from the guide)

### What the feature is (vanilla)
- No engine kick: `generic_object_binder:update` re-registers every tick, for `clsid.tushkano_s` /
  `clsid.rat_s` only, `set_callback(callback.use_object, self.use_kick, self)`; `use_kick` builds a
  `hit()` (power 1, `hit.wound`, bone `bip01_spine`, impulse 1000, `draftsman = who`) and calls
  `obj:hit(h)` (`bind_monster.script` `use_kick`, `update`). Registration is skipped for a dead
  monster (the `not alive()` branch returns first, handling the loot callback).
- No prompt, in vanilla too: `set_tip_text(self.object:set_tip_text(...))` sets then clears the text
  (same line). Do not add one (behaviour change, not sync).
- Engine path: `kUSE` → `CActor::ActorUse` (`ActorInput.cpp`) → `m_pUsableObject->use(this)` →
  `CUsableScriptObject::use` → `eUseObject` callback.

### Why a peer had nothing to run
- A mirror's binder never ticks: `CGameObject::shedule_Update` skips `CScriptBinder::shedule_Update`
  for `xrr_is_remote_authored(this)` (`GameObject.cpp`). `bind_monster` registers the kick only from
  `update`, so a mirror has no use callback. (A mirror stalker does: `xr_motivator` registers at
  `net_spawn`.)

### Peer side
- `CActor::ActorUse` (`ActorInput.cpp`), inside `if (m_pUsableObject && !cast_inventory_item())`:
  `if (!xrr_relay_mirror_npc_use(m_pObjectWeLookingAt)) m_pUsableObject->use(this);` — right after
  `xrr_corpse_drag_release()`. Declared in `core/xrr_engine_bridge.h` ("bool
  xrr_relay_mirror_npc_use(CGameObject* target)").
- `xrr_relay_mirror_npc_use` (`NU`) relays only when **all** hold: manager present, not host, session
  active; `xrr_is_npc_mirror(target)`; `CEntityAlive::g_Alive()`; `target->cast_base_monster()`. Then
  `PEER_NPC_USE` = `u64 my_snetid, u16 target_id`, `send_to_host_reliable`, log
  `[xrRazom][npc_use] relay use of monster %u to host`, and returns true so the local `use()` is
  skipped. Otherwise false and vanilla runs.
- Exclusions and why: dead mirrors fall out on `g_Alive()` and stay with `MUTANT_LOOT`; stalkers fall
  out on `cast_base_monster()` because their use callback *is* registered on the peer, and running
  it host-side would open the **host's** talk/loot UI.
- Scope given up: a mod's scripted `obj:use(actor)` on a peer's mirror is not relayed (it lands on the
  same empty callback the key press used to).

### Wire
- One row `XRR_MSG( PEER_NPC_USE, 0, "PEER_NPC_U" )` in the NPC section after `PEER_NPC_HIT_ECHO`
  (`net/xrr_msg_table.h`); dispatched in `net/xrr_net_rpc.cpp` `dispatch_one`
  (`case XrrMsgType::PEER_NPC_USE: xrr_handle_peer_npc_use(rd)`). No return message.

### Host side
- `xrr_handle_peer_npc_use` (`NU`): host only, level loaded; refuses `target_id == 0` (the host's
  actor); proxy from `mgr->dummies().host_id(sender)` → `Level().Objects.net_Find`; target re-checked
  `cast_base_monster()` + `g_Alive()` on the authoritative copy; then `target->use(proxy)` and nothing
  else. Log `[xrRazom][npc_use] peer %llu uses monster %u via proxy %u`.
- `CGameObject::use`, deliberately not the Lua-bound `CScriptGameObject::Use`: the latter's
  actor-only tail calls `StartCarBody` for a `CInventoryOwner` target, and the proxy is
  `CActor`-derived (comment above the handler in `NU`).
- Whatever callback the host's binder installed runs with the avatar as `who_use`: vanilla
  `use_kick`, or a mod's replacement. The hit is an ordinary host hit (damage, `draftsman` = proxy,
  goodwill, impulse); the flight reaches the peer on `ALIFE_NPC_STATE_BULK`.

## 3. Decisions worth keeping

- **Relay the use, not the hit.** Rejected: register the callback on the mirror and relay the
  resulting hit through `PEER_NPC_HIT` — zero protocol change, but xrRazom would re-implement the
  binder's registration decision (which clsids, which handler) as a second source of truth and
  diverge from any mod that changes `use_kick` or widens it.
- **Not a `WORLD_USE_INTENT` verb.** A Lua verb handler whose only body is `obj:use(who)` is a
  DLL→Lua→DLL round trip; special-casing a C++ verb inside the Lua registry is worse than one row.
- **Not un-gating the mirror binder.** The binder skip stops schemes and the state manager fighting
  the stream; reopening it for a registration side effect is not a trade.
- **Hook at the actor site, not `CUsableScriptObject::use`.** "who_use is the local actor" becomes
  implicit, the base class stays vanilla.

## 4. Known gap (guide "Known gaps")

- **The kicker's mirror raises no `eHit`.** Verified: the only host→peer hit echo is
  `PEER_NPC_HIT_ECHO`, sent solely from `xrr_handle_peer_npc_hit` (`net/xrr_rpc_npc_hit.cpp`,
  `send_rpc_to(sender_netid, PEER_NPC_HIT_ECHO, …)` — the one sender in the tree). A host-applied hit
  whose draftsman is a proxy is not fanned out. So peer-side `monster_on_hit_callback` listeners keyed
  on "the actor hit a monster" stay silent for that peer's own kick. Gameplay (flight, damage,
  goodwill, aggro) is host-authoritative and streams back.

## 5. GAMMA (mod-specific; for `gamma/mods/perk_based_artefacts.md`, package G — or one line here)

- The design's §4 "Mods in the class" describes mod 52's copy. In the `G.A.M.M.A` profile
  `G.A.M.M.A. Artefacts Reinvention` (modlist line 381) outranks `52- Perk-Based Artefacts -
  Demonized` (line 763), and its `perk_based_artefacts.script` wraps both
  `generic_object_binder.use_kick` and `.update` **inside a `--[[ … ]]` block** (the block opens just
  before "Patch for Ball for kicking monsters" and closes before "Patch for First Person Death").
  Ball's kick there is the `on_key_press` (`kUSE`) handler, which on a mirror calls
  `set_health_ex(0.01)` (refused) then `target:hit(h)` (relays) — already recorded in
  `gamma/mods/perk_based_artefacts.md`. So in GAMMA the relay carries only vanilla's rat/tushkano
  kick; the "picks up the mod with no per-mod work" claim and the two `db.actor` degradations apply
  to mod 52 standalone only. The design's own ⚠ box already says this; fold only the corrected
  statement.

## 6. Contradictions (index in `contradictions_A.md`)

- **MU1.** Design §4: relays when `mirrors().is_mirror(target->ID())`. Code: `xrr_is_npc_mirror(target)`
  (class rule: a `CCustomMonster` or `CAI_Crow` in a peer world, `mirror/xrr_mirror_registry.cpp`).
  The mirror set was retired (PR 98). Settled; fold the code.
- **MU2.** Design §2: the binder skip is for `xrr_is_mirror_npc(ID())`. Code:
  `!xrr_is_remote_authored(this)` (`GameObject.cpp`), which is avatar class or a *live* npc mirror
  (`xrr_peer_world_live`). Consequence worth one clause: a dead mirror's binder does tick, which is how
  vanilla's loot callback registers on a corpse. Settled; fold the code.
- **MU3.** Status "design only, nothing implemented". Code: built (afa9e3fbd). Settled.
- **MU4.** Design §4 GAMMA paragraph: mod 52's wrappers are live. Code (mod tree): the winning
  Reinvention copy comments them out. Settled by the mod sources; the design's ⚠ note already agrees.

## 7. Suspected code defects

- **D-MU1 (low).** `xrr_handle_peer_npc_use` trusts the payload's `sender` netid; the dispatch passes
  no connection (`xrr_handle_peer_npc_use(rd)`), so a peer can name another player's proxy as
  `who_use`. Same pattern as `xrr_handle_peer_npc_hit`. Cheap fix: resolve from the connection like
  `handle_use_intent` does. Trust only, no gameplay bug.
- **D-MU2 (low, unverified).** The host does not check that the proxy is alive / not downed before
  `target->use(proxy)`; a downed player's kick would still run. Not observed.

## 8. Wrong code comments

None. (`NU` header, the two inline comments and the `ActorInput.cpp` comment match the code.)

## 9. In-game status claims to confirm

The design's §6 gates were never recorded as run (no memory note, no ledger):
1. Peer kicks a tushkano / rat: flies on both machines, no damage desync?
2. Host kick while the peer watches (regression baseline)?
3. Peer F on a dead mutant mirror: mutant-loot UI as before, no `PEER_NPC_USE` in the log?
4. Peer F on a live mirror stalker: talk unchanged?
5. Peer spamming F: one kick per press?
6. Solo: unchanged?
If none ran, the guide section carries a †.
