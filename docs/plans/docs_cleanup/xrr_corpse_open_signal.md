# Ledger: docs/designs/peer-authority/xrr_corpse_open_signal.md

Package I, target `docs/guides/item_sync.md` ("Corpse loot"). `NT` = `src/xrGame/xrRazom/net/xrr_rpc_npc_trade.cpp`;
`NC` = `xrRazom/gamedata/scripts/xrr_net_client.script`; `PC` = `xrRazom/gamedata/scripts/xrr_patch_client.script`.

## 1. Verdict

**ABSORBED → `guides/item_sync.md`** (proposed FOLD), with additions. The doc's status line ("design,
rev 2 … nothing implemented") is stale (the ⚠ in the README); §10 says implemented and merged. The
built mechanism is the guide's "Corpse loot" section and it is correct. Missing: the per-machine
semantics (each machine's riders fire at its own first open), the accepted host-first-opener cost, the
deferred reply, and the Haruka split as the worked example. Most of the doc (eager-era matrix,
deletion list, review record) is history.

## 2. Facts to fold

- **No death-time loot path.** Nothing generates corpse loot at death: `xrr_finalize_corpse`,
  `xrr_corpse_finalize`, the pending-death-drop machinery and the death-time corpse broadcast are gone
  (grep: no hits for any of them). Generation runs at the first open: on the host, vanilla
  `use_callback`; for a peer, `CONTAINER_OPEN`. **[in-guide: Corpse loot]** ("generated at the first
  open, by vanilla, on the host").
- **Host, peer open** (`handle_container_open` Corpse arm, `NT`): Lua `xrr_ensure_corpse_loot(id)`
  (`NC`), then `xrr_schedule_deferred_box_send(sender, id, kind=1)` (created items need a server tick
  to reach the inventory). `xrr_ensure_corpse_loot`: `_G.xrr_looting_for_peer = true` around a `pcall`
  of `death_manager.create_release_item` through the module field (wrappers fire), then
  `item_money.actor_on_loot_money` (mints the money item; idempotent, zeroes `corpse:money()`).
  **[in-guide]**; the deferred reply **[missing]** (one clause).
- **Corpse contents reach peers as facts** (creation rows / `ITEM_SPAWN` with the corpse as parent,
  releases, `ITEM_MOVE`), opener or not; `CONTAINER_READY` is only the "prep done" signal
  (`world_sync_objects.md` "Boxes, corpses and traders"). **[in: world_sync_objects]**; item_sync needs
  one pointer sentence. **[missing]**.
- **Per-machine riders.** `death_dropped` (vanilla `se_save_var` inside `create_release_item`) is set
  on each machine by its own first open: the peer's local vanilla branch runs at its first open over a
  gutted body (leaf mutes, `PC`) and sets its own flag; xrRazom writes no `death_dropped` anywhere
  (grep: only the vanilla quest script). So per-player riders (XP, faction encyclopedia unlock,
  `npc_on_use`) fire once per machine, at that machine's first open; late joiners need nothing.
  **[missing]** — the key behavioural fact of this design.
- **Accepted cost: the host is first-opener-gated.** A peer-first open runs generation on the host and
  sets the host's flag, so the host's own later open falls through vanilla's living-NPC path: no host
  XP, no faction unlock for that corpse. **[missing]** → known gaps (or decisions).
- **Peer leaf mutes** (`PC`, inside the client apply): `create_item`, `try_spawn_ammo`, GAMMA's
  `try_spawn_powders/_bullets/_casings/_sin_artefacts`, `spawn_cosmetics`, `set_weapon_drop_condition`
  → NOP; `keep_item` → `RETURN_FALSE`; `item_money.actor_on_loot_money` → NOP;
  `death_manager.item_by_story_id` emptied and `init_drop_settings` wrapped to re-empty it (its
  condlist's `%+info%` effects would replicate); `treasure_manager.try_spawn_treasure` /
  `create_random_stash`, `xrs_rnd_npc_loadout.create_item_on_npc` → NOP; `guaranteed_loot`'s
  `npc_on_use` unregistered. `create_release_item` itself stays live. **[in-guide: Corpse loot]** (short
  form); the `item_by_story_id` reason **[missing]** (one clause).
- **Inertness does not rest on the mute list**: the client alife-create gate
  (`xrr_client_alife_create_blocked`, `alife_simulator_script.cpp` gated `create` / `spawn_item` /
  `create_ammo`) refuses every non-actor-parented create on a peer, and the host-owned release refusal
  in `_G.alife_release` (`xrr_core.script`) covers the release half; the mutes only cut RNG churn and log
  noise. **[missing]** — this is the rule that makes the section robust to unknown mods.
- **Haruka Scavenging, worked example** (`xrr_patch_skills.script`): on a peer `scavanger_effect` runs
  with skill 0 (XP grant only) and sends the use-intent verb `skills:scavenge` with the peer's skill;
  the host runs the world pass with that skill (`scavenge_with`). The patch's outermost
  `create_release_item` wrap cancels Haruka's `haruka_scavanger` time event when
  `xrr_looting_for_peer` is set, so a peer-triggered generation grants the host no XP.
  **[in-guide]** only as "`xrr_patch_skills` reads it"; mechanism **[missing]** (2–3 lines; mod patch,
  so short).

## 3. Decisions worth keeping

- **Loot is lazy, as in vanilla**: the first open is the de-facto "corpse looted" event that mods hook
  (Haruka, FDDA, Ironman, Anti Savecum). Generating at death broke every rider. **[in-guide]** (first
  sentence of the section); keep.
- **Mute the leaves, not `create_release_item`**: a blanket NOP discards the whole wrapper chain on
  peers (mod wraps are installed at file scope, before our patch). **[in-guide]**.
- **The world half is host-authoritative once ever; the per-player half runs on every machine's own
  first open** (the use-intent split, `peer_world_actions.md`). **[missing]**.
- **Target is SP parity**: FDDA's config-dependent latch consumption breaks Scavenging in single-player
  GAMMA too; co-op inherits whatever the installed body-search config does. **[missing]**; optional.
- **No new wire**: the peer-open path already existed; the census loot-flag leg and `IsUsedStorage`
  were dead and deleted (grep: gone). Drop as history.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Host first-opener gating (no host XP / faction unlock after a peer-first open) | yes, by design | — | `item_sync.md` known gaps |
| No avatar guard on corpse loot generation (doc §6.6): a peer opening a dead avatar sends `CONTAINER_OPEN` corpse (`xrr_request_container_open`, `sync/xrr_container_sync.cpp`, no dummy check) and the host's Corpse arm (`NT`) runs `xrr_ensure_corpse_loot` on it with no `xrr_is_player_dummy` check | yes, no guard in either place | — | §8b; the doc calls it latent because "avatar corpses are not lootable", but the open request does reach the host |
| FDDA latch mis-arm: peer-triggered generation arms FDDA's latch for a corpse the host did not open (§6.2) | not checked (mod-side) | not exercised | memory / GAMMA mod note (G), not item_sync |
| Detach-corrective early flag (§6.3): an unsolicited corpse snapshot closes a third peer's gate | moot: no reconcile writes `death_dropped` any more | — | drop |
| Death-grip window (§6.4): opening within ~500 ms of death | `handle_container_open` has no active-slot defer | not recorded | ask; drop if never seen |
| FDDA body search and the faction encyclopedia unlock | — | not exercised (doc §10) | ask user |

## 5. Contradictions (prefix VB)

- **VB13 status.** Doc header: "design, rev 2 … nothing implemented". Doc §10 and the code: implemented
  and merged. README `implemented` ⚠. Doc stale.
- **VB14 reconcile flag tail.** Doc §5/§6.3: the snapshot reconcile's `death_dropped` tail
  (`xrr_container_sync.cpp`) is kept as the re-open guard. Code: no xrRazom code writes
  `death_dropped`; the vanilla body sets it on the opener's machine. Settled by code (the corrective
  snapshot is gone with `CONTAINER_READY` carrying no items).
- **VB15 retired slot.** Doc §7: `JOIN_ENTITIES_BULK` stays as a `// retired` enum marker. Code: no such
  row (`net/xrr_msg_table.h` rows carry no wire value, so a deleted message leaves no gap). Settled.

## 6. In-game test status

- README row: `implemented` ⚠ (no †).
- Doc §10: origin bug fixed in-game (GAMMA Scavenging XP rises on the peer); base-Anomaly gates pass.
  Not exercised: FDDA body search, the faction encyclopedia unlock.
- No memory note records a run.
- **Questions for the user:** has FDDA's body search been used by a peer on a corpse (loot appears,
  XP right)? Ever seen the host get a duplicate weapon when a corpse is opened right at death?

## 7. Drop list

- Status header, rev history, §1 problem, §3 eager-era matrix and host-row nuance, §5 deleted-code list,
  §7 cleanups, §8 pre/post-build gates, §9 review record, all line anchors, the GAMMA mod-copy paths,
  the Interaction Dot Marks dead-namespace note.

## 8. Code findings

(a) Wrong code comments: none found (`NC` comment on `xrr_ensure_corpse_loot`, `PC` mute comments and
`NT` Corpse arm comment match).

(b) Suspected defects:
- **Corpse loot generation runs on a dead peer avatar** (`handle_container_open` Corpse arm, `NT`;
  `xrr_request_container_open`, `sync/xrr_container_sync.cpp`). A peer opening a dead avatar's body
  sends `CONTAINER_OPEN` kind corpse, and the host calls `death_manager.create_release_item` on the
  avatar with `xrr_looting_for_peer` set. What `death_manager` then does with an actor-class object
  (community lookups, item spawns into the avatar, money) was not traced. Sure about the path; impact
  unknown. Fix site per the doc: an `xrr_is_player_dummy` check at the host's Corpse arm.

## 9. Stale claims in other docs

- `docs/gamma/SUPPORT_STATUS.md` item 2 (G): "is corpse-loot generation host-only, with container sync
  reconciling the peer? One test covers all of them" → generation is host-only and lazy (first open);
  the peer receives the results as facts. The question is answered by the code; the per-mod test stays
  G's call.
- `docs/designs/peer-authority/xrr_container_item_mutate_forward.md` §8 ("Corpse contents reach a peer
  only on its LOOK … then a deferred solicited send") — goes with that source; agrees with the code.
