# Wave 6 — item ownership: the re-parent verb, the channel collapse, and routing

Status: **DESIGN DRAFT — awaiting review, NO CODE.**
Parent: `xrr_shared_id_space.md` §7; `xrr_track_b_possession.md` (Wave 2, now closed).
Branch `refactor/shared-id-space-refactor`. Proto **65**, next free `XrrMsgType`
slot **0xA4** — both read at the source (`xrr_net_handshake.cpp:237`,
`xrr_net_rpc.h:910`), never cached here.

**Scope enlarged 2026-07-28 on user direction.** The wave is no longer just the
verb; the pieces are not separable:

1. **The verb** — a peer-side move primitive (the original scope).
2. **The channel collapse** — the item wire is unoptimized. Sixteen live messages
   become seven, and most of what they carry becomes ownership transfers.
3. **Routing** — Wave 2's Stage 6 is folded in. Wave 2 is closed; if the
   architecture is changing, it changes now.
4. **Folded-in fixes** — T1/T2/T3 (one defect), T8, T9.

> **This supersedes `xrr_shared_id_space.md` §7's ordering steps 3–5.** That list
> reads: verb → Waves 3+4 → verb rollout → **Wave 5** → **Stage 6 last**. Folding
> Stage 6 in **decouples routing from Wave 5**, and that is safe on the parent's
> own reasoning: its stated hard dependency (`xrr_shared_id_space.md:873-878`) is
> that Stage 6 needs *the verb*, not creature/avatar adoption. **Wave 5 is absent
> from §7's stage table here and is unblocked by none of it** — it remains a
> separate wave, still after this one. Update the parent doc when this plan is
> approved; a reader who consults it first will otherwise get a different
> shipping order.

Decided by the user, no longer open:

- **Detach-addon stays a request.** The host destroys and re-spawns locally; the
  result reaches peers as facts. It has to — a detach has no single entity to
  move (§3.4).
- **The avatar corpse returns to the pre-Stage-3 state**: the loot UI opens, the
  inventory shows empty (§5/E).
- **Quest items are consumed on the host**, on the avatar's real inventory
  (§5/D) — with one hard prerequisite the plan must not skip.

---

## 0. Prerequisite answered: peer-side avatars hold real inventories

**Yes — real, but thin, and everything in them is peer-local.**

Another player's avatar arrives on a peer as a locally-minted `xrr_avatar`
(`xrr_mirror_spawn.cpp:140`, `spawn_item(..., u16(-1), true)` — no requested id,
so a lease draw; creature mirrors do not adopt, that is Wave 5). It is
`CActor`-derived (`xrr_peer_avatar.h:25`), so it has a working `CInventory`.
Three writers put **real entities** into it; two things that look like inventory
are not:

| Writer | Site | What it puts there |
| --- | --- | --- |
| Mirror-weapon fallback | `xrr_mirror_weapon.cpp:215` | a real weapon CSE at a **lease id**, no `mirror_map` row |
| Mirror torch | `xrr_mirror_torch.cpp:173` | a real `device_torch` at a lease id, driven into `TORCH_SLOT` |
| Corpse reconcile (on demand) | `xrr_container_sync.cpp:984` | the host's whole listed inventory, **adopting host ids** |
| *not* a writer | `xrr_mirror_detector.cpp:79`, `xrr_mirror_prop.cpp:100` | `add_attachment` — bone visuals, no CSE |
| *not* a writer | `xrr_peer_avatar.cpp:~550` | outfit/helmet are `ChangeVisual` only |

**The "never mint into an avatar" guard is host-only** —
`if (mgr && mgr->is_host() && mgr->is_player_dummy(client_id))`
(`xrr_mirror_weapon.cpp:199`). On a peer the fallback runs. Logged 2026-07-28:
`mirror weapon fallback spawned wpn_scar_new_acog -> id=42616 parent=42618`,
where 42618 is an `xrr_avatar` mirror. So "only a streamed visual weapon" is
wrong at the line: it is a real entity that merely has no shared identity.

Two corrections to that guard's reputation: `avatar_already_holds_desired` is
reached only under `mgr->is_player_dummy(e.client_id)` (`:367`), and
`is_player_dummy` takes a **host** id while a peer's avatar `client_id` is
lease-drawn — **the branch never executes on a peer**, and Wave 5 will silently
activate it. And it is a **deferral, not a veto**: the drain mints anyway on
timeout (`:379-387`).

### 0.1 What must be true for a peer avatar mirror to accept a transferred item

1. **`xrr_transfer_item` is hard-gated to the host** (`xrr_possession.cpp:67`).
2. **Both ends must be ONLINE locally.** `Process_event_ownership` gates the
   parent write behind `is_object_valid_on_svclient` for both ids (`:43/:51`),
   which needs a live, non-destroyed `CGameObject`
   (`xrServer_svclient_validation.cpp:6-22`). Mirror NPCs are unpinned and go
   offline by distance (`xrr_mirror_spawn.cpp:221-227`) — **a distant mirror is
   not a legal source or destination.** Avatars are pinned. A *corpse* is legal
   (the dead-parent refusal is `game->Type() != eGameIDSingle`, never true here).
3. **The peer's own reject hook eats a detach.** `xrr_on_world_item_reject`'s
   peer branch (`xrr_world_items.cpp:435-443`) queues **any** item detached from
   a non-actor parent into `s_pending_peer_destroys`, and the drain releases it
   next frame *precisely because it is now free-standing* (`:258-259`). **The
   verb must exempt its own moves or it undoes itself one frame later.**
4. **The flCanSave policy is inverted.** Host: `to_avatar ? FALSE : TRUE`
   (`:200`). Peer: every mirror-class destination and the ground want FALSE.

The auto-place fight is narrower than the Track B note claims: `CInventory::Slot`
self-activates only when the slot already matches or nothing is active
(`Inventory.cpp:427-434`), and `reconcile_active_weapon` wins the slot back
within a tick via `strict_placement`. The companion hazard named in the same
breath, `SelectBestWeapon`, **does not exist** — `if (IsGameTypeSingle()) return;`
(`Actor_Weapon.cpp:181`).

### 0.2 The stream reduces to activation/pose — with a wire dependency

`ensure_weapon` / `reconcile_active_weapon` survive as "which weapon is in hand";
`spawn_weapon_entity` dies **for avatars** and stays for runtime mirror NPCs.

But **`PLAYER_EQUIPPED` carries a section, never an item id**
(`xrr_player_sync.cpp:934-947`), and neither does `ALIFE_NPC_WEAPON_CHANGE`
(`xrr_alife_send.cpp:128-135`) nor `WPN_STATE_EDGE`. An avatar mirror with a real
inventory can hold two items of one section, and the activation half becomes
ambiguous. **A `u16 item_id` on `PLAYER_EQUIPPED` must land in the same proto
bump as the collapse** — after it, the ambiguity gets worse, not better.

### 0.3 "A second writer would fight the snapshot stream" does not survive

Three writers already exist; the reconcile is destructive only to ids the host
did not list (`xrr_container_sync.cpp:1004-1011`); and pass 1 pairs by shared id
(`:868-869`), so an item moved in at the host's id is **`kept`**. The thing that
does *not* pair today is the fallback mint. Giving the mirror the real item
**removes the reason the fallback exists**.

One constraint replaces it: the census qualifies an item only if its **server
entity's parent** is the container at census time (`:695-705`). A move that has
issued SELL but not landed BUY censuses as `other-parent`, and the host's entry
duplicates through pass 3. Deferred-state seam #5, in a new place.

---

## 1. The verb

```cpp
// Peer-side counterpart of xrr_transfer_item. Session-gated, peer-only.
// host_item_id and dest_host_id are HOST ids; resolution is internal, so
// Wave 5's deletion of the translation maps stays a body edit, not a call-site sweep.
// dest_host_id == 0xffff -> the world (world_pos mandatory).
// Returns false and changes NOTHING on failure, so every failure stays a
// measurable fallback rather than a silent divergence.
bool xrr_move_item(u32 host_item_id, u32 dest_host_id,
                   const Fvector* world_pos,
                   u32 world_lvid = u32(-1), u16 world_gvid = u16(-1));
```

Borrowed verbatim from `xrr_transfer_item`: the `GE_OWNERSHIP_REJECT` +
`GE_CHANGE_POS` pair (world arm), the `GE_TRADE_SELL` + `GE_TRADE_BUY` pair
(owner→owner), the CSE placement writes, and "parentage comes from the SERVER
entity, never `H_Parent()`". The peer runs its own in-process `xrServer`
(`Level_network.cpp:303`, `psNET_direct_connect` → `Server->OnMessage` inline),
so all of it works there. **The verb's body already exists; it is one `if` away.**

Owned separately — each a finding, not a preference:

| # | Duty | Why |
| --- | --- | --- |
| 1 | Resolve through **`xrr_server_entity`**, not the alife registry | The engine's non-alife NPC bolt is a real parented server entity with no registry entry (`xrr_entity_release.cpp:49-55`). `try_link_existing_world_item` resolves registry-only (`xrr_world_items.cpp:758`), so a hook literally at `:762` never fires for that class. |
| 2 | Exempt the move from `s_pending_peer_destroys` | §0.1 (3). |
| 3 | Force `flCanSave = FALSE` | The current value is **TRUE**: `xrr_spawn_item_with_snapshot` never touches the flag. Mandatory, not defensive. |
| 4 | Re-point or erase `m_weapons[client]` | `reconcile_active_weapon` **rebinds** the tracked id to any section-matching item (`xrr_mirror_weapon.cpp:142`), and `release_weapon` `GE_DESTROY`s whatever it names (`:85`) with no parent check. Proven live on the host: `release_weapon: client_id=149 item_id=37732` destroyed a shared gear entity. Death is safe today only because `move_to_dead` erased the entry first; a live weapon swap has no such rescue. |
| 5 | Queue the physics fixup on the world arm | Verb-moved items are already online and take neither `spawn_ground_item`'s runtime fixup (`:694`) nor the deferred one (`:176-178`). |
| 6 | Write the N→N `mirror_map` row | The arm it replaces does (`:774`). Writing nothing is a behaviour change: `xrr_handle_world_item_remove`'s mapped path (`:896`) would miss, and `xrr_handle_join_explosives_auth`'s skip test (`:1035`) would stop skipping. |
| 7 | Never take the actor's own items | `is_player_dummy(0)` is TRUE on a peer (the host player's avatar registers at host id 0) and 0 is also the peer's own actor id. |

---

## 2. The channel collapse

### 2.1 The honest arithmetic

**16 live item-domain slots → 8.** But the enum *grows*, because the file forbids
renumbering and reuse — it says so twice (`xrr_net_rpc.h:236-239` for
`XRR_RETIRED_0x60`, `:89-92` for the 0x2B gap). So: **7 new slots at the numeric
tail (0xA4–0xAA, next free 0xAB) under a new em-dash "Shared ID space, Wave 6"
header; 15 retired in place — 16 once stage 8 retires `PARTY_ITEM_CONSUME` 0x96.** A plan that claims "the enum shrinks" is wrong at
the file's own rules. What shrinks is the **live surface: 16 → 8** — 17 → 8 if
`PARTY_ITEM_CONSUME` goes with §5/D (host-side quest consumption).

The eighth survivor is **`JOIN_WORLD_ITEMS` 0x12, which keeps its slot** and only
changes payload (§2.4a). Changing a payload inside the wave's own proto bump is
ordinary — Wave 2 did it repeatedly (`LOAD_LEVEL`'s auth-replace bool →
`XrrLoadKind`, `TRADER_STOCK_RESP`'s flags bit1). Only *reuse of a retired
number* is forbidden.

> **Naming — DECIDED (user, 2026-07-28): the host→all field-diff message is
> `ITEM_STATE`, not `ITEM_MUTATE`.**
>
> `ITEM_MUTATE` would have collided conceptually with the existing `INV_ITEM_OP`
> op 2 = MUTATE. The two are **the same operation in opposite directions over the
> same `InvFieldMask`**, and that is a symmetry worth making explicit rather than
> a collision to rename away:
>
> | | peer → host | host → all |
> | --- | --- | --- |
> | **entity half** | `ITEM_INTENT` | `ITEM_SPAWN` / `ITEM_MOVE` / `ITEM_REMOVE` |
> | **state half** | `INV_ITEM_OP` MUTATE *(my items → PeerDb)* | **`ITEM_STATE`** *(host-owned items → mirrors)* |
>
> `ITEM_STATE` sits in a set of **facts** — SPAWN / MOVE / REMOVE / STATE, all
> host→all, all statements about the world — and stops reading as a sibling of
> `INV_ITEM_OP MUTATE`, which is a *report* a peer makes about its own inventory.
>
> **`ITEM_ACTION` was considered and rejected:** it reads as a verb, which is what
> `ITEM_INTENT` already is, so it would put the two verb-sounding names on the two
> messages that are least alike.
>
> **Merging the two is also rejected:** `INV_ITEM_OP` carries ADD/REMOVE, which
> are PeerDb bookkeeping that must not collapse into the entity channel — a record
> that outlives the entity cannot be populated by a fact broadcast about that
> entity (§2.4's PeerDb row).
>
> **Read the split as:** `ITEM_STATE` = *characteristics changed*;
> `ITEM_INTENT` = *do this verb for me*. Unload and detach are **both** — an
> intent going up, and `ITEM_STATE` + `ITEM_SPAWN` coming back down (§3.4).

### 2.2 The target vocabulary

| Message | Direction | Payload |
| --- | --- | --- |
| `ITEM_SPAWN` | host → all | id, `XrrItemSnapshot`, parent (0xFFFF = world), placement tail |
| `ITEM_MOVE` | host → all | id, new parent (0xFFFF = world), placement tail, optional refresh snapshot |
| `ITEM_REMOVE` | host → all | id, reason (destroy / offline / retire) |
| `ITEM_STATE` | host → all | id, `InvFieldMask`, values |
| `ITEM_INTENT` | peer → host | verb byte, item id, dest, args |
| `CONTAINER_SNAPSHOT` | host → peer | chunked **set** statement (replaces 3 bulks) |
| `CONTAINER_OPEN` | peer → host | container id, kind |

**`ITEM_STATE` is new capability, not a collapse.** There is **no host→peer
per-item mutation message anywhere in the enum**: `INV_ITEM_OP` is peer→host only
(`xrr_net_manager_send.cpp:1160` gates on `!is_host()`;
`xrr_rpc_player_sync.cpp:870` bails on `!is_host()`). Today a host-side
condition/ammo/upgrade change on a container item reaches peers **only by
re-sending the whole container**. That is the growth law in its purest form, and
`ITEM_STATE` is the one message that breaks it. It reuses `InvFieldMask`
verbatim (`xrr_net_rpc.h:985-1003`) — same 11 bits, same ascending-order rule.

#### 2.2a `INV_ITEM_OP` **is** `ITEM_INTENT` — settle the name in stage 6

Raised by the user after the 5c gate, and it holds up: three of `INV_ITEM_OP`'s
four ops are the same verbs as the fact family, one direction earlier.

| peer → host (`INV_ITEM_OP`) | host → all |
| --- | --- |
| `ADD` | `ITEM_SPAWN(parent)` |
| `REMOVE` | `ITEM_REMOVE` |
| `MUTATE` | `ITEM_STATE` |
| *(none)* | `ITEM_MOVE` |

The MUTATE row was already conceded above — §2.2 calls the two "the same
operation in opposite directions", and 5c made them share ONE codec
(`xrr_read_inv_fields` / `xrr_write_inv_fields`) so the field order could not
drift. The 5c follow-up then tightened the ADD row the same way: ADD used to be
pure bookkeeping (PeerDb only), and now it CAUSES an entity via
`xrr_promote_peer_item_into_avatar`, whose creation seam emits the matching
`ITEM_SPAWN`. That is intent → host acts → fact, exactly the shape §5/B gives
detach / unload / disassemble.

**They are still two channels, and the reasons are structural, not historical:**

1. **Authority.** `ITEM_*` are the host's statements about entities it owns.
   `INV_ITEM_OP` is a peer's report about its own inventory, which is
   peer-authoritative — duty 7 makes `xrr_apply_item_state` refuse any fact
   aimed at the local actor's items. Same verbs over two authority domains.
2. **The missing row is the proof.** There is no `INV_ITEM_OP` MOVE, because a
   move needs two endpoints and an entity that already exists — that is the
   verb's job (§1). ADD/REMOVE speak about existence *within one owner*; MOVE
   speaks about the boundary between owners.
3. **The field sets differ.** `INV_ITEM_OP` carries `SLOT` / `PLACE`;
   `ITEM_STATE` structurally cannot — `XrrItemSnapshot` has no such members and
   `xrr_write_inv_fields` skips those two bits deliberately (the equip channel
   owns the visible loadout). One mask, two field sets.

**So the work for stage 6 is naming, not collapsing.** The enum should read
`ITEM_INTENT` (the name §4/§7-stage-7 already uses) so the intent/fact split is
legible from the vocabulary instead of being reconstructed from two handler
files. Stage 6 is where it belongs — it already opens this area to delete
`write_item_fields` / `XrrWorldItemWire`, and a rename is a wire-compat change
that should ride a bump it is already paying for. **Do not treat the overlap as
duplication and try to delete one side** — the peer would then either lose
authority over its own pockets or gain it over the world.

One thing that looks like redundancy and is not: a peer's mutate crosses the
wire twice (`INV_ITEM_OP` up, `ITEM_STATE` out to the others). That is a star
topology relaying one change, not two systems doing one job.

#### 2.2b `0` is a RELATIVE id and must stop appearing on the wire — stage 6

User's framing, and it generalises past the bug that prompted it: **`0` is not a
shared id at all.** It means "this machine's actor" — the engine spawns the actor
first on every machine and vanilla bakes it in (`AC_ID = 0`, `_g.script:51`).
Every other id in the protocol is either shared (items), registry-resolved
(mirrors, avatars, stashes) or universal (`0xFFFF` = world). `0` is the single
exception, and putting it on the wire is ambiguous **by construction**: a host
naming its own actor and a peer reading its own actor produce the same number.

It has now bitten twice — the `ITEM_MOVE` shortcut of §7.14 (every gift-to-host
swallowed on the giver), and the `device_pda` id collisions the pickup handler
carries a comment about. Today's answer is discipline: *resolve through the
registries, never identity-first*. Discipline is what failed.

**Rejected: give the host actor a real reserved id.** The actor's id is 0 by
engine construction and `AC_ID` is referenced across the base scripts, so
changing it is fighting the engine. A reserved-but-empty id would also need
lifetime care across world reloads (the hazard `xrr_forget_gear_reservations`
exists for — a stale reservation freed into a rebuilt generator corrupts the
heap), and it would need host-side 0↔alias translation on every send and
receive: a one-row `mirror_map`, the concept Wave 4 deleted.

**Adopt instead: a sentinel, the pattern already in the tree.**
`XRR_PARENT_HOST_ACTOR` (0xFFFD), symmetric with `XRR_ITEM_DEST_SELF` (0xFFFE)
and `XRR_AIM_TARGET_SELF`. The host substitutes it wherever it names its own
actor as a parent or destination; peers resolve it through the dummy registry
they already have (the host player registers there at host id 0). No
reservation, no translation table, no engine change — and the ambiguity becomes
**inexpressible** rather than merely avoided, which is the difference between
defense by construction and defense by discipline.

Belongs in stage 6 because it is a wire-semantics change (proto bump) plus an
audit of every send site that can carry the host actor as a parent/dest —
stage 6 pays for both anyway, and it pairs with the `ITEM_INTENT` rename above.
Deliberately NOT done during the 5c gate: three unplayed fixes plus a bump is
regression risk for a class that is currently closed.

### 2.3 What collapses

| Today | Becomes | Note |
| --- | --- | --- |
| `PLAYER_ITEM_DROP` 0x32 | `ITEM_INTENT(DROP)` | **must carry the full snapshot** — it is the spawn payload on the promotion arm (`xrr_promote_leased_id`). Intents are not automatically small. |
| `PLAYER_ITEM_PICKUP` 0x33 | `ITEM_INTENT(TAKE)` | `pos` is **not** vestigial — it feeds the 16 m colocation check (`xrr_rpc_player_sync.cpp:706-720`, `NAMED_ID_MATCH_DIST_SQ`) that refuses a named id sitting far from the pickup point. ⚠ **The "8 collisions" figure is unsourced**: zero `[possess] pickup:` lines exist in any log currently on disk, including the 2026-07-28 run. Re-measure before using the count to justify the field; the qualitative argument stands on its own. The `shared_id == 0` fuzzy arm dies rather than carrying over. |
| `WORLD_ITEM_SPAWN` 0x5E | `ITEM_SPAWN` / `ITEM_MOVE` | the receive side already forks that way (`try_link_existing_world_item` vs `spawn_ground_item`) |
| `WORLD_ITEM_REMOVE` 0x5F | **split by cause**: `ITEM_MOVE` (pickup) / `ITEM_REMOVE` (destroy, offline, retire) | four causes today with no way to tell them apart; `offline` and `destroy` are different facts — one should not free the id |
| `CONTAINER_DELTA` 0/1 | `ITEM_INTENT(TAKE/PUT)` + host-built `ITEM_MOVE` | kills the **verbatim relay**; the `kind` byte dies with the host→local translation |
| `CONTAINER_DELTA` 2/3 | `ITEM_INTENT(DETACH_ADDON/UNLOAD)` | **already** pure intents — they return before the relay (`xrr_rpc_npc_trade.cpp:126/:139`). The "four sub-actions" framing implies a uniform relay that does not exist. |
| `TRADER_BUY` 0x4F + `TRADER_SELL` 0x50 | `ITEM_INTENT(TAKE/PUT)` | literally the container take/put with a different container class — `xrr_host_process_buy:748` already says so in a comment |
| `TRADER_DELTA` 0x51 | `ITEM_MOVE` / `ITEM_SPAWN` | **this channel is the model**: host-*built* with a re-stamped authoritative id, not a verbatim relay. Copy this shape, not the container one. |
| `PEER_GIVE_ITEM` 0x3A | `ITEM_INTENT(GIVE)` + `ITEM_MOVE` | a **capability addition**: today a third machine never learns a gift happened |
| `ALIFE_NPC_INVENTORY` 0x40 | `CONTAINER_SNAPSHOT(kind=NPC)` | its `client_id` field is dead (always 0); it is **unchunked** today while both siblings chunk |
| `DESPAWN_REQUEST` 0x64 | `ITEM_INTENT(DESTROY)` | **audit first** — the handler is a bare Lua bounce with no class check |
| `CONTAINER_CONTENTS` + `TRADER_STOCK_RESP` + `ALIFE_NPC_INVENTORY` | one chunked `CONTAINER_SNAPSHOT` | 3 → 1. **`JOIN_WORLD_ITEMS` is deliberately NOT folded in** — §2.4a |
| `JOIN_WORLD_ITEMS` 0x12 | **stays, same slot, new payload**: `XrrItemSnapshot` + chunking, still **additive** | the encoding fix is the real payoff; the fold is not (§2.4a) |
| `CONTAINER_REQUEST` 0x5B + `TRADER_STOCK` 0x4D | `CONTAINER_OPEN` | 2 → 1; the `kind` byte survives here because host-side prep genuinely differs |

**One collapse is a bug fix, not a cleanup.** The world channel has its **own**
item encoding — `write_item_fields` / `XrrWorldItemWire`
(`xrr_world_items.cpp:327-375`, `:797-834`) — and it is **lossier** than
`XrrItemSnapshot`: no `remaining_uses`, no `gl_grenades`, and one merged `ammo`
u16 where the snapshot has both `ammo_count` and `ammo_elapsed`. **A dropped
eatable or a GL-loaded weapon loses those fields on the host→peers leg today**,
even though `PLAYER_ITEM_DROP` carried them. It also writes the id as u32 where
the snapshot writes u16.

> Correction to the first draft: `ITEM_SPAWN(id, section, snapshot, …)` has
> `section` redundant — the snapshot already carries `item_id` **and** `section`
> (`xrr_item_snapshot.h:33-34`). Keeping it separate re-creates exactly the
> duplication above.

### 2.4 What genuinely cannot collapse

| Thing | Blocker |
| --- | --- |
| the chunked **bulks** | They are **SET statements**, not sequences of element statements. Their whole value is the surplus-release pass, whose input is *"every id the host did NOT list"*. A stream of SPAWN/MOVE/REMOVE cannot express *"and nothing else is in here."* Chunking makes it worse — the reconcile is destructive and must not run on a partial set (`if (!last_chunk) return -1`). |
| `str cfg` on `TRADER_STOCK_RESP` | the trader's live `items\trade\*.ltx` path; without it a mirror prices at `trade_generic.ltx` |
| the `CORRECTIVE` flag | the only way to bypass the peer's `STOCK_RECONCILE_COOLDOWN_MS`. **Corrected 2026-07-28:** its refused-intent caller (`xrr_trade_sync.cpp:782`) **dies with routing** (§4.4); the caller that keeps the bit alive is the **restock resync** (`:1263`) — see the ordering constraint below |
| `is_treasure` / `solicited` / `FINAL` | gated on the **reconciled total**, which is `-1` until the final chunk — properties of the completed set, not of any item |
| **money** | a property of an OWNER, not an item. A buy changes two balances; `ITEM_MOVE` names one item. Keep it on the container bulk + an explicit owner rider. |
| `CONTAINER_OPEN` | names a container, never an item — and its arms may **generate** the contents before replying (box loot, corpse loot, deferred restock) |
| `NPC_LOCK` / `_RESULT` / `_UNLOCK` | arbitrates dialog access; its grant payload is an NPC pstor blob. Also: it excludes the sender for a *different* reason (the sender gets a richer reply) — do not sweep it into the exclusion-index deletion. |
| `PLAYER_INVENTORY` / `INV_ITEM_OP` / the `LOAD_LEVEL` bundle | PeerDb persistence. **A fact broadcast about an entity cannot populate a record that must outlive that entity** — the avatar is destroyed at every transition and save-load; PeerDb re-creates it. Only the field *mask* is shared with `ITEM_STATE`. |
| the equip/activation channel | pose, not possession — and none of the three messages carries an item id today |
| `MUTANT_LOOT`, `PEER_STASH_DEPLOY`, `JOIN_ENTITIES_BULK` | section-keyed or entity-less |

**Second, independent reason the bulks cannot become a stream — wholesale
replacement has an ordering hazard a set statement does not.** A restock is
`buy_supplies` destroying the trader's entire ruck and spawning new stock. The
obvious encoding is N × `ITEM_REMOVE` + M × `ITEM_SPAWN` — and **that reopens
`ADOPT-OVER-RELEASED`.** The Stage 4 gate already learned this the hard way and
recorded it: *"a re-minted id in a REMOVE-then-ADD batch would be adopted while
its old object was still being torn down"*, which is precisely why the resync
replaced the delta stream. An id-keyed **set** reconcile pairs survivors, adopts
the new items and releases the surplus in the **spawn-before-destroy** order that
a batch of independent facts cannot guarantee.

So `CONTAINER_SNAPSHOT` survives on **two** arguments, not one: a stream cannot
say *"and nothing else is in here"*, **and** a stream cannot order a wholesale
replacement safely over recycled ids. Any future temptation to "just emit facts
for a restock" has to answer the second one too.

### 2.4a `JOIN_WORLD_ITEMS` stays separate — RESOLVED (user, 2026-07-28)

Folding the world bulk into `CONTAINER_SNAPSHOT` would inherit its **destructive**
surplus pass. **The world cannot survive that, and does not need it.**

**Why the world is not a container.** `xrr_send_join_world_items` sends **only
online items** (`if (!obj || !obj->m_bOnline) continue;`). A container's contents
are fully enumerable — `box->m_items` is the whole truth. The world's are not, so
*"not in the list"* means **"gone, or merely offline"** — an ambiguity a container
never has.

**The concrete failure.** Two players split up; the peer stands at a stash the
host has never walked to. The peer's own alife has those ground items **online
locally**; the host has them **offline**, so they are absent from the list. A
destructive pass deletes them — silently, and permanently until the host happens
to walk there.

**The proof-of-concept already exists and shows the cost.**
`JOIN_EXPLOSIVES_AUTH` *is* a destructive ground reconcile, and to be safe it had
to (a) send **offline entities too** — no `m_bOnline` filter in its loop — and
(b) **narrow to one class**. It affords that by shipping **ids only**: measured
2026-07-28, **194 explosive ids (~390 bytes)** against **140 world items** at
~70 bytes each (~9.8 KB). Generalising means shipping the host's free-standing
set across the whole alife registry — ~21.5 k objects on a *fresh* world per the
Wave 0 telemetry, spanning every level.

Second-order: the unified reconcile's **census predicate** (§2.5 parameter 1) has
no world implementation. For a box it is `m_items`; for the world it would be a
walk of the whole alife registry filtered to free-standing items — an operation
of a different order, with no natural bound for the **release scope** either.

**And the world already has its destructive reconcile — class-split three ways:**

| Class | Mechanism |
| --- | --- |
| ghost statics | `STATIC_LIVE_SET` (spawn-id bitset) |
| all.spawn explosives | `JOIN_EXPLOSIVES_AUTH` |
| live removals | `WORLD_ITEM_REMOVE` → `ITEM_REMOVE` |

`JOIN_WORLD_ITEMS` is deliberately the **additive half**: it links or spawns,
never releases. Folding it into a set statement would duplicate and conflict with
machinery that already works.

**Decision: do not fold. Take the two payoffs separately.**

1. **The encoding fix is the real one and is independent** — move the world
   channel onto `XrrItemSnapshot`, killing `write_item_fields` /
   `XrrWorldItemWire` and the `remaining_uses` / `gl_grenades` / merged-`ammo`
   data loss (§2.3).
2. **Chunking** — 140 items ≈ 9.8 KB in one unchunked reliable message, against
   two siblings that flush at `XRR_BULK_CHUNK_BYTES = 1100`. Chunk the world bulk
   directly; it does not need the shared reconcile to do that.

**No fifth parameter.** A `destructive` flag whose only caller passes `false` is a
parameter that exists to document an exception — which is exactly how the
container and trade reconciles ended up with fuzzy paths nobody could delete.
"Set statement" keeps meaning one thing.

### 2.5 The three reconciles become one

`xrr_reconcile_container` (`:739`), `apply_inventory_payload`
(`xrr_npc_inventory.cpp:46`) and `reconcile_trader_inventory`
(`xrr_trade_sync.cpp:336`) collapse into **one id-keyed function with four
parameters**:

1. **census predicate** — box `m_items` / corpse `m_all` / NPC `m_all`
2. **release scope** — where slot/ruck ownership lives. The trade version is the
   general form: match over `m_all`, release restricted to `m_ruck`, so the
   mirror's SLOTS (owned by the weapon stream and the torch registry) are never
   destroyed. The container version is this one with
   `release_scope == census_scope`.
3. **exclusion policy** — `device_torch` today, and **structurally subsumed by
   (2)**: the torch lives in `TORCH_SLOT`, so a ruck-only release scope excludes
   it without naming it.
4. **owner tail** — money / `death_dropped` / `rearm`

**`is_corpse` vs box vs NPC is fully absorbed by (1)+(4) and does not survive as
a parameter.** `apply_inventory_payload`'s clear+respawn, its `outfit_`/`helm_`
exception (vestigial — `drain_pending_mirror_setups` deleted its own for the same
reason) and its release-before-spawn ordering all die here.

### 2.6 What the collapse deletes from the suppression layer

`xrr_shared_id_space.md` §2.1's implication that the whole layer melts is **too
optimistic by about half — and it also undercounts**, because the two largest
deletions are not on its list.

**Read every entry below as a verdict on a ROLE, not on a container.** Two of
these maps have more than one consumer, and only some of those consumers die.
Deleting the storage because one of its roles died is the single easiest way to
break this section.

- **Dies with the collapse (largest):** the **universal arm** of
  `xrr_suppress_world_item` (`xrr_possession.cpp:182`). It exists only because
  the SELL/BUY pair leaves the item momentarily free-standing and
  `Process_event_ownership` fires `xrr_on_world_item_taken` *before* writing the
  new parent. With one fact channel an owner→owner transfer emits `ITEM_MOVE`
  directly and never routes through the world hooks at all. The grenade
  suppressions (`xrr_mirror_spawn.cpp:588`, `xrr_rpc_player_sync.cpp:383`) go
  with it.
- **Dies with the collapse (second largest) — the WORLD-ITEM-CHANNEL ROLE of the
  three private self-suppression maps**, not the maps themselves. The role
  answers "this item is moving through MY channel, so the world-item channel must
  not also claim it"; one channel means no second claimant. What dies:
  - both readers of that role — `xrr_net_manager_send.cpp:1346` and `:1464`
    (`if (xrr_is_trade_transfer(obj_id) || xrr_is_container_transfer(obj_id))`);
  - **`xrr_suppress_if_container`** (`xrr_container_sync.cpp:76`), which is the
    *writer* for that role, together with the `xrr_is_container_transfer`
    accessor's use by those two readers;
  - `s_trade_suppressed_items` (`xrr_trade_sync.cpp:1030`) and the *different*
    `s_suppressed_items` in `xrr_send_to_peer.cpp:20` — **verify single-consumer
    before deleting the storage**; only their world-item role is established here.

  ⚠ **The container `s_suppressed_items` map itself SURVIVES.** Its PUT-arm
  writes (`:1180/:1198/:1221`) and its `xrr_on_box_item_added` reader (`:1738`)
  are a different role, kept by the SURVIVES bullet below. Only one of the three
  is named in `xrr_shared_id_space.md` §2.1.
- **Dies with routing:** the **sender-scoped** arm of `xrr_suppress_world_item` +
  `pop_world_item_exclude`.
- **Dies with `ITEM_STATE`:** `s_recent_detach_boxes` + `in_detach_window`, and
  the `s_box_push_dirty` / `s_box_loot_activity` debounce family — they exist
  only because the delivery mechanism for a host-side container mutation is a
  whole-container push.
- **SURVIVES, inverted:** the `xrr_is_container_transfer` guard inside
  `xrr_on_box_item_added` (`xrr_container_sync.cpp:1738`), and the PUT-arm
  suppression that feeds it (`:1180/:1198/:1221`) — i.e. **the container
  `s_suppressed_items` map keeps living**, with one role gone and one kept.
  **Correction to `xrr_shared_id_space.md` §2.1:** these are *not* "arbitration
  glue that exists because these channels overlap" — they guard one **engine**
  event reachable by two code paths on the same machine. Deleting them because
  the channels collapsed would double-emit every host-side box arrival.
- **SURVIVES:** `s_pending_rejects`, `pending_ids`, the synced-container TTL,
  `xrr_is_arena_gear_box`, `xrr_note_possession_contended` (which becomes
  load-bearing — it is the `ITEM_INTENT` refusal rate), and
  `s_pending_peer_destroys` — which must be **exempted** for verb-issued moves,
  not deleted.

---

## 3. The container-arrival detector

The user's point: if the container channel becomes a generic transfer, the host
must detect when an item **genuinely appeared** in a container, not just in the
world.

### 3.1 The discriminator is free, and it is not where it looks

**Creation into a parent never touches the server ownership path at all.**
`Process_event_ownership` is entered only when `0xffff == e_entity->ID_Parent`
(`:59`), and a spawn-into-a-parent is synthesised **client-side** by
`CLevel::g_sv_Spawn` via `cl_Process_Event` (`Level_network_spawn.cpp:162-179`).
That is exactly why the box hook fires for creation while
`xrr_on_world_item_taken` does not.

**So: ownership seams = moves only. Creation seams = creation only. SPAWN-vs-MOVE
falls out of which seam fired.** No new state, no "announced set".

> There is **no host-side "announced to peers" set anywhere in the tree**
> (grep-verified). `s_suppress` is a 2 s **negative** TTL list — inverted
> polarity, wrong lifetime, wrong keying. An announced set would be a genuinely
> new mechanism, and it is not needed.

### 3.2 The two creation seams

Complete cover is two disjoint sites. **Both already carry an xrRazom call one
line away** (`xrr_note_fresh_id_mint`), and **neither passes `ID_Parent`** even
though it is in scope at both:

| Seam | Covers |
| --- | --- |
| `xrServer::Process_spawn`, `tpExistedEntity == nullptr` (`xrServer_process_spawn.cpp:137`) | anything with an online parent or no parent |
| `CALifeSimulatorBase::spawn_item`, `registration == true` (`alife_simulator_base.cpp:141`) | **offline** parents |

**A generic container-arrival detector is a two-argument signature change plus
dropping the peer-only gate — not a new mechanism.** And the `spawn_item` arm is
the **only** seam that can cover an offline container: every part of the
container channel today (send, census, hooks, loot generation) is `net_Find` /
`object_by_id` based, so no CObject hook can ever see one.

### 3.3 What exists today, and the real gap

- `CInventoryBox::OnEvent` (`InventoryBox.cpp:45`) is the **only** container add
  hook. It is CObject-only, it fires identically for a genuinely-new item and a
  baked child re-attaching on box online, and **`xrr_on_box_item_added` discards
  the `item_id` it is handed** and sets a whole-box dirty bit. It reports **box
  dirtiness, not item arrivals** — the identity is available and thrown away.
- **Corpses have no add hook at all** (`CAI_Stalker::OnEvent` GE_OWNERSHIP_TAKE,
  `ai_stalker_events.cpp:33`, is un-hooked). That is why
  `xrr_on_weapon_magazine_unloaded` had to be hand-written as a seam.

> **Correction to the framing:** the work is not "add detection to
> `CONTAINER_DELTA`" — actions 2/3 were never relayed, so there is nothing there
> to extend. It is *"pass the identity the box hook already has, give corpses the
> equivalent, and hook the two creation seams."*

### 3.4 Detach is TWO engine paths, not one

This decides what the detector must emit — and it is why detach cannot ride an
`ITEM_MOVE`.

| Path | When | Entities, in order |
| --- | --- | --- |
| **Section swap** (`alife_clone_weapon`) | only `typ == "scope"` **and** the weapon's section differs from its `parent_section` (`item_weapon.menu_scope`) | create addon → create weapon clone (**new id**) → destroy old weapon |
| **In-place** (`CInventoryItem::Detach`, `inventory_item.cpp:301`) | silencer, GL, ordinary attachable scope | weapon **mutated in place, id preserved**; exactly one new addon entity |

So the detector emits `ITEM_SPAWN ×2 + ITEM_REMOVE ×1` for the first and
`ITEM_STATE + ITEM_SPAWN` for the second. **No move anywhere** — which is
precisely why keeping detach a request is right.

---

## 4. Routing (Wave 2 Stage 6, folded in)

### 4.1 The send side is far smaller than the doc claimed

**In Anomaly there is essentially ONE peer-side owner→owner seam:**
`CScriptGameObject::TransferItem` (`script_game_object_inventory_owner.cpp:615`).
The Tronex funnel is **`On_Item_Exchange`** (`ui_inventory.script:3442-3443` →
`npc_from:transfer_item(obj, npc_to)`), and its five callers are `:1084`
(Donate), `:1098` / `:1100` (`Action_Move`'s **loot** arm), `:2482`
(`TMode_Sell`) and `:2526` (`TMode_Buy`). `Action_Move_All`, `LMode_TakeAll` and
`LMode_PutAll` loop over `Action_Move`.
**One C++ reroute covers all of them plus ~40 base-script call sites.**

⚠ **Anchor the reroute on `On_Item_Exchange` / `TransferItem`, not on
`Action_Move`.** `Action_Move`'s **trade** arm is a UI-cell move only —
`self.CC[bag]:TransferItem(self.CC[bag_to], obj)` — and never calls
`On_Item_Exchange`; trade reaches the funnel directly from `TMode_Sell` /
`TMode_Buy`. A veto or reroute prototyped at `Action_Move` would silently miss
**all trade traffic**. The C++ conclusion is unaffected: everything still bottoms
out in `npc_from:transfer_item`.

Corrections to the doc's three-seam list:

- **`move_item_from_to` (`UIActorMenuDeadBodySearch.cpp:22`) is DEAD CODE in
  Anomaly.** `ui_inventory.script`'s `init_mode` sets `flags.ret = true`
  unconditionally, so `CUIGameSP::StartCarBody` returns before
  `SetMenuMode(mmDeadBodySearch)`. The engine's own xrRazom comment at
  `UIGameSP.cpp:255-257` says so. **That whole row of work does not exist.**
  (That comment sits in the `CInventoryBox` overload; the corpse overload's own
  veto-return is at `:238-239`, ahead of `SetMenuMode(mmDeadBodySearch)` at
  `:247` — same conclusion, different line.)
- **A fourth seam is missing from the doc: `CScriptGameObject::TakeItem`
  (`:652`)** — it fires `GE_TRADE_SELL/BUY` with **zero xrRazom hooks** and is the
  live pickup path whenever FDDA is enabled (deployed as
  `db/mods/10_fdda_gamedata.db0`; `take_item_anim.script:35` sets
  `flags.ret_value = false` so the engine's own `SendPickUpEvent` never fires,
  then `:52` calls `actor:take_item`).
- `Game().SendPickUpEvent` has **four** static callers, not one
  (`Actor_Feel.cpp:144/:273/:318`, `script_game_object_inventory_owner.cpp:694`);
  `:318` is dead under `IsGameTypeSingle`. The feel-deny line is
  `game_cl_base.cpp:438`, not `:437`.

**Reroute list: `TransferItem`, `TakeItem`, `SendPickUpEvent`.**

### 4.2 The ownership predicate needs one addition

`parent:id() ~= AC_ID` (AC_ID = 0 = the local actor, `_g.script:51`) is correct
for parented items and **structurally blind to the parentless case** — a ground
item has `parent == nil` and falls through to LOCAL. **No predicate anywhere in
the tree answers "is this entity host-owned."** That predicate is new work and
belongs in the C++ bridge, not in four Lua copies.

### 4.3 Batching is mandatory, and N is measured

**1293 items in 326 ms** — host log 00:30:04.647–00:30:04.973, all
`parent 2011 -> 1637`, across **38 distinct frame stamps**, peaking at 74 in one
frame and tailing to single digits — plus two 228-item bursts. Not hypothetical,
not a handful. And each of those 1293 `CONTAINER_DELTA`
messages carries a full `XrrItemSnapshot` of which the TAKE reader uses only
`item_id` and `section` — so the intent shrinks as well as batches.

### 4.4 The in-flight guard, and a delete-list correction

The peer-side feel-deny has **no container analogue**:
`GlobalFeelTouch::is_object_denied` compares by CObject **pointer** and is read
only from the ground paths (`Actor_Feel.cpp:131/231/301`). Nothing stops a player
clicking an item that has not moved yet.

`s_pending_release` has exactly the right shape (per-local-id, 5 s TTL, one
writer at `:1278`) but guards the **send** side only. **Correction to the delete
list: its multiclick role cannot simply be deleted** — though *not* for the
reason the first draft gave.

The original argument was that a duplicate intent no-ops on the host
(`container_item_by_id` returns -1 at `:1079`) and the caller then schedules a
full container re-send (`:1162`), so spam-clicking a 1293-item stash becomes
repeated full pushes. **§4.4a removes that mechanism**: a duplicate click is
*contention* (the id exists, it has moved), and contention gets no corrective.
The amplification cannot occur.

**What survives is the UI argument in the paragraph above** — there is no
container analogue of the feel-deny, so nothing stops the player clicking an item
that has not moved yet. Delete `s_pending_release`'s async-destroy-reselection
role (already dead via id-keying) and **repurpose the set as the UI-facing
in-flight guard.**

Also: *"revocation machinery — never built"* is vacuous —
`grep -rni 'revocation|revoke'` across the tree returns nothing. Drop it from the
delete list rather than tracking it.

#### 4.4a Is the corrective re-send needed at all? — audited 2026-07-28

`xrr_schedule_deferred_box_send` has **six calls in five roles** (`:1335` and
`:1344` are two branches of one detach handler), **and two of those roles are not
corrective sends at all.** They must not be swept up together. The sixth row
below is the trade twin and is a different function —
`xrr_send_trader_stock(buyer, npc_host_id, /*corrective=*/true)` on a different
message — listed here because it dies for the same reason:

| Site | What it actually is | Verdict |
| --- | --- | --- |
| `xrr_rpc_npc_trade.cpp:34` (corpse), `:69` (box) | the **deferred OPEN response** — `xrr_ensure_corpse_loot` / `xrr_ensure_box_loot` spawn via `alife():create()`, which needs a server tick to materialise | **survives unchanged** — this is `CONTAINER_SNAPSHOT` answering `CONTAINER_OPEN` |
| `xrr_container_sync.cpp:1162` (TAKE unresolved) | corrective after the peer **already took locally** | **dies with routing** |
| `:1335` / `:1344` (detach fail) | corrective after the peer **already released** its pre-detach weapon | **dies with routing** |
| `:1442` (unload fail) | corrective after the peer **already cleared the magazine** | **dies with routing** |
| `xrr_trade_sync.cpp:782` (buy unresolved) | the trade twin of the TAKE case | **dies with routing** |

The code states the reason itself at `:1150`: *"This is Stage 6's failure
semantics arriving early… **Stage 6 removes the flicker by removing the
optimistic local take**; until then a visible refusal beats a silent
divergence."* And `:1442`: *"The peer cleared its magazine optimistically — send
it the real contents back."* **Both reasons are the optimism. Remove the
optimism and the reason evaporates** — nothing happened locally, so there is
nothing to snap back.

**But the mechanism has a second job nobody wrote down.** A refused intent is the
**only thing that reveals host/peer disagreement about a container's contents**.
Under routing the peer's view did not change — but it may have been wrong
*already*, and the intent is what surfaced it.

**So demote it, do not delete it** — and split by cause, which
`container_item_by_id` already distinguishes internally:

- **Contention** (the id exists but has moved — another player took it): the host
  has already broadcast the `ITEM_MOVE`, so the peer converges on its own.
  **No corrective.** `xrr_note_possession_contended` counts it, and that counter
  becomes the refusal-rate metric the routing model is judged on.
- **Divergence** (the id resolves to nothing at all): under a reliable, ordered
  fact stream this should be **impossible**. It is a real bug. **Corrective +
  loud log** — and it costs nothing, because it is the same code path as the
  open response.

That converts a routine mechanism into a detector, which is the shape the rest of
this refactor already uses.

**Consequence for §2.4:** the `CORRECTIVE` flag on the stock response survives,
but its surviving caller is the **restock resync** (`xrr_trade_sync.cpp:1263`),
not the refused intent (`:782`). And the restock is exactly the case that must
stay a **set statement** rather than a fact stream — see the ADOPT-OVER-RELEASED
ordering constraint in §2.4.

### 4.5 The ordering audit is smaller than feared

**The Tronex loot UI is already state-driven, not action-driven.**
`LMode_RefreshInventories` (`:2140`) diffs the live inventories and
**synthesises** `actor_on_item_take_from_box` from the diff (`:2172-2181`), and
`ActorMenu_on_item_before_move` (`Cond_Move`, `:915`) is an existing **vetoable**
callback. So both the answer-lands refresh and the in-flight click veto need
**zero monkey-patching**.

The ammo-aggregation hazard is softer than recorded: the Track B reference
`item_weapon.script:317` points at the **base** layer, but the **effective**
override (repo-root `gamedata/scripts/`, `00_modded_exes`) has `ammo_aggregation`
at `:444` with a **deferred** body that re-reads live state. Reading the base
layer gives the wrong conclusion.

---

## 5. Scope groups, revised

### A. Actions that become transfers

The load-bearing corrections, unchanged:

- **On the two machines that own the entity, pickup and drop are already
  id-preserving transfers.** Host log: `transfer wpn_fn2000(37732): parent 149 ->
  65535` then `parent 65535 -> 1637` — one id, and **zero** `[possess] pickup:`
  and **zero** `[possess] promote` lines all session. What is not a transfer is
  the **receive side on a machine that already holds the id**.
- **`kept=7 spawned=20` on corpse 42675 is not the number a converted
  NPC-inventory path improves.** Those are `reconcile_container`'s counters at
  the death push, and the per-item diag shows all 20 as `mapped_local=65535
  local_cse=<none> local_parent=65535` — **none could have been kept.** The
  payoff is `released=3` (two of those three are fallback-mint duplicates of the
  same weapon) and the fact that `kept=7` exists at all.
- **Two destinations have a real reason to release rather than move:**
  `CONTAINER_DELTA` 2 (detach — §3.4), and `remove_client`'s child loop on
  ENTITY_OFFLINE (the entity left the peer's world; the ids **must** be freed or
  a later re-online cannot re-adopt them).

### B. Mutation requests — **now in this wave**

The earlier verdict "Stage 6, not Wave 6" is **overridden by the user**: Wave 2
is closed, Stage 6 is folded in, so B ships here. The code reading behind the old
verdict still stands and is now just an ordering fact: none of detach / unload /
disassemble is an ownership change, so they take the `ITEM_INTENT` path and their
results come back as facts via §3.

- **Four** predicate sites, not three: `evaluate_parts` (def `:240`, check
  `:242`), `detach_addon` (`:256`/`:258`), `Action_Unload` (`:275`/`:278`),
  `func_disassembly` (`:287`/`:289`). The doc's cached `:154/:173/:185` are ~100
  lines stale.
- The disassembly refusal has a **second cause** the plan must not lose: the
  comment above it says container items lack part-conditions and vanilla CTDs on
  `pairs(nil)`. Forwarding fixes it incidentally — the host has the data.
- **Design wrinkle:** the disassembly tool lookup resolves via
  `db.actor:object(sec)`, so a host-run disassembly must check the **requesting
  peer's avatar** inventory for the tool — possible only because Wave 2 gave
  avatars real inventories.
- **Repair / upgrade of a container item is structurally unreachable**, not
  "untested / likely broken": every vanilla repair/upgrade UI builds its
  candidate list from `db.actor:iterate_inventory` alone
  (`ui_workshop.script:509`, `item_repair.script:225/248`,
  `inventory_upgrades.script:821`) and no overlay changes the scoping. The doc's
  "same shape, for free" has nothing to attach to.

### C. Quest identity — **the HOLD survives; only reanchor dies**

The user's correction is **proven right.** The swallowed fail in
delivery/measure/fate (`:1183/:1243/:1275`) covers **three** causes the code
conflates into one branch:

| Cause | Dies with Wave 6? |
| --- | --- |
| (a) the id no longer resolves at all — destroy+re-mint churn | **yes** — and per §8 it may already be dead as of Track B Stages 2–4 |
| (b) the id resolves but the entity is in a **peer's** inventory, not the host's | **no** — a location problem, not identity |
| (c) **the peer holding it disconnected**, so `release_peer_proxy` GE_DESTROYed the avatar and every child (`xrr_peer_proxy.cpp:644-656`) — `alife_object(id)` fails, landing in the same branch as (a) for an unrelated reason | **no** |

So `reanchor_task_item` (`:228`) and its three call sites die. **The HOLD stays.**
`has_item_by_id` (`:1287/:1302/:1311` — the only three sites in the file) is
correct id logic and stays.

Two siblings hold the same fail with **no** reanchor and cannot get one:
`recover_mutant_data` (`:1119`) and `RIOC` (`:1148`) store `item_id` in a
**module-local** save table, not `db.actor`'s pstor, so
`load_var/save_var(db.actor, …)` cannot reach them.

Out of scope, and easy to over-credit the verb for: `actor_has_item` / `_amount`
/ `_count` (`:1082-1099` — the actor-singleton class, confirmed verbatim against
`xrr_nearest_player_actor_gates.md` §4.2), `PASS_FUNCTORS` (`:245-249`),
`task_watch_entry` (`:254-303`), `party_item_count`, and the stage-advance halves
inside the same wrapped functions.

### D. Host-side quest consumption — **cheap, with one hard prerequisite**

Most of it already exists:

- **(a) PROVEN true.** The host's avatar really does contain the peer's
  mid-session acquisitions — Stages 2–4 park pickup / container-take / trade-buy
  / gift inside the host's avatar entity, and `xrr_record_avatar_item`'s
  `avatar_held_item()` guard (`xrr_possession.cpp:770`) is gate-verified for all
  four channels.
- **(c) the premise was wrong for five of six families.**
  `recover_mutant_data_unset`, `cleanup_recover_item_on_corpse`,
  `xr_effects.remove_quest_item` (used by **both** measure_task's and fate_task's
  `on_complete` in `tm_dynamic.ltx`) and chimera_scan's `alife_release_id` all
  remove **by id** via `alife_object` / `level.object_by_id`, not restricted to
  `db.actor` — so they **already** reach a host-side avatar-held entity. **Only
  `delivery_task`'s `remove_delivery_item` is section+`db.actor`-locked** and
  silently no-ops otherwise, ignoring the `var.item_1_id` its own accept-logic
  already writes.
- **(b) THE PREREQUISITE — and it is a blocker.** **No host→peer "your item N is
  gone" message exists anywhere in the RPC surface.** `xrr_destroy_avatar_item` →
  `xrr_release_entity` → `GE_DESTROY` → `CALifeSimulatorBase::release()` fires
  exactly two xrRazom hooks: one peer-only (`xrr_on_alife_actor_item_release`,
  early-returns on host) and one creature-only (`xrr_on_alife_entity_release`,
  which broadcasts `STATIC_RELEASED` only for all.spawn statics). `INV_ITEM_OP`
  is peer→host only.
  **So §5/D requires `ITEM_REMOVE` first. Built alone, host-side
  consumption creates a new duplicate-item desync class instead of removing one.**
- **(d)** `set_task_completed`'s peer-side `on_complete = nil` (`:795-811`)
  **stays, and becomes more central** — it is what stops the peer's local replay
  racing the host's now-authoritative removal.
- **(e)** The party-consume machinery collapses into "the host removes wherever
  the items are" — but only as a package with (b). `PARTY_ITEM_CONSUME` 0x96 then
  dies (it is the only host→peer intent in the tree).
- **Open:** both strips are **section**-keyed while the host's destroy primitive
  is **id**-keyed. When a peer holds three of one section at different
  conditions, does PeerDb hold enough to pick which, and must the host reproduce
  vanilla's removal order?

### D′. Other forced removal — including **the peer's own engine deleting items by itself**

The host-authority channel **already exists**: `alife_release_client` /
`_client_id` (`xrr_core.script:312-326`) → `RequestEntityDespawn` →
`DESPAWN_REQUEST` → `OnEntityDespawnRequest`, plus a host-only auto-broadcast for
ground items (`xrr_world_items.cpp:557-586`, wired into
`xrServer_process_event_destroy.cpp:115`). **The gap is call-site discipline, not
a missing mechanism.**

| Site | Runs on | Gated? | Verdict |
| --- | --- | --- | --- |
| **`release_item_manager.clear()`** (`release_item_manager.script:64`) | **both**, independently | **no gate at all** — unpatched vanilla in every layer | **THE CLEAN VIOLATION — staged, see below.** A 5 s repeating `CreateTimeEvent` releases anything free-standing past the 4 h / 12 h MCM threshold, off **each machine's own `items_marked_for_removal` table and its own game clock**. Host firing is fine (auto-broadcast). **The peer's independent execution silently deletes a ground item the host still owns, and nothing ever tells either side.** |
| `xrr_strip_quest_items_on_complete` (`xrr_patch_quests.script:322`) | peer only | yes (`XrrIsHost()` early-out) | **Wrong primitive.** `alife_release_id` (raw local destroy) on what are, under shared ids, host-owned entities. Also section-keyed, so host and peer can pick different instances. **Dies in stage 8** (§5/D). |
| `OnPartyItemConsume` (`:1738`) | peer only | yes | Same wrong primitive; here the *decision* is already host-authoritative (the host computed the count), only the execution is raw. **Dies in stage 8.** |
| `game_setup.script` `[remove_objects]` / `[replace_items]` (`:392`) | **both**, independently | no | Deliberate — config-deterministic and CRC-gated by the HELLO fingerprint. The downstream id-recycling symptom is already fixed peer-side (`xrr_patch_client.script:81-133`, id+section fingerprint). **Not converted; recorded.** |
| `safe_release_manager` (host, vanilla) | host | n/a | Bypasses `xrr_release_entity` for the raw `sim:release`, but switches offline first, so it avoids the UAF class. **Audit-only.** |
| `set_task_completed` (`:795-811`) | peer | yes — **nils the whole `on_complete` condlist** | **Already correct**, and it is *why* the two strip functions exist. Becomes more central under routing. |
| `xrr_patch_workshop.script:34` `host_release` | peer | yes | **Already the target pattern** — NPC-owned ingredients route via `RequestEntityDespawn`. |
| sleepbag / tent pack-up (`xrr_patch_common.script:446`) | peer | yes | Already the target pattern. |
| `actor_on_stash_remove` cancel (`xrr_patch_client.script:756`) | peer | yes | Already the target pattern (peer suppresses, host acts) — **and the model for the `release_item_manager` fix.** |
| `release_shadow` (`xrr_net_client.script:20`) | peer | n/a | **Deliberate exception** — shadows are peer-local, the host has no record. |
| `tasks_pump_station_defense.script` `cleanup()` (`:147`) | ? | **indirect only** | Host-safety depends on *two other files'* gating staying intact. Worth an explicit guard. |

**One site cannot simply be gated off:** the peer half of `game_setup` is what
makes the peer's `[remove_objects]` set match the host's. Turning it off needs
`STATIC_LIVE_SET` to cover the class, which it partly already does — a separate
ticket, not a Wave 6 stage.

**The `release_item_manager` fix, and why it belongs in stage 5.** Under the fact
channel the host's own release already becomes `ITEM_REMOVE` and reaches every
peer, so the peer's copy of the timer has nothing left to do: **peer-session-gate
`clear()` and stop.** That is the same shape as the `actor_on_stash_remove`
cancel already in the tree (peer suppresses, host acts). Gating it *before*
`ITEM_REMOVE` exists would be safe but pointless — the peer would simply stop
cleaning up items the host also never announces the removal of — so the gate that
proves it is the one where the removal actually arrives.

**Reachability is unverified and decides whether this is live or latent** — see
§8 item 13. `clear()` is armed from `on_game_load`
(`CreateTimeEvent(0,'release_item',5,clear)`, `:45-47`), and a peer joins through
the fresh-newgame flow rather than a save restore
(`peer_transition_is_fresh_newgame`). If `on_game_load` does not fire there, the
timer never starts on a peer and the whole finding is latent.

### E. The exit criterion — **DECIDED: previous state, minimal**

**The avatar corpse returns to its pre-Stage-3 state: the loot UI opens, the
inventory shows empty.** Delete the 11-line `IsInvOwner` wrap
(`xrr_patch_inventory.script:102-111`) and stop. **No C++ suppression of the
search trigger** — the empty window *is* the accepted state, exactly as before
Stage 3.

Verified: the wrap is load-bearing for exactly one thing — `ParseInventory`'s
`IsInvOwner` branch (`ui_inventory.script:587`). The other two call sites (`:498`
name/icon, `:1420` weight) are cosmetic. Deleting it does **not** close the
window (the C++ trigger is clsid-blind: `Actor.cpp:2026`, `ActorInput.cpp:628`)
and does **not** touch the sync layer (`xrr_request_container_open` fires from
`UIGameSP.cpp:232` before any Lua predicate; `xrr_reconcile_container` already
treats an avatar corpse like any corpse).

Consequences to record:

- `xrr_track_b_possession.md` §4.1 death settlement returns to **correct-but-unexercised**, its pre-Stage-3
  state — a reversion, not a new regression.
- It **removes** the stale-item dupe surface documented at
  `xrr_track_b_possession.md:1355-1357`, which existed only because Stage 3
  opened looting.
- **Separate required work item:** the host runs `xrr_ensure_corpse_loot` on
  whatever id a peer names with `kind == 1` (`xrr_rpc_npc_trade.cpp:28-35`) with
  **no player-dummy guard** — i.e. corpse-loot *generation* against a player.
  Reverting the wrap does not close that. **Deliberately deferred to stage 9**, so
  the wrap removal and the guard land in one gate — even though the code it
  touches belongs to `CONTAINER_OPEN` (stage 6). If stage 6 ships well ahead of
  stage 9, move it forward rather than leaving the hole open in between.

---

## 6. The folded-in fixes

### 6.1 T1 + T2 + T3 — one defect, one false premise

**The premise: "flCanSave=FALSE means the engine handles the avatar for free."
For avatars it is false.** So xrRazom compensates by explicitly destroying
avatar-held entities at teardown — and routes that destroy through the
**gameplay** event path, which is network-hooked.

**Q1 — does a stale `xrr_avatar` survive a save? YES, definitively.**
`CSE_ALifeCreatureActor::can_save()` returns hard `true`
(`xrServer_Objects_ALife_Monsters.h:350`); `CXrrPeerAvatar` registers as that
class (`object_factory_register.cpp:260`); the save filter skips only
`!can_save() / redundant() / ID_Parent != 0xffff`
(`alife_object_registry.cpp:60-79`); `CALifeObjectRegistry::load` has **no
filter** (`:136-152`), and `alife_storage_manager.cpp:150-160` then re-runs
`PerformIDgen(id)` for every loaded object; **no xrRazom load-time sweep exists**
(grep-verified); and nothing releases the avatar before the host writes a save
(`xrr_net_level_change.cpp:370-372` and `:595-597` both explicitly decline, on
the flCanSave argument).

**Why you have never seen one:** `can_switch_online(false)` is set at spawn and
`m_flags` is serialized, so `try_switch_online` bails — **the resurrected avatar
is a permanently-offline, invisible CSE that still burns its id.**

The log gives a two-armed controlled experiment, stronger than an absence
argument: after the transition autosave reload, ids `42618` / `42625` (both
`sec=xrr_avatar`) and `42290` / `42532` (both `parent=42618`) came back as
`lease grant: id N already taken locally` — while `42616` and `42579`, **the two
that `begin_level_teardown` did release**, were re-issued to brand-new mirror
spawns. Released → free and reused; unreleased → collided.

**Q2 — when do T2/T3 fire?**

| | Fires on | Verdict |
| --- | --- | --- |
| **T2** (`begin_level_teardown` → `release_weapon`) | **host level transition** (2× in the session) and **host save-load** (1×). Never harmfully on a peer — `xrr_on_world_item_destroy` early-returns on `!is_host()`. | **Not OK** — exactly the case the user flagged |
| **T3** (`release_peer_proxy` child cascade) | **peer disconnect only** (`xrr_net_manager.cpp:542` is the sole live caller; the Lua `ReleasePeerProxy` binding has zero callers) | **OK** — the avatar is genuinely going away |

Your instinct splits correctly.

**Q3 — is the release loop needed? Your hypothesis holds, but two of the three
arguments for it are wrong and must not go in the commit message.**

- `begin_level_teardown`'s own comment is **refuted at the line**: "leaving weapon
  items live and parented to their stalker when level teardown fires setDestroy"
  is the **ordinary vanilla state** — every NPC holds a weapon at every unload —
  and `xrServer::Perform_destroy` (`xrServer_sls_clear.cpp:29-40`) already
  rejects children then destroys parent-last. `"incorrect destroy sequence"` is a
  bare `Msg` with no action attached (`xr_object_list.cpp:139`; the
  `R_ASSERT(false)` under it is inside `#if 0`).
- **But "same end state" is NOT proven.** `xrServer::entity_Destroy`
  (`xrServer.cpp:869-887`) frees the CSE only when the entity is **not
  alife-controlled**, and `SLS_Clear` never touches the alife object registry —
  while `release_weapon`'s guard only ever fires on entities that **are** in that
  registry. The two paths differ in exactly the thing that matters. They converge
  only *because* `CALifeSimulatorBase::create` sets `m_bALifeControl = false` for
  a `!can_save()` object (`alife_simulator_base.cpp:249-253`) — i.e. as a
  **consequence of fixing T1**, not as an independent justification.
- **And there IS a hard crash in that window:** `CLevel::ClearAllObjects`
  (`Level_network.cpp:535-585`) `GE_OWNERSHIP_REJECT`s every parented CObject in
  a `while (ParentFound)` loop and then `FATAL("pObj->H_Parent()==NULL")` in
  single-player — a **release-build FATAL**, not a debug assert. It does not
  weaken the deletion case (the loop is generic; every vanilla NPC's weapon goes
  through it) but **any gate must watch for that FATAL.**
- **On the quit-to-menu path — the exact scenario the disputed comment was
  written for — `begin_level_teardown` today runs only via phase 2**
  (`xrr_on_level_objects_removed`, called *after* `remove_objects`). **It cannot
  be preventing the crash the comment describes.** That is the strongest argument
  for deletion, and it is not the one the comment gives.

**Q4 — the two classes genuinely differ.** Mirror NPCs are
`CSE_ALifeHumanStalker`, whose `can_save()` resolves to
`CSE_ALifeObject::can_save()` and honours the flag. Corroborated quantitatively:
109 mirror spawns on that peer and **6 lease collisions after reload, all six
avatar-linked — zero mirror-NPC ids collided.** The six
(peer log `:15413-15418`) are 42625 and 42618 (the two `xrr_avatar` mirrors),
42624 and 42617 (**the id each avatar spawn silently draws next** — absent from
every other line in the log, and every non-avatar-adjacent id in the same
contiguous spawn run is *not* in the collision list), and 42290 and 42532 (the
avatar-held fallback weapons). Add that second draw to stage 0's silent-mechanism
list: **whatever consumes the avatar's neighbouring lease id logs nothing.**

> **ANSWERED by stage 0 (2026-07-28): it is a `device_pda`.** The avatar spawn
> path draws **two** lease ids — the `xrr_avatar` CSE and its PDA child — and
> nothing had ever logged the second. Measured 6/6 avatar windows drawing exactly
> 2 ids with the second always `device_pda`, against every NPC-mirror window
> drawing exactly 1 (`draw-trace(avatar-mirror-spawn) MINT-SITE #2: … section=device_pda`).
> Both peers then reconcile to **6 collisions, 6 explained, zero unattributed**:
> 2 avatars + 2 PDAs + 2 fallback weapons. So the stale-avatar subtree T1
> resurrects is **three ids wide per avatar**, not one — which is what stage 2
> has to free.
>
> Two sub-findings worth keeping: `spawn_weapon_entity` draws exactly 1 id per
> window (107/107), so there is no hidden second draw there; and the earlier
> `31555` outlier is closed by absence, not by explanation — it does not recur.

**Q5 — the folded fix, in this order (hunk order is load-bearing):**

1. **Fix `can_save` first.** `CSE_ALifeObject`'s ctor does `m_flags.one()`
   (`xrServer_Objects_ALife.cpp:374`), so `flCanSave` is TRUE by default and
   nothing clears it on the real actor — **deferring
   `CSE_ALifeCreatureActor::can_save()` to the base is behaviour-identical for
   vanilla actor persistence.** One line, or a small `CXrrPeerAvatar`-level
   override if zero vanilla surface is wanted.
   ⚠ `can_save()` also decides **alife control**
   (`alife_simulator_base.cpp:249-253`), and the two xrRazom spawn sites set the
   flag on **opposite sides of `switch_online`** (`xrr_peer_proxy.cpp:526-534`
   *after*, deliberately — its comment says "so it's save-path only, never the
   create() `m_bALifeControl` branch"; `xrr_mirror_spawn.cpp:162-170` *before*).
   Evaluate against both orderings and against `entity_Destroy`'s
   `m_bALifeControl` branch.
2. **Then delete `begin_level_teardown`'s weapon release loop.** Not before —
   today it is an *accidental partial workaround* for T1 on the **peer** (and a
   race, not a mechanism: on the host the release and the save are inside one
   synchronous `change_level` with no `ProcessGameEvents` between, so it
   contributes nothing there and its only observable consequence is the bogus
   REMOVE).
3. **Keep the torch's `enable(false)`.** Its real obligation is a
   **release-build** `R_ASSERT(attached_objects().empty())`
   (`attachment_owner.cpp:52`), separable from its destroy. Do it as a **new
   teardown-only helper** — `release_torch` has six call sites and editing it
   changes five other behaviours. `release_prop` destroys no entity at all
   (`remove_child` only).
4. `release_weapon`'s **other call sites are untouched** by a loop-only change:
   `xrr_mirror_registry.cpp:115`, `xrr_mirror_spawn.cpp:323`,
   `xrr_world_items.cpp:705` (dying anyway in Stage 1).

**Gate:** host + 2 peers, both armed; host transition, host save-load, peer
disconnect. PASS = zero `FATAL("pObj->H_Parent()==NULL")`; **zero `lease grant:
id N already taken locally` naming an `xrr_avatar` id or one of its children**
after the reload; no new "incorrect destroy sequence" lines.

> **Two corrections to this gate, from the stage 1 run (§7.2.2).**
>
> 1. **"Zero `WorldItemRemove BLOCKED`" is struck** — it was measured at 4 and 14
>    in two ordinary sessions and tracks how much container looting the players
>    did, not correctness (every blocked item was destroyed correctly by the
>    container channel in the same millisecond). Gating on it would fail a good
>    build.
> 2. **The avatar-subtree collision count is the RIGHT metric and it is live: 8
>    lines / 4 unique ids** (avatar + PDA + **two** fallback weapons), measured
>    2026-07-28. Unlike stage 1, stage 2 has a real number to drive to zero.
>    Expect it to clear the avatar and PDA; the two fallback weapons are stage 3's
>    duplication bug and may survive stage 2.
>
> Also: Q5 item 4's reference to `xrr_world_items.cpp:705` as a `release_weapon`
> call site is **resolved** — stage 1 deleted that arm.

> **Reframing for MEMORY:** this family is filed under "stale-mirror ORDERING".
> For T1/T2/T3 that is wrong — the ordering is fine. **The defect is that xrRazom
> routes a TEARDOWN destroy through the GAMEPLAY destroy event**
> (`Process_event_destroy`, network-hooked at `:115`) instead of leaving it to
> the teardown destroy (`SLS_Clear` / `Perform_destroy`, not hooked at all).

### 6.2 T8 — `s_pending_peer_destroys` fingerprint *(quick, folded in)*

Raw ids held across a frame, no fingerprint, **no logging at either end** (`:442`
enqueue, `:258-259` drain). Add the id+section fingerprint the
`safe_release_manager` queue already needed for the same class
(`engine_deferred_id_keyed_queues`), plus the enqueue/drain `Msg` pair. The verb
needs the exemption regardless (§1 duty 2).

### 6.3 T9 — grenade mirror `flCanSave` *(one line, folded in)*

`xrr_mirror_spawn.cpp:577` is the only parentless mirror spawn of eight that does
not set `flCanSave = FALSE`. Narrow window, one line, do it for uniformity.

### 6.4 Other F-sweep findings — separate tickets, not this wave

`T4` container-mirror items savable in a **static** box (`local_id = host_id` at
`:744`, and pass 3 never clears the flag); `T5` the Lua spawn gate's three
openings (`id_parent == 0` exempt, `create_ammo` and `clone_weapon` unbound, and
`_G.alife_create` forwarding **any** non-nil parent to the ungated alias —
strictly wider than the C++ rule); `T6` `clone_weapon` leaking a CSE and a lease
id; `T7` `apply_inventory_payload`'s release-before-spawn (**absorbed by §2.5**);
`T10` `XrrIsHost()` true on an orphaned peer (Lua only — the C++ sites fail
**closed** via `is_session_active()`).

**Sound already, do not "fix":** `move_to_dead`; `release_ground_item`'s
free-standing guard (**doing real work** — but note it is situational, not a
design guarantee: the same id on the same channel blocked twice and passed once
in one session, depending only on whether the local copy happened to be parented
at that instant); the adopting mints; `pending_restore`; the statics drains;
session teardown (`xrr_world_items_clear`, `end_session`, `xrr_trade_sync_clear`
release **nothing**; `xrr_mirror_map_release_all` and `destroy_session_mirrors`
**no longer exist**); the mirror torch's temp-CSE dance (**refuted** —
`Spawn_Write` carries the concrete id, so `Process_spawn` re-reserves rather than
drawing a second lease id).

---

## 7. Stages

Each stage is one commit with its own in-game gate and deletes what it replaces.
The game stays playable co-op after every stage.

| # | Stage | Wire | Deletes |
| --- | --- | --- | --- |
| **0** | ✅ **SHIPPED + gate-PASSED 2026-07-28.** **Instrumentation + `xrr_move_item`, called from nowhere.** Msg on `s_pending_peer_destroys` enqueue+drain; a capped per-item diag in the reconcile's surplus loop; one Msg in `apply_inventory_payload` (it logs **nothing at all** today); arm `xrr_diag_note_released_id` from `xrr_release_entity` itself — today only the ghost-static drain arms it, so `ADOPT-OVER-RELEASED` **cannot fire** for the container surplus loop or the NPC-inventory clear. Host console `xrr_spike_move`. | none | nothing — **stated, not disguised.** Three of the mechanisms this wave touches are silent today; building against that is how the last three wrong theories happened. |
| **1** | ~~**Death drop:**~~ **Host-detach-to-world.** Replace `try_link_existing_world_item`'s silent `return false` with the verb, after moving its resolve to `xrr_server_entity`. **Renamed 2026-07-28 — "death drop" was measured to be the wrong name for it, see §7.1.** RUNTIME `WORLD_ITEM_SPAWN` caller only; the join bulk deliberately keeps the refusal. | none | the `source_npc_id` → `release_weapon` arm (measured inert — §7.1) |
| **2** | ✅ **SHIPPED + gate-PASSED 2026-07-28 (`0ebd30605`).** **T1/T2/T3 folded fix** (§6.1), in the stated hunk order. **T9 folded in; T8 was already done in stage 0.** Plus one hunk the gate forced — see §7.4. | none | `begin_level_teardown`'s weapon loop |
| **3** | ✅ **SHIPPED + gate-PASSED 2026-07-28 (`c889bbf4c`).** **Mirror-weapon fallback stops duplicating.** Extend `avatar_already_holds_desired` to NPC mirrors and fix its host-id/local-id predicate bug; make the match id-keyed. **The measured dup window was post-apply, not activation — see §7.5; a third hunk (snapshot settle window) closed it.** | none | the duplicate-mint path for snapshot-fed mirrors |
| **4** | ✅ **SHIPPED + gate-PASSED 2026-07-28**, in two commits with a gate each. **4a** (`dae2baabf`) = Wave 3: the object resolvers answer by identity, the map stays as a `MAP-DIVERGENCE` probe, and the grenade link moves to `xrr_grenade_link.{h,cpp}` — see §7.6. **4b** = Wave 4: the map is deleted, ~60 call sites collapse, the two membership answers become world-state tests — see §7.7. | none | **the map** |
| **5** | **⚠ READ §7.3 FIRST (stage 1 carry-forward). The fact channel.** `ITEM_SPAWN` / `ITEM_MOVE` / `ITEM_REMOVE` / `ITEM_STATE`, the two creation seams (§3.2), and the corpse add hook. Retire the world/container/trade **fact** messages in place (the intent halves live until stage 7 — §2.3). **Also: peer-session-gate `release_item_manager.clear()`** (§5/D′) — the host's release now arrives as `ITEM_REMOVE`, so the peer's own auto-cleanup timer has nothing left to do. | **proto bump** | the universal `xrr_suppress_world_item` arm; the **world-item-channel role** of the three private suppression maps, incl. `xrr_suppress_if_container` — **not** the container map itself (§2.6); the box-push debounce family; **the peer half of `release_item_manager`** |
| **6** | **`CONTAINER_SNAPSHOT` + `CONTAINER_OPEN`** and the unified reconcile (§2.5). `JOIN_WORLD_ITEMS` keeps its slot and gets the snapshot encoding + chunking, still additive (§2.4a). **Also: rename `INV_ITEM_OP` → `ITEM_INTENT` (§2.2a) and add `XRR_PARENT_HOST_ACTOR` so a bare `0` — a RELATIVE id — stops appearing on the wire (§2.2b)** — its three ops ARE the fact family one direction earlier, and the name is the only thing hiding the intent/fact split. Naming only: §2.2a says why the two channels must both survive. | same bump | **3** bulks → 1; 2 open messages → 1; `apply_inventory_payload`; **`write_item_fields` + `XrrWorldItemWire`** — they must die *here*, not in stage 5: `xrr_send_join_world_items` (`:609`) and `xrr_handle_join_world_items` (`:940`) are their **second** caller pair, so deleting them a stage early leaves the join bulk with no encoder and stage 5's own gate fails at join |
| **7** | **`ITEM_INTENT` + routing** (§4) — **runs as stage-6 commits 4a/4b/4c, resliced 2026-07-30, see §7.18** (an op's sender-exclusion dies with its prediction, never earlier). Reroute `TransferItem`, `TakeItem`, `SendPickUpEvent`; batch; the in-flight guard is built fresh (commit 0 deleted `s_pending_release`). | same bump | the sender-exclusion layer; the optimistic mutations and their **contention** correctives — **the divergence corrective survives as a detector, and the two `CONTAINER_OPEN` responses were never correctives at all** (§4.4a); the disassembly refusal + `ui_xrr_disassemble_take_first` |
| **8** | **Host-side quest consumption** (§5/D) — **requires stage 5's `ITEM_REMOVE`.** | none | `xrr_strip_quest_items_on_complete`, `OnPartyItemConsume`, `PARTY_ITEM_CONSUME` 0x96, `reanchor_task_item` |
| **9** | **`IsInvOwner` wrap removed** (§5/E), plus the `xrr_ensure_corpse_loot` player-dummy guard. | none | the 11-line wrap |

**Stage 0 gate result (2026-07-28), two sessions, host + 2 peers then host + 1 peer:**
the spike moved a mirror-held `wpn_vintorez` to the ground and it survived
(duty 2's exemption and duty 4's `forget_weapon_item` both fired, and the moved id
never appears in a `RELEASE` drain); `s_pending_peer_destroys` answered §8 item 2;
`apply_inventory_payload`'s `to_release` measured **0 across 340 applies**, so the
T7 release-before-spawn ordering hazard is **not reachable** on this channel;
`ADOPT-OVER-RELEASED` fired 4 (capped) with a census tail; zero
`WORLD-BUILD DIVERGENT`, zero FATALs, zero stack traces, zero fingerprint
mismatches. **One deviation:** the "1 adopt fallback per peer" the gate expected to
persist read 0 in run 1 and 6 in run 2 — it moves with gameplay, so it is not a
stable invariant and stage 1 must not gate on it.

### 7.1 Stage 1 prep findings (2026-07-28) — read before gating it

All measured from the three archived stage 0 peer logs (`C:\Users\riabk\wave6-s0`),
before any stage 1 code existed. Two of them overturn things this plan and the
stage 1 prompt asserted.

**1. A death drop does NOT reach the branch stage 1 replaces.** The host drops
the active weapon *before* pushing the corpse's contents
(`death-drop hook: finalizing corpse id=N after active-item drop`), so the
dropped weapon is absent from the corpse snapshot and its host id is **free** on
the peer when `WORLD_ITEM_SPAWN` lands. It adopts cleanly today —
`[LSS] Spawning object [wpn_groza35065][wpn_groza][35065]`, i.e. the host id
itself. `try_link_existing_world_item` finds nothing at that id and returns false
via the `!existing` arm, not the parented arm.

The branch stage 1 replaces needs the peer to hold an entity **at the host's id
AND parented** at SPAWN time. That is the *reverse* order: the peer adopts host
ids into a corpse/container mirror first (`adopt=37926 -> got=37926 into=34504`),
and the host *then* takes one of those out and drops it. **Repro: the host loots
an item out of an NPC corpse and drops it, with the peer nearby.** Stage 1 is
still correct and still the right change — it is just not the death-drop path.

**2. The adopt-fallback counter cannot gate this stage — it is already 0.** The
prompt's "1 / 0 / 6 across three runs" conflates two different log lines:
`host_id=N taken locally` (`xrr_mirror_map.cpp:116`, the adopt fallback) reads
**0 / 0 / 0** across all three stage 0 peer logs, and the gate script's own saved
`report-run1.txt` records `CHANGED adopt fallback 1 -> 0` on both peers. The
**6** is `lease grant: id N already taken locally` (`xrr_id_space.cpp:620`) — the
avatar + PDA + fallback-weapon subtree of §6.1 Q4, unrelated. Judge stage 1 on
the deliberate repro above, per item, never on a session count.

**3. The `source_npc_id` → `release_weapon` arm was inert, and the deletion fixes
nothing.** `move_to_dead` erases `m_weapons[client_id]` before the corpse push
and says so at the line, so the lookup always missed. Measured: all 84–115
`release_weapon` firings per session came from `remove_client` (EntityOffline,
singletons) or `begin_level_teardown` (three bulk bursts); **zero** from this
arm, and none fired anywhere in the death bursts. The deletion removes a
**hazard**, not a bug: a *live* mirror dropping via the engine's single-item rule
reaches the same arm, and `release_weapon` `GE_DESTROY`s whatever the entry names
with no parent check (§1 duty 4).

**4. Task 0 is instrumented, not answered.** The cheap experiment is in
(`CInventory::UpdateDropItem` — the emitting `GE_OWNERSHIP_REJECT` line — plus
`CStalkerActionDead::execute` and its `can_drop_active_weapon()` result, all
mirror-gated). What the logs *prove* so far is only **timing**: the ~20
`cause=external` detaches per peer per session coincide with the host's death
burst to within ~40 ms, every ejected item is that mirror's single
fallback-mint weapon, and the corpse censuses `listed=0` immediately after. That
is consistent with `CStalkerActionDead` → `SetDropManual` →
`CInventory::UpdateDropItem`, and consistent with the corpse's re-enabled brain —
but coincidence in time is not identification, and it stays open until the
`dropmanual detach` line and a `cause=external` enqueue land on the **same id**.

### 7.2 Stage 1 gate run (2026-07-28) — Task 0 answered, Stage 1 dormant

Host + 1 peer, both on the same build. **Clean**: `fingerprint_mismatch=0`,
`WORLD-BUILD DIVERGENT=0`, `FATAL=0`, zero stack traces, adopt fallback 0,
`RemoveBLOCKED=4` (top of the pre-existing 1–4 band, not an increase).

**Task 0 — ANSWERED, and it is an identification, not a coincidence.** 20/20
`dropmanual detach` lines matched a `cause=external` enqueue **on the same id**,
0 unmatched, all from mirror corpses. `CStalkerActionDead::execute` ran **29×**
on mirror corpses with `can_drop_active_weapon() == 1` **every time**. So:

- `move_to_dead`'s stated reason ("a dead NPC has no brain so
  `CStalkerActionDead` never runs") is **false**, as §8 item 1 suspected.
- §8 item 1's own leading candidate — that the no-eject rested on
  `fl_death_anim_on` never being set — is **also false**. The gate never blocks.
- The host ran its own death drop **20×** in the same fight. **One decision,
  made twice**, and the peer's copy was only invisible because
  `s_pending_peer_destroys` swept it in ~12 ms.

**Fix (this stage): the peer-side death planner is cut by ROLE, not identity.**
`CAI_Stalker::shedule_Update`'s mirror cut now also takes
`xrr_is_peer_session() && !g_Alive()`. Mirror-ness is the wrong key twice over —
`move_to_dead` clears `m_client_ids` at the instant the corpse appears, and a
mirror-only test would leave the peer's own alife-spawned corpses planning
anyway. Host and solo are untouched (`xrr_is_peer_session()` is false), which
matters: the host's `CStalkerActionDead` is the *legitimate* producer of the
death drop, so ungating it globally would delete death-drop loot from
single-player.

> ⚠ **Expected consequence, do not misread it next run.** Those 20 sweeps were
> **the whole of `s_pending_peer_destroys`'s real work** (20/20 releases). With
> the planner cut, its release count should drop toward **0**. §7's gate item 5
> says a drop to 0 means "investigate rather than celebrate" — here it is the
> intended effect of this change, not an upstream regression. The queue itself
> stays (it is the catch-all for any peer-side eject from a non-actor parent).
> The corpse's weapon now stays parented and is cleaned by the reconcile's
> surplus pass instead — which is the model `move_to_dead` already describes.

**Stage 1 itself never executed**: `verb MOVED = 0`, `verb refused = 0`. The
branch was not reached, and §7.1's repro was wrong too.

**7.2.2 Re-run with the role gate (2026-07-28) — PASSED, user-verified in game.**

| | before | after |
| --- | --- | --- |
| `CStalkerActionDead::execute` on peer corpses | 29 | **0** |
| `dropmanual detach` | 20 | **0** |
| `peer-destroy … -> RELEASE` | 20 | **0** |
| `surplus release … why=not-in-host-set` | 1 | **9** |

The 9 are exactly the fallback mints (lease-band ids, all `wpn_*`, all parented
to corpses). **The cleanup handed off from `s_pending_peer_destroys` to the
reconcile's surplus pass** — the model `move_to_dead` always described. User
confirmed in game: no duplicates, corpse contents identical on host and peer.

**Stage 1 is dormant, not untested:** `worlditem-link census` read **420 calls,
PARENTED = 0**, `no_entity=403` (96 %), `free_standing=17`. The precondition does
not occur on this channel at all.

Two counters moved; both attributed, neither a regression:

- **`WorldItemRemove BLOCKED` 4 → 14.** Every blocked item was destroyed
  correctly by the container channel in the same millisecond (`cause=xrr-release`
  → `entity gone`), and two `bolt_bullet`s were destroyed with **no** world REMOVE
  at all. The container channel is authoritative here; the world channel's refusal
  is redundant. ⚠ **This counter measures how much container looting happened, not
  correctness — it is not a valid gate criterion** (same defect as §7.1's
  adopt-fallback count). See the stage 2 note in §6.1 Q5.
- **Lease collisions 6 → 8.** Fully attributed: avatar `34557` + PDA `34556` +
  **two** avatar-held fallback weapons (`34518`, `34488`). The peer swapped
  weapons and the avatar accumulated a second fallback mint. That is **stage 3's**
  bug, and it widens §6.1 Q4's stale avatar subtree from 3 ids to 4.

**7.2.1 The real blocker: `WORLD_ITEM_SPAWN`/`REMOVE` conflicts with this
architecture.** They are *creation and destruction* facts being used to express a
*parentage transition*. When the host takes an item off a corpse and drops it,
the peer receives REMOVE(N) then SPAWN(N) as two unrelated events and
**destroys + re-mints the entity** — the exact destroy+re-mint the shared-id
invariant exists to eliminate. Measured on `wpn_ak74` id 34999:

```
17:37:40.474  WorldItemRemove: unmapped host=34999 - identity verified
17:37:40.474  WorldItemRemove BLOCKED: local=34999 parent=34038
17:37:40.499  peer-destroy DRAIN id=34999 ... -> kept (entity gone)
17:37:44.609  [LSS] Spawning object [wpn_ak7434999][wpn_ak74][34999]
```

4.1 s apart. **The REMOVE destroys the very precondition the SPAWN's verb call
needs**, so on this channel the verb can never have a caller. That is §2.3's
`WORLD_ITEM_REMOVE` row arriving as a measurement: "four causes with no way to
tell them apart" — here the cause was *"the item moved into an inventory"*, and
the channel can only spell that REMOVE.

**Consequence for the stage order.** Stage 1 is a **correct but dormant
primitive**; its first real caller is `ITEM_MOVE` in **stage 5**, not
`WORLD_ITEM_SPAWN`. Two independent things must land before the branch is
reachable at all: stage 5's cause split (so a move stops being spelled REMOVE),
and snapshot-fed mirror inventories (**stage 3**) so the peer holds the *host's*
id rather than a lease-id fallback mint. The `worlditem-link census` added here
measures `PARENTED` directly, so that reachability stops being a guess.

### 7.3 CARRIED INTO STAGE 5 — do not lose these

Three debts from stage 1. All three are invisible in the code and in the stage
table; this is the only place they are written down.

1. **The death drop still rides `WORLD_ITEM_SPAWN`, unchanged.** Stage 1 changed
   nothing about it: the host still drops the weapon, still broadcasts SPAWN, and
   the peer still runs `spawn_ground_item` + adopts the host id. The stage was
   named "death drop: detach-to-world" and did not touch the death drop. **Stage
   5 is where that path actually moves onto `ITEM_SPAWN`/`ITEM_MOVE`.**
2. **`WORLD_ITEM_REMOVE`'s cause split is the load-bearing half, not a cleanup.**
   §7.2.1 measured the failure directly: host takes an item off a corpse and
   drops it → REMOVE(N) then SPAWN(N) 4.1 s apart → the peer destroys and
   re-mints a shared identity. Splitting REMOVE by cause is what stops that, and
   it is also what gives the verb its first caller. Do not let it become "phase
   two" of stage 5.
3. **`xrr_move_item`'s world arm is UNEXERCISED and must not be treated as
   proven.** The call site in `try_link_existing_world_item` is live but dormant —
   measured 420 calls / `PARENTED=0` over a full session, so it has never once
   run in anger. Kept deliberately (user's call, 2026-07-28) because stage 5
   needs exactly it. **Stage 5's gate is its first real test**; budget for it
   failing there rather than assuming stage 1 validated it. The other two arms
   (owner→owner, ground→owner) have never executed either.

### 7.4 Stage 2 gate record (2026-07-28) — passed on run 2; run 1 forced a fifth hunk

Shipped `0ebd30605`. The four planned hunks landed as specified (§6.1 Q5 order;
`can_save` deferred at the class — both avatar spawn sites clear `flCanSave`
only *after* `spawn_item`'s synchronous `register_object`, so the
`create()` `m_bALifeControl` branch is untouched at both orderings, and stale
avatars in pre-fix saves self-heal one save-cycle later because their saved
`m_flags` already carries `flCanSave=FALSE`).

**Run 1 (19:04): primary metric passed, one gate item failed.** Lease-grant
collisions 0/0/0 (baseline 0/6/11 — the two fallback-weapon ids cleared too,
not just avatar+PDA), `H_Parent()==NULL` 0, destroy-seq 0 — but
`fingerprint_mismatch` read **25** on peer 1 and **4 recycled free-standing
ids (live `xrr_squad_beacon`) were wrongfully released**: the first live
firing of the hazard T8's fingerprint was built to watch. Mechanism (from the
log + drain source, not conjecture): `xrr_world_items_reset_maps`' queue purge
runs at LOAD_LEVEL receipt, BEFORE `net_Stop`'s bulk destroy; the bulk destroy
refills `s_pending_peer_destroys` with ~2800 externals; entries survive into
the new world; fresh mints recycle the hottest ids — which stage 2 itself made
the ex-mirror weapons/torches (pre-stage-2 their enqueues landed *before* the
purge point, which is why mismatch was always 0 until now). **Fix = phase-2
purge** (`xrr_world_items_drop_stale_peer_destroys` from
`on_level_objects_removed`), the same two-phase pattern as the mirror id maps.
In-session fingerprint *enforcement* stays deferred, unchanged from stage 0.

**Run 2 (19:21): full pass.** Purge fired 2×/peer (one per unload), mismatch
0/0/0, released 0/0/0, collisions 0/0/0, all FATAL classes 0. Benign
asymmetry for the record: peer 2's transition-1 census read `ours=1331` (vs 16
on peer 1) — a static-reconcile release burst, all drains kept; the known
non-deterministic reconcile volume, not a stage effect. Torch arm genuinely
exercised both runs (`device_torch` entries parented at unload, no
`R_ASSERT`). Logs: `C:\Users\riabk\wave6-s0\logs-stage2-run{1,2}-2026-07-28\`;
gate script gained SECTION 7 (collision classifier) + the `S2` purge marker.

### 7.5 Stage 3 gate record (2026-07-28) — passed run 1; the dup window was not where §6.1 put it

Shipped `c889bbf4c`. Measuring the baseline (stage-2 archives, via the gate
script's new SECTION 8 detector) before coding found the real mechanism: **the
duplicate mint fired 0–2 ms after `inventory apply` for essentially every
snapshot-fed NPC** (~40–65/peer per join wave) — apply's items exist as CSEs
adopting host ids but are not yet online/in `m_all`, and the queue entry is
already consumed, so `npc_inventory_pending` read false and the drain minted.
The activation window the stage line implied is real but marginal; A2's
"surplus release" counter (~10/session) was the corpse reconcile silently
scrubbing these dupes at death, which is why corpses always looked clean.

Three hunks: **(1)** `SETTLE_MS` (3000) post-apply window inside
`XrrNpcInventoryQueue::has_pending` — the avatar side's `GEAR_INFLIGHT_MS`
mechanism applied to NPC snapshots; below `ACTIVATE_TIMEOUT_MS` (6000), and
apply's `rearm` refreshes the arm deadline so it cannot lapse inside the
window. **(2)** `owner_already_holds_desired` (renamed from `avatar_…`) now
defers the mint for every mirror class AND the deadline last-resort mint
(held-but-stuck → the timeout diagnostic, not a duplicate). The old gate's
predicate bug: it fed a **local** id to host-id-keyed `is_player_dummy`, so it
never fired on a peer — audit of the other five call sites found them all
genuinely host-domain. **(3)** `find_desired_item` — id-keyed entry
resolution (bound `item_id` first; section only binds/re-binds, incl. after a
snapshot re-apply replaces the bound entity), shared by
`reconcile_active_weapon` and the guard so they cannot disagree.

**Gate run 1 (19:57, host + 1 peer): PASS.** Post-apply mints **0**
(baseline ~40–65), fallback spawns 86→**16** (all outside the window:
runtime-NPC/settle-expiry materialisations), arm timeouts 0, surplus releases
10→**3**, every invariant 0, no gameplay issues (NPCs armed). ⚠ The report's
PEERC "FAIL" column was the **stale** stage-2-run-2 log (install not launched)
re-measuring the baseline — the roster's LastWrite caught it.

**Bonus, load-bearing for stage 5: stage 1's verb world-arm fired in anger for
the first time and PASSED** — `move wpn_cz52(host 31156/local 31156): parent
40291 -> 65535 (world)`, EXEMPT honoured, item survived, zero adopt fallback.
§7.2.1's reachability prediction confirmed: snapshot items at host ids are
what makes the branch reachable. §7.3 debt 3 downgraded from "never executed"
to "executed once, cleanly"; its owner→owner and ground→owner arms remain
unexercised. Named residual (pre-existing, not closed): equip-spam within the
arm window can reset `e.spawned` while a mint is coming online → rare
same-section double mint. Logs:
`C:\Users\riabk\wave6-s0\logs-stage3-run1-2026-07-28\`.

### 7.6 Stage 4a gate record (2026-07-28) — passed, on thin channel coverage

Stage 4 is split in two commits, each gated (the sequencing
`xrr_shared_id_space.md` §7 Wave 3 prescribes). **4a = Wave 3**: the two object
resolvers (`xrr_resolve_host_id`, `xrr_wire_id_from_local`) answer by identity;
the map stays, written and read as before, but gains a `MAP-DIVERGENCE` alarm
that fires only when a caller **consults a record whose two ids differ**.

**Three deviations from the stage-4 prompt, all forced by the code:**

1. **The grenade-link table moved into 4a**, not 4b. A blind identity flip
   breaks the LINK path outright, and worse — `net_Find(host_grenade_id)` on the
   originator can name an unrelated local object and kinematic-freeze it. New
   `xrr_grenade_link.{h,cpp}`; the `xrr_mirror_map_record` calls stay beside it
   for one stage so the measurement runs against unchanged map content.
2. **Only two of the four helpers flipped.** `xrr_host_to_local_item_id` /
   `xrr_local_to_host_item_id` double as **membership oracles** at five sites
   (`world_objects:621`, `world_items:1328`, `alife_send:253`, the two `has_host`
   guards). There "identity-only" is not a flip but the world-state redesign that
   is 4b's call-site work; flipping them blind would have silently inverted the
   world_objects auth-walk membership answer — the mass-release hazard.
3. **Added `[xrRazom][grenade] LINK`.** The success path was invisible (only the
   failure logged), so "0 links dropped" was indistinguishable from "no grenade
   was ever thrown" — a gate cannot be built on that.

**Gate run 1 (20:40–20:44, host + 1 peer, jupiter): PASS.** `MAP-DIVERGENCE` 0
both machines; `taken locally` 0; every standing invariant 0; no FATALs, stack
traces or fingerprint mismatches; SECTION 8 post-apply mints 0. **3 grenade
links, all genuinely non-identity** (39287→34526, 39690→34524, 40305→34523),
0 dropped, and the user confirms the grenades flew correctly — the one
translation Wave 4 keeps now runs off the map.

**Why the 0 is the strong reading, not the trivial one:** adopt fallback was 0,
and nearly every map-record site fires *only* on a failed adopt
(`container_sync:1012`, `trade_sync:479`, `net_script:869`, `possession:520`,
`npc_inventory:154`). The map therefore held nothing but identity records all
session, apart from the 3 grenade links now routed elsewhere. That is the Wave 4
entry criterion, measured for a third consecutive session.

**⚠ What this run did NOT exercise — carry into gate 4b.** The channels the
resolver flip actually touches were near-idle, and they fail *silently* (a prop
that stops taking host corrections just looks slightly wrong; there is no log
line either way):

- **Destroyable destroy: 0.** The 49 "destroyable" log hits are `[LSS] Spawning
  object [...][physic_destroyable_object]` — spawns. `xrr_resolve_host_id`'s
  three destroyable arms never ran.
- **Telekinesis 1 line, heli 0, physics props unlogged.**
- **No `LINK (adopt failed)`** — no host NPC threw a grenade, so the
  receiver-side branch (`xrr_mirror_spawn.cpp`) is compile-verified only.
- **Single world entry, no transition, no save/load** — the grenade-link clear
  in `xrr_world_items_reset_maps` never ran.

Proceeding to 4b was the user's call (2026-07-28) after the concern was stated:
gate 4b needs a transition and save/load anyway. The cost is that a silent
physics-prop regression would land mixed into 4b's ~60-call-site diff instead of
4a's four-file one — **if one surfaces, suspect the resolver flip first.**
Logs + report: `C:\Users\riabk\wave6-s0\s4a-run1\`.

### 7.7 Stage 4b gate record (2026-07-28) — passed; the map is gone

**The map is deleted.** Both maps, both item-id helpers, all five mutators, and
~60 call sites. 30 files, −279 net lines. `xrr_mirror_map.{h,cpp}` keeps its name
and holds what survives: the adopt probe, the `taken locally` alarm,
ADOPT-OVER-RELEASED, and the two identity resolvers.

**Deviation from the stage-4 prompt:** `xrr_resolve_host_id` /
`xrr_wire_id_from_local` were KEPT rather than inlined into their callers.
Deleting them would duplicate the same two-step (grenade link, then identity)
across five sites — physics, telekinesis, three destroyable arms — and the shim
comment at `xrr_physics_sync.cpp:175` already records why one implementation
exists.

**The two membership answers, and how they were settled:**

1. `world_objects` pass 1 → the SE's `flCanSave`. The code comment's stated
   reason was **wrong** and was replaced: it argued id-space ("its local_id is
   NOT a host_id"), which Wave 1 made false. The load-bearing reason is the
   **join-window race** — a runtime `WORLD_OBJECT_SPAWN` mirror the host's auth
   snapshot predates is not in `host_by_id`, so dropping the skip releases it.
2. `world_items` explosives auth → **deleted, not replaced.** An identity mirror
   matches `host_set` on the very next line.

Both `WORLD_ITEM_REMOVE` / `WORLD_OBJECT_REMOVE` handlers merged to the
**stricter** half: the section fingerprint is now REQUIRED, where the old mapped
path released without one. Protocol note 13 guarantees section-verified removes,
and the map row was the only other evidence of identity.

**Gate run 1 (22:36–22:47, host + 1 peer; jupiter → zaton → l10_red_forest):
PASS.** The argued hazard, answered with numbers rather than reasoning:

```
world-objects: host=482 released=0 identity_links=479 spawned=3
world-objects: host=180 released=0 identity_links=180 spawned=0
world-objects: host=166 released=0 identity_links=166 spawned=0
explosives:    host_set=194 released=0   (x3)
```

`released=0` alone would be weak — a test that skips everything also releases
nothing. `identity_links` at 479/482, 180/180, 166/166 is what proves the
`flCanSave` test **discriminates**: it classified the near-total host set as
non-mirrors and let them match, while the 3 genuine mirrors went to pass 2.

Everything else: all invariants 0 (adopt fallback, WORLD-BUILD DIVERGENT, lease
DRY, contended, fuzzy, NOT materialised, destroy-sequence, `H_Parent()==NULL`),
zero FATALs / stack traces / fingerprint mismatches across 3 world entries and 93
inventory applies; grenade links 3 made / 0 dropped / 0 adopt-failed; stage 3
post-apply mints 0. **Stage 1's verb fired twice more and both survived**
(`wpn_bm16` 25600, `wpn_ak74u` 51003, both `parent → 65535`, EXEMPT honoured) —
§7.3 debt 3 now has three live firings across two sessions. Two lease-grant
collisions on one peer id (34501, provenance invisible, classified OTHER) — the
4a run read 0 but had no transitions; watch, don't attribute.

**⚠ UNTESTED, carried forward:** save/load and heli (no heli spawned; heli
treatment stays compile-verified + logic-argued only). And *structurally*
untested: adopt fallback measured 0, so the two consequences that fire only on a
failed adopt never ran — **the `PLAYER_ITEM_PICKUP` `0` key is now unreachable**
(a fallback-minted item picked up by a peer duplicates instead of destroying
cleanly) and **`from_item` names local ids** for such items. Both are documented
at their sites; both are gated on an alarm that reads 0.

**Observed: 870 `WorldItemRemove BLOCKED` on the peer (14 in the 4a run), and
what it turned out to be.** Worth recording because it is a *measured* instance
of the channel overlap stages 5–6 collapse. 867 of the 870 land in one 440 ms
window at 22:44:23, immediately after a **24-hour sleep** (`HOST sleep init
hours=24`, 22:44:20). The sleep tripped vanilla's trader supply refresh; the host
destroyed each trader's old stock, and every SE release fired
`broadcast_world_item_remove`. All 867 name items the peer's **trader mirrors
hold parented**, across exactly five parents — Ashot 35034 (519), Barmen 35027
(160), Zaton mechanic 35016 (91), medic 35026 (63), tech 35024 (34) — so
`release_ground_item` refused every one. 450 ms later the authoritative snapshot
did the real work: `reconcile_trader: npc=35034 kept=1 destroyed=518 spawned=497
fuzzy=0 adopt_fail=0`. Nothing lost, nothing duplicated. **Not a 4b regression** —
the route is identical to 4a's (which logged 14 through the same path) and a peer
edit cannot change what the host emits. It is 867 messages whose only effect was
to be refused, from a channel that does not own trader stock. **Repro: sleep 24 h
within mirror range of a trader hub.**

**⚠ Build fragility, unresolved.** This diff sits near MSVC's LTCG stack limit.
Deleting ~60 call boundaries gave the back-end more inlining freedom, and
`xrEngine`'s link died three times in a row with `C1001` (`p2\main.c` line 234,
naming an arbitrary third-party file) + `LNK1000 IMAGE::BuildImage`, on a deep
`link!InvokeCompilerPass` recursion — while HEAD one commit earlier linked clean.
It is **probabilistic, not deterministic**: the same source and the same
`WholeProgramOptimization=true` later linked fine. Mitigations, in order of
preference: retry the build; set `WholeProgramOptimization=false` for
`xrRazom.vcxproj` (Release/Release-AVX — `ProfiledDX11`/`VerifiedDX11` already
ship that way, and it costs only cross-module inlining for xrRazom's own TUs); or
find the deep chain with `/VERBOSE:LTCG` on xrEngine and place one `noinline`.
Guessed `noinline`s on `xrr_move_item` and `try_link_existing_world_item` did
**not** help. Logs + report: `C:\Users\riabk\wave6-s0\s4b-run1\`.

Stages 0–4 are wire-free. **Waves 3+4 unblock the moment Stage 1's gate passes** —
they need only the first verb application, not the rollout, and Stage 4 can be
taken immediately after Stage 1 if Stage 2 is not ready.

**One proto bump for stages 5–7**, on the discipline Wave 2 used: both installs
always run the same build, the wave lands as one branch, no cherry-picking a
middle stage. `PLAYER_EQUIPPED`'s `u16 item_id` (§0.2) rides that bump.

### 7.8 Stage 5a gate record (2026-07-28, run 1) — CONDITIONAL PASS, committed on the user's call

Host + 1 peer, both on the 23:46 build, proto 66 accepted 23:52:48. Logs:
`C:\Users\riabk\wave6-s0\logs-stage5a-run1-2026-07-28\`.

**Clean:** WORLD-BUILD DIVERGENT 0, fingerprint_mismatch 0, peer-destroy
released 0 (57 + 2768 enqueued, all kept), H_Parent/destroy-seq 0, no stack
traces. ADOPT-OVER-RELEASED census 115/1412 and 113/1367 per world entry — the
known join-time ghost-reconcile pattern (`was_online=0`), not fact-channel
traffic. `release_item_manager` peer gate armed on both world entries. The new
avatar-destroy arm fired once (`energy_drink` 37686) and the peer correctly
refused its non-avatar-parented copy (owning-channel rule held).

**The verb went live: 10 moves, 0 refusals, 0 fallback releases.** First-ever
ground→owner executions (8 — host/NPC pickups re-parenting peer ground copies
into avatar/NPC mirrors) and first owner→owner executions (2 — the corpse-loot
leg of the §7.2.1 repro: `wpn_m98b` ×2, corpse 2011 → host-avatar mirror, duty-2
exemptions consumed, the trailing `CONTAINER_DELTA` relay degraded to the
predicted benign "unresolved, no destroy" no-op). **The loot-out leg of §7.2.1
is proven: one ITEM_MOVE, no destroy.**

**Not closed:**

1. **The drop half of the acceptance repro never ran** — `worlditem-link census:
   PARENTED=0, verb_ok=0` on both world entries. The looted items were never
   dropped near the peer, so the ITEM_SPAWN→parented→verb-world-move arm (§7.3
   debt 3's world arm on this channel) is still unexercised. Also unexercised:
   `ITEM_REMOVE(OFFLINE)` (no offline-by-distance event) and a ground-item
   explosion destroy.
2. **Regression found and fully traced: the gift (Send-To) channel.** Peer
   dropped scar 14866 / m82 45003 → host picked them up (pickup ITEM_MOVE
   correctly parked the peer's copies in host-avatar mirror 34558) → host
   gifted them back ~6 s later → the gift-receive spawn's adopt found the ids
   squatted **by the recipient's own avatar-mirror copies** → both gifts minted
   identity-less (34548/34547), a ghost stayed in the mirror, and the re-gift
   of 34548 back to the host could not resolve and minted 1647 — identity
   degraded at every later hop. Pre-5a the pickup REMOVE destroyed the peer's
   copy, so gift adopts always found the id free. **`PEER_GIVE_ITEM` is now the
   one owner-exit blind to the fact channel.** Decision (user): the gift is a
   reparent like everything else — un-suppress the gift transfers so they emit
   ITEM_MOVE, give `xrr_move_item` an own-avatar destination arm (dest == this
   peer's own avatar ⇒ own actor; flCanSave TRUE there — duty 3's premise is
   false for the peer's own inventory; the OnItemTake seam then reports
   INV_ITEM_OP ADD at the SHARED id), and reduce `PEER_GIVE_ITEM` to intent +
   materialization fallback. **Blocked on the real divergence: peer-side avatar
   mirrors hold only a slim inventory** (fallback weapon, torch, whatever MOVEs
   park there), while the model — vanilla MP — replicates every player's full
   inventory to every client. Next work item = avatar full-inventory
   replication over the fact channel (ITEM_SPAWN parent arm + join bulk +
   creation-site emits), then the gift edits on top.

### 7.9 Stage 5b gate record (2026-07-29, three runs) — PASSED; gifts are reparents, avatars carry real inventories

Stage 5b (user-directed, not in the original stage table): §7.8's gift regression
fixed at the model level, plus the §0 prerequisite delivered — every player's
full inventory replicated to every peer (the vanilla-MP model), all on proto 66
(trailing-field wire extensions only, tolerant of a mixed build in both
directions). Logs: `C:\Users\riabk\wave6-s0\logs-stage5b-run{1,2,3}-2026-07-29\`.

**As built:** gift = host-built ITEM_MOVE pair after the (still suppressed)
transfer — recipient gets dest = `XRR_ITEM_DEST_SELF` 0xFFFE (the vanilla-MP
per-recipient ASPLAYER trick; a peer cannot resolve its own avatar's host id),
everyone else the avatar id, the giver skipped; `xrr_move_item` gained the
to_self arm (own actor, the one sanctioned duty-7 exception, **flCanSave TRUE**
— OnItemTake repairs the flag mid-move and duty 3's FALSE would corrupt it) and
OnItemTake reports INV_ITEM_OP ADD at the shared id; `PEER_GIVE_ITEM` shrank to
intent + materialization fallback (presence check → refresh only). Avatar
inventories: `xrr_send_join_player_items` (join, one ITEM_SPAWN(parent) per
held item, joiner's own avatar skipped, device_torch skipped) +
`xrr_broadcast_avatar_items` (post-materialization); peer parent arm resolves
player dummies ONLY (no identity fallback) with a 60 s retry queue (mirrors
spawn ~16 s after the join dump); the equip channel's "never mint into
avatars" rule extended peer-side. Container PUT / trader ADD arms verb-move an
avatar-mirror-held copy instead of double-minting; CONTAINER_DELTA host→peer
copies and TRADER_DELTA gained a trailing `u16 taker_avatar`, and the TAKE /
trade-remove arms re-parent into the taker's mirror instead of destroying.

**Run 1** (host + 2 peers): gift chain clean including peer↔peer — 6 `(self)`
moves + 6 `refresh only` per peer, 0 identity-lost, 0 verb refusals; dumps
294–627 items, `never resolved` 0. One pre-existing watch item: both peers hold
a stale `sim_default_killer_2` at id 19456, which the host recycled for an ammo
box — collision guards refused correctly on both (1 adopt fallback + 1 clean
drop, the run's only non-zero). **Defect: disconnect teardown broadcast 627
per-item REMOVEs** racing ENTITY_RELEASED's mirror teardown.

**Run 2**: **the §7.2.1 drop half finally ran and PASSED ×3 per peer**
(`PARENTED=3 (verb_ok=3)` both peers — corpse loot → avatar mirror → drop →
verb world-move; §7.3 debt 3 closed). **OFFLINE leg PASSED** (23 × `kept (id
not freed)` after both players teleported away; the per-player bubble covers
items — nothing offlined while either player stayed near). Explosion leg
dropped: ground items are not explosion-destructible (user). The teardown burst
recurred at 211 (= the leaver's exact inventory) — **the run-1 suppression
guarded the wrong arm**: `Process_event_destroy` runs `Process_event_reject`
per cascade child BEFORE the hook (`:94` vs `:115`), so every child read
free-standing and broadcast through the GROUND arm. Fix: the hook now takes
`parent_at_destroy` (the engine's pre-reject `parent_id`, `:48`) and keys both
arms on it; NPC/corpse/box-held destroys now emit nothing (their reconciles own
them — this also removes the accidental REMOVEs the post-reject state emitted
for ordinary inventory destroys, e.g. 5a-run-1's energy_drink, which we now
know went through the free-standing arm).

**Run 3** (disconnect re-test): two peer disconnects, **zero** avatar-release
lines on any machine, all invariants 0. ⚠ Honesty note: the player-arm's
positive path (single REMOVE on a host consume of a mid-session pickup) has
never fired under the new keying — desk-verified only; watch for single
`destroyed inside avatar` lines in ordinary play.

**Known residual (stage 5c/6 territory):** item STATE drift on mirror copies
(condition/ammo) until `ITEM_STATE`; the stale-corpse id-recycle class behind
the 19456 collision.

### 7.10 Stage 5 completion split — 5c additive, 5d subtractive (decided 2026-07-29)

What remains of the original stage-5 row splits into exactly two commits with
two gates, and the split line is the FAILURE MODE, not the feature list:

**5c — everything additive, one cross-test gate.** `ITEM_STATE` (+ the
`PLAYER_EQUIPPED` `u16 item_id` from §0.2 — same bump, and the avatar
inventories 5b shipped are what make the section ambiguity real), the two
creation seams (§3.2), the corpse add hook + the box hook's discarded identity
(§3.3), the §3.4 detach detector's in-place arm, and the box-push debounce
family's death (§2.6 files it under "dies with ITEM_STATE"). These are
mutually independent, touch disjoint emit sites, and while they land every
fact is still double-covered by the live container/trade channels — so their
failure mode is DOUBLE-TELLING, which the 5b prechecks already catch and log.
One session script cross-tests all of them with distinct log signatures.

**5d — everything subtractive, gated on 5c's own logs.** Retire the
`CONTAINER_DELTA` host→peer fact role and `TRADER_DELTA` in place; delete the
universal `xrr_suppress_world_item` arm and the world-item-channel role of the
transfer-suppression maps (§2.6). Killing the relays flips the failure mode to
MISSING coverage — any 5c emitter gap becomes silent divergence the moment the
old channels stop backstopping it — which is why it cannot share a commit with
5c: a gate failure would be unattributable between "new emitter broken" and
"old channel removed too early".

**The merge condition for 5d is measured, not asserted:** 5c adds a
delta-redundancy census (each host→peer CONTAINER_DELTA / TRADER_DELTA apply
counts as `acted` vs `noop-behind-fact`). When a 5c gate session reads
`acted = 0`, the relays provably carry no unique information and 5d is a
deletion, not a bet. Any `acted > 0` line names the seam 5c missed.

Carried debts for 5d specifically: the §3.4 section-swap arm needs
`ITEM_REMOVE` for a CONTAINER-parented destroy (the 5b destroy hook
deliberately emits nothing for those — the content push covers it only until
the push dies); and `write_item_fields` / `XrrWorldItemWire` still die in
stage 6, not 5d.

### 7.11 Stage 5c build record (2026-07-29, four runs) — additive half built, gate NOT closed

Built on proto **66** (no bump — new opcode `ITEM_STATE` 0xA7 plus
length-guarded trailing fields only). Four in-game runs, each one answering the
previous run's open question. Logs archived per run.

**As built.** `ITEM_STATE` (host→all field diff, `InvFieldMask` reused verbatim;
the read/write/merge codec is now ONE definition shared with `INV_ITEM_OP`
MUTATE, so the two directions cannot drift); emit sites = the INV_ITEM_OP
handler (all-except-sender), the container detach/unload host handlers, and the
**host arms of every actor mutation seam** (condition, uses, reload, GL, addon,
upgrades, deferred parts blob) — those seams were peer-only reporters and are
symmetric now. Both creation seams (§3.2) emit `ITEM_SPAWN(parent)` one frame
deferred (both callers bake fields AFTER the mint returns). Corpse add hook
added, box hook uses the identity it was discarding. `PLAYER_EQUIPPED` carries
`u16 item_id` end to end. Box-push debounce family deleted. Delta-redundancy
census added.

**What the runs established, in order:**

1. **Run 1 (3 machines).** Container spills reached nobody; corpses only
   *looked* healthy because the deferred corpse broadcast still exists. The
   census could count drops but not NAME them — the real failure was
   diagnostic, and every drop path now logs `item-creation DROP id=… — <why>`.
2. **Run 2 (E2, peer-generated treasure box) — the creation seam is PROVEN.**
   Host `Pre-spawning box loot id=3779` → the peer's reconcile of the solicited
   bulk 20 ms later read `cse_children=2 … kept=2 spawned=0`: the per-item facts
   had already built both entities at the host's ids and the destructive
   reconcile paired them. Run 1's apparent failure was never delivery.
3. **The real cause of run 1's symptoms: the peer's OPEN container UI.**
   `xrr_schedule_container_refresh` was called by the delta/detach paths and by
   nothing on the fact paths, so a fact-created entity existed locally while the
   panel kept drawing the list it built on open — the entire "reopen heals"
   class. Fixed on the spawn / move / state / remove applies.
4. **Run 3 (trader + container).** `restock_excluded=866` — the seam stays out
   of a wholesale restock, ✅ §2.4. That required moving
   `xrr_host_restock_schedule` to BEFORE `buy_supplies` (it ran after, so the
   gate could never have covered the spawns it exists for). `item-state census
   applied=21 (parked=1) refused=0` on both peers — the refusal class (5/6 live,
   62/49 post-transition) is gone: a state fact whose spawn is still parked now
   MERGES into the parked snapshot. **`container acted=0 noop=1`** — the right
   direction for 5d, on a sample too thin to mean anything.
5. **Run 4 (detach retest).** The §3.4 swap ghost is CLOSED and log-verified
   (`ItemRemove: id=14866 … destroyed inside 14904 — releasing the mirror
   copy`). Getting there corrected a wrong assumption: the swap destroys the old
   weapon through `alife_release` (`_g_patches.script`'s `alife_clone_weapon`),
   which **never reaches `Process_event_destroy`** — so the destroy hook could
   not have seen it at any width. The seam is the host arm of
   `xrr_on_alife_actor_item_release`, which the Lua binding fires with the
   ORIGINAL parent intact.

**Two corrections to earlier claims in this document's own voice, recorded so
they are not repeated:** the level-transition player-item dump is NOT missing
(`sync_join_all` re-runs; `JoinPlayerItems` lands 1.5 s before the burst that
looked like a gap), and the corpse channel was never a "false pass" of
delivery — only of UI refresh.

**Deliberate narrowing, measured not assumed:** items created into a **live
NPC** get no fact (`live_npc_parent=176` in run 3 — mostly bolts). Their mirrors
exist only inside the host's broadcast set, so a fact for one a peer does not
mirror can only park and expire, and the gate requires `never resolved = 0`.
Stage 6 folds NPC inventories into `CONTAINER_SNAPSHOT` and takes this class.
The destroy/remove arms use the SAME holder set (player, box, corpse) so the two
channels cover exactly the same ground. A parent that is merely not-online-YET
now waits 120 frames before being written off (a holder's own `spawn_supplies`
creates its gear from inside the holder's spawn — measured: the joining peer's
avatar dropped its `device_pda` exactly that way).

**Untested at commit time** — the last edits landed after run 4:
- the peer's optimistic detach release is DELETED (it destroyed the very entity
  the host's per-item answer is about; run 4 measured a peer left with no gun
  after an in-place detach, `cause=xrr-release`). Its dupe-guard role is
  obsolete — takes resolve by id, and the id either survives (in-place) or is
  explicitly removed (swap);
- `s_pending_release` consequently has **no writer left**; its two multiclick
  guards always read false. Left standing on purpose — its other role is on
  stage 6's delete list and the family should go together;
- the `ItemState` diagnostic now prints `merged into a parked spawn` instead of
  a contradictory `applied` with `sec=<none>`.

**Not yet exercised at all:** three detaches in a row on one weapon; a take
immediately after a detach (what the deleted optimistic release guarded); a
container-heavy stretch that makes `container acted` meaningful. **The 5c gate
is therefore OPEN** — see `xrr_wave6_stage5c_handoff.md`.

### 7.12 Stage 5c gate run (2026-07-29, 3 machines) — 5c holds; it uncovered the seam 5b left open

Three installs on one build (all `AnomalyDX11AVX.exe` @ 12:37:08 — parity
checked before reading a line). Host + PEER1 (`Anomaly xrRazom Peer`, *Kulya*) +
PEER2 (`Peer - Copy`, *Gaben*). Must-be-zero sweep **clean**: no `never
resolved`, no `WORLD-BUILD DIVERGENT`, no adopt fallback, no lease or id
collision, no FATAL, no stack trace. Both peers disconnected cleanly.

**What the run settled.**

- **The container detach chain is correct end to end.** The host detached a
  scope inside box 9375 and both peers logged the swap and the in-place half
  identically: `ItemRemove: id=14866 … destroyed inside 9375` →
  `ItemState id=14973 mask=0x009 … -> applied`. No reopen anywhere.
- **T2, partially.** Kulya took the freshly-cloned `wpn_scar_new(14973)` 7 s
  after that detach; every machine moved it by id, no duplicate. The
  sub-second race is still untested.
- **T3 has its number and it is NOT zero:** `container acted=22 noop=10`
  (PEER1), `acted=16 noop=10` (PEER2). Plus nine
  `container-take: id N unresolved in container 2011 — corrective send` per
  peer, for the *same* ids, inside 10 s. **5d's merge condition fails**, and the
  shape says why: the relay and the fact channel reach observers in *both*
  orders over one busy stash. Before 5d, establish which of the two the host
  actually sends first for a container take — this is an ordering question, not
  necessarily a missing seam. See §7.13.
- **No level transition happened**, so that quarter of T4 is still open.

**What it uncovered — the peer-local creation seam (fixed, unbuilt).**

Three firings of `weapon arm for avatar N (…) found no inventory item`, across
**both** players, on **both** observers: Gaben's `wpn_akms_1p29 → wpn_akms`
(12:44:26) and Kulya's `wpn_aek_ps01 → wpn_aek` (12:45:34/:46/:50). The host's
own timeout diagnostic names the symptom exactly as the user reported it —
`want=wpn_akms in_inv=0 act_slot=3 act=wpn_saiga12s`: the avatar keeps the
weapon that was in that slot before.

The chain: a `menu_scope` detach is a section swap, so `item_weapon.detach_scope`
clones the weapon at a **new id** inside the peer's own inventory
(`xrr_patch_client.script` deliberately keeps actor-parented detach local). That
id reaches the host as `INV_ITEM_OP ADD`, which wrote **PeerDb and the record
only — never the entity**; `xrr_record_avatar_item`'s `avatar_held_item` guard
then dropped even the record. Stage 5b had removed the avatar fallback mint, so
the equip channel had nothing to arm and correctly refused to invent a copy.

**The contrast is the proof, and it is in this one log:** the *same* detach
performed host-side inside a container replicated perfectly (14866 → 14973),
because 5c's creation and alife-release seams cover host-side creation. Nothing
covered peer-side creation into the peer's own inventory — and the class is
wider than weapons (crafting, disassembly, unload spill, quest rewards).

**Fix:** `xrr_promote_peer_item_into_avatar`, called from the ADD handler when
the id names no entity here. This is not a new model — the join already spawns
the peer's WHOLE inventory into the avatar (`xrr_materialize_avatar_inventory`);
this applies the same invariant to what the peer acquires afterwards, through
§1.4's existing promotion primitive. The 5c creation seam broadcasts the
resulting `ITEM_SPAWN(parent = avatar)` to the other peers for free, with
`avatar_owner_conn` already excluding the owner. Refuses rather than mint a
fresh id (the peer keys every later `INV_ITEM_OP` by ITS id, so an entity at a
different one is unreachable). Census: `avatar-promote census: made / already_owned
/ id_taken / failed` — **`id_taken` must stay 0**.

Two mechanical points, both found by re-reading the diff and worth keeping:
`Process_spawn` only QUEUES the client object, so the record must be written
directly (the held-guard reads false for a tick) — the materialise does the same
for the same reason; and the promotion arms `s_gear_inflight` but must **not**
gate on it, or the second of a back-to-back pair is refused, which is exactly
the detach's addon + clone.

**Still open on the ghost half.** The pre-swap weapon (35632) is still inside the
avatar on the host and on PEER2 — no `avatar … drops` line, no `ItemRemove`. The
logs cannot say whether the peer's `INV_ITEM_OP REMOVE` was never sent or
arrived and no-op'd, because **neither side logs unless it acts**. Both halves
are instrumented now (`InvRemove sent` on the peer, `InvRemove no-op` on the
host); the next run answers it.

**Diagnostic gap closed on the way:** `ItemState` refusals are now always
printed. The 5c gate saw `refused=5` on PEER2 and could not learn which items
they were — only 40 of 360 applies printed, and the cap ate the refusals with
them.

### 7.13 Carried into 5d

- **`container acted = 0` is not met** (22 / 16 this session). Answer the
  ordering question first: for a container take the host runs `xrr_transfer_item`
  (SELL → `Process_event_reject`, BUY → `Process_event_ownership` →
  `xrr_on_world_item_taken` → `ITEM_MOVE`) *and* re-broadcasts the
  `CONTAINER_DELTA` relay. Which one leaves the host first decides whether
  `acted` is a missing seam or a race, and the fix differs completely.
  **→ Answered in §7.15: neither.** The premise was wrong — the ITEM_MOVE in
  the chain above never fired for peer intents (the transfer suppressed it
  universally); the relay was the only teller, so `acted = 0` was unreachable
  by construction.
- The nine `container-take … unresolved … corrective send` lines per peer are
  the same phenomenon seen from the other end (relay lands after the fact) and
  should fall out with it. **→ §7.15: they were host-initiated moves** —
  fact-first is structural on that path, so the lines were healthy noops.
- ~~**Follow-up:** the peer's own in-place detach has no addon-detached
  bridge~~ — **folded in on the user's call.** `xrr_on_weapon_addon_detached`
  now exists as the exact mirror of the attach seam (`WeaponMagazined.cpp:1476`):
  peer arm sends `INV_ITEM_OP MUTATE(ADDON_STATE)`, host arm broadcasts
  `ITEM_STATE(ADDON_STATE)`, both behind the same `xrr_actor_owned_item` filter.
  Four call sites — the three arms of `CWeaponMagazined::Detach` (scope,
  silencer, GL) and `CWeaponMagazinedWGrenade::Detach` — one line each, after
  the bitfield clear and before the base class spawns the addon back.
  Only the bitfield travels: the reappearing addon is a CREATION and rides its
  own channel on both machines (`OnItemTake` → ADD → the new promotion on the
  peer, the stage 5c creation seam on the host). **This is §3.4's two-path split
  seen from the engine side** — the section swap needs a creation seam, the
  in-place detach needs a state seam, and neither substitutes for the other.
  Without it the host's ENTITY kept a stale `addon_state` (what a host save
  serializes, what a corpse search shows); the held weapon looked right because
  `PLAYER_EQUIPPED` carries `addon_state` itself, which is why it went
  unnoticed. No echo risk: `XrrItemSnapshot::apply_to` re-applies addons through
  `SetAddonsState`/`InitAddons`, never `Detach`, and duty 7 keeps `ITEM_STATE`
  off the peer's own inventory anyway.

### 7.14 The gift seam predicted locally — found by the user, fixed 2026-07-29

The 5c follow-up run left one residual: on the GIVER only, a gifted weapon left
the recipient's avatar mirror unarmable (`weapon arm for avatar 43448
(wpn_aek_ps01) found no inventory item`, `ItemState … sec=<none> -> refused`).

**The first diagnosis was wrong and is recorded because the correction is the
useful part.** It looked like an `ITEM_MOVE` gap — the handler opens with
`if (!cur) return;`, so a move cannot create a missing entity — and the proposed
fix was to send the giver an `ITEM_SPAWN` instead. The user rejected it: that
re-creates an entity that should never have stopped existing, and asks the host
to repair damage the peer did on its own authority.

**What was actually happening.** The host handler was already correct —
`xrr_transfer_item` on the shared entity, then `send_gift_item_move` stating the
fact. The peer-giver arm of `xrr_send_to_peer`, however, called
`xrr_release_entity` on its own copy the moment the player clicked *Send To* —
before the host had transferred anything or answered. `send_gift_item_move` then
had to skip the giver, in its own words: *"The giver is skipped — its copy is
already destroyed."* A local possession change with no approval, plus a fact
channel bent around it.

Same class as the optimistic detach release §7.11 deleted, and it survived
because it was load-bearing: before the ADD promotion the host frequently had no
entity to transfer (`no avatar-held entity to transfer … recipient falls back to
a local spawn`), so the destroy made the fallback consistent. Making the avatar's
inventory genuinely real is what unblocked the deletion.

**The fix is subtractive.** The peer does nothing locally; the giver is no longer
skipped by the fact; and `xrr_move_item` gains `host_stated`, which relaxes
exactly one refusal — duty 7's source check, so an item may leave our own actor
**when the host says so**. Peer-side prediction stays banned; that is what duty 7
protects. Obeying the authority is not prediction.

Two consequences that needed handling, both easy to miss:

1. **The drop bridge.** Detaching from the local actor fires `CActor::OnItemDrop`
   inside the synchronous `u_EventSend`, and the bridge would answer a gift-away
   with `PLAYER_ITEM_DROP` — asking the host to put on the ground the item it
   just handed to someone else. Impossible before (duty 7 refused every such
   move), so nothing guarded it. `xrr_verb_is_moving_own_item` marks the
   dispatch; the bridge treats it as the transfer it is.
2. **Failure is now a refusal, not a fallback — behaviour change.** With the
   giver keeping its copy, relaying a gift the host could not perform would
   DUPLICATE the item. So a peer gift the host cannot transfer is refused
   outright and logged (`gift … REFUSED … the giver keeps it, nothing
   relayed`); the recipient gets nothing. Rare by construction now, and the
   honest reading of "possession changes are the host's".

**Gate run 1 (2026-07-29 17:50 build): p2p gifts PASS, gift-to-host exposed a
second, older bug — id aliasing in the `ITEM_MOVE` handler.**

Peer→peer worked exactly as designed on every machine (`gift wpn_saiga12s(44911):
already re-parented into our actor by ITEM_MOVE — refresh only`). Peer→**host**
left the giver still holding the item — visibly, and provably: ids 41374 and
41461 were gifted to the host at 17:56:38 / 17:56:44 and **re-gifted by the same
peer 25 s later**, which the host then refused.

The giver received the fact and dropped it on the floor. `xrr_handle_item_move`
opened with a raw `if (cur->ID_Parent == new_parent) return;` — a HOST id
compared against a LOCAL one. A gift to the host arrives as `dest 0` (the host
actor's id there); on the giver the item is parented to its own actor, **also
0**. The fact read as "already true" and was swallowed.

This is precisely the aliasing the verb's own destination resolver is built to
prevent — *"is_player_dummy(0) is TRUE on a peer … and 0 is ALSO this peer's own
actor id. The two must never be aliased"* — re-introduced by a shortcut that ran
**before** resolution. Third machines were immune (their copy sits in the giver's
avatar mirror, never id 0), which is what disguised it as a host-recipient
problem rather than an aliasing one.

**Fix:** delete the shortcut. The verb already has the same test after
resolution (`cur_parent == want_parent`), where it is correct and authoritative;
its log line is now capped instead of pre-empted. One rule holds again — nothing
outside the verb compares a host id to a local one.

Swept for the pattern: one other `ID_Parent ==` comparison exists
(`xrr_send_to_peer.cpp:70`) and is sound — both sides are local ids.

**Audit of the sibling seams — the gift was the only one.** Drop, container put
and trade sell all leave the local entity alive: the engine's own vanilla move
re-parents it and the bridge sends bookkeeping only
(`xrr_is_trade_transfer` / `xrr_is_container_transfer` → `INV_ITEM_OP REMOVE`,
no world-spawn). `xrr_release_entity` appears in no other outbound peer intent —
every remaining call is an apply-side release (mirror teardown, container
reconcile, host-stated removal), which is the authority acting, not a peer
predicting.

### 7.15 Stage 5d — the census question answered; relays retired (built 2026-07-29, gate OPEN)

**§7.13's ordering question dissolved: there was no race, and `acted = 0` was
structurally unreachable.** Three code facts, found by tracing rather than
logs (the run A/B logs were lost — today's two later launches truncated all
three installs, and `wave6-s0` has no 5c archive):

1. **The taker never received its own relay** (`send_rpc_all_except(sender)`,
   `xrr_rpc_npc_trade.cpp`). Its census arm read zero for its own takes
   trivially; run B's `acted=1288` machine was the *observer*.
2. **The fact channel structurally never covered peer-initiated container or
   trade moves.** `xrr_transfer_item`'s owner→owner branch suppressed the
   ownership seam *universally* and delegated the announcement to the relay —
   in its own words, "told … by its owning channel (CONTAINER_DELTA,
   PEER_GIVE_ITEM), not by this hook". Every peer move an observer saw was
   therefore `acted` **by construction**, forever. `acted` never named "a seam
   5c missed" — it named this delegation.
3. **Host-initiated moves were the mirror image**: the vanilla `TransferItem`
   path armed no world suppression, so the seam emitted ITEM_MOVE first and
   the relay (sent after the events) always landed second → `noop` plus one
   spurious `container-take: … unresolved … corrective send` line per peer per
   host move. The "~9 same ids on both peers" were ~9 host loots, fact-covered
   and healthy. Run B's `1288 external peer-destroys` on the taker were the
   peer-destroy census's **enqueued** side (its own optimistic takes passing
   the reject hook; drain found them actor-parented → `released=0`).

So §7.10's premise — "while 5c lands, every fact is still double-covered by
the live container/trade channels" — was never true for peer-initiated moves,
and the §7.10 line-item "delete the universal `xrr_suppress_world_item` arm"
was not part of the subtractive half: it is the **additive prerequisite** that
makes the relays redundant at all.

**Built (proto 66 → 67), user's call to fold retirement in with the flip:**

- `xrr_transfer_item` gained `fact_exclude_conn`: 0 keeps the universal
  suppression (the gift path only — `send_gift_item_move`'s per-recipient
  dest-self rewrite is inexpressible by the generic seam); a sender conn makes
  the arming sender-scoped, so the ownership seam states
  `ITEM_MOVE(item → dest)` to all except the intent's sender — the
  ground-pickup model, now uniform. Container TAKE/PUT + trade buy/sell pass
  their sender.
- **CONTAINER_DELTA is peer→host intent only** (like actions 2/3 always were):
  the host re-broadcast and its trailing taker u16 are deleted, along with the
  host fanout in `xrr_notify_container_move` (the host's own moves were
  already fact-covered — that fanout was the double-teller). A refused take now
  correctly tells *nobody* (the old relay broadcast even refusals — observers
  acted on moves the host never made). `xrr_apply_container_delta` is
  host-only; its PUT presence-check survives as host-side dedupe (a duplicate
  PUT would otherwise reach arm 2 post-lease-consume and fresh-mint).
- **TRADER_DELTA is retired outright** (slot kept). Its money field is
  absorbed by the stock bulk, which was already the authority
  (`TRADER_STOCK_RESP` carries money, solicited at every trade open +
  corrective + restock resync), and **NPC_LOCK serializes trader access**, so
  no other peer can be mid-trade while a trader mirror sits between stock
  syncs — the inter-sync staleness the delta used to patch is unobservable.
  Its parked-stock patch arm dies with it (same argument).
- **`xrr_on_world_item_taken` resolves via `xrr_server_entity`** now, not the
  registry: with the relay gone this seam is the only voice, and the
  registry-only lookup silently skipped the non-alife corpse bolt (the
  bandit-63788 class).
- The delta-redundancy census is deleted — its measuring instrument (relay
  applies on peers) no longer exists.

**Deliberate narrowings, documented not hidden:** the trade-buy degrade
(avatar missing → destroy inside a live NPC) and trade-sell arm 2 (promote
into a live NPC) emit no fact — the live-NPC inventory class is stage 6's
`CONTAINER_SNAPSHOT(kind=NPC)`; observers converge at their next solicited
stock, behind NPC_LOCK. The container TAKE degrade is *not* a narrowing: the
5c-widened destroy hook states ITEM_REMOVE for container-parented destroys
(so §7.10's carried debt on that class is already closed in-tree).

**The 5d gate is no longer a census number** (the census died with the
relays). It is behavioural, three machines: both peers loot one shared stash
(cross-wise + take-all), container put both directions, corpse loot incl.
bolts, trader buy/sell by peer AND by host, a peer-detach → put → other-peer
take chain — then the must-be-zero sweep (no `never resolved`, no adopt
fallback, no id collision, no FATAL) plus convergence checks: no ghost copies
in the other observer's container/trader view after reopen, no
`CONTAINER_DELTA … reached a peer` line anywhere (that line = a stale build in
the mix).

**Gate run 1 (2026-07-29 ~19:25–19:35, 3 machines): container half AND trade
half PASSED.** (First read-through wrongly called the trade half unexercised —
the exact trap §"log-reading traps" records: the trade handlers log only on
failure, so a fully successful trade session is invisible to a
`trade-buy|trade-sell` grep. The user corrected it; the transfers were there.)
User reports no in-game abnormalities. Log
evidence: host applied **1338 transfers** with **0 unresolved, 0 corrective
sends, 0 error-prefixed xrRazom lines**; the observer of the bulk take-all
(PEER2) converged 1:1 — 1343 verb moves / 1340 peer-destroy exemptions — while
the taker (PEER1, 59 moves) correctly received nothing for its own takes. The
spurious per-host-move "unresolved — corrective send" line is **extinct** (0
on all machines). Censuses: `released=0` everywhere (nothing wrongly
destroyed; the taker's 1299 external *enqueues* all drained re-parented),
`id_taken=0`, item-state `refused=0`, `fingerprint_mismatch=0`, 0 starved
mints across a level transition; every creation DROP is the known live-NPC
class. No `delta-redundancy census` line on any machine = all three on the
new build. Gifts exercised in all six directions (`moved=1`/`(transferred)`),
corpse loot incl. 2 bolt transfers (the `xrr_server_entity` widening did its
job), transition clean.
**Trade evidence (trader 19758, jup_a6 Ashot):** both peers AND the host
bought and sold — PEER1 (avatar 648) sold ration_ukr + kit_hunt / bought
wpn_mk14; PEER2 (avatar 1637) sold colt1911 + fn2000 / bought ak74u; the host
sold 5× ammo_vog-25 + a letter / bought wpn_remington700; PEER1 later sold
wpn_pkm_zulus. Every trade reached the observing peer as an ITEM_MOVE
verb-move between the correct mirrors within ~6 ms (avatar mirror ↔ trader
mirror 46757; host-player mirror 46540), including trades made while the
observer had no trade window. **The money-absorbed-by-stock-bulk claim is
proven with closed arithmetic:** the two stock sends bracket the trades at
527 items / 1,339,393 → 533 / 1,357,955, and (+2 +6 −1 −1) = +6 exactly.
TRADER_DELTA's absence cost nothing observable.
**The remaining owed items closed on second reading (user prompted both):**
- **The detach chain ran, richer than planned:** Kulya's in-inventory detach
  (clone `wpn_aek(35474)` + `ps01(35475)` + `wpn_sil_tgp-a(35476)`, all
  ADD-promoted) → put into box 9375 → the HOST took clone + silencer →
  attach = section swap to `wpn_aek_ps01(46854)`, `ItemRemove: destroyed
  inside` identical on both peers → swap-detached AGAIN inside the container
  (46854 destroyed inside 9375) → container unload (`wpn_aek(46849) ammo=30
  in cont=9375`). Every leg converged on all three machines.
- **The "self-minted sell" was arm 1 by design, and always will be:** the
  debug-created `wpn_pkm_zulus(35455)` was ADD-promoted into the avatar at
  19:32:11 and sold at 19:32:17. The ADD promotion rides the same reliable
  FIFO ahead of any intent, so arm 2 is structurally shadowed — reachable
  only on promotion failure, which the census guards (`id_taken=0 failed=0`).
  Closed as a defensive fallback, not a test target.
- **Contention is untestable solo** → downgraded to a monitoring item for
  real multi-player sessions. 5d left the corrective machinery untouched and
  made the refusal path strictly safer (observers no longer act on refused
  takes).

**Bonus closures this run:** §7.12's open ghost question is answered — the
`InvRemove no-op` diagnostic shows the peer's REMOVE is sent after every
put/gift, arrives, and correctly no-ops (`avatar 648 does not hold it`), all
session. And an id-recycling case passed live: 35476 (silencer, destroyed
19:29) was re-minted as an ammo box by 19:32 and its later remove named the
new section correctly.

**STAGE 5d GATE CLOSED 2026-07-29.** Residual watch items: contention in real
sessions (corrective send + snap-back is the expected shape), and two
transient `weapon arm for avatar 46540 … found no inventory item` lines at
join (host-avatar equip raced its inventory materialization; self-healed by
19:26:56, no recurrence).

### 7.16 Stage 6 commit 2 — CONTAINER_SNAPSHOT + CONTAINER_OPEN + the unified reconcile (built 2026-07-29, UNBUILT/UNTESTED — gate OPEN)

**What was built.** §2.5's collapse, whole: the three reconciles
(`xrr_reconcile_container`, `reconcile_trader_inventory`,
`apply_inventory_payload`) are one kind-driven `xrr_reconcile_set(kind,
local_id, items, money)` in `xrr_container_sync.cpp`; the three bulks
(CONTAINER_CONTENTS 0x5C, TRADER_STOCK_RESP 0x4E, ALIFE_NPC_INVENTORY 0x40)
are one chunked **CONTAINER_SNAPSHOT = 0xA8**; the two solicitations
(CONTAINER_REQUEST 0x5B, TRADER_STOCK 0x4D) are one **CONTAINER_OPEN = 0xA9**
whose host handler keeps the three prep arms (box loot / corpse loot /
NPC_LOCK-gated trader prep + restock defer). All five old slots retired in
place as `XRR_RETIRED_0x..`; next free slot **0xAA**; proto stays 67. Net
−242 lines across 25 files.

**Wire.** Snapshot chunk: `u8 kind (0=box 1=corpse 2=npc), u8 flags (0x01
FINAL 0x02 SOLICITED 0x04 CORRECTIVE 0x08 TREASURE), u32 cont_id, [npc: u32
sync_uid], u16 count, count × XrrItemSnapshot`; final-chunk tail `u32 money`
(corpse+npc) + `str cfg` (npc). OPEN: `u8 kind, u32 cont_id`. kind=npc carries
BOTH keys by decision (2026-07-29): the uid is the deferred queue's safety key
(a host-id-keyed queue is the documented unsound deferred-id-keyed-queue
pattern), the entity id resolves static CAI_Trader traders (never
mirror-registered). uid removal deferred to a possible creature-identity wave.

**The reconcile's kind table** (parameters per §2.5, no booleans survive):
Box = census `m_items`, release == census; Corpse = census qualified `m_all`,
release == census, tail money+death_dropped; Npc = census qualified `m_all` +
IsInvalid skip, release **ruck-only**, tail money. Matched-outside-release-
scope → kept untouched (`slotted`, generalized from trade). The Npc release
mechanic is the trade detach machinery, exported as
`xrr_npc_detach_destroy_items`. The old NPC-join clear+respawn (and its §6.4
T7 release-before-spawn hazard), the `outfit_`/`helm_`/`device_torch`
string exclusions, and the trade reconcile die entirely — the ruck-only
release scope subsumes every named exclusion.

**Send scope fork (send-side argument, NOT a wire field):** trade-stock sends
stay ruck-only (a full list would let pass 3 duplicate the mirror's
stream-owned equipped weapon); the join sweep sends `m_all` (mirror spawns
empty, weapon/outfit must arrive; the weapon arm's `has_pending`/settle gate
still keys the same uid). Stock-recipient registration (restock resync
targeting) happens only for ruck-scope sends — join full-list sends never
registered on the old channel either.

**Peer Npc arrival** (`xrr_npc_snapshot_arrived`, trade_sync): resolve uid →
mirror, else `client_id(host_id)`, else `net_Find(host_id)` as CInventoryOwner
(static trader); unresolved → the generalized `XrrNpcInventoryQueue` (now
holds parsed snapshots + money/cfg; absorbed `s_pending_stocks`; 2/frame
throttle + SETTLE_MS + timeout kept). Cooldown + CORRECTIVE bypass, cfg apply,
`s_synced_traders`, stock-pending/open-UI semantics preserved verbatim from
the retired handler, including the queued-case lost-open.

**Deliberate behavior deltas (audit these at the gate, they are not bugs):**
1. Npc surplus is now census-qualified ∩ ruck — a mid-transfer item whose CSE
   parent already moved is SPARED (old trade destroyed it). Safer direction.
2. `rearm` fires after every Npc apply (was join-only); it is a guarded
   re-assert (`no desired weapon → return`), expected no-op mid-trade.
3. A join Npc apply stamps the stock cooldown — a trade open within 3 s of
   that apply logs `duplicate response, reconcile skipped` (benign: same set).
4. Join Npc snapshots now carry + apply the NPC's money (0x40 never did).
5. Join snapshots whose mirror is ALREADY online apply immediately, bypassing
   the 2/frame queue throttle — narrow window (burst ordering makes queueing
   the norm); watch join-frame hitching on dense joins.
6. Per-chunk receive logging dropped: one `recv_container_snapshot` line per
   completed set + `send_container_snapshot: … chunks=N` on the host.
7. Trader money/cfg ride the final chunk only (was: every chunk header).
8. The `net_Find(host_id)` resolve fallback now also applies to join stalker
   snapshots (was trader-only). Ordering-protected the same way: phase 2 rides
   the same reliable stream after STATIC_LIVE_SET, so ghost statics are gone.

**Gate design (host + 1 peer, one session):** join into a populated level
(box sweep + chunked kind=npc stalker inventories + throttle + weapon arm
no-dupe), open a stash (SOLICITED + TREASURE notify), loot a corpse (money +
death_dropped), trade with a stalker trader (OPEN kind=npc behind NPC_LOCK,
buy/sell facts unchanged, `slotted=` keep), force a restock (`reconcile_set:
kind=2` shows kept/released pairing, not full churn), one refused take
(corrective re-send). Tripwires: zero fuzzy on named ids, `adopt_fail=0`, no
`RETIRED_4D/4E/5B/5C/40` in either log, no double-spawn on back-to-back
snapshots, `to_release`-class regressions now visible as `released=` on
kind=2 joins (expected 0). Watch item from 6a stays: `! move: host X -> local
X is not a live inventory item` retries — the self-heal (corrective snapshot
+ set reconcile) survives structurally; decision = keep, don't fix ordering.

#### 7.16.1 Gate run 1 (2026-07-29 22:05–22:12, host + peer 1; logs `C:\Users\riabk\wave6-s6\commit2-{host,peer1}.log`) — TWO REGRESSIONS FOUND, one shared root cause; fix built, gate stays OPEN

Peer 2 correctly excluded (stale 20:36 build; host+peer1 both 22:03:56).

**What passed, log-proven:** zero retired-slot arrivals / malformed / FUZZY /
SPAWN FAILED / adopt_fail on either machine, all three kinds exercised hard
(peer: 44 box / 11 corpse / 167 npc reconciles; box join sweep spawned 1432 +
kept 1292 with released=0; trader sends chunked ×20). The **pending machinery
is load-bearing and worked**: two corrective stock sets 49 ms apart (both
CORRECTIVE → cooldown bypassed) and the second reconciled as `kept=526
spawned=0 pending=525` — zero double-spawn. The **restock wholesale
replacement** worked as designed: `kept=1 spawned=525 released=521` against
re-minted ids is the correct shape, twice. Box/corpse OPEN solicits answered
through the deferred sends.

**Regression A — the synced-latch (delta 3's real cost).** The join full-list
apply inserted `s_synced_traders`, so the peer's first trade open (22:07:58,
Ashot) sent NO stock solicit → the peer never became a **restock recipient**.
The host actor then traded (host-side buy_supplies re-minted the entire ruck,
silently — restock-suppressed creations emit no facts by design), and the
peer kept trading against the join-time ids: two refused buys at 22:11:05
(`trade-buy: id N unresolved — corrective send`). Self-healed — the
corrective registered the peer as a recipient and the 22:11:17 restock resync
converged — but the user-visible refusal is a regression vs the old channel,
where the first open always solicited.

**Regression B — the lost settle window (delta 5's real cost).** After the
22:11:45 level transition the ordering inverted: mirrors spawned during the
loading screen (22:12:00.75), the kind=npc join sets arrived after
(22:12:02.18) → mirror already online → **immediate apply path** → no queue,
no SETTLE window → the weapon arm minted a fallback duplicate **6 ms after
the apply** — 22 mirrors got both a snapshot weapon and a fallback weapon.
The initial 22:06 join was clean only because the snapshots happened to
arrive before the mirrors.

**Fix (built 2026-07-29, needs rebuild + gate run 2): `XRR_SNAP_STOCK = 0x10`.**
The emitter stamps it on ruck-scope npc sends. The receive branches on it:
STOCK sets keep the old TRADER_STOCK_RESP semantics (immediate apply,
cooldown + corrective bypass, synced-trader latch, stock-pending/open-UI);
non-STOCK (join full-list) sets are queued UNCONDITIONALLY — the old
ALIFE_NPC_INVENTORY semantics: uid-keyed, 2/frame throttle, SETTLE stamp, no
latch, no cooldown. Queue entries carry the stock bit so drained stock sets
keep their latch/stamp. Deltas 3 and 5 are eliminated (each was the flag's
absence); deltas 1/2/4/6/7/8 stand.

**Pre-existing classes seen, not commit-2:** 39 `move: … not a live inventory
item` — ITEM_MOVEs for restock-suppressed creations the host actor then
bought; items materialize on any later drop/spawn seam, and with the STOCK
fix the peer's solicited stock also covers the trade window. 2× join-time
`weapon arm … found no inventory item` (known 5d watch). One transition-time
axr_main/actor_effects Lua callback error + `zat_b18_reset_memory`
INFO-PORTION oscillation — vanilla/overlay noise. 68 mirror-weapon fallbacks
vs 20 in the 6a session = mid-session mirror onlines (design path — only
join/trade sends carry inventories), content difference, except the 22
duplicates counted under Regression B.

**Not log-verifiable, asked the user (2026-07-29):** "Stash found" — run 1
could not answer it (the opened stash was not a treasure cache; the flag rode
39 join sends + 1 solicited but the notification path was never reachable).
Trade-window contents — "can't say I noticed anything", no defect observed,
no positive confirmation either. Both stay on the run-2 checklist, plus
corpse `death_dropped` persistence: open a KNOWN treasure cache (marked
stash) on the peer and take from it; eyeball the trade list against the
host's before buying.

#### 7.16.2 Gate run 2 (2026-07-29 22:25–22:28, host + peer 1, both exes 22:24:57; logs `commit2r2-{host,peer1}.log`) — PASSED, both regressions fixed log-proven; STAGE-6 COMMIT 2 GATE CLOSED

**Regression A verified fixed.** Peer trade open 22:26:49 → `request_trader_
stock` SENT (the join apply no longer latches synced) → host answered
`flags=0x12` (SOLICITED|STOCK, 525 items, 19 chunks) → UI opened → the
22:27:34 restock resync reached the peer as `flags=0x14` (CORRECTIVE|STOCK)
and reconciled `kept=1 spawned=517 released=522` — the session's ONLY
released>0 kind=2 line, exactly the wholesale replacement, exactly where it
belongs. **Zero refused buys, zero `unresolved`, zero `duplicate response`.**

**Regression B verified fixed.** Temporal scan: **zero fallback-after-
reconcile events for any living mirror, zero fallbacks in the post-transition
rejoin window** (run 1 had 22 exactly there). Post-transition kind=2 sets ran
through the queue (spawn→apply ≈ 2.3 s, drain-paced ~2/frame). The 5
fallback∩reconcile id overlaps are id REUSE across the transition — a
pre-transition mirror's design-path fallback, torn down, its local id
re-minted for a different NPC whose snapshot then queued normally.

**Sweep:** zero retired-slot / malformed / FUZZY (the raw `FUZZY` grep must
be case-sensitive — `fuzzy=0` fields false-match otherwise) / SPAWN FAILED /
adopt_fail on both machines. 43 box (all from-empty joins, released=0), 1
corpse, 138 npc reconciles. 4 `not a live inventory item` (pre-existing
restock-suppressed-creation class), host's 17 `!` lines = the known
session-start actor_effects/axr_main callback traceback + LAN-host notice.

**Residuals carried (non-blocking):** "Stash found" treasure notification
still never exercised in either run (no marked-cache take happened; the C++
side is an unchanged flag-carry + Lua call); corpse `death_dropped`
persistence unverifiable from logs; trade-window visual sanity = "nothing
noticed" only. All three fold into normal-play monitoring.

**STAGE-6 COMMIT 2 GATE CLOSED 2026-07-29.** Next: stage-6 commit 3
(JOIN_WORLD_ITEMS re-encode onto XrrItemSnapshot + chunking, §2.4a), then
commit 4 (routing / optimistic-take removal, §4).

### 7.17 Stage 6 commit 3 — JOIN_WORLD_ITEMS onto XrrItemSnapshot + chunking (SHIPPED `922141d2b` 2026-07-30 — gate run 1 PASSED, GATE CLOSED, §7.17.1)

**What was built.** §2.4a's two payoffs, taken separately as decided — the fold
was NOT done. `JOIN_WORLD_ITEMS` keeps **slot 0x12** (same name, same
direction, same additive role — reuse in place, nothing renumbered); proto
stays **67**; next free slot stays **0xAA**.

**Wire.** Per chunk: `u16 count`, then per entry `XrrItemSnapshot` + `f32
x,y,z` + `u32 lvid` + `u16 gvid`. No parent field (free-standing is the
message's subject) and no separate id field (the snapshot carries `item_id`) —
the §2.3 correction about `section` being redundant applies to the id too.
Chunked with the existing `JoinBulkChunker` at `XRR_BULK_CHUNK_BYTES`, **no
FINAL flag and no terminator**: the channel is additive, so a chunk is a
complete independently-appliable statement. That is the §2.4a decision paying
off directly — `CONTAINER_SNAPSHOT` needs FINAL only because its reconcile is
destructive.

**Retired:** `write_item_fields`, `XrrWorldItemWire`, `read_world_item_wire`
(all three join-only since 5a), the dead `u32 source_npc` alignment field, the
u32 id, and the `char sec_buf[128]` section cap.
`xrr_write_item_se_data` is now file-static — no channel writes a blob inline
mid-stream any more, so `xrr_read_item_se_data`'s `u16(-1)` drain mode has no
caller (kept: a wire reader that cannot skip its own field is a trap).

**Four fixes ride along, three of them measurable in the gate.**
1. `remaining_uses` / `gl_grenades` / split `ammo_count`+`ammo_elapsed` now
   cross (§2.3's data-loss claim) — and the host captures them from the LIVE
   object via `xrr_item_snapshot_of_se`, which for an online ground item is the
   real `CInventoryItem`.
2. **The join bulk never called `xrr_defer_item_props` at all** — it was the
   last item channel with no post-online apply, so `remaining_uses`, the live
   GL magazine (`SetAmmoElapsed2`), the client `upgrade_install` and
   `InitAddons` never ran there even for fields the old wire did carry. Added,
   at a **120 s deadline**: a join item's `add_online` is postponed until
   `POSTLOAD_SETTLE_FRAMES` past precache and then drained a few per frame,
   while the deadline is measured from queue time (mid-load), so the 2 s
   default would expire on every entry, silently. Same window and reasoning as
   the world-create gear injection.
3. `spawn_ground_item`'s hand-rolled CSE bake is delegated to
   `xrr_spawn_item_with_snapshot` (a world parent takes its offline branch —
   the identical `alife->spawn_item` call). This kills the second bake
   implementation and **fixes ammo boxes on both arms**: the old code wrote
   `ammo_elapsed` (always 0 for a box) into `am->a_elapsed`, repaired only by
   the post-online `apply_to`. It also removes a latent FATAL —
   `CSE_ALifeInventoryItem::add_upgrade` hard-crashes on a duplicate
   (`xrServer_Objects_ALife_Items.cpp:319`) and the old loop fed it the wire's
   list unchecked; the shared bake assigns `m_upgrades` instead.
   `gl_grenades`/`remaining_uses` are deliberately NOT baked, matching the
   shared spawn: no honest CSE representation, and a ground item is
   `flCanSave=FALSE`, so nothing ever serializes this CSE.
4. **`s_pending_props` is now fingerprinted by section.** The queue is id-keyed
   and this commit makes entries wait up to 120 s — long enough for an id to be
   freed and re-minted (the documented deferred-id-keyed-queue class). A
   resolved object whose section differs from the captured snapshot's is
   dropped loudly instead of having a stranger's condition/ammo/uses written
   onto it. Applies to every caller, not just the join path.

**The join writer now uses the channel's own membership predicate**
(`is_ground_item_se`) instead of its open-coded copy. A level-static explosive
barrel IS a `CSE_ALifeItem` (`CSE_ALifeItemExplosive : CSE_ALifeItem`,
`xrServer_Objects_ALife_Items.cpp:1166`), so every online barrel rode the join
bulk as pure payload while the runtime channel excluded it; the peer owns those
from its own all.spawn and `JOIN_EXPLOSIVES_AUTH` reconciles them. **Chunk
counts before/after are the measurement** — the barrel share of the ~140-item
bulk was never logged, so no number is claimed here.

> ⚠ **FOUND, NOT FIXED — planted mine after a host level transition OR SAVE-LOAD.**
> `s_planted_explosives` is the only thing distinguishing a runtime-planted
> mine from a level-static barrel, and `clear_level_sync_state` clears it at
> every level change **on the host too**
> (`xrr_net_level_change.cpp:47` → `xrr_world_items_reset_maps`). So a mine
> planted, then left and returned to, is thereafter classified as level-static.
> **Measured in the commit-3 gate (2026-07-30): the trigger is much wider than
> "transition" — a plain host QUICKSAVE-LOAD runs the same reset.** The host log
> at 14:22:38.639 shows `on_host_save_load` → `item-creation census (level
> transition)` → "state reset complete", i.e. `xrr_world_items_reset_maps` ran
> and the tag set was emptied mid-session on the host's own level. That makes
> the misclassification routine rather than exotic, and raises this from a
> curiosity to the next item worth fixing after commit 4.
> **This hole is pre-existing and already live on the runtime channel** —
> `is_ground_item_se` gates the online / creation / destroy seams, so such a
> mine already emits no `ITEM_SPAWN` and no `ITEM_REMOVE`. Commit 3 extends its
> reach to the join bulk: a peer joining after that round trip previously got
> the mine (the unfiltered class test carried it) and now does not — an
> invisible explosive on that peer. Narrow (plant → transition away → return →
> peer joins) but real. Candidate fixes: stop clearing the set on transition
> (host-side ids outlive the transition with their entities; the new hazard is
> a recycled id being misclassified as planted), or key "did this come from
> all.spawn" off `m_tSpawnID` the way `STATIC_LIVE_SET` already does. Needs its
> own reasoning + gate; deliberately not bundled with a wire change.

**Gate (host + 1 peer, the fields the old encoding lost).** Host places, before
the peer joins: a **partially-eaten eatable**, a **GL-loaded weapon** (VOG in
the underbarrel, primary magazine partial), a **partial ammo box**, an
**upgraded weapon**. Peer joins cold. Proof: paired `join-item OUT` (host) /
`join-item IN` (peer) diag lines carrying `uses / gl / ammo`, so the fields are
provably captured AND read; `JoinWorldItems: N items in C chunk(s)` on the host
against per-chunk `received N (linked= spawned= failed=)` on the peer, summing
to N with `failed=0`; **zero `pending item props DROPPED`** lines; zero
`SPAWN FAILED` / section-mismatch / adopt-fail. Then in-game: pick each item up
and read uses, GL round, magazine, upgrades. Also confirm barrels behave
normally on the peer (they left the bulk).

#### 7.17.1 Gate run 1 (2026-07-30 14:18–14:23, host + peer 1 "Kulya", both exes 13:22:19) — PASSED, GATE CLOSED

**Chunking is exact.** Host `130 items in 9 chunk(s)`; peer chunks
9+17+18+18+18+17+19+13+1 = **130, `failed=0`**. After a host quicksave-load:
`127 in 8` → 17+17+17+18+18+17+19+4 = **127**. And the delta is fully
accounted: the peer picked up exactly 3 items at 14:20:38.460 (44129
`wpn_aek_ps01`, 55323 `bottle_metal`, 14866 `wpn_scar_new_acog`), each landing
on the host 12 ms later as `[possess] transfer … parent 65535 -> 648` at the
SAME id with 0 contended intents. **130 − 3 = 127** — nothing lost across the
save-load, and the items correctly left the bulk by ceasing to be
free-standing.

**The data-loss fix is log-proven.** GL weapon 14866: host OUT `uses=0 gl=0x01
ammo=20/0` → peer IN `gl=0x01 ammo=20/0 -> identity`. Neither the grenade nor
the split magazine could cross the retired wire at all. Eatable uses matched
OUT/IN throughout (`toolkit_r7`=4, `flask`=3, `vodka`=3, `antirad_kalium`=3,
`drug_sleepingpills`=5, `breadold`=1, …). Identity adoption 100 %: census
`calls=130 no_entity=130 sec_mismatch=0 free_standing=0 PARENTED=0`,
`adopt_fail=0` on both machines. 126 of 130 entries delivered an se_object
blob.

**New guard clean:** zero `pending item props DROPPED` in a session that
included a host save-load. Sweep: zero `SPAWN FAILED` / `spawn_fail` /
section-mismatch / `BLOCKED` / `fuzzy` / case-sensitive `FUZZY` /
`![xrRazom]` on either machine. The `!` lines are the known benign set —
`StopScriptAnim`→`actor_on_first_update` (twice, once per world entry,
identical signature), missing `xrr_avatar\die1-3` sounds, `treasure_manager
[journal]` warning. Two false alarms worth recording so the next reader does
not re-chase them: grepping `adopt_fail` matches the FIELD NAME `adopt_fail=0`
inside every `reconcile_set` census line (169 hits, all zeros — match
`adopt_fail=[1-9]`), and the 14:22:47 traceback is the same benign
session-start one, re-fired by the second world entry.

**NOT provable from logs — the post-online `apply_to`.** Success AND expiry are
both silent (expiry was silent before this commit too), so the 120 s deadline
rests on circumstantial evidence: the join items' CObjects materialised ~235 ms
after the bulk (`[LSS] Spawning object [wpn_scar_new_acog14866]` at
14:19:06.337), three orders of magnitude inside the window, plus zero drops.
The three items actually picked up were two weapons and a bottle, so **no
partially-used eatable was handled in-game** — the `uses` field on a live
object is still only inferred. One `Msg` in the drain (on apply and on expiry)
would make it provable if this ever matters again.

**Barrel filter: mechanism confirmed, size unmeasured.** `free_standing=0 /
no_entity=130` says the identity-link population is now EMPTY, which is
consistent with barrels having been exactly that population — they were the
only entries that ever linked instead of spawning. But there is no before/after
count in one world, and this session ran with debug mode on (smart terrains not
spawning squads), so 130 against the earlier ~140 figure is not a clean
comparison.

### 7.18 Stage 6 commit 4 — routing (§4), resliced into 4a/4b/4c (decided 2026-07-30); 4a BUILT, UNBUILT/UNTESTED — gate OPEN

**The reslice, and the race that forced it.** The original stage-7 row bundles
"remove the optimism" with "stop excluding the sender". Those cannot ship
separately in the order "exclusion first": while a peer still predicts locally,
its own echo is **stale by one RTT**, and the verb's already-true test is
against the *current* state, not the state the echo was an answer to. Concrete
failure: take a container item (local predict + intent), drop it before the
echo lands — the echo `ITEM_MOVE(item → your avatar, dest-self)` finds the
item free-standing, `cur_parent(-1) != my_id`, and the verb *re-takes the item
the player just dropped*; the DROP's own answer never corrects it because the
drop's SPAWN excludes the dropper. Convergence also breaks anywhere an echo has
non-idempotent side effects (`actor_on_item_take` → ammo aggregation releases
the merged-away box). **Rule: an op's sender-exclusion dies in the same commit
as its local prediction, never earlier.** So:

- **4a — the echo path, prediction untouched.** `broadcast_item_move` does the
  per-recipient dest-self rewrite itself (`avatar_owner_conn`, the same
  resolver the creation seam uses); `xrr_transfer_item`'s
  `fact_exclude_conn == 0` now means "the seam speaks to everyone" instead of
  "universal silence"; `send_gift_item_move` DELETED — the gift's fact rides
  the ownership seam, which fires *during* the transfer and therefore still
  precedes the PEER_GIVE_ITEM relay on the same reliable lane (the 5b ordering
  the recipient's presence check depends on). Container/trade/pickup intents
  still arm sender-scoped entries, and their sender IS the destination
  avatar's owner, so the self payload goes out only for host-initiated moves
  into an avatar — i.e. today, gifts exactly. Wire unchanged, payloads
  byte-identical to the old gift emission. Net −44 lines.
- **4b — the routing flip (per op: prediction + exclusion die together).**
  Reroute `TransferItem` / `TakeItem` (parented arm) / `SendPickUpEvent`
  behind a new bridge predicate ("peer session + source is host-owned", the
  §4.2 parentless-case-aware one, with peer-local exceptions: arena gear
  boxes, mirror torches, own system PDA); delete unload's
  `UnloadMagazine(false)` optimism; `OnItemTake` stops sending TAKE_GROUND
  (the intent moves to the pickup seam), retiring the marker maps'
  pickup-suppression role; **flip every degrade path from honour-by-destroy to
  refuse** (`container_release_item` on unresolved TAKE, `detach_and_destroy`
  on buy, the pickup handler's `xrr_release_entity` fallback — under routing
  the peer took nothing, so destroying the entity would lose the item for
  everyone); demote the refused-intent correctives per §4.4a by surfacing the
  resolve cause (contention → count only, no-entity divergence → corrective +
  loud); shrink + frame-coalesce TAKE intents per container (§4.3); build the
  in-flight guard fresh (C++ id→deadline set, duplicate intents dropped at the
  send seam; Cond_Move veto for UX). A verb-applying re-entrancy guard keeps
  the echo's own `SendPickUpEvent` out of the reroute.
- **4c — mutation-intent completion.** `XRR_INTENT_DISASSEMBLE`; host runs it
  against its entity with the tool resolved from the requester's avatar
  (§5/B); parts return as facts (needs the spawn-into-self arm generalized
  from `xrr_send_to_peer`'s fallback); the refusal +
  `ui_xrr_disassemble_take_first` die here, not in 4b — the refusal is a
  working stopgap and the parts-delivery seam is genuinely new machinery.

**Deliberately untouched by all three:** restock resync keeps CORRECTIVE (set
statement, §2.4 ADOPT-OVER-RELEASED ordering); the two CONTAINER_OPEN
responses; PUT/SELL/DROP/ADD/REMOVE/MUTATE stay report-style (own-inventory
authority, §4.3) **and keep their sender exclusions** — for a report op the
exclusion is what keeps prediction coherent, so it is structural there, same
family as the drop-SPAWN dedup and the parented-spawn avatar-owner skip
(`broadcast_item_spawn_to`), both of which also survive; the planted-mine
save-load hole (§7.17) is the next fix *after* commit 4.

**4a as built (2026-07-30).** Files: `xrr_world_items.cpp` (rewrite +
forward-decl of `avatar_owner_conn`; taken-seam comment), `xrr_possession.cpp/.h`
(conditional arming + contract comment), `xrr_net_manager.h` /
`xrr_net_manager_send.cpp` (decl + def + host-giver call site deleted),
`xrr_net_rpc.cpp` (GIVE-handler call site deleted). Behaviour delta is gift
emission ONLY: same payloads, same recipients (ready-gated, giver included),
same relative order; 2-player container/trade/pickup traffic is byte-identical
because the excluded sender is the avatar's owner, so the split loop reduces to
the old all-except send.

**4a gate (host + 1 peer):** gift host→peer, peer→host, and (if a third machine
is ever warranted, not by default) peer→peer — recipient gets the item, giver
loses it on the fact, `[send-to]` lines show `moved=1` with **no**
`send_gift_item_move`-era double emission; container take/put, trade buy/sell,
ground pickup/drop regression — log-identical shapes to the commit-2/3 gates
(no new ItemMove refusals, no `raw 0`, no `already parented` lines outside the
NPC-death-burst class); tripwire: zero `ItemMove … refused by the verb —
releasing` on either machine (would mean an echo escaped the exclusion).

#### 7.18.1 4a gate run 1 (2026-07-30 15:22–15:2x, host + peer 1 "Kulya", both exes 15:21:54; logs `C:\Users\riabk\wave6-s6\commit4a-{host,peer1}.log`) — PASSED, 4A GATE CLOSED

**Gift evidence, both directions, exact.** Peer→host ×2 (`wpn_scar_new_acog`
45001, `wpn_m82` 54455): peer `sent … moved=0` (its arm does nothing locally —
`moved` is host-side only), host `received target=host … (transferred)`, and
the GIVER's copy left its actor on the host's fact — peer
`move …: parent 0 -> 35069` (host-player mirror) 9–14 ms after its own `sent`
line. Host→peer ×2 (`wpn_rg-6` 27425, `guitar_a` 33546): host `moved=1`;
recipient applied the dest-self fact FIRST — `move …: parent 35069 -> 0
(self)` — and the relay's presence check then logged `already re-parented into
our actor by ITEM_MOVE — refresh only`, which is the 5b ordering surviving the
move into the seam, log-proven. Exactly ONE ITEM_MOVE application per gifted
item; `(self)` count = 2 = the two inbound gifts.

**Tripwires zero on both machines:** `refused by the verb — releasing` (the
escaped-echo detector) 0/0; `raw 0`, `retired direction`, `unknown op`,
case-sensitive `FUZZY`, nonzero `adopt_fail`/`spawn_fail`, stack traces,
FATALs — all zero. Peer `already parented — no-op` count is 0: no echo reached
any sender (the exclusions 4a deliberately keeps are intact).

**Regression shapes match the commit-2/3 gates.** Host: 22 possession
transfers — ground pickup (`65535 -> 648` wpn_bm16), corpse loot
(roubles/money/bandit_patch `63788 -> 648`), puts INTO the corpse
(`648 -> 63788` wpn_aek, wpn_rg-6). Peer: 20 box + 65 npc + 1 corpse
`reconcile_set`s, join stash `spawned=1292 … adopt_fail=0` clean. The four
`not a live inventory item` retries are one burst inside an NPC-death
re-parent (stalker 35392; its weapon verb-dropped to world in the same frame)
settled by the corpse snapshot 251 ms later — the standing 6a watch class, and
its dest is a corpse, i.e. the byte-identical single-payload branch.

**One NEW log class, investigated, NOT 4a — record it:** 19×
`There is no spawn callback on object with id 648 from object with id X` on
the host at 15:22:52, a burst during the host's OWN world load, 15 s before
the peer connected. Emitter is `CClientSpawnManager::remove`
(client_spawn_manager.cpp:82/:96) called by the hit/sound-memory managers of
save-serialized mutants (psysucker 47155, burer 35613, …) whose memory still
references **last session's avatar id 648** — the avatar is never serialized
(flCanSave=FALSE), so the loaded save's NPC memory dangles. Engine-handled
(log + return). Pre-existing class made visible only because this session
loaded a save in which NPCs had accumulated memory of the avatar; absent from
every archived gate log for exactly that reason. Same family as "avatar ids
leak into serialized NPC state" — worth its own ticket if it ever does more
than log. Known-benign set otherwise unchanged (join-window
`PLAYER_STATE: no mirror` present in all archived peer logs,
StopScriptAnim/die-sounds/journal lines, ADOPT-OVER-RELEASED detector with
census tail).

### 7.19 Stage 6 commit 4b — the routing flip (BUILT 2026-07-30, UNBUILT/UNTESTED — gate OPEN)

**The flip, per op — prediction and sender-exclusion die together (§7.18's
rule).** TAKE / TAKE_GROUND / BUY / UNLOAD no longer mutate the peer's world;
PUT / SELL / DROP / ADD / REMOVE / MUTATE stay report-style with their
exclusions.

**Send side (peer).**
- `xrr_route_transfer_item` (container_sync) — the §4.1 reroute, called from
  `CScriptGameObject::TransferItem` AND `TakeItem`'s parented arm (the FDDA
  live path) before any local event. Routes only "into MY OWN actor" from a
  box / corpse (batched TAKE) or a live `CInventoryOwner` (BUY — which
  therefore also covers **companion loot**, same op, money stays Lua-side).
  Declines: host, no session, `xrr_verb_applying()` (the echo's own events),
  PUT/SELL directions, NPC↔NPC script transfers, arena gear boxes, dying
  objects (consumed), in-flight duplicates (consumed + capped log).
- `xrr_route_ground_pickup` — called from `game_cl_GameState::SendPickUpEvent`
  after the vanilla `feel_touch_deny` (the RTT cover, exactly vanilla MP's
  model). Peer-local exceptions that must stay local or become unpickable:
  own system PDA (`m_original_owner`), registry-owned mirror torch.
- **TAKE batching + shrink (§4.3):** intents are frame-coalesced per container
  (`s_pending_take_batches`, flushed by `xrr_tick_intent_takes` in
  `XrrNetManager::update`) — new op-5 wire: `u8 kind, u32 cont_id, u16 count,
  count × (u16 item_id, str section)`. Take-all of the 1293-item stash = ONE
  message. Wire changed in place at proto 67 (branch rule).
- Unload's `wm->UnloadMagazine(false)` optimism deleted — the last predicted
  container mutation; the answer is ITEM_STATE (whose apply refreshes the open
  panel) + the ammo's creation facts.
- `xrr_on_actor_item_take` **no longer sends TAKE_GROUND at all** (the intent
  leaves the pickup seam pre-take) — the marker fork died with it; the marker
  maps survive for the OnItemDrop bridge. OnItemTake is now: flCanSave repair
  + ITEM_INTENT ADD, unconditionally.
- **In-flight guard (§4.4), built fresh** in possession.cpp: id→tick map, 5 s
  TTL; marked at every routed send, cleared by any ITEM_MOVE / ITEM_REMOVE
  naming the id (and wholesale at level reset). Enforced at the send seams
  (duplicate = consumed click) and at the UI via the existing vetoable
  `ActorMenu_on_item_before_move` callback (`xrr_callbacks.script` →
  `XrrWorld():IsItemIntentPending`) — the container analogue of the ground
  feel-deny, exactly as §4.5 promised (zero monkey-patching).

**Receive side (host) — every degrade flips destroy→refuse.**
- `container_item_by_id` / `npc_item_by_id` gained an `XrrItemResolve` cause
  out-param (Resolved / NoEntity / Collision / Contended / Dead) — the §4.4a
  split made mechanical.
- `xrr_apply_container_take` (replaces the TAKE arm of the deleted
  `xrr_apply_container_delta`; the PUT arm became `xrr_apply_container_put`,
  behaviour unchanged): per item — resolved → `xrr_transfer_item` with NO
  exclusion (the seam's dest-self ITEM_MOVE is the taker's take); transfer
  fail / avatar-not-materialised → REFUSE loudly (`container_release_item`
  degrade deleted); Contended → counter only; NoEntity/Collision/Dead →
  one corrective snapshot per batch + loud log. Batch summary line
  `container-take batch: cont=N moved= contended= refused= divergent=`.
- `xrr_host_process_buy`: same treatment (`detach_and_destroy_item` degrade
  deleted; contention logged no-corrective — NPC_LOCK makes it the host's own
  trade or a restock race; divergence keeps the CORRECTIVE snapshot).
- Ground pickup handler: sender-scoped suppression DELETED (the picker needs
  the MOVE), `xrr_release_entity` fallback DELETED (refuse instead); the
  restore-flood comments rewritten — with the OnItemTake send gone, every
  arriving TAKE_GROUND is a real pickup, so no-entity is now LOUD and
  already-parented feeds `xrr_note_possession_contended("ground-pickup")`.
  The colocation guard survives (its hazard is now a wrong-item transfer, not
  a destroy).
- Detach / unload handlers: unresolved → contention (nothing) vs divergence
  (corrective), stale "peer released/cleared optimistically" comments
  rewritten.

**Echo path additions:** `refresh_if_container` now also schedules for a LIVE
`CInventoryOwner` (the BUY echo must refresh an open trade window — the Lua
`on_container_ui_refresh` already handles both panes and no-ops when closed);
`xrr_move_item` sets `s_verb_applying` across its event dispatch so its
ground→owner arm's `SendPickUpEvent` is not re-routed.

**Known accepted behaviours (gate audit list):**
1. Routed actions land after one RTT; the UI cell may stage-move and snap back
   on the next refresh until the echo applies. Failure UX = "the item didn't
   move" (§4 cost, accepted at scoping).
2. Trade money moves immediately in Lua while the item arrives on the echo; a
   refused BUY leaves money paid until the corrective + reopen (decision 3 of
   the commit-4 proposal, accepted — NPC_LOCK makes it divergence-rare).
3. A container→NPC script transfer on a peer no longer sends any intent (the
   old code MIS-sent it as a self-take). Mirrored-logic scripts cover it; a
   divergence here surfaces at the next container open.
4. A refused intent produces NO fact — the in-flight entry expires by TTL
   (5 s) and the item becomes clickable again.
5. `xrr_send_to_peer`'s marker map lost its OnItemTake reader but keeps its
   OnItemDrop one — still not vestigial.

**Gate design (host + 1 peer):** box + corpse: single takes, put-back, and a
big-stash Take-All (expect ONE `TAKE intent: … items=N` line, one
`container-take batch` with moved=N, and N dest-self applies on the peer);
ground pickup + re-drop + re-pickup; trade buy + sell + companion loot if
available; unload + GL detach inside a container; gift regression (4a); a
double-click on the same item (expect `intent … already in flight — click
dropped`); transition + rejoin. Tripwires: zero `REFUSED` on the host in
normal play, zero `divergent` (a nonzero is THE §4.4a detector firing), zero
`refused by the verb` on the taker for dest-self applies, contention counter
telemetry at end_session, no `retired direction`, and the peer's items all
arrive `(self)` — grep `\(self\)` count == takes+buys. Watch: dense Take-All
frame hitching on the peer (N verb transfers in the echo burst arrive chunked
by the host's per-item sends, not one frame — confirm).

#### 7.19.1 4b gate run 1 (2026-07-30 16:07–16:16, host + peer 1, both exes 16:07:29; logs `C:\Users\riabk\wave6-s6\commit4b-{host,peer1}.log`) — PASSED, 4B GATE CLOSED

**The arithmetic is exact.** Host transfers INTO the taker's avatar: 1292 from
stash 2011 + 11 from corpse 63788 + 6 from box 9375 + 5 from the ground
(65535) + 4 from live NPC 19758 (routed BUYs) + 2 gifts from the host actor =
**1320 == the peer's `(self)` apply count, to the item.** Every possession
change into the avatar arrived as exactly one dest-self ITEM_MOVE and applied.
The peer's per-source `(self)` histogram mirrors the host's per-machine
(2011/35338/9375/65535/35413/35069) — dest resolution correct across the id
domains.

**Batching (§4.3) log-proven.** The stash Take-All went out as ONE intent and
came back as `container-take batch: cont=2011 moved=1288 contended=0 refused=0
divergent=0`; the 1292 dest-self applies drained over 11.8 s (16:14:51.6 →
16:15:03.5), paced by the host's per-item sends — no one-frame slam, and the
user reported nothing visible beyond the drain. 21 further single-item TAKE
intents (box + corpse), 5 TAKE_GROUNDs, routed unload
(`container_unload: [wpn_scar_new_acog] id=45001 ammo=20 in cont=63788` —
resolved and executed host-side, ITEM_STATE mask=0x104 applied back on the
peer), sells ×2, puts ×9, drops ×5, gifts both directions (4a regression
clean, `(transferred)` / `moved=1`).

**Tripwires zero on BOTH machines:** `divergent`, host `REFUSED`,
`refused by the verb`, `retired direction`, `raw 0`, `unknown op`,
case-sensitive FUZZY, nonzero adopt_fail/spawn_fail, stack traces, FATALs.
`contention telemetry (session end): 0 contended intents`. One
`pending item props DROPPED` on the peer = the commit-3 recycled-id
fingerprint guard firing CORRECTLY (id 1779: captured recipe_advanced_3,
box_paper wears it now); one `BLOCKED by synced flag` = the normal reopen
debounce.

**Known noise, all pre-existing classes:** the dangling-NPC-memory
`no spawn callback on object 648` ×19 (recorded at §7.18.1); join-window
`PLAYER_STATE: no mirror`; StopScriptAnim/die-sound/pcall families scaled by
3 world entries; ADOPT-OVER-RELEASED detector ×4 (ammo churn);
`not a live inventory item` retry bursts ×4 settled by following facts (the
standing 6a watch class). **One line worth naming:** peer
`weapon arm for avatar N (wpn_aek…) found no inventory item — NOT minting`
×7 — the commit-2 anti-dupe guard holding while the gifted wpn_aek was in
transit between machines; correct behaviour, zero dupes.

**Two "not exercised" claims corrected by the user (2026-07-30):**
- **GL detach WAS exercised — in the corpse — and worked, success-silent** (the
  recorded log-reading trap: the detach handler logs only on failure). Proof:
  `ItemState id=14906 mask=0x008 (ADDON_STATE) sec=wpn_scar_new parent=35338`
  applied on the peer at 16:12:51, and the detached
  `wpn_addon_grenade_launcher_m203` materialised in the corpse (its transient
  handled by the fingerprinted peer-destroy queue: `now_parent=65535 → kept`).
- **The click-spam test WAS run** ("clicked like hell when taking") — zero
  `already in flight` lines + zero duplicate intents + exact arithmetic means
  the Cond_Move veto absorbed every repeat click BEFORE the C++ dedupe: the
  §4.4 UI guard is positively proven, not merely unexercised.

---

## 8. What could not be established — and the experiment for each

1. ~~**Does the peer's mirror *corpse* eject its active weapon locally?**~~
   **ANSWERED (user, in-game, 2026-07-28): it does not.** The behaviour is
   confirmed, so the verb can rely on the mirror still holding the weapon when the
   host's `WORLD_ITEM_SPAWN` arrives — which is stage 1's whole premise.
   **What remains open is the MECHANISM, and it is not what the code claims.**
   `move_to_dead`'s comment says a dead NPC has no brain so `CStalkerActionDead`
   never runs. That is **false at the line**: `m_client_ids.erase` makes
   `xrr_is_mirror_npc` FALSE for a corpse, and `CAI_Stalker::Think` runs
   `brain().update()` *before* its `!g_Alive()` return (`ai_stalker.cpp:1510` vs
   `:1537`) — the planner does run. The leading unproven candidate is
   `can_drop_active_weapon()` (`stalker_death_actions.cpp:111`) via
   `fl_death_anim_on`, which a wire-driven ragdoll mirror plausibly never sets.
   **Why it still matters, and why it is not urgent:** if the no-eject rests on
   `fl_death_anim_on`, it is an *accident of how mirrors die*, not a guarantee —
   so anything that changes the mirror death path (Wave 5's creature adoption, or
   a future death-anim sync) could switch ejection on. The exposure if it ever
   fires is **bounded**: an ejected item hits `s_pending_peer_destroys`, is
   destroyed, and the corpse reconcile re-spawns it — churn, not loss — and the
   verb removes the one item that matters from the corpse anyway.
   **Do not spend a gate on this.** Instrument only if the mirror death path is
   touched: `Msg` in `CStalkerActionDead::execute` and on the
   `can_drop_active_weapon()` result, gated on a mirror-corpse predicate.

   > **STAGE 0 MEASUREMENT (2026-07-28) — the visible behaviour stands, the
   > "still holding it" clause does not.** Two three-machine-class runs measured
   > **20 weapons per session detached from mirror NPCs** on the peer
   > (`parent → 65535`), every one of them a **peer-side fallback-spawned**
   > weapon (`spawn_weapon_entity`), destroyed by `s_pending_peer_destroys`
   > ~12 ms later. So an eject **does** happen; it is invisible only because the
   > queue erases it within a frame, which is exactly why the in-game
   > observation and the code disagreed.
   >
   > **Proven:** the detach is **not** xrRazom's own `GE_DESTROY` cascade — the
   > `cause=` discriminator recorded `ours=0` for all 20 releases across 3969
   > enqueues (`xrr_release_in_flight`, `xrr_entity_release.cpp`).
   > **Not proven:** what *does* detach it. The corpse's re-enabled brain (the
   > `move_to_dead` → `xrr_is_mirror_npc` false → `brain().update()` chain above)
   > remains the leading candidate; the discriminator establishes an exclusion,
   > not an identification.
   >
   > **STAGE 1 PREP (2026-07-28) — and it cannot move it even by accident.** The
   > fallback mint carries a **lease id**, so
   > `try_link_existing_world_item`'s lookup *by the host's id* never resolves to
   > it: the ejected weapon is structurally outside the branch stage 1 replaces.
   > The same measurement showed the death-dropped weapon's host id is **free**
   > on the peer at SPAWN time, so that path does not reach the parented arm at
   > all — see §7.1 for what does.
   >
   > **Consequence for stage 1:** the item the mirror holds when
   > `WORLD_ITEM_SPAWN` arrives is a **fallback mint with no shared identity and
   > no `mirror_map` row** — not the host's entity. Stage 1 must not move it. The
   > paragraph above predicted the exposure correctly ("churn, not loss"); what
   > it got wrong is the premise that the verb can rely on the mirror still
   > holding *the* weapon. Stage 3 removes the fallback; until then the two
   > coexist.
2. ~~**Does `s_pending_peer_destroys` ever release anything?**~~
   **ANSWERED by stage 0 (2026-07-28): yes, and it is load-bearing — do not
   delete it.** Per peer per session: **~4000 enqueues, 20 releases**, split
   `enqueued=75 (ours=47 external=28) released=20 (ours=0 external=20)` in the
   first world entry, then `2911 (ours=16 external=2895) released=0` at the next
   — the second bucket is the **level-teardown flood**, where everything detaches
   and the world dies before the drain runs. The 20 releases are the queue's only
   real work and **all 20 are `external`**; xrRazom-initiated enqueues (63) never
   survive to the drain, they self-resolve.
   **T8 measured clean:** **zero fingerprint mismatches across ~8000 enqueues**
   over both runs, so the one-frame lifetime does bound the recycled-id class.
   The `now_parent` check also earned its place — it caught an avatar's
   `device_pda` and fallback weapon being detached and **re-attached**, and
   correctly kept both instead of destroying them.
3. **Can `Level().CurrentEntity()` be null while `g_pGameLevel` is non-null at
   reject time?** If so the `!actor` arm queues the peer's **own** drops.
4. **Does the host debit the trader's money on a peer buy?** `xrr_host_process_buy`
   never calls `set_money`, and the delta reads `owner->get_money()` **live** at
   broadcast time. Settle before deciding where the money rider lives.
5. **Do `DESPAWN_REQUEST`'s Lua callers ever pass a non-item entity id?** The
   handler is a bare bounce with no class check. If yes it cannot fold into an
   `ITEM_` verb.
6. **Does `reanchor_task_item`'s trigger still fire?** It predates Track B
   Stages 2–4 by two weeks. *Experiment:* run each of the three quests, hand the
   item over via trade **and** drop+pickup, several round trips; watch `:237-238`
   and the HOLD printfs.
7. **Is a per-item `ITEM_STATE` stream cheaper than the push it replaces?** The
   push is debounced at 150 ms, quieted at 600 ms, hard-capped at 4000 ms, and a
   chunk carries ~10–20 snapshots in ≤1100 bytes. **Break-even is roughly "fewer
   than one mutated item per 4 s per container."** A host bulk-repair could invert
   the saving.
8. ~~**Does folding `JOIN_WORLD_ITEMS` into `CONTAINER_SNAPSHOT` need a
   non-destructive mode?**~~ **RESOLVED (user, 2026-07-28) — it is not folded.**
   See §2.4a. The world's destructive reconcile already exists, class-split three
   ways; the join bulk is the additive half and stays that way. It takes the
   snapshot encoding and chunking, and keeps slot 0x12.
9. **Do the ungated Lua spawn bypasses (T5) fire live?** One instrumentation build
   with `Msg` in `CALifeSimulator__spawn_ammo` and `__spawn_item2/3` gated on
   `xrr_is_peer_session()`; one session with companion resupply, smart-terrain
   traversal and an agent-rescue task sizes the whole Lua half in one run.
10. **Does T4 (container-mirror children in a static box) reach the peer's
    autosave?** Needs **no new code** — open a host-stocked static box,
    transition, check for host-band ids and `lease grant … already taken locally`.
11. **`ITEM_MOVE` / `ITEM_STATE` ordering.** Splitting them creates an ordering
    requirement that does not exist today (every delta carries its snapshot
    inline). **Answered by reading, not open:** there is no
    `ConfigureConnectionLanes` anywhere in the tree, and `send_reliable` passes no
    lane argument (`xrr_net_rpc.cpp:381-392`), so every reliable send shares lane 0
    and GNS guarantees in-order delivery across message types. **But neither half
    can ever move to an unreliable send** without breaking refresh-before-move.
12. **Which entity does the host pick** when a peer holds three of one section at
    different conditions (§5/D)?
13. **Does `release_item_manager`'s 5 s timer actually start on a peer?** It is
    armed from `on_game_load` (`CreateTimeEvent(0,'release_item',5,clear)`,
    `release_item_manager.script:45-47`), and a peer joins through the
    fresh-newgame flow rather than a save restore
    (`peer_transition_is_fresh_newgame`). **If `on_game_load` does not fire there,
    the whole finding is latent rather than live** — which decides whether the
    stage-5 gate below is a fix or a precaution.
    *Experiment:* add a temporary `printf` in `clear()` naming the ids it is about
    to release, and run one session with a dropped weapon aged past the MCM
    threshold (4 h / 12 h in-game). Silence on the peer with firing on the host
    proves it latent; firing on both proves it live. Cross-check the peer log for
    ground items disappearing with no matching host `WorldItemRemove`.

---

## 9. Corrections to the prompt and the existing docs

1. **"The SPAWN arm has no matching 'this is a move' check."** The check exists
   (`xrr_world_items.cpp:762`); it lacks the *action*. The hook is a **one-line
   replacement of an existing refusal.** The two arms are also not the same test
   (`:728` is parent **and** class) and they **resolve differently** — `:758` is
   registry-only while the adopt probe uses `xrr_server_entity`.
2. **`kept=7 spawned=20` (corpse 42675)** — §5/A. None of the 20 could have been
   kept.
3. **"The only thing that releases it is the corpse reconcile"** — true as *first*
   releaser, but the release is generic (three items, two of them fallback
   duplicates), and `remove_client`'s child loop is a guaranteed second releaser
   at teardown.
4. **`spawn_ground_item` logs nothing on success** — indirectly it does under a
   dev build (`add_online` → `alife_switch_manager.cpp:65`, `[LSS] Spawning
   object`). Items spawned into an **online parent** skip `add_online` and really
   are LSS-silent.
5. **`xrr_adopt_host_id` is not in `core/xrr_id_space.h`** — it lives in
   `sync/xrr_mirror_map.h:24`.
6. **`find_matching_container_item` no longer exists** — `container_item_by_id`
   (`:1047`) replaced it.
7. **`xrr_mirror_map_release_all` / `destroy_session_mirrors` no longer exist**;
   `xrr_trade_sync_clear` releases nothing.
8. **`reset_level_state` is not peer-only** — it runs on the host from
   `on_host_level_change` and twice from `on_host_save_load`. And
   **`begin_level_teardown` runs on BOTH machines** (peer callers
   `xrr_rpc_join.cpp:290`, `xrr_rpc_world.cpp:457`); it is host-only in
   *consequence*, because `xrr_on_world_item_destroy` early-returns on
   `!is_host()`.
9. **`xrr_patch_client.script` line numbers** in `xrr_track_b_possession.md`
   (`:154/:173/:185`) are ~100 lines stale; and there are **four** predicate
   sites, not three.
10. **`move_to_dead`'s stated cause is wrong** even though its behaviour is right.
11. **`move_item_from_to` is dead code in Anomaly**; `CScriptGameObject::TakeItem`
    is a live, un-hooked seam the doc never mentions.
12. **`xrr_shared_id_space.md:476`'s claim that mirrors' host-range ids are absent
    from the peer's autosave is false for avatars.**
13. **The arbitration-mechanism list** is in `xrr_shared_id_space.md` §2.1, not
    `xrr_track_b_possession.md` §2.1, and it names **7**, not ~10. Of those: 1
    dies outright, 1 with routing, 1 conditionally, **4 survive** — and the list
    **undercounts**, because the two largest deletions (§2.6) are not on it.
14. **The peer log paths in `CLAUDE.md` are stale** — Sandboxie was removed
    2026-07-21. Canonical: `D:/Games/Anomaly xrRazom Peer/appdata/logs/` and
    `D:/Games/Anomaly xrRazom Peer - Copy/appdata/logs/`.
15. **The ammo-aggregation reference `item_weapon.script:317`** points at the base
    layer; the **effective** override has it at `:444` with a deferred body that
    re-reads live state. Reading the base layer gives the wrong conclusion.
16. **`CONTAINER_DELTA` "four sub-actions" implies a uniform channel** — actions 2
    and 3 are **never relayed** (`xrr_rpc_npc_trade.cpp:126/:139`). Only 0/1 have
    a relay to collapse.
