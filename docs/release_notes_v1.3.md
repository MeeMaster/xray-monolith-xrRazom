# xrRazom v1.3

**Everyone in a co-op session must update to this version.**

**Updating from an older version:** xrRazom no longer depends on MCM and no longer ships its own main menu, so a few files from the previous install must not be left behind. Either delete xrRazom's gamedata entirely and reinstall clean, or delete these files by hand:

- `gamedata\scripts\xrr_mcm.script`
- `gamedata\scripts\ui_main_menu.script`
- `gamedata\configs\ui\ui_mm_main_16.xml`
- `gamedata\configs\ui\ui_keybinding.xml`

If you use MCM, restore `ui_main_menu.script` from your MCM install afterwards — the old xrRazom copy must be replaced with MCM's original, not kept.

## Mod support
The main theme of this release is making mods behave in co-op — most of the testing happened on GAMMA. Rather than patching one mod at a time, most of the work went into general mechanisms (mod-created world objects, per-player mod data, host-owned settings, party-aware checks), so a lot of mods that were never patched individually simply started working, and supporting the next one gets easier. The list below names the ones I specifically brought up.

### Mods now working
- Hideout Furniture (Aoldri), Hideout Furniture Expansion (Maid & HarukaSai), Gadgets for Hideout Furniture (DoktorDauerfeuer) — placing furniture, workbenches, stoves, the artifact harvester, weapon showcases, lamps and stash pack-up all work for peers.
- Dynamic Anomalies Overhaul (Demonized) — the host owns the anomaly lifecycle; peers no longer delete or respawn the world's anomalies locally.
- New Tasks (iTheon) — task triggers are party-aware: a peer reaching the objective advances the quest (House of Horrors verified in-game; the other five tasks not thoroughly tested yet).
- Custom iTheon's PDA Taskboard (lizzardman) — a peer's taskboard now lists real tasks and can accept them.
- RF Receiver Hidden Packages (Tweaki_Breeki) — no more peer crash shortly after joining; one package for the party, anyone can find and collect it.
- Immersive Sleep (tkcrits) — the tiredness check for sleeping judges the whole party, not each machine separately.
- Personal Adjustable Waypoint (Catspaw) — your waypoint stays your own personal marker instead of appearing as a broken objective for everyone.
- Glowsticks — throwing, dropping and picking them up works for peers (a burnt-out one may keep glowing on the other machine until it despawns).
- Warfare A-Life Overhaul — fixed a peer crash when joining a warfare game.

## Peer kills finally count
If you play as the peer, your fights now register like the host's: stalker kills award rank and reputation, faction relations shift, kill news and gossip fire, and you appear on the PDA rankings board. In GAMMA, peers previously couldn't damage neutral or storyline NPCs at all — fixed, and your hits are now judged as player hits by the whole mod set (damage model, stealth alerts, death animations).

## Your progress survives
A peer's own state — skill XP, limb health, thirst, quest variables, mod data — now persists on the host and comes back on every rejoin. It also syncs continuously in the background, so a crash loses about a minute of it instead of the whole session. Quest state both players touch is merged instead of the host's copy overwriting yours.

## Smoother players over the internet
Movement smoothing for remote players was effectively off, so at real ping other players stuttered and teleported. It's restored and armored against packet loss: players move smoothly at 100+ ms ping, standing turns no longer snap.

## One shared world
- Anomalies fire at the same time on every machine; no more phantom double discharges on the peer, and zones that spawn disabled no longer glow.
- The emission forecast is shared: countdowns, the PDA "emission expected" estimate and the crow warnings same everywhere.
- The world clock belongs to the host, synced to the millisecond; mods can no longer drift a peer's clock, and engine slow-mo is disabled during a session.
- Sleeping, fast travel and books that pass time are group actions: the party gathers first, everyone's clock jumps together, and everyone gets the fade.
- Zone FM plays the same station and the same track for everyone standing at a speaker.
- Mines now trigger for the whole party — a peer-planted mine explodes for everyone, and peers trip host mines too.
- World objects created by mods (stashes, level changers, cars, radiation fields) now exist on peers; a peer's world used to be missing over a thousand of them.

## Looting, items & trading
- Corpse loot generates when a body is first opened, the way vanilla does — so mods riding that moment (Scavenging XP) work again.
- Weapon parts condition is decided by whoever owns the item, so it no longer drifts between machines.
- Items mods hand you directly — quest rewards, crafted results, unpacked containers — now actually arrive in a peer's inventory.
- Crafting from a nearby stash works on a peer (it used to contribute nothing), and peer crafting/repair runs the full mod chain so it behaves like the host's.
- Stashes and containers keep their contents even when far away; the host's craft/repair buttons also work again on modded installs.

## Quests & tasks
- Task titles and descriptions show the host's real text on peers — previously wrong text, or a crash.
- Peers get the "Mission updated" notice when the host advances a quest stage.
- Fetch tasks show their "Needs: item" preview again.
- Encyclopedia and article unlocks share reliably between players.

## Your character, joining & saves
- Joining is visible and robust: the host sees staged notifications (connecting, character picked, joined), a mid-load peer can't be stranded by a host level change or save load, and a stuck join recovers instead of leaving you standing in the void.
- During the load screen you're safe — no input, no damage, no world audio — until the world is actually ready.
- Sleep and thirst no longer roll back after a crash-rejoin.
- A player who leaves disappears properly: no ghost on the party HUD or map, no permanently blocked "gather the party" checks.
- Saving respects mod save-blocks on both machines, and the host applies its own rules to peer quicksave requests.
- PCs with different CPU generations can connect again — mixed rigs were falsely rejected as a "mod mismatch".
- Copying one install to a second PC now gives a clear error naming the file to delete, instead of an endless connecting screen.
- GAMMA: lethal damage downs you for rescue as intended — GAMMA's damage system was bypassing the downed state entirely.

## Options & interface
- **New:** xrRazom's settings live in the game's own Options menu (Options → xrRazom) — MCM is no longer required to configure the mod.
- **New:** Session rules panel: the host sets the gather radius and whether fast travel requires the whole party.
- **New:** the host can own world-affecting mod settings for the session, so both machines simulate the same world (Dynamic Anomalies Overhaul is the first covered).
- xrRazom no longer ships its own copy of the main menu and keybind files: GAMMA's menu skin is back, and other mods' keybinds (Unjam Reload, Close Quarter Combat, Toggle Scope…) are no longer discarded.
- The party HUD no longer overlaps a restyled companion list (Minimalist companion UI).
- Friendly fire is the host's rule — one setting on the host, instead of needing the toggle on every machine.

## Performance
- The host runs noticeably lighter with peers connected: a metronomic hitch every couple of seconds is gone, and per-frame networking cost dropped across the board.
- A remote player's gunshots are proper world sounds with distance falloff — not full-volume in your ears.
- Another player landing no longer shakes your screen or plays your landing sounds (GAMMA).

## Crashes fixed
- Peer crash hovering a weapon in a corpse the host never touched (GAMMA).
- Host crash from a leftover eat/drink animation prop standing in the world.
- Peer crash when leaving a session during a save-load rejoin.
- Crash around level transitions and dismissed loading screens.
- Crash re-entering a level after monster ability effects.
- Script error on peers from distance checks on smart terrains.
