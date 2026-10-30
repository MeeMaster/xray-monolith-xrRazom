# Ledger: docs/audits/peer_local_minting_audit_2026-09-13.md

Package W1 (group G3). HISTORY: its census re-checked against the tree (static read, `docs/cleanup` HEAD); the sites
still live go to known gaps. Paths relative to `src/xrGame/xrRazom/` unless stated.

## 1. Verdict

**HISTORY** (confirmed). The audit's premise is gone: `xrr_adopt_host_id` no longer logs `minting identity-less` and
no caller spawns on its refusal, except gear restore. Every host-object spawn on the peer now goes through
`xrr_claim_host_id` (`sync/xrr_mirror_map.cpp`) and refuses or waits. The per-entry fallback tally
(`s_fallbacks_this_entry`, `adopt fallbacks last world entry`, `WORLD-BUILD DIVERGENT`) is gone. Of the 11
identity-less sites, 1 still mints identity-less, 6 now refuse, and 4 are gone with their files or channels. The host-
side identity loss the audit names "for orientation" is fixed: `xrr_promote_leased_id` adopts a free id or refuses,
never a fresh mint.

## 2. Facts to fold — the census today

§1 sites (the audit's "mint identity-less on refusal"):

| # | Audit site | Today | Still mints locally? |
|---|---|---|---|
| 1 | mirror / avatar spawn (`mirror/xrr_mirror_spawn.cpp`) | `MirrorRegistry` claim: `xrr_claim_host_id(id, sec, "mirror", false)`; Wait → retried `MIRROR_CLAIM_RETRY_MS` (5 s), Refused → `mirror claim refused … entry dropped`. Creature rows: `register_row` → `xrr_host_row_claim_id` | no — refuses |
| 2 | peer grenade drain | `drain_pending_grenades`: unnamed id or a claim other than Claimed → `not claimed here — no visual`; spawn at the host id | no — refuses |
| 3, 4 | `CONTAINER_SNAPSHOT` offline / live reconcile (`sync/xrr_container_sync.cpp`) | gone: no spawn in `xrr_container_sync.cpp`; box contents are rows + item facts | gone |
| 5–7 | `spawn_ground_item` / ITEM_SPAWN into a box / into a live parent (`sync/xrr_world_items.cpp`) | file gone; `spawn_copy` (`sync/xrr_item_facts_peer.cpp`) claims, logs `ItemSpawn: … not claimed here (…) — not spawned` | no — refuses (parented waits park) |
| 8 | gift into the local actor (`sync/xrr_send_to_peer.cpp`) | `xrr_spawn_gift_into_actor`: host id → claim; Wait parks under the own actor, Refused → `the id is held here — not spawned`. No id → a section spawn at a fresh (lease) id, by design | no for host ids; section-only gift is a deliberate lease mint |
| 9 | gear bundle (`player/xrr_pending_restore.cpp`) | `XrrPendingRestore::inject_at_world_create`: `xrr_adopt_host_id` fails → `spawn_item(…, 0xffff)`, logs `gear restore: id=… taken locally — minting identity-less`, counted in `Gear injected … (N id fallback(s))` | **yes — the one live site** |
| 10 | heli mirror mint (`sync/xrr_heli_sync.cpp`) | gone: helis ride rows | gone |
| 11 | `WORLD_OBJECT_SPAWN` (`sync/xrr_world_objects.cpp`) | `spawn_world_object` claims, `WorldObject … not claimed here — not spawned` | no — refuses |

Fact for the guide: **[in-guide: The claim, out of scope]** — "Gear restore … is the one caller that may still log
`minting identity-less`" is correct. Note the gear path uses the bare `xrr_adopt_host_id`, not the claim: it never
evicts a squatter or withdraws a pool id (none is expected, since the host serves gear ids reserved before it mints
the lease, `xrr_serve_peer_gear_ids`). One clause, optional.

§3 (dead adopt in `xrr_apply_container_put`): gone. The container put is `sync/xrr_container_intent.cpp` arm 2,
`xrr_promote_leased_id`, with "Refused: never a fresh spawn". Trade sell likewise (`sync/xrr_trade_sync.cpp`).

§4 deliberate peer mints (all draw the lease through `PerformIDgen(0xffff)` → `xrr_lease_draw`):

| Audit entry | Today |
|---|---|
| mirror torch (`mirror/xrr_mirror_torch.cpp`) | gone: the file spawns nothing |
| avatar's bolt | `CXrrPeerAvatar::mint_local_bolt` (`player/xrr_peer_avatar.cpp`), reached from `MirrorRegistry::spawn_weapon_entity`; peer only, latched on the server child list |
| squad beacon | `sync/xrr_squad_sync.cpp`, `BEACON_SECTION` `spawn_item` |
| `xrr_spawn_section_into_actor` | gone from the tree (it lives only in stale `.claude/worktrees/`); the actor-parented Lua create (`id_parent == 0`) replaces it |
| task shadow | now C++: `xrr_create_task_shadow` (`mirror/xrr_mirror_registry.cpp`) via `XrrAlife():CreateShadow`, called from `xrr_create_shadow_npc` (`xrr_net_client.script`); no longer `xrr_create_direct` |

→ `world_sync_objects.md` "The claim", **Out of scope**: lists gear restore and task shadows only. **[missing]**: the
avatar's local bolt, the squad beacon, and the section-only gift (`xrr_item_intent_gift_section`, already in
item_sync "Section-only gifts"). Task shadows: add the C++ anchor `xrr_create_task_shadow`.

§5 gate bypasses (where a peer mints with no host record):

| Bypass | Today | Home |
|---|---|---|
| `id_parent == 0` exempt | still: `xrr_gated_spawn_item2/3`, `xrr_gated_spawn_ammo`, `xrr_gated_register` (`alife_simulator_script.cpp`) | **[in-guide: engine doc Create, spawn, register]** |
| workshop bypass window | now the peer-chain window (`XrrNet():SetPeerChainWindow`, `run_peer_chain` in `xrr_patch_workshop.script`); `xrr_client_alife_create_blocked` (`mirror/xrr_mirror_registry.cpp`) returns false inside it for any parent | **[in-guide: item_sync chain window + known gap "A create parented to a host-owned box inside the chain window"]** |
| `xrr_create_direct` | ungated alias bound to `create` / `spawn_item*` (`alife_simulator_script.cpp`); its one Lua caller is the `_G.alife_create` shim in `xrr_patch_client.script`, for `level_changer` sections only (explicit-id creates now go through the gated `create`) | **[missing]**: a peer-created level changer is a peer-local object no channel announces → `world_sync_objects.md` known gaps (no base-game caller found; unverified) |
| lease starvation | still: dry pool → `PerformIDgen` falls through to the vanilla mint, `lease pool DRY` (`xrr_lease_draw`); the pre-grant window (`s_last_draw_pregrant`) is gone — the lease is applied before the build's first mint | **[in-guide: engine doc Ids]** |
| `create_ammo` | gated on `id_parent != 0` (`xrr_gated_spawn_ammo`) | **[in-guide: engine doc]** |

Not in the audit, also a peer-local mint path: engine-internal C++ spawns (`CWeapon::SpawnAmmo`, `F_entity_Create` +
`M_SPAWN`) run on the peer. **[in-guide: engine doc "the peer runs its own server"]**.

## 3. Decisions worth keeping

- **Refuse, never mint at a fresh id.** A copy at the wrong id is unaddressable by every id-keyed sync; a missing
  object is what a divergent one is already worth. This is "identity or nothing" (overview). **[in-guide]**
- **Gear is the deliberate exception**: refusing would boot the peer without its own gear, so it restores under an
  unshared id and logs it. **[in-guide: The claim, out of scope]**.
- **Refusal precedents keep their shape:** a parked parented fact that expires is dropped, not minted parentless
  (`xrr_park_parented_spawn` deadline, `sync/xrr_item_facts_peer.cpp`). Already guide material ("parks in the parented
  queue").

## 4. Open items

| Item | Code confirms open? | Home |
|---|---|---|
| Gear restore mints identity-less on a failed adopt | yes (`inject_at_world_create`) | already `item_sync.md` Identity ("A failed adopt is the only remaining place…") and `world_sync_objects.md` out-of-scope; no new row |
| Peer `alife_create` of a `level_changer` section bypasses the gate | yes (`xrr_patch_client.script` shim → `xrr_create_direct`); no base caller found, mod callers unknown | `world_sync_objects.md` known gaps, worded unconfirmed; proposed code_issues row K2 |
| Chain-window creates parented to a host box | yes | already item_sync known gaps |
| Silent mint before the first lease | yes, rare | item_sync known gaps (Ids), optional |
| "Whether any of the 11 fires" (gate run) | moot: 10 of 11 refuse or are gone | drop |

## 5. Contradictions

- **SI11 adopt contract.** Doc: `xrr_adopt_host_id` logs `minting identity-less` with two arms and the caller spawns
  anyway. Code: `xrr_adopt_host_id` returns `u16(-1)` silently and only `xrr_pending_restore.cpp` logs that text.
  Settled by code.
- **SI12 host-side identity loss.** Doc "What this audit does NOT cover": `xrr_possession.cpp` promote of an id
  neither leased nor free, container put / trade promote failure → fresh spawn. Code: `xrr_promote_leased_id` adopts
  a never-leased free id or refuses (`TAKEN on host — not promoted`); container put and trade sell do nothing on
  refusal. Settled by code.

## Code comments (list only, not edited)

| File | Site | Was | Proposed now |
|---|---|---|---|
| `sync/xrr_container_intent.cpp` | container put, the duplicate-PUT early return | "A duplicate PUT must not reach arm 2: the promote would find the lease consumed and fresh-mint an identity-less copy." | "A duplicate PUT finds the item already in the container: refresh its props, nothing else." (the promote never fresh-mints, and with an entity at the id arm 2 is not reached — it would restate) |

## Stale links

- `docs/gamma/nito_pack_triage_2026-09-21.md` (one mention, package G) and `docs/README.md` row 120.
- The audit links `xrr_stable_peer_item_ids.md` (deleted by I) and memory `project-remove-peer-adopt-fallbacks`
  (check whether that memory note still exists before repointing).
