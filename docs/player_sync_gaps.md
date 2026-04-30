# Player Sync Gaps — xrRazom vs STogether

Analysis date: 2026-04-29

## 1. PDA Map Marker on Proxy Spawn - SHIPPED

**Priority:** High | **Effort:** Trivial (2 Lua lines)

STogether adds `level.map_add_object_spot(id, "green_spot", character_name())` on proxy `net_spawn` and removes it on `net_destroy` (`MBindStalker_STOGETHER.script:16,39`).

xrRazom: proxy appears in-world but is invisible on minimap/PDA. Add the spot in `xrr_net_server.script:OnClientReady` after registering the dummy, remove on disconnect.

## 2. Item Drop / Pickup Sync — SHIPPED 2026-04-30

Typed `PLAYER_ITEM_DROP` (0x2A) and `PLAYER_ITEM_PICKUP` (0x2B), peer→host→all relay. Engine bridge in `CActor::OnItemDrop` / `OnItemTake` (skips `just_before_destroy` consumption path). Receivers spawn via `CALifeSimulator::spawn_item` (+0.5m Y so physics settles instead of clipping floor) and despawn via `GE_DESTROY` event for online entities or `release()` for offline ones. Pickup matcher uses engine position (not stale `o_Position`) within 4m of the picked-up location.

## 3. Consumable / Pickup Animation Broadcast

**Priority:** Low | **Effort:** High (requires custom animations)

STogether broadcasts animations for item interactions (`MPCallbacks_STOGETHER.script:29-58`):
- `actor_on_item_take` → pickup animation on proxy
- Eating, drinking, bandaging, medkit, drugs → corresponding use animation on proxy

The animations used (`werasik2aa_pickup`, etc.) are custom assets bundled with STogether, not vanilla. Replicating this would require creating or sourcing new animations, not just wiring up sync.

xrRazom: no item-use/pickup visuals on proxies.

## 4. Stamina / Power Replication

**Priority:** Low-Medium | **Effort:** Small (1 new mask bit)

STogether tracks `db.actor.power` per-player and resets it to 1 on respawn (`MPMain_GamePatches_STOGETHER.script:274`).

xrRazom: PLAYER_STATE does not carry a stamina/power field. Edge case: a sprinting peer whose proxy can't transition to sprint because local power is zero on the receiver side. The receiver-owned velocity classification in `UpdateCL` partially papers over this.

## 5. body_state_flags Completeness

**Priority:** Audit needed | **Effort:** Depends on findings

Vanilla `actor_mp_state.h:99` packs `body_state_flags : 15` which includes crouch, run, sprint, jump, lean, prone. Our `AiStateMask` in `xrr_player_sync.h` may only cover the movement tier subset.

**Action:** audit `xrr_player_sync.h` AiStateMask bits against the full `body_state_flags` layout in `actor_mp_state.h:96-101`. If crouch/jump/prone bits are unmapped, those animations won't replicate correctly.

## 6. World Interaction Sync (Campfire / Door / Button)

**Priority:** Low | **Effort:** Medium

STogether handles `OnPlayerInteracted` for world objects (`MClientCall_STOGETHER.script:132-180`). Not strictly player-state but affects shared-world feel.

xrRazom: no world-interaction sync. Deferred.

## Future Considerations

- Configurable respawn on death (teleport to nearest campfire / smart terrain). STogether has this as MCM toggle.
- `DropInvOnDeath` / `ClearInvOnDeath` MCM toggles — optional loot-drop behavior on player death.

## Not a Gap

| Feature | Status |
|---------|--------|
| Radiation | Already replicated (`PLAYER_RADIATION = 0x0200`) |
| Player death pose | Proxy already ragdolls like any NPC on death. STogether's `OnICustomAnimation("waunded_1_idle_0")` was a workaround for their proxy type. |
| P2P trade | STogether doesn't have it either |
| Task sync | Tracked as deferred (CLIENT_LEVEL_READY Phase 2) |
| `SetDrawPlayerMarks` | Lua map spot is sufficient |

## Reference Files

- `Enemy mod/gamedata/scripts/MBindStalker_STOGETHER.script` — map spot pattern
- `Enemy mod/gamedata/scripts/MPCallbacks_STOGETHER.script` — animation broadcasts
- `Enemy mod/gamedata/scripts/MPMain_GamePatches_STOGETHER.script` — death/respawn, item drop
- `Enemy mod/gamedata/scripts/MPMain_STOGETHER.script:844` — SetDrawPlayerMarks
- `xray-153-ship/src/xrGame/actor_mp_state.h:96-101` — body_state_flags layout
- `xrRazom/src/xrGame/xrRazom/sync/xrr_player_sync.h` — current AiStateMask
- `xrRazom/gamedata/scripts/xrr_net_server.script` — proxy spawn (map spot target)
