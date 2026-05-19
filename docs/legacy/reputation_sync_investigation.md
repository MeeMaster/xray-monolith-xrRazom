# Reputation/Relation Sync Investigation

## How Vanilla Relations Work

`GetAttitude(from, to)` in `relation_registry_inline.h:69-93` sums five components:

```
attitude = personal_goodwill(from -> to)
         + reputation_factor(from.Reputation, to.Reputation)
         + rank_factor(from.Rank, to.Rank)
         + community_goodwill(from.Community -> to specifically)
         + community_to_community(from.Community -> to.Community)
```

Thresholds: `< attitude_neutral` = Enemy, `< attitude_friend` = Neutral, else Friend.

### Attack/Kill Cascade (`relation_registry_actions.cpp`)

When `RELATION_REGISTRY::Action(attacker, target, ATTACK)` fires:

1. **Group-level**: All members of target's `CGroupHierarchyHolder` group get `ChangeGoodwill(member_id, attacker_id, delta)` -- entire nearby squad becomes hostile.
2. **Community-level**: `ChangeCommunityGoodwill(target.Community, attacker_id, sympathy * community_member_attack_goodwill)` -- whole faction shifts (scaled by `Sympathy()`).
3. **Exemption**: `stalker_attack_team_mate = stalker && stalker_from` -- if both attacker AND target are `CAI_Stalker`, cascade is skipped ("friendly fire = accidental").

### Where Relations Are Stored

- `RELATION_REGISTRY` singleton -> `CALifeAbstractRegistry<u16, RELATION_DATA>`
- `RELATION_DATA` contains: `PERSONAL_RELATION_MAP` (u16 target_id -> SRelation) + `COMMUNITY_RELATION_MAP`
- Keyed by `u16 object_id()` -- assigned by server at spawn, new each session for proxies
- Serialized per-character in alife save system

### Trigger Point

`entity_alive.cpp:315-322`:
```cpp
if (g_Alive() && IsGameTypeSingle())
{
    CEntityAlive* EA = smart_cast<CEntityAlive*>(HDS.who);
    if (EA && EA->g_Alive() && EA->ID() != ID())
    {
        RELATION_REGISTRY().FightRegister(EA->ID(), ID(), this->tfGetRelationType(EA), HDS.damage());
        RELATION_REGISTRY().Action(EA, this, RELATION_REGISTRY::ATTACK);
    }
}
```

On death (`entity_alive.cpp:341-342`):
```cpp
if (IsGameTypeSingle())
    RELATION_REGISTRY().Action(smart_cast<CEntityAlive*>(who), this, RELATION_REGISTRY::KILL);
```

---

## Current Bugs

### Bug 1: Squad cascade is skipped for proxy attacks

`relation_registry_actions.cpp:190`:
```cpp
bool stalker_attack_team_mate = stalker && stalker_from;
```
Since `CProxyStalker` inherits `CAI_Stalker`, `stalker_from` is non-null -> entire group/community goodwill change is silently skipped. Only the single `ForceSetGoodwill(-10000)` in `xrr_rpc_npc_hit.cpp:76` applies (brute-force one-target only).

### Bug 2: FIGHT_HELP logic is Actor-only

The "you helped someone in a fight" positive boost (lines 117-141) only fires when `smart_cast<CActor*>(from)` succeeds. Proxy never gets credit for helping.

### Bug 3: No persistence across reconnect

Proxy gets a fresh `u16 object_id` each session. All personal/community goodwill stored against old ID is lost on disconnect.

---

## Answers

### 1. Can host's A-Life see peer based on its own reputation?

**Yes.** The relation system only needs `CInventoryOwner` interface (`object_id()`, `Community()`, `Reputation()`, `Rank()`, `Sympathy()`). `CProxyStalker` inherits all from `CAI_Stalker`.

Fix needed: exclude `CProxyStalker` from the "stalker-on-stalker = ignore" guard:
```cpp
bool stalker_attack_team_mate = stalker && stalker_from && !xrr_is_player_dummy(from->ID());
```

### 2. Can we persist peer reputation on host?

**Yes.** Two options:

**Option A (recommended):** Store relation snapshot in `PeerPlayerData`:
```cpp
struct PeerReputationSnapshot {
    xr_map<u16, CHARACTER_GOODWILL> personal_goodwill;  // NPC id -> goodwill toward proxy
    xr_map<CHARACTER_COMMUNITY_INDEX, CHARACTER_GOODWILL> community_goodwill; // faction -> goodwill toward proxy
};
```
On disconnect: snapshot all non-zero goodwill targeting proxy's object_id.
On reconnect: replay onto new proxy's object_id.

**Option B (stable ID):** Reserve fixed u16 range for peer proxies, always assign same ID. Deeper change to alife allocator.

### 3. How to propagate peer reputation change to host?

The relay already exists -- `PEER_NPC_HIT` sends hit to host, host applies `target->Hit(&hit)`, which fires `RELATION_REGISTRY().Action(proxy, target, ATTACK)`. The cascade just needs unblocking (Bug 1 fix).

For **peer-side awareness** (peer sees NPCs become hostile), send lightweight RPC:
```
PEER_RELATION_UPDATE (host -> peer):
  u8   count
  per entry:
    u16  npc_id (or 0xFFFF for community-level)
    u8   community_index (when npc_id == 0xFFFF)
    s32  new_goodwill
```

### 4. How to propagate "whole group becomes enemy"?

This is exactly what the vanilla cascade does once Bug 1 is fixed:
1. All group members get negative personal goodwill toward attacker
2. Entire community gets negative community-to-character goodwill (sympathy-scaled)

No custom code needed for host side. Just the one-line guard fix.

---

## Implementation Plan

| Step | What | Scope |
|------|------|-------|
| 1 | Fix cascade guard in `relation_registry_actions.cpp` | 1 line C++ |
| 2 | Remove `ForceSetGoodwill(-10000)` hack from `xrr_rpc_npc_hit.cpp:76` | Delete 1 line |
| 3 | Add `PeerReputationSnapshot` to `PeerPlayerData` | Small struct |
| 4 | Snapshot on disconnect, restore on reconnect in `xrr_peer_db.cpp` | ~50 lines |
| 5 | New `PEER_RELATION_UPDATE` RPC (host -> peer) | Standard msg pattern |
| 6 | Peer handler applies relation update to local registry | ~20 lines |

Step 1 alone fixes "only the one damaged becomes hostile". Steps 3-4 add persistence. Steps 5-6 add peer awareness.

### Key Files

| File | Role |
|------|------|
| `src/xrGame/relation_registry_actions.cpp` | Attack/Kill/Help cascades |
| `src/xrGame/relation_registry_inline.h` | GetAttitude formula |
| `src/xrGame/relation_registry.h` | Registry API |
| `src/xrGame/relation_registry.cpp` | ForceSetGoodwill / SetGoodwill / ChangeGoodwill |
| `src/xrGame/entity_alive.cpp:315-342` | Trigger points (Hit + Die) |
| `src/xrGame/xrRazom/net/xrr_rpc_npc_hit.cpp:76` | Current hack (ForceSetGoodwill -10000) |
| `src/xrGame/xrRazom/player/xrr_peer_db.h` | Peer persistence (add reputation here) |
| `src/xrGame/InventoryOwner.h:206-208` | Community()/Reputation()/Rank() accessors |
