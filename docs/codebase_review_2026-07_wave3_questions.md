# Wave 3 (Stage 5) — open questions & decision log

Status legend: **BLOCKING** = implementation waiting on your answer.
**REVIEW** = implemented on my own judgment; veto/adjust if wrong.

---

## Q1 [REVIEW] 5.1 — object_factory_register.cpp: NEITHER forward-decl NOR bridge helper works cleanly — kept the include as a marked deliberate exception

**Context.** `xrServerEntities/object_factory_register.cpp:32` includes
`xrRazom/player/xrr_proxy_stalker.h` for the single
`ADD(CProxyStalker, CSE_ALifeHumanStalker, CLSID_AI_PROXY_STALKER, "proxy_stalker")` line (:260).

**Why both suggested fixes fail:**
- **Forward-decl — does not compile.** `ADD(a,b,c,d)` expands to `add<a,b>(c,d)`
  (line 193), a template that instantiates the client-class creation function —
  the complete `CProxyStalker` type is required at the ADD line, exactly like
  every sibling monster include in the same `#ifndef NO_XR_GAME` block.
- **Bridge registration helper — adds conditional complexity + link risk.** The
  ADD line at :260 compiles in BOTH factory branches: client build
  (`add<a,b>`) and server-entities-only build (`#else` → `add<b>` — no client
  type needed, and the include is already inside the client-only `#ifndef`).
  Replacing the line with a bridge call would need a *new* `#ifndef NO_XR_GAME`
  split around it (helper for the client branch, plain `add<CSE_ALifeHumanStalker>`
  for the server branch) — more engine-file conditionals than the one include,
  plus a link dependency on xrRazom code from whatever project builds the
  NO_XR_GAME branch.

**Implemented:** kept include + ADD line, both marked `// xrRazom`, include
comment states the justification. This file is a class-registration TU whose
whole job is including every registered class's header — the "bridge-only"
rule targets behavioural engine files, which this is not.

**DECISION (user, 2026-07-02): accept exception.** Include + ADD line stay,
marked `// xrRazom`.

---

## Q2 [REVIEW] 5.3e — stalker_animation_manager.h keeps `xrr_device_torso.h` (value member) as a marked deliberate exception

**Context.** `stalker_animation_manager.h:15` embeds `XrrDeviceTorso m_device_torso;`
by value → the complete type is needed in this widely-included header.

**Options considered:**
- **Move the struct into xrr_engine_bridge.h** — XrrDeviceTorso needs
  `ai_monster_space.h` (MonsterSpace enums); the bridge header currently
  includes NOTHING and is included from xrEngine too. Adding an xrGame include
  to the bridge would poison its include-order-independence.
- **Pimpl / pointer member** — heap allocation + lifetime management on a
  per-stalker hot struct; invasive, not behaviour-neutral by construction.
- **Keep as exception (implemented)** — xrr_device_torso.h is self-contained
  (one plain struct, includes only ai_monster_space.h, zero xrRazom internals,
  no steam). Marked `// xrRazom: deliberate non-bridge include`.

**DECISION (user, 2026-07-02): accept exception.**

---

## Q3 [REVIEW] 5.3f — xrEngine/device.cpp + x_ray.cpp keep `xrr_steam.h` / `xrr_net_init.h` (decl-only boot headers)

**Context.** J-MED flags the xrEngine→xrGame tree reach-in. Both headers are
**decl-only** (4 + 2 free-function declarations, zero includes beyond the
pragma, no steam SDK leakage) — the only "violation" is the file path.

**Real fix = project surgery:** relocating the boot seam to a neutral include
dir (or making the bridge header xrEngine-visible) moves files / touches
vcxproj — out of scope for a behaviour-neutral wave per your instruction
("propose, don't force"). Also note these are *boot* functions (SteamAPI init,
GNS poll thread) that conceptually precede the gameplay bridge.

**Implemented:** kept both includes, marked as deliberate exceptions.

**DECISION (user, 2026-07-02): leave PERMANENTLY.** The boot seam is a
documented permanent exception; the relocation proposal is dropped — do not
re-flag these two files in future reviews.

---

## Q4 [REVIEW] 5.4 — fifth solo uid-map sender found and gated: `xrr_broadcast_monster_ability_effect`

The J-MED list named four is_host()-only senders. While verifying poltergeist
call sites (5.5) I found the same defect class in
`xrr_broadcast_monster_ability_effect` (`net/xrr_rpc_monster_ability.cpp`):
gate was `!mgr` only, and `poltergeist_flame_thrower.cpp:111` calls it
ungated → every solo poltergeist flame/death minted a uid-map entry
(`xrr_uid_for_host_id` inserts on first use). Added the same
`is_host() && is_session_active()` gate as the other four.
(The sibling `xrr_send_monster_ability_effect` was already safe in solo — its
`player_dummy_peer_netid == 0` bail precedes the uid mint.)

**DECISION:** _pending_ (accept = nothing to do)

---

## Q5 [REVIEW] 5.3c — two equivalence notes on the monster-group migration

1. **burer.cpp:363-373 (gravi hit):** replaced `mgr->is_player_dummy(eo->ID())`
   (host-id-space lookup) with bridge `xrr_is_player_dummy(eo->ID())`
   (local-id-space). On the host these are the same table (proxy host_id ==
   local id) — and this code runs host-side only (gravi ability state machine
   is AI-gated off on mirrors). The file's own sibling sites (:452, :472)
   already used the bridge predicate for the same enemy object, so this also
   removes an inconsistency.
2. **controller_psy_hit.cpp tube scan:** the old loop iterated
   `peers() → player_dummy_host_id(netid)`; the new one iterates
   `xrr_player_dummy_ids()` (the dummy registry directly). Same *set* (a peer
   without a registered dummy contributed nothing before — `hid == 0` skip);
   iteration *order* may differ, so with 2+ eligible visible proxies the
   controller could pick a different one. Selection among eligible targets was
   arbitrary registry order before too; I judged this within "logically
   identical". The `is_host()` gate is preserved via `xrr_is_host()` (solo:
   registry empty → loop no-op, same as before).

**DECISION:** _pending_

---

## Q6 [REVIEW] 5.3e — GAME_NEWS deferred-broadcast machinery moved out of the engine file

`script_game_object_inventory_owner.cpp` *defined* an xrRazom subsystem inline
(pending-news queue: `xrr_set_news_sound`, `xrr_tick_pending_news`,
`xrr_receive_game_news`, and the gated queue-push inside `_give_news`). Moved
the whole block verbatim into `net/xrr_rpc_world.cpp` (which already owns the
GAME_NEWS receive dispatch and forward-declared `xrr_receive_game_news`);
the engine file keeps one self-gating bridge call `xrr_queue_game_news(...)`.
No new .cpp file → no vcxproj change. Behaviour identical (same statics, same
flush point `XrrNetManager::update` → `xrr_tick_pending_news`).

**DECISION:** _pending_

---

## Q7 [REVIEW] Wire-enum homes: `MonsterAbility` + `MonsterEffectType` moved into xrr_engine_bridge.h

Engine files (burer / controller_psy_hit / bloodsucker inline / poltergeist* /
pseudo_gigant) write `MA_*` into `CBaseMonster::xrr_ability` and pass `ME_*`
to the ability-effect senders — the enums are part of the engine↔xrRazom
contract, so they now live in the bridge (single definition; internals get
them via their existing bridge includes; `xrr_rpc_monster_ability.h` includes
the bridge for its remaining internal decls). `xrr_ai_flags.h` keeps the
internal-only `AiFlagBit`/`FLAG_MONSTER_*` wire bits with a pointer comment.

**DECISION:** _pending_

---

## Post-test fixup round (user-reported bugs, 2026-07-02 in-game session)

Not Wave-3 regressions — both pre-existing, surfaced by the Wave-3 test matrix.

1. **Trader stock shows the trader's equipped weapon on peer (host doesn't).**
   Root cause: the trade UI (ui_inventory.script `ParseInventory(npc)` →
   `iterate_ruck`) lists exactly the trader's RUCK, but `xrr_send_trader_stock`
   serialized `m_all` (ruck + belt + slots); the peer-side reconcile spawns
   every received item as a plain child of the mirror (lands in ruck), so the
   host's slotted personal weapon materialized as tradeable ruck stock.
   Fix (`sync/xrr_trade_sync.cpp`, no wire change): sender iterates `m_ruck`;
   `reconcile_trader_inventory` scans `m_ruck` symmetrically and no longer
   destroys the mirror's active weapon (the old destroy existed only to dodge a
   section collision that ruck-only scoping removes; the mirror's held weapon
   belongs to the mirror-weapon stream, not trade sync). The slot-DropItem
   teardown in the destroy path is kept as defensive.

2. **PeerDb sidecar lost after load-back → joiner mis-routed to faction screen.**
   Repro: load save A (sidecar) → in-game load save B (no sidecar; peer
   correctly SESSION_RESET, PeerDb cleared) → in-game load save A again with
   no peer connected → peer joins → faction screen. Root cause:
   `on_host_save_load` early-returned when `m_players.peers().empty()`, so the
   load-back never re-read A's sidecar (host restart worked because
   `start_host` reloads when PeerDb is empty).
   Fix (`net/xrr_net_level_change.cpp`): peerless-host save-loads now run
   `reset_level_state()` + `m_peer_db.clear()/load(save_name)` before
   returning — PeerDb and the per-level registries (destroyed ids etc.) always
   follow the world. Also closes the adjacent hole where a later joiner would
   have received the PREVIOUS world's JOIN_DESTROYED_OBJECTS list.

3. **Solo-session `[xrRazom]` log lines (host log reviewed):** all lines are
   pre-existing Lua-layer boot/patch/bookkeeping (`xrr_core loaded`,
   `Patching …`, `on_game_load(xrr)`, `set_game_loaded`, `end_session` on
   quit-to-menu/exit). None of the Wave-3-gated engine senders leaked (no
   prop/anim/beep/container traffic). No action; quieting the Lua boot noise
   is Stage 8 material if desired.

---

## Notes (no decision needed)

- **5.2 "handled" semantics:** `xrr_send_peer_destroyable_hit` returns true for
  *any* peer-in-session call — including the inner bails (no level / non-actor
  hit source) — because the old inline call-site guards suppressed local damage
  unconditionally in a peer session. Documented at both the bridge decl and the
  implementation.
- **DestroyablePhysicsObject::Hit ordering (settled 0.2):** guard kept AFTER
  eHit callback / AffectHit / HitScale / inherited::Hit, with the documenting
  comment ("peer keeps local physics reaction; host phys sync corrects; do not
  hoist").
- **PHElement::setMass (settled 0.1):** propagation kept; comment rewritten as
  a vanilla-consistency fix (sibling mutators already push to ODE), noting it
  is currently inert and that xrRazom has no setMass callers.
- **EliteDetector.cpp has a second `xrr_reveal_keepalive` call (:266)** beyond
  the one in the B17 list (:63) — both got `// xrRazom` markers.
- **`xrr_intercept_level_change`** preserves the original's quirk of running the
  host branch (`set_host_directed_level_change(false)` + `on_host_level_change`)
  whenever a manager exists — including solo — exactly as before; only the code
  location moved.
- **Include-hygiene proof (2026-07-02, post-sweep):**
  `grep '#include "…xrRazom/…"' src/` → engine files outside
  `src/xrGame/xrRazom/` include ONLY `core/xrr_engine_bridge.h`, except the
  5 marked deliberate-exception lines in 4 files: `object_factory_register.cpp`
  (Q1), `xrEngine/device.cpp` + `xrEngine/x_ray.cpp` (Q3),
  `stalker_animation_manager.h` (Q2). Full listing reproducible with:
  `rg '#\s*include\s+"[^"]*xrRazom/' src --glob '!src/xrGame/xrRazom/**'`.
