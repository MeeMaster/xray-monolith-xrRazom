# Review — package I (`docs/guides/item_sync.md`)

Independent phase-4 review, read against the code (paths relative to `src/xrGame/xrRazom/`).
Anchor sweep: every backticked identifier in the guide was grepped; all exist except the one wrong
function in R3 (the misses `ITEM_ACTION`, `device_condition`, `healing_charge`, `unpatched`,
`device_flare`, `UIInventory:IsInvOwner` are deliberate non-code names or vanilla/mod-side). Every
relative link resolves; every `#anchor` checked (`#items`, `#ids`, `#the-claim`,
`#boxes-corpses-and-traders`, `#known-gaps`, the three `xrr_sync_reference.md` anchors) exists.
Old-guide comparison: every identifier of the old guide survives except `xrr_patch_skills` as a
backticked token (the content is still there as `xrr_patch_skills.script`).

Counts: **3 errors, 6 losses, 9 nits.**

## Errors

**R1 — error — Peer actions on items › Takes › "The take seam", step 1.**
Guide: "It resolves the live item (`net_Find`). Without one there is no seam, but the take itself
still runs."
Code: `xrr_peer_take_item` (`sync/xrr_possession.cpp`) does call `xrr_transfer_item` without a live
item, but `xrr_transfer_item` itself opens with `net_Find` + `smart_cast<CInventoryItem*>` +
`getDestroy()` and returns false (`transfer: item %u not a live inventory item`). So without a live
item there is no seam **and no take**. The old guide ("Without one, there is no seam and no take")
was right; the ledger (`xrr_peer_item_take_seam.md` §2, VB8) read only the `if (itm)` wrapper and
not the callee. The callers log the refusal (`pickup: … not transferable … REFUSED, nothing moved
anywhere`; `container-take: … REFUSED (transfer failed)`).
Fix: "1. It resolves the live item (`net_Find`). Without one there is no seam and no take:
`xrr_transfer_item` refuses an item with no live client object, and the caller logs the refusal."

**R2 — error — Known gaps › Actions and loot, "A container take of an item with an online server
entity but no client object runs without the take seam."**
Code: the container take never reaches the seam in that state. `xrr_apply_container_take`
(`sync/xrr_container_intent.cpp`) resolves through `xrr_held_item_by_id`, which returns
`XrrItemResolve::Dead` when `net_Find` finds no live object; Dead is not "diverged"
(`xrr_item_resolve_diverged` is NoEntity/Collision only), so the item is counted `divergent`, no
restate is sent, and the peer's in-flight mark simply times out (5 s). Even past the resolve,
`xrr_transfer_item` would refuse (R1). Same for the ground pickup: `m_bOnline && !live` calls
`xrr_peer_take_item`, whose transfer refuses.
Fix: delete the bullet, or replace it with the true (minor) gap: "**A take of an item whose host
copy is online but has no client object yet is refused without an answer**: the container take
resolves it as dying, the ground pickup's transfer refuses, and the peer's click unlocks only when
its 5 s in-flight mark expires."

**R3 — error — Bolts, "Expiry" bullet.**
Guide: "A free-standing destroy goes out as `ITEM_REMOVE DESTROY` (`xrr_on_world_object_destroy`,
`sync/xrr_item_facts_host.cpp`)".
Code: `xrr_on_world_object_destroy` is in `sync/xrr_world_objects.cpp` and handles non-item world
objects (`xrr_is_world_object_se`, `broadcast_world_object_remove`). The item path, including the
`is_thrown_bolt_expiring` branch and the "every machine runs its own fuse" grenade skip, is
`xrr_on_world_item_destroy` in `sync/xrr_item_facts_host.cpp`. The wrong anchor comes from the
ledger (`xrr_thrown_bolt_pickup.md` §2, "`xrr_on_world_object_destroy` path in `FH`"); the old
guide had no Bolts section.
Fix: replace the function name with `xrr_on_world_item_destroy`.

## Losses

**R4 — loss — Decisions that stand.** The stable-ids ledger (§4, last-but-one row) routes the
direction "the peer never mints at all (vanilla MP shape, would retire the lease)" to Decisions as
one line; it is absent. Fix (one line under the lease decisions): "**Direction, not built: the peer
never mints at all**, as in vanilla MP; that would retire the lease."

**R5 — loss — Decisions that stand / Rules.** `item_fact_authority_triage` §3's second decision is
dropped: no detection payloads on facts — `ITEM_MOVE` carries no section; the fix removes the
producer of stale copies instead (`xrr_move_item`'s "Self-consistency only" section check). The
ledger offers item_sync Rules or `world_sync_objects.md` decisions (W1) as its home; if W1 took it,
this is not a loss. Fix:
append to the "A peer applies a host fact" rule: "Facts carry no detection payload (no section on
`ITEM_MOVE`): a stale copy is fixed at its producer."

**R6 — loss — Takes / Decisions.** `xrr_peer_item_take_seam.md` §3's rejected alternatives are gone:
shipping a mod's `world_itm_*` tables to peers (a per-mod wire for one mod), and per-mod `parent_id`
polling (rf_packages and radio moved onto the seam). The guide keeps only "an adapter on the seam".
Fix: add to the "Never replay" paragraph: "Also rejected: shipping a mod's own tables to peers, and
per-mod polling of `parent_id`."

**R7 — loss — Known gaps › "Corpse loot can run on a dead avatar … No harm has been seen in-game."**
The ledgers (`xrr_wave6_reparent_verb.md` §4, `xrr_corpse_open_signal.md` §4) name the effect and
the missing guards: `death_manager.create_release_item`'s `keep_item` releases anim items and
rewrites weapon condition in the dead avatar's inventory, and neither `handle_container_open`
(`net/xrr_rpc_npc_trade.cpp`) nor `xrr_ensure_corpse_loot` checks `xrr_is_player_dummy`. "No harm
seen" hides what to look for. Fix: "…neither side checks for an avatar, so vanilla's release pass
(`keep_item`, weapon drop condition) runs over the avatar's real gear."

**R8 — loss — A dead player's body.** Guide: "looting a dead peer was enabled once and moved most
items onto the ground under new ids". The ledger (`xrr_wave6_reparent_verb.md` §4) adds that the
measurement predates the `xrr_promote_leased_id` identity-or-nothing change, so today's behaviour is
unknown. Fix: append "(measured before drops and puts became identity-or-nothing; today's behaviour
is unmeasured)".

**R18 — loss — Container-held writes: the chain window, item 2.** The guide says "the peer's
create gate lets item creates through" (true: `xrr_client_alife_create_blocked` returns false while
`peer_chain_window()` is set, `mirror/xrr_mirror_registry.cpp`) but not what becomes of a create
parented to a host-owned box. `xrr_container_item_mutate_forward.md` §4 row 1 routes it "ask / known
gaps if confirmed": a partial-ammo remainder `alife_create_item(section, stash_obj)` inside the
window makes a peer-local entity in the host's box that no channel announces ("a loss, not a dupe",
unconfirmed). Not traced here either. Fix: a Known-gaps line, worded as unconfirmed, or ask the
user.

## Nits

**R9 — nit — How a peer applies host moves.** "`NoOp`: the server entity already says so (tested
before anything else)". In `xrr_move_item` five refusals come first (host id out of range, no
server entity, not an item, no local actor, a move out of the own actor not host-stated). Fix:
"(tested before any look at the local copy)".

**R10 — nit — Identity, seam 3.** "it runs when no peer session is up". The gate is
`!xrr_is_peer_session()` — "this machine is not a peer in a session" — so it runs on a host with
peers connected (a transition) and in solo. "No peer session" reads as "no peers". Fix: "it runs on
any machine that is not a session peer (host or solo) when the sidecar has any character".

**R11 — nit — Identity, seam 4.** "It stops reserving when free ids would fall below the floor".
`xrr_reserve_gear_ids_after_load` tests `free < floor` before each peer and re-takes that peer
whole, so it can end below the floor. Fix: "Before each peer it checks the free ids against the
floor…; a peer is never split."

**R12 — nit — Identity, seam 7 (materialise).** Lists three arms; the code has a fourth: an unmarked,
unleased, free id is spawned at directly (requested-id spawn). And an entry whose spawn fails is
dropped from PeerDb (`next` never receives it). Fix: add "a free id is spawned at; a failed spawn
drops the entry."

**R13 — nit — Takes step 4.** "`xrr_inv_fields_diff`: every field but `ATTACHED`". It also never
diffs `fire_mode`, `gl_mode`, `SLOT`, `PLACE` or `FIXED`. Fix: "the snapshot's engine fields
(condition, count, ammo, addons and scope, uses, upgrades, launcher), not `ATTACHED` or the fire
modes".

**R14 — nit — The lease.** "It never shrinks while the peer holds it". The host's record shrinks as
ids are promoted (`host_lease_consume`) and when the after-load re-take loses ids. The intended claim
is about the wire. Fix: "The host never revokes an id from the peer's pool: `ID_LEASE_GRANT` carries
a count and ids, with no revoke."

**R15 — nit — The lease, hand-out list.** "`host_mint_lease_inline`, inside the level send …, from the
world being left" is true only for a transition; on a join or save-load notify the level send mints
from the current world. Fix: drop "from the world being left" here (the transition paragraph below
already says it).

**R16 — nit — Drops / Known gaps.** The drop handler's own log names a gap the guide omits: when the
avatar holds the item but the transfer to the ground fails, "the paired REMOVE will destroy it and
the dropper keeps an untracked copy" (`xrr_handle_player_item_drop`). Fix: one Known-gaps line under
Possession.

**R17 — nit — Takes.** "used by the ground pickup and the container take (a trade is not a take)":
companion loot is a `BUY` (`xrr_host_process_buy` → `xrr_transfer_item`), so a peer looting a
companion fires no `xrr_on_peer_item_take`. Worth saying, since to the player it is a take. Fix:
"(a trade is not a take, and neither is companion loot, which travels as a `BUY`)".

Not raised (checked and correct): the a-life seam order in `xrr_on_alife_ids_restored` (forget →
gear → leases, host-and-session gate on the lease half); the disconnect order; `CLIENT_READY`'s
re-take before the grant and the `host_has_lease` skip with its exact log text; the serve's
clear-then-retake-then-rekey order; the take/put/sell/drop arms and sender exclusion; the
`MUTATE`-unknown-pid exception mask; gifts (refuse when the giver's avatar does not hold it, host
recipient into the host actor, host-as-giver release on failure); money arms and refund; the
`CONTAINER_MUTATE` admission (three fields, parent = named container, box/corpse/dead avatar, offline
uses write dropped); the se-data voice routing (`host_voices_item` / world channel / own item /
`in_window`); m_data hold ceiling (30 s) and `apply_mdata`; bolts' `bolts_await_report` set at a
cross-level transition and cleared by `store_inventory` and the serve; the modular-scope zero rule;
the attached flag path; the bake/apply split. Style: no line numbers, dates, commit refs or
dev-process labels (`v13` is the sidecar's real version tag).
