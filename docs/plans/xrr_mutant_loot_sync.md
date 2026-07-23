# Mutant-parts looting sync (butchering) — plan

Status: IMPLEMENTED 2026-07-23 (uncommitted) — MUTANT_LOOT 0x9F, proto 57;
netproto-reviewer passed clean. Build + in-game test pending. Lock timeout was
dropped in favor of disconnect-release only (a connected peer standing in the
loot UI is the same as vanilla's player-in-UI lock); LOOTED_EDGE broadcasts
both edges (true = looted, false = lock released with loot left, clearing a
transient deny on peers). Deferred cosmetic gap: the mutant guide-article
unlock doesn't fire for peers (host rolls with the corpse as npc precisely so
the host isn't credited either).

Open-edge symmetry (post-test fix #3, uncommitted): the host's own open-lock
(use-callback sets looted=true at F-press) was never broadcast, so peers were
only gated lazily via a denied REQUEST — and EA's anim-end direct start
bypasses the use-callback gate entirely. Now: a host-side ui_mutant_loot.start
wrap broadcasts LOOTED_EDGE(true) at open (and SetMutantState broadcasts the
final state at close, as before); peers mirror every edge into BOTH gates —
the se flag (use-callback) and the pstor "looted" var (FillList's own check,
which EA's bypass still honors). The peer's EA re-entry branch re-asserts the
gate and never rolls locally (empty list if a verdict raced); crow/unmapped
EA sessions are tracked (_mutant_ea_local) and stay pure vanilla. The host's
REQUEST grant also sets its own pstor mirror, closing the reverse hole (host
EA direct-start opening a peer-held table). Residual: host save taken while a
peer held a loot lock persists looted=true for that corpse (one corpse
unlootable after loading that save); EA with take_item_anim=off never opens
any loot UI (vanilla-EA behavior) and can leave the host-side lock held until
the peer disconnects.

FDDA enhanced_animations composition (post-test fix, uncommitted): EA also
wraps `ui_mutant_loot.start` — swallows the callback's call, plays the skinning
anim, then re-enters start with `ea_flag` set and indexes `ui_mutant_loot.GUI`
right after, so a deferred open nil-crashed there. The peer wrap now passes
EA's re-entry through synchronously (cache landed during the anim; missing
cache degrades to a local roll reconciled by CLOSE) and, on the initial call in
EA mode, only caches on STATE instead of opening mid-anim. Denied verdicts
cache an empty table so any later open path shows "useless" instead of rolling.

## How vanilla works (verified)

Mutant corpse loot is **entirely virtual** — no items ever exist inside the corpse,
neither at death nor later. Everything lives in `ui_mutant_loot.script` (base game,
no overlay overrides it in any layer):

- **Interaction gate**: `bind_monster.script:58-85` arms the use-callback only while
  a knife is equipped (condition check). Use fires `monster_on_actor_use_callback`
  (`ui_mutant_loot.script:195-220`).
- **Open = lock**: the callback checks `se_load_var(id, name, "looted")` and bails if
  set; otherwise it **immediately sets `looted=true`** (`:207`) so NPCs don't loot the
  corpse the player has open, checks body decay (`st.death_time` vs
  `MutantLootDecayTime`), then opens `UIMutantLoot`.
- **Lazy roll**: `FillList()` (`:463-492`) loads the cached table
  `load_var(obj,"loot")`; if nil it rolls `loot_mutant(section, clsid, tbl, nil,
  dont_create=true, obj)` (`:95-168`, per-entry `math.random() <= chance` from
  `mutant_loot.ltx`) and caches via `save_var(obj,"loot",tbl)`. **The roll happens per
  client, on first open, with unsynced RNG.**
- **Loot click**: `Loot()` (`:372-461`) per item: `item_knife.degradate()`,
  `alife_create_item(sec, db.actor, item_prop_table)` (spawns **directly into the
  looter's inventory**, condition randomized), optional Hunter's-Toolkit bonus roll,
  decrements `self.loot`, writes the remainder back with `save_var(obj,"loot")`.
- **Close = unlock/finalize**: `SetMutantState()` (`:494-515`) sets `looted=false` +
  `xr_corpse_detection.set_valuable_loot(true)` if loot remains, else `looted=true`
  + valuable-loot false.
- **NPC path**: `xr_corpse_detection.script` GOAP (`get_all_from_corpse`) calls
  `loot_mutant(..., npc, nil, corpse)` with `dont_create` falsy → items spawn straight
  into the **NPC's** inventory, then `se_save_var(..., "looted", "true")`. This is why
  NPC-looted corpses look empty — corpses are *always* empty; only the flag matters.
- **State storage**: `looted` = `se_save_var` (persistent per-object alife storage,
  in the save). Loot-remainder table = `save_var` → `db.storage[id].pstor` (local,
  online-object). `death_time` = binder storage field. Crows are a special case
  (non-persistent `save_var`, `bind_crow.script`) — crows are not mirrored to peers,
  out of scope.

## The co-op gap (verified)

1. **Nothing syncs any of it.** `looted` and the rolled table are per-client local.
   Host and peer each roll independently → different items, double loot; a rejoining
   peer starts with fresh local state → loots again.
2. **Container sync can't carry it and shouldn't.** Monsters are not
   `CInventoryOwner` — `xrr_reconcile_container` explicitly bails
   (`xrr_container_sync.cpp:653-657`), the corpse-search UI never opens for monsters
   (`Actor.cpp:2026`), and join loot-state kinds are box=0 / stalker-corpse=1 only
   (`xrr_net_client.script:917-921`). Correct: the loot is virtual, so there is no
   inventory to reconcile.
3. **Peer looting works locally today** (user-confirmed, code-confirmed): the
   client create-gate exempts actor-parented spawns at the binding
   (`alife_simulator_script.cpp:641-649`, `id_parent == 0`), so `Loot()`'s
   `alife_create_item(sec, db.actor, …)` spawns fine on the peer, and the item
   reaches the host avatar via the existing delta-inventory sync like a pickup.
   The gap is purely the unsynced roll + `looted` state — no spawn plumbing needed.
4. What already works in our favor: peer-side NPC corpse-search AI is stubbed
   (`xrr_patch_client.script:406`), so NPC mutant-looting only ever runs on the host;
   `death_manager`-class generators are all NOP'd on peers, so there's no stalker-style
   divergence to unwind.

## Design: host-authoritative table + vanilla open-lock, request/writeback

Vanilla already has the right concurrency shape (lock at open, write back remainder
at close). We extend that lock across the wire instead of inventing a new model.
Same pattern as the existing `NPC_LOCK` talk-lock. Host is the single source of
truth for each mutant corpse's `looted` flag and rolled loot table; the roll happens
**once, on the host**, with the host's RNG.

### Wire

One new `XrrMsgType` — `MUTANT_LOOT` (append at end of its section; next free slot
per `xrr_net_rpc.h`, currently 0x9F) — with a leading sub-action byte, per the
established sub-action convention. Bump `XRR_PROTOCOL_VERSION` (canonical value in
`xrr_net_handshake.cpp` — read it there at implementation time).

| sub | dir | payload |
|---|---|---|
| 0 REQUEST | peer→host | `u16 host_id` |
| 1 STATE | host→peer | `u16 host_id`, `u8 verdict` (0=ok+table, 1=looted/denied, 2=decayed, 3=in-use), loot table when ok |
| 2 CLOSE | peer→host | `u16 host_id`, `u8 is_more_loot`, remaining loot table |
| 3 LOOTED_EDGE | host→all peers | `u16 host_id`, `u8 looted` — flag edge broadcast (host player or NPC finished a corpse) so peer tooltips/prompt stop offering it |

Loot table encoding: reuse the generic pstor serializer
(`xrr_pstor_serialize.*`) to ship the `{ [sec] = {count=n} }` table verbatim — it
already handles nested string/number tables; no bespoke format.

### Flow

1. **Peer presses Use** on a dead mutant mirror: peer-side patch of
   `ui_mutant_loot.monster_on_actor_use_callback` — resolve
   `host_id = XrrMirrors():host_id_including_dead(local_id)`-equivalent, send
   REQUEST, do **not** open the UI yet. Local knife gating (bind_monster) stays
   untouched — knife/condition are the peer's own.
2. **Host handles REQUEST** (Lua, `xrr_net_server.script`), replicating the vanilla
   open sequence against host state: if `se_load_var(looted)` → STATE(denied); if
   decayed by host `death_time` → STATE(decayed); else set `looted=true` (the vanilla
   lock, blocks host player + host NPCs too), record lock owner client_id, roll via
   `ui_mutant_loot.loot_mutant(dont_create=true)` into `save_var(obj,"loot")` if not
   already cached, reply STATE(ok + table).
3. **Peer receives STATE(ok)**: writes the table into its local
   `save_var(mirror_obj,"loot")`, opens the vanilla UI. `FillList` finds the cache →
   never rolls locally. Denied/decayed → set local `looted` / show the vanilla
   "st_body_useless" / decay message.
4. **Peer loots**: vanilla `Loot()` runs locally, completely unmodified — knife
   degrade, huntkit bonus, effects, statistics, and the actor-parented item spawn
   (exempt from the create-gate) are all correctly the peer's own. Items land in
   the peer actor's inventory → existing delta-inventory sync carries them to the
   host automatically.
5. **Peer closes** (`SetMutantState` patch on peer): send CLOSE with the remaining
   table. Host writes it into its own `save_var(obj,"loot")`, runs vanilla
   `SetMutantState` semantics (`looted` flag + `set_valuable_loot`), clears the lock,
   and emits LOOTED_EDGE if terminal.
6. **Host player / host NPC looting**: pure vanilla, zero changes to behavior. Two
   tiny host-side hooks only to *broadcast* the terminal edge: wrap
   `UIMutantLoot:SetMutantState` and the mutant branch of
   `xr_corpse_detection.get_all_from_corpse` to send LOOTED_EDGE. Peers apply it as
   local `se_save_var(looted)` so their Use prompt stops early instead of a
   request/deny round-trip.

### Lock robustness

- Host auto-releases a peer-held lock on that peer's disconnect (host already tracks
  per-client teardown) and via a generous timeout (e.g. 120 s) as a belt-and-braces
  guard — vanilla's own `SetMutantState(false)` path is the release, this only covers
  a peer that vanished mid-UI. On release with no CLOSE received: restore
  `looted=false`, keep the cached table (nothing was claimed authoritatively — any
  items the dead peer spawned before vanishing are that peer's inventory problem,
  same class as any disconnect-while-holding-items case).
- Simultaneous open: second opener gets STATE(in-use) → vanilla-style "someone is
  looting" no-op. Same semantics vanilla gives NPCs vs the player.

### Join / rejoin

- No table snapshot needed at join: REQUEST always consults the host, so a rejoining
  peer can never re-roll or re-loot. This closes the reported "rejoined peers get
  fresh loot" gap by construction.
- Optional polish (recommended, cheap): extend the `JOIN_ENTITIES_BULK` se_save_var
  scan (`xrr_join_sync.cpp:263-314`, currently `_loot_dropped`/`_death_dropped`) with
  kind=2 for mutant `_looted` keys so peer prompts are correct immediately after
  join instead of after the first denied request.

### What this deliberately does NOT do

- No pre-rolling at death, no items in corpses, no container-sync involvement, no
  per-claim host validation of each Loot click — the open-lock makes the table
  exclusively owned for the duration of the UI, so claim validation is redundant.
- No sync of the knife requirement, knife degradation, huntkit bonus, effects,
  statistics, or guide-article unlock — all looter-local in vanilla, stays local.
- Crows: not mirrored on peers; out of scope.

## Implementation checklist (when approved)

1. `xrr_net_rpc.h` — `MUTANT_LOOT` enum entry (next free slot, end of matching
   section).
2. `xrr_net_manager_send.cpp` — writer with sub-action byte; pstor-blob table
   payload.
3. `xrr_net_rpc.cpp` — `dispatch_one` case → route to Lua with table decoded.
4. `xrr_net_handshake.cpp` — proto bump.
5. `xrr_net_server.script` — REQUEST/CLOSE handlers + lock registry (owner client_id,
   timeout tick, disconnect release) + host-side LOOTED_EDGE hooks.
6. `xrr_net_client.script` + `xrr_patch_client.script` — peer patches:
   `monster_on_actor_use_callback` (request instead of open), STATE handler (cache +
   open UI), `SetMutantState` (send CLOSE), LOOTED_EDGE handler. `Loot()` itself
   stays untouched (actor-parented spawns are create-gate-exempt).
7. MEMORY.md slot/proto update after user test.

## Verify at implementation time

- Monster binder pstor persistence: confirm `db.storage[id].pstor` ("loot" cache)
  survives host save/load via the binder save path, so a half-looted corpse stays
  half-looted across host reload (the `looted` se_save_var definitely does).
- Mirror-side `death_time`: peer mirrors get `Die()` at join for pre-dead monsters —
  decay verdict comes from the host in STATE, so peer-local decay skew is cosmetic
  only; confirm no peer-side early-outs block the REQUEST before it's sent.

## Resolved questions (2026-07-23)

1. Partial-loot visibility: lazy (other player sees leftovers on next open) —
   ACCEPTED by user; will be checked in-game for feel.
2. Peer loot click: WORKS today (user-confirmed) — the create-gate exempts
   actor-parented spawns, so no spawn plumbing is part of this feature.
