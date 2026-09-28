# Live-NPC inventories ride the item-fact channel

Issue #85, PR #86. Branch `feat/live-npc-item-facts`, based on `develop-mt`
`17fa5c1f9`.
Status: **committed as `3cc2f235e` (C1), `0604a19b0` (C2) and `31774e0cd` (a
container refresh fix); verified on vanilla host + 1 peer, GAMMA gates open.**
No baseline run was made on `develop-mt`; older logs stood in for it.

Deviations from the text below:

- `apply_pending_creation` keeps a drop arm for a live parent that is no item
  holder (`non_holder_parent` in the census).
- `xrr_classify_holder` answers `LiveNpc` for an offline `CSE_ALifeTrader`. It
  answered `None`, which dropped a restock's spawns on a peer holding the trader
  offline. Host side, a release under a host-offline static trader now emits a
  REMOVE.
- A requester snapshot entry is dropped when `netid_by_conn` no longer knows its
  connection; `xrr_trade_forget_peer` is gone.
- The peer's `AI_TORCH` arm runs only on a living mirror, caches "no torch, off",
  and re-checks the cached torch (online, parented, lit and attached as stated).
- `move_to_dead` puts the mirror's torch out. No engine path does it, and the
  Lua death callback can be overridden.
- The NPC torch is picked by section `device_torch` on both machines, as
  `sr_light` picks it. Headlamps (`device_torch_dummy`, `device_torch_nv_*`) are
  `CTorch` too and reach live NPCs through trader stock, corpse loot and
  companion inventories.
- `[device_torch]` has `anim_item = true`, so the fact channel's use-animation
  filter dropped its ITEM_SPAWN. The host emit exempts it under a live NPC.
- A deferred trade reply that reaches its deadline unconverged logs the first
  item that disagrees.
- A full-list set for an NPC or trader the peer holds offline is applied to its
  CSE on arrival, as an offline box's already was. Parked until the holder came
  online there, it reconciled against a CSE the facts had since changed: four
  weapons the host bought from Sidorovich were refused and respawned into his
  stock, and a stalker mirror lost a fact-delivered item as surplus. Client-only
  fields (uses, upgrades) are not carried by that path; the next trade or corpse
  open re-applies them. Verified for Sidorovich; no offline-seeded stalker came
  back online in the test run.
- Proto 112 lands in C1, but the torch reaches peers as a fact only from C2 (the
  `anim_item` exemption). A C1 peer under a C2 host mints a second torch at the
  same proto; this matters only when bisecting.

Open, not fixed:

- **Stale weapon binding after an offline seed.** `respawn_cse_items` releases a
  peer-offline mirror's bound weapon without `forget_weapon_item`. If the host list
  no longer holds it, `m_weapons` keeps the freed id until the mirror is back
  online, and a teardown in that window makes `release_weapon` GE_DESTROY whatever
  now wears the id. Fix: forget the binding for each released id absent from the
  host list.
- **Other `anim_item` stock.** The ITEM_SPAWN exemption covers `device_torch`
  only. `guitar_a` and `harmonica_a` sit in `[supplies_generic]`, so their restock
  creations still drop; the on-open stock reply carries them, but between opens
  the peer lacks them.
- **Seed queue vs. same-frame REMOVE.** A full-list set is queued and drained
  after dispatch in the same frame, so a REMOVE in that batch is applied first and
  the older set respawns the item. Predates this change; static traders now take
  seeds and their restocks stream REMOVEs. Narrow: a seed fires only after 600 ms
  of stable count.
- Gate 5 is confounded: `respawn_cse_items` releases and re-adopts the same ids in
  one frame, one ADOPT-OVER-RELEASED line each, for offline traders and mirrors as
  it already did for boxes.

- **Peer-side creation into a host-owned parent.** On a peer the five-argument
  `alife_create(sec, pos, lvid, gvid, id)` is ungated for any parent.
  Streamlined Upgrades' `kit_binder` runs on the peer (item binders are not
  mirror-gated) and mints a kit into a mirror or a host-owned box. General gap,
  its own commit: refuse the `id` branch when the parent is host-owned.
- **Script animation props.** `state_mgr_animation` creates and releases a real
  item per eat / drink cycle. Food and drink sections are not `anim_item`, so
  each cycle is now an ITEM_SPAWN and an ITEM_REMOVE to every peer, beside the
  visual prop channel. Count it in gate 2 before deciding on a filter.
- A corpse already dead when the peer joins can show a floating light if the
  host's torch is lit. Predates this change.

## Problem

A mirror NPC's inventory is only correct at the moment of a snapshot:

- the join sweep (`EmitJoinSync` phase 2, `kind=Npc`, full `m_all`; static traders
  through `XrrJoinSync::traders`, ruck only);
- the deferred runtime-spawn snapshot (`xrr_schedule_npc_snapshot`, settle 600 ms / cap 3 s);
- the on-open trade snapshot (ruck only) and the restock corrective resync.

Between snapshots the host sends only part of what happens to a live NPC's items:

| Event on a live NPC | Sent today? | Gate |
|---|---|---|
| World item picked up (MOVE) | yes | `xrr_on_world_item_taken`, ungated |
| Item arrives from a container / hand-off / trade (MOVE) | yes | the same seam: `Process_event_ownership` runs it for every server-side take, `GE_TRADE_BUY` included |
| Item destroyed / released (REMOVE) | yes, **except during a restock** | `holder_takes_removals` |
| Item created inside it (SPAWN) | **no** | `holder_takes_item_facts` → `apply_pending_creation` "parent is a live NPC (snapshot channel owns it)" |

Creations are the only gap. The one technical reason on record for dropping them is
the `buy_supplies` comment in `script_game_object3.cpp`: a fact stream over a
wholesale replacement reopens ADOPT-OVER-RELEASED. The ordering argument under C1
answers it. Outside a restock nothing is recorded: the drop began in stage 5c as a
forward promise ("Stage 6 folds NPC inventories into CONTAINER_SNAPSHOT"), and
`c8026def0` later relabelled it "decided". The only rationale written down is "reuse
an existing path" (`xrr_live_session_385427c39.md` §3). That predates shared ids.

The gap produces three workarounds:

1. **The mirror torch registry.** `sr_light` creates `device_torch` inside NPCs at
   night. The creation is dropped, so the peer mints its own torch through
   `MirrorRegistry::ensure_torch` (`spawn_item` + `Process_spawn`, a peer-local id)
   on every `AI_TORCH` on-edge, and releases it on the off-edge. That is two
   identities for one engine object, plus guards in `alife_release`,
   `enable_attachable_item`, possession and container_intent to protect the mint.
2. **The restock machinery.** Removals without creations would empty a trader on
   every peer. So restocks mute both halves (`xrr_host_restock_pending` at three
   sites), defer CONTAINER_OPEN replies, and send an 800 ms corrective snapshot to a
   recipient list (`s_pending_restocks`, `s_stock_recipients`,
   `s_deferred_stock_requests`, `xrr_tick_restock_diffs`).
3. **Stale comments.** `xrr_mirror_apply.cpp:712` says "the inventory snapshot
   excludes device_torch". The `kind=Npc` sender sends all of `m_all`, torch
   included (`xrr_container_sync.cpp:966`). **Suspected duplicate:** a mirror that
   came online lit gets the host torch from the snapshot *and* a minted one from
   `AI_TORCH`. The reconcile releases only ruck ids, and the minted torch is slotted,
   so both survive. Verify in the baseline run below.

## Target model

A live NPC's inventory is driven by facts, like a player's or a container's.
Snapshots only seed it: at join, when a mirror first comes online, and on the
on-open request, which stays as the self-heal. After seeding, every creation,
arrival, move and removal is a fact. No domain needs its own replica. The mirror
weapon stream already works this way: it selects the host's item and never mints
for an NPC (`spawn_weapon_entity`).

## Changes

Two commits. The fact opening and the restock removal land together: opening
removals without creations, or the reverse, empties or doubles a trader's stock on
peers for as long as the two are apart.

### C1 — `feat(sync)`: live-NPC creations are item facts, a restock is ordinary facts

**Facts**

- `xrr_item_facts_host.cpp`: `holder_takes_item_facts` accepts
  `XrrHolderClass::LiveNpc`. `holder_takes_removals` collapses to it.
  `apply_pending_creation` loses the live-NPC drop arm and `s_create_npc_parent`.
- **A pending snapshot dedupes, it does not own.** Fact and snapshot are idempotent
  in either order, so this only saves sending a fresh NPC's loadout twice. Three
  cases when a creation drains:
  - no deferred NPC snapshot pending for the parent: emit the fact now;
  - snapshot pending, item not yet in the parent's inventory (its CObject is not
    online with the NPC as `H_Parent()`): keep the entry and retry next tick, and
    emit it on its last attempt;
  - snapshot pending and the item is in the inventory: skip, the snapshot carries
    it.

  Skipping on "snapshot pending" alone loses the item: it reaches `m_all` frames
  after the creation drains, and a snapshot firing in that gap omits it with
  nothing to resend. Add `bool xrr_npc_snapshot_pending(u16)` in
  `xrr_container_sync` over `s_deferred_npc_snapshots`, and count the skip in the
  creation census. This also covers `spawn_supplies`: the loadout is created before
  the scheduled snapshot fires.
- `xrr_on_npc_item_added` stays corpse-only. Arrivals into a live NPC already go
  out through `xrr_on_world_item_taken`. Opening this hook would send a second MOVE
  for each of them, a MOVE after every creation SPAWN, and a MOVE per child each
  time an NPC comes online, because a parented spawn raises a client-side
  `GE_OWNERSHIP_TAKE` (`Level_network_spawn.cpp`).
- Rewrite the comments that say the snapshot channel owns a live NPC's inventory:
  `holder_takes_item_facts`, the `XrrHolderClass` header in `xrr_item_facts.h`,
  `xrr_on_npc_item_added` in `xrr_container_intent.cpp`, and the hook call in
  `ai_stalker_events.cpp`.
- **Every live holder is seeded when it comes online.** A fact only lands on an
  item the peer already has: `apply_item_move` refuses a MOVE for an unknown id
  without a log line, so an item the host buys from an unseeded trader never
  reaches the host avatar's inventory on the peer. Stalkers are seeded by
  `xrr_schedule_npc_snapshot`. A static `CAI_Trader` (`m_trader`, `m_lesnik`) is
  not a `CCustomMonster`, takes the world-object branch of the online hook, and
  is seeded only by the join sweep (`XrrJoinSync::traders`), which re-runs on a
  level change. Schedule the same snapshot for `CAI_Trader` in that branch. The
  peer already applies it: `XrrNpcInventoryQueue::drain` resolves a static trader
  by id. Log the refused MOVE when its destination resolves locally, since that
  is a divergence and not the routine case.
- Bump `XRR_PROTOCOL_VERSION` once, in this commit. The wire is unchanged, but
  host and peer behaviour are coupled: an old peer under a new host mints a torch
  beside the host's, and a new peer under an old host gets no NPC torch at all.
- Peer side, one change: `xrr_handle_item_remove` erases a parked
  `s_pending_parented` entry for the id before its `!se` return. Without it a
  SPAWN parked on a mirror that is not up yet, followed by its REMOVE, lands later
  as a ghost at a freed id. Avatars have this today; live-NPC creations multiply
  it.
- Otherwise the peer is unchanged. ITEM_SPAWN into a live parent adopts or links in
  `spawn_item_into_parent` (`xrr_item_facts_peer.cpp`). A parent the peer does not
  have parks the spawn for `PARENTED_WAIT_FRAMES` (3600 frames), then drops it. The
  engine seats the item: the parented spawn's client-side `GE_OWNERSHIP_TAKE` runs
  `CAI_Stalker::OnEvent` → `inventory().Take`, the path the `kind=Npc` reconcile
  already spawns through. Fact and snapshot are idempotent in either order: the
  spawn arm treats an id already under that parent as present, and the reconcile
  matches by id and counts pending props as present.

Ordering argument (why a reused id is safe, and the answer to the `buy_supplies`
comment): REMOVE is emitted inside `Process_event_destroy`, which is where the host
frees the id. A creation is queued at its spawn and drains at least one frame
later. So on the reliable channel a reused id's SPAWN always follows its REMOVE.

Inside one restock the old stock goes first: `CPurchaseList::process` calls
`sell_useless_items()` before it spawns, and `DestroyObject` reaches
`Process_event_destroy` synchronously on the direct-connect server. The new stock
still does not reuse those ids, because of the id generator: `vfFreeID` stamps the
freed id's block with the current time, and `tfGetID` mints from the block with the
oldest stamp. On the peer, `xrr_adopt_host_id` already flushes the stale CObject
(`xrr_destroy_client_object`). ADOPT-OVER-RELEASED stays a diagnostic.

**Restock**

- Remove `xrr_host_restock_pending` and its three call sites (removals, creations,
  CONTAINER_OPEN deferral in `xrr_rpc_npc_trade.cpp:61`), plus `s_create_restock`
  and the `restock_excluded` census field.
- Remove `s_pending_restocks`, `xrr_host_restock_schedule`,
  `xrr_tick_restock_diffs` (and its call in `xrr_net_manager.cpp`),
  `s_stock_recipients`, `xrr_trade_note_stock_recipient`,
  `s_deferred_stock_requests`, `xrr_host_defer_stock_send`, and
  `xrr_trade_forget_peer`'s restock half. Remove the bridge declaration in
  `xrr_engine_bridge.h`.
- `script_game_object3.cpp` `buy_supplies`: drop the schedule call and its comment.
  **Keep** the peer-session early return: that decides who is allowed to restock.
- **The on-open request stays; only its reply's item list becomes redundant.** The
  request is the peer's restock trigger (`xrr_prepare_trader_stock` →
  `trade_manager.update`; vanilla restocks on dialog, and the peer cannot run it).
  It is also the parts-minting look (`xrr_mint_parts_on_look`), and the reply is the
  only carrier of trader money and the trade cfg (`XRR_SNAP_STOCK` tail). The reply
  is also the barrier the peer's trade UI waits on.
- **Replacement for the removed deferral:** the reply must follow the restock's own
  facts on the wire, or the UI opens on the old stock and the look mints parts on
  items about to be destroyed. One test decides both whether to defer and when the
  deferred reply is ready. The NPC's inventory is *converged* when
  `s_pending_creations` holds nothing for it and its client inventory matches the
  server: every `m_all` item is a CSE child of the NPC, and every CSE item child is
  in `m_all`. The pending half needs an any-frame query;
  `xrr_creations_pending_for_parent` counts the current frame only.
  - Converged after `xrr_prepare_trader_stock`: reply synchronously, as today. An
    ordinary open pays no delay.
  - Not converged: defer. `DeferredNpcSnapshot` gains a requester connection and
    the send flags, and entries are keyed on (npc, requester) so a requester entry
    coexists with the broadcast one. It sends the solicited stock reply to the
    requester, not the full-list broadcast, once the inventory converges or the
    deadline passes.
  - A requester entry replies whenever the NPC object still exists: an empty ruck
    sends, and so does an NPC that died while the entry waited. The broadcast
    entry's `count > 0` and death drops do not apply to it, or the peer's trade UI
    waits out `STOCK_REQUEST_RETRY_MS`. Only a vanished object drops the entry, as
    the synchronous send does today.

  Testing for queued creations alone is not enough: a restock whose purchase list
  rolls nothing only destroys, and the destroyed items stay in `m_ruck` until the
  client drains the event. A reply sent in that gap names ids whose REMOVE is
  already on the wire, and the peer's reconcile respawns them.
  The box poll (`xrr_schedule_deferred_box_send`) does not fit: it reads
  `CInventoryBox::m_items`, and its `min_items` test assumes the count only grows,
  where a restock shrinks it first.
- Slimming the reply to money + cfg only is possible later. It changes the payload
  (proto bump) and deletes little, because the `kind=Npc` reconcile stays for
  seeding. Not in this change.

Cost to check in the test: a restock becomes N REMOVE + M ITEM_SPAWN sent to every
peer, where before it was one snapshot to the peers that had traded with that NPC.
A peer holding the trader offline takes the spawns into the trader's CSE
(`spawn_item_into_parent`'s offline arm).

### C2 — `refactor(mirror)`: the NPC torch is the host's torch

Depends on C1.

- **The torch state is level-triggered.** Host, `xrr_ai_broadcast.cpp`: every
  entry sent for a stalker carries `AI_TORCH`, not only the on/off edge. Today the
  bit is added on an edge or on the heartbeat, and the heartbeat fires only when
  the delta mask has been empty for `HEARTBEAT_TICKS`, which a walking stalker
  never is. The bulk is unreliable, so an edge-only bit is lost with its packet.
  Cost: one byte per stalker entry. No wire change.
- `xrr_mirror_apply.cpp` `AI_TORCH` arm: find the mirror's own `CTorch` in
  `inventory().m_all`. On `on`: slot it in `TORCH_SLOT` if unslotted, then
  `enable(true)`, then `Switch(true)`. On `off`: `Switch(false)` and
  `enable(false)`. No torch present yet means no-op, and the next entry retries:
  that covers a mirror that comes online lit before its snapshot seeds the torch.
  The arm keeps the last state it applied per mirror and returns on a match, so a
  repeated entry costs a compare. Nothing is minted and nothing is queued. Extract
  the body shared with `xrr_apply_mirror_torch`.
- `MirrorRegistry` torch state (`m_torches`, `ensure_torch`, `release_torch`,
  `m_pending_torch_switches`) becomes **avatar-only**. The NPC calls in
  `xrr_mirror_registry.cpp` (remove_client, offline edge, death, clear) become
  no-ops for NPCs because NPCs never enter `m_torches`. Leave them, or narrow them
  if they read wrong.
- The avatar-protection guards stay: `alife_simulator_script.cpp:303`,
  `script_game_object_inventory_owner.cpp:1393`, possession, container_intent. Fix
  any comment on them that still says "stalker"/"NPC". They stop covering the NPC
  torch, which is safe: a peer's `alife_release` refuses host-owned ids
  (`xrr_core.script`), and `sr_light.check_light` reaches a mirror only through the
  death callback, where detaching the torch is the wanted result.
- Fix the stale comments at `xrr_mirror_apply.cpp:712` and `xrr_net_rpc.h:220`.
- Teardown: the torch is now an ordinary child with `enable(true)`. `Torch.cpp`'s
  defensive self-detach in `net_Destroy` covers the `CAttachmentOwner` assert on
  unload. **Accepted risk:** that assert is a live `R_ASSERT` in release builds,
  and the self-detach only helps when the torch is destroyed before its parent.
  Today's explicit detach on the death and offline edges goes away with the
  registry entry. Gate 6 is the check. If it fails, those edges get an
  inventory-scan detach sharing the `AI_TORCH` off arm's helper.

Out of scope: the avatar torch. The log from 2026-09-27 17:15:22 shows two
`device_torch` ids (3178, 33258) under avatar 33271. That is its own change.

## Test gates (host + 1 peer, vanilla then GAMMA)

Baseline on `develop-mt` first, logs archived:

- night, a lit stalker group: count `[idspace][mint] device_torch` on the peer, and
  check for two torch ids under one mirror (the suspected duplicate);
- an item handed to a live NPC by script and an NPC looting a box: confirm each
  already reaches the peer as an ITEM_MOVE. If one emits nothing, the arrival hook
  decision in C1 is reopened.

After C1–C2:

1. `[idspace][mint] device_torch` = **0** on the peer. Lit NPCs show a cone at the
   head bone. Dawn and scheme changes (kamp/animpoint) turn it off, and the host's
   REMOVE lands. A patrol that comes online lit while walking shows its cone
   without first standing still.
2. `item-creation census`: no `npc_parent` drops. `emitted` rises; the new
   snapshot-pending skip counter is non-zero on mirror spawns. A torch created
   while a mirror's snapshot is still pending is on the peer afterwards. No
   `ItemSpawn(parent) … never landed` line names an NPC parent, and no mirror
   holds an item the host has removed.
3. NPC given an item by script (dialog/gift) and NPC picking loot from a box: it
   appears in the mirror at the host id, with no `surplus release` on the next trade
   snapshot, and one ITEM_MOVE per arrival. The host buys from Sidorovich before
   the peer has opened him: the item is in the host avatar's inventory on the
   peer, and no refused-MOVE line names it.
4. Trader restock (walk away, return, re-open): the peer's stock matches the host's
   by id, and the trade window opens on the new stock. No `restock_resync` lines.
   An open with no restock in flight replies in the same tick. Burst, from the RPC
   stats against the baseline's corrective snapshot for the same trader: the
   REMOVE + ITEM_SPAWN bytes stay under twice the snapshot's, and no peer frame
   exceeds 100 ms while it lands. If either fails, the creation drain gets a
   per-tick cap like `EAGER_BOX_LOOT_PER_TICK`.
5. `ADOPT-OVER-RELEASED` and `adopt fallbacks last world entry` do not grow over
   the baseline.
6. Lit NPC going offline and online, dying, and a level transition: no
   `CAttachmentOwner` assert, clean exit on both sides, and the light goes off on
   the mirror when the NPC dies.
