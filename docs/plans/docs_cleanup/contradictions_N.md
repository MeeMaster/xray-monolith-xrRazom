# Contradictions: package N

Doc-says / code-does rows from the N ledgers. Full text in each named ledger. **Rule:** the guide
states only what the code does.

| Id | Ledger | Doc says | Code does | State |
|---|---|---|---|---|
| N1 | xrr_coop_companions | NPC info snapshot goes "behind every `LOAD_LEVEL`" | `xrr_send_actor_snapshot` → `XrrNpcInfoSync::send_snapshot`, sent right behind `WORLD_CREATE` (`xrr_level_send_world_create`) | settled by code |
| N2 | xrr_coop_companions | "Avatar goodwill is already forced to ally by `xrr_disguise_sync`" | Companion→avatar ally goodwill is forced only in `disg_eval_proxy`, i.e. only while that peer is disguised | **open: ask user** whether companions stay friendly to an undisguised hostile-faction avatar |
| N3 | xrr_coop_companions (memory `project-coop-companions`) | "A companion mirror has no squad (`get_object_squad` returns nil)" | Squad rows: a peer holds a squad whenever it holds a member; nil only while the row is parked/dropped | settled by code; memory line stale |
| N4 | xrr_coop_companions | Parts resync "now also" broadcasts for companion-held items (only live-NPC case) | `host_voices_item` also covers every live NPC's ruck (`xrr_npc_ruck_item`); companion predicate adds slot/belt items | settled by code |
| N5 | xrr_peer_hit_callback_seam | Body: no new message, local `eHit` raise with `invulnerable()` gate, bar lags one hit | `PEER_NPC_HIT_ECHO` slot; `eHit` raised only in `xrr_handle_peer_npc_hit_echo`; no invulnerable gate (rev 2 agrees) | settled by code |
| N6 | xrr_peer_hit_callback_seam | Send gates `mirrors().is_mirror_or_corpse` + `dummies().is_dummy_local`; sites behind a mirror test | Sites gate on `xrr_peer_world()`; sender tests `xrr_is_npc_mirror(victim)` only | settled by code |
| N7 | xrr_peer_hit_callback_seam | Heli binder ticks on a mirror, `st.hit` live | `CHelicopter::Hit` returns early on a peer; `patch_peer_heli_binder` marks the peer heli initialised/story/immortal | settled by code (reason 2 stale; reason 1 holds) |
| N8 | xrr_peer_hit_callback_seam vs `engine/actor-avatar-npc.md` | Design: `xr_logic` never sets up schemes on a mirror | Engine doc: a mirror's `net_Spawn` still runs `xr_logic` setup | settled by code: engine doc right (`setup_gulag_and_logic_on_spawn` → `xr_logic.initialize_obj`, since a peer's `register_npc` is a no-op); design wrong |
| N9 | xrr_peer_hit_callback_seam | Echo `eHit` "skipped for a boneless or killing hit" | Skipped only for a monster; a stalker raises on both (vanilla order) | settled by code |
| N10 | xrr_peer_hit_callback_seam | `gameplay_silent_kills` / killing-friends never count a peer's hit; fix = one rewrite each | Silent kills: `xrr_rewrites/xrr_silent_kills.ltx` + `xrr_patch_silent_kills` + `xrr_patch_stealth_kill_detection`. Killing friends: peer before-hit raise records it; `xrr_patch_killing_friends` own-goodwill scope | settled by code |
| N11 | — | (unused: checked, no contradiction) | — | — |
| N12 | xrr_peer_hit_scale | Use-intent `obj_id` is `u32` and `level.object_by_id` truncates | The `u16` Lua binding (`lua_world_send_use_intent`) wraps it on the peer | settled by code |
| N13 | xrr_peer_hit_scale (memory `project-perk-based-artefacts-investigation`) | Memory: host Dragon's Eye explosion waits on Living Fire Fix 3 | `MarkPlantedExplosive` gone; G15 recorded pass in `xrr_living_fire_fixes.md` | settled; memory item stale |
| N14 | xrr_peer_hit_scale | Per-victim state in separate tables (`hit_type[id]`, `de_roll[id]`) | One `records[id]` with fields, plus `hit_bone` | settled by code |
| N15 | xrr_peer_hit_scale | `FOUNTAIN` flag | No such flag; money sections always fountain (doc §13 agrees) | settled by code |
| N16 | guide_check_N (code comment) | `CWeaponRG6::RefillMagazineForMirror` / `CWeaponSSRS::` comments: several `SpawnRocket` in one frame exhaust the ID pool ("Not enough IDs", `id_generator.h:100`) | The assert fires only when every generator block is empty; peer spawns draw from a 512-id lease with a local fallback. Real reason: one rocket is all firing needs, and the refill runs every replayed burst | settled; replacement comments in `guide_check_N.md` §3 |
| N17 | guide_check_N | Guide links `NPC_HIT_PEER` to `actor-avatar-npc.md#hits` | That section covers peer→NPC only; `NPC_HIT_PEER` is in "The peer avatar" / `player_sync.md` | settled; fix the link |
