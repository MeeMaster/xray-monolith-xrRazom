# Proxy Combat Engagement Investigation

## Symptom

Peer shoots an NPC from behind. The relation cascade fires correctly — the
target and faction become hostile. But the NPC never turns, never investigates,
never engages. Peer can empty a magazine into the same target's back and the
NPC dies without ever reacting. When the same scenario is played with the host
Actor, the NPC eventually turns and engages without needing line-of-sight.

## Hit Pipeline (Both Actor and Proxy)

C++ side is symmetric:

1. Bullet / `PEER_NPC_HIT` → `CAI_Stalker::Hit` (`ai_stalker_fire.cpp:266`)
2. `memory().hit().add(power, dir, attacker, bone)` populates hit memory
3. `inherited::Hit` → `CCustomMonster::Hit` → `CEntityAlive::Hit`
4. `RELATION_REGISTRY::Action(attacker, target, ATTACK)` fires goodwill cascade
5. Memory tick → `CMemoryManager::update()` calls `danger().add(*hit_object)`
   for every hit object → `CDangerManager` produces `eDangerTypeAttacked = 5`
   with the attacker as `object()`

Both attackers reach the same code with the same data. The divergence is on
the Lua side.

## The Lua-Side Divergence

Anomaly's `xr_danger.script` **replaces** the engine's danger evaluator at
[xr_danger.script:859-860]:

```lua
manager:remove_evaluator(stalker_ids.property_danger)
manager:add_evaluator(stalker_ids.property_danger, evaluator1)
```

`evaluator_danger:evaluate()` → `eval_danger()` → **`is_danger()`** (local function
at xr_danger.script:157). The proxy hit is filtered out at line 218:

```lua
if not (best_danger_object
        and (IsMonster(best_danger_object) or IsStalker(best_danger_object))
        and npc:relation(best_danger_object) >= 2) then
    return false
end
```

`is_danger` returns false → `danger_flag` stays false →
`evaluator_check_danger:evaluate` returns false → the script danger action
never runs → NPC never investigates → NPC never sees proxy → NPC never enters
combat. The target sits like a paper target.

## Root Cause: Three Independent Bugs

### Bug 1 — `IsStalker` doesn't recognize proxies

[`object_factory_register.cpp:260`](../src/xrServerEntities/object_factory_register.cpp#L260):

```cpp
ADD(CProxyStalker, CSE_ALifeHumanStalker, CLSID_AI_PROXY_STALKER, "proxy_stalker");
```

[`clsid_game.h:26`](../src/xrServerEntities/clsid_game.h#L26):

```cpp
#define CLSID_AI_PROXY_STALKER  MK_CLSID('A','I','_','P','X','S','T','L')
```

Vanilla `IsStalker` ([_g.script:2838-2843] in `C:\tmp\anomaly_unpacked`):

```lua
function IsStalker(o, c)
    if not (c) then c = o and o:clsid() end
    return c and (c == clsid.script_stalker
               or c == clsid.script_actor
               or c == clsid.stalker
               or c == clsid.actor) or false
end
```

`clsid.proxy_stalker` (the section name registered by `ADD`) is exposed to Lua
as a numeric value (32 in our test build) but the four hardcoded checks above
all reject it. `is_danger` rejects the proxy.

### Bug 2 — `save_var` / `load_var` boolean false bug

[_g.script:2598-2612]:

```lua
function load_var(obj, varname, defval)
    ...
    return db.storage[id].pstor and db.storage[id].pstor[varname] or defval
end
```

The `... or defval` idiom returns `defval` when `pstor[varname]` is `nil` **or
`false`**. So `save_var(npc, "xr_combat_ignore_enabled", false)` writes false
but `load_var(npc, "xr_combat_ignore_enabled", true)` reads back `true`.

This breaks the vanilla "Actor shot us → unlock combat" fast-path in
[`xr_combat_ignore.script:129-132`]:

```lua
if (ene_id == AC_ID and load_var(obj, "xr_combat_ignore_enabled", true) == false) then
    st.enemy_id = ene_id
    return true
end
```

The Actor combat path never goes through this branch in practice; Actor
combat works because the actor passes the full filter chain via different
conditions. Our proxy must do the same.

### Bug 3 — `combat_ignore` condlist is Actor-centric

Most NPCs have a logic-section `combat_ignore` condlist like
`{!actor_enemy} true, false` — read as: "ignore combat unless the Actor is the
enemy". `ignore_enemy_by_overrides` evaluates this for **any** candidate
enemy, including the proxy. The condlist resolves to `true` (ignore) for
non-Actor enemies regardless of relation.

## Failed Approach: Global `IsStalker` Patch

First attempt: monkey-patch `_G.IsStalker` to also accept `CLSID_AI_PROXY_STALKER`.

Crashed twice:

1. **Save load** — `xr_conditions.script:1684` calls `IsStalker(server_entity)`
   during smart_terrain job assignment. My wrapper tried `o:id()` but server
   entities expose `id` as a numeric field, not a method, producing
   `attempt to call method 'id' (a number value)`.

2. **Peer join** — `dynamic_news_manager.WelcomeToNetwork` iterates 65 534 ids
   and calls `IsStalker(nil, se_obj:clsid())`. With my patch the proxy passed,
   then `se_obj:alive()` was called on something that didn't expose the method
   (specific failure mode unclear; the proxy's alife state during the welcome
   window may be partial). The whole vanilla iteration system was never wired
   to handle proxies.

~65 vanilla scripts call `IsStalker` (see commit message). A global patch
opens every one of those code paths to proxy participation, which is not what
we want — we just want the proxy to count as a stalker for danger evaluation.

## Final Fix: Four Scoped Wrappers

[`xrr_patch_common.script`](../xrRazom/gamedata/scripts/xrr_patch_common.script)
`patch_combat_ignore_proxy_bypass()`:

1. **`xr_combat_ignore.ignore_enemy_by_overrides`** — return `false` for
   proxies, so the `{!actor_enemy} true, false` condlist stops gating.

2. **`xr_combat_ignore.is_enemy`** — return `obj:alive() and enemy:alive()
   and obj:relation(enemy) >= 2` for proxies, skipping the entire vanilla
   filter chain (safe-zone / distance / condlist overrides).

3. **`xr_danger.evaluator_danger:evaluate`** — wrap with a **scoped IsStalker
   swap**. Save the vanilla `_G.IsStalker`, install a proxy-aware version,
   call `orig_eval` via `pcall`, restore vanilla. Every other vanilla code
   path (`dynamic_news_manager`, `smart_terrain`, `xr_motivator`, ~60 others)
   sees the unchanged `IsStalker` and stays blind to proxies. `pcall` ensures
   that even if vanilla throws inside the evaluator, the global pointer is
   always restored.

4. **`heli_combat:is_enemy`** — same scoped IsStalker swap. The vanilla
   `heli_combat:is_enemy` at [heli_combat.script:79](../../../../../tmp/anomaly_unpacked/scripts/scripts/heli_combat.script)
   rejects `if not (IsStalker(obj) or IsMonster(obj))` before reaching the
   `heli_enemy_flag` / community / distance checks. With the swap active, the
   proxy passes that filter and the rest of the function handles it correctly
   — `bind_heli.script:232` already sets `db.storage[proxy_id].heli_enemy_flag`
   when the proxy attacks the heli, so subsequent targeting works the same as
   any other entity. (Not in-game tested — heli encounters are scripted/warfare
   events that are hard to trigger on demand.)

The scoped swap is shared between wrappers 3 and 4 via a local helper
`call_with_proxy_isstalker(fn, ...)` that always restores `_G.IsStalker` via
`pcall`, even if vanilla throws.

Solo mode is a complete no-op because `XrrPlayers():IsPlayerDummy(id)` returns
false for every id when there's no host session. Peer mode is also harmless:
`xrr_patch_client.apply()` runs after `xrr_patch_common.apply()` and replaces
`xr_combat_ignore.is_enemy` with `RETURN_FALSE` for mirror inertness.

### Why Monster Perception Doesn't Need a Patch

The C++ enemy manager (`CEnemyManager::useful`) calls a Lua callback only when
one has been registered via `npc:set_enemy_callback(...)`. The only script
that ever registers an enemy callback is `xr_combat_ignore.reset_generic_scheme`
([xr_combat_ignore.script:435]), which runs only for entities that get the
`xr_combat_ignore` generic scheme — i.e. stalker NPCs. Monsters never go
through that path, so `m_useful_callback` is nil for them and the C++
`useful()` returns true unconditionally. Monster perception only needs the
proxy to be visible (`STYPE_VISIBLEFORAI`, set by `CCustomMonster::net_Spawn`)
and at hostile relation (set by the cascade in `CEntityAlive::Hit`). Both are
already true for proxies.

`bind_monster.script:196` and `bind_heli.script:254` do call `IsStalker(obj)`,
but only to attribute kill stats ("killed_monsters", "helicopters_downed").
A proxy kill is silently uncredited — peer should track its own stats client-
side anyway.

`mob_camp.script:204` rejects proxies in the `enemy == nil and was_hit` branch
that decides whether an idling camp mutant should return home. It's an
edge-case scheme used by warfare camp jobs, not primary monster behavior,
and a proxy hit still propagates through the regular C++ enemy manager —
not patched.

## Verification Sequence (from the test session that confirmed the fix)

```text
[xrRazom][combat] proxy clsid resolved — PROXY_CLSID=32
[xrRazom][combat] proxy bypass patch INSTALLED (...)
[xrRazom][combat] HIT_CB npc=sim_default_stalker_019434 attacker=stalker_xrr_proxy_stalker1451 relation_pre=1 first_hit=true
[xrRazom][combat] is_enemy FIRST-CALL npc=sim_default_stalker_019437 proxy=stalker_xrr_proxy_stalker1451 relation=2 result=true
[xrRazom][combat] is_enemy FIRST-CALL npc=sim_default_stalker_019434 proxy=stalker_xrr_proxy_stalker1451 relation=2 result=true
... (10 different NPCs evaluated, relation=2 result=true for all)
[xrRazom][danger] eval npc=sim_default_stalker_019434 result=true bd_type=5 bdo=stalker_xrr_proxy_stalker1451 proxy_is_bdo=true
```

`bd_type=5` is `eDangerTypeAttacked` ([danger_object.h:23]). `result=true`
means `is_danger` passed, `danger_flag` was set, the script danger action
took over and the NPC investigated.

## Reference Tables

### `CDangerObject::EDangerType` ([danger_object.h:16-27])

| Value | Symbol                          | Source                                  |
| ----- | ------------------------------- | --------------------------------------- |
| 0     | `eDangerTypeBulletRicochet`     | `SOUND_TYPE_BULLET_HIT` near NPC        |
| 1     | `eDangerTypeAttackSound`        | `SOUND_TYPE_WEAPON_SHOOTING` near NPC   |
| 2     | `eDangerTypeEntityAttacked`     | `SOUND_TYPE_INJURING`                   |
| 3     | `eDangerTypeEntityDeath`        | `SOUND_TYPE_DYING`                      |
| 4     | `eDangerTypeFreshEntityCorpse`  | visible corpse                          |
| 5     | `eDangerTypeAttacked`           | **hit memory** (the proxy-hit path)     |
| 6     | `eDangerTypeGrenade`            | grenade                                 |
| 7     | `eDangerTypeEnemySound`         | enemy sounds when relation is enemy     |

### Script-Side Filter Chain

```text
CMemoryManager::update (C++)
  └─ danger().add(hit_object)         eDangerTypeAttacked (5)
xr_danger.evaluator_danger:evaluate (Lua, replaces C++ evaluator)
  └─ eval_danger
     └─ is_danger (local)
        ├─ heavy_wounded / hostage / safe_zone
        ├─ best_danger_object IsStalker or IsMonster                  ← Bug 1
        ├─ npc:relation(best_danger_object) >= 2                       ← cascade
        ├─ corpse_detection / help_wounded / kill_wounded schemes
        ├─ best_danger_object:alive()
        ├─ xr_combat_ignore.is_enemy(npc, best_danger_object, true)    ← Bug 2/3
        └─ danger_in_radius (120 000 sq m for "attacked")
```

`is_enemy(npc, proxy, true)` internally calls `ignore_enemy_by_overrides`
which evaluates the NPC's `combat_ignore` condlist — Actor-centric, see
Bug 3. Our three wrappers neutralise that gate for proxies without changing
behaviour for any other entity type.
