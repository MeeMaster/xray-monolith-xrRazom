# xrRazom 1.5

**Everyone in a co-op session must update to this version.**

**Updating an existing install:** three scripts were removed in this release, and old copies left behind would replace the game's quest scripts with outdated ones. Delete `tasks_pump_station_defense.script`, `tasks_stash.script` and `xrr_patch_quest_spawns.script` from `gamedata\scripts` - in the game folder on a direct install, or inside your xrRazom Co-op mod folder on MO2.

## Cars, with passengers
Cars now work in co-op. Until now only the driver saw a car move; now everyone sees it drive, hears its engine and watches it take damage, and if it blows up, it blows up for everyone. Friends can ride along: press F on a driven car to take a free seat. Drive through a level changer and the car comes with you, passengers included.
- Most vanilla cars have a passenger seat, and the UAZ and the ZAZ have a back seat too.
- Passengers sit in proper seated poses, and you see your own body in the chase camera.
- A player who goes down in a seat is thrown out, so a friend can reach them.
- Mounted guns, and guns on mod cars, turn and fire the same on every screen, and each shot hits once.
- On GAMMA, Darkasleif's Cars Fixes still puts everyone out of the car at a level changer, as it does in solo.

## Map marks, pings and player colours
You can now put your own marks on the PDA map, with an icon, a note and a colour: right-click the map to place one, and right-click a mark to follow, edit or remove it. In co-op the whole party shares one set of marks, saved in the host's game. Follow a mark and your arrow leads to it, just like a task. Pings show up on the map and minimap too, with the name of whoever pinged.
- The ping key is unbound by default: set it in Settings -> Control -> Keybinds, under xrRazom Co-op.
- Left-click a stash or any other map spot without a task to follow it instead. People, traders and squads can't be followed.
- You can ping from the PDA map, and a ping on another level shows on that level's map.
- Each player has their own colour, kept across rejoins and saves. Other players' arrows use it, and whatever they follow gets a pulsing frame in their colour, unless you're following it too.
- With Fair Fast Travel installed, a mark's menu can offer the mod's travel and guide trips, at its usual price and cooldown.

## Shared companions
Companions now belong to the whole party, not just the host. Anyone can recruit one, give it orders and hand it gear, and each companion follows whoever last told it to, or whoever recruited it.
- The recruit limit counts the whole party's companions.
- A client's orders work like the host's: the dialog menu, the wheel's squad modes, the party cycle keys, move-to-point and waypoints.
- A companion remembers who it follows across rejoins.
- Clients can give a companion items and take them back, up to the usual 30 kg.
- Companions show on every player's map, and companions set to ignore combat still defend a client who is attacked.

## Joining, rebuilt from the host's world
A joining client used to build the world from the game's own spawn list, and then the host corrected whatever differed. Now the host sends its world as it is. Every object reaches the client with the same identity it has on the host, or not at all, and NPCs and monsters come online from the host's state, in the gear they actually carry. Items arrive with their real condition and uses. This is a big rewrite of the most fragile part of co-op, so if anything is missing or doubled after a join, please report it.

## Mods now working
- The Anomalous Stash
- G_FLAT's Individually Recruitable Companions
- Darkasleif's Cars Fixes

## Mod fixes
- **Stealth Overhaul (xcvb)** - a client is judged by their own stance and noise, not the host's.
- **New Storylines (Demonized)** - quests a client takes now place their quest items in the world, and the Monolith storyline no longer crashes a client in its evening window.
- **New Tasks (iTheon)** - a client's kills count in Brain Game, Gambling with Life and Vengeance Amplified.
- **Fair Autocomplete Tasks (Priler)** - a client joining no longer cancels the host's tasks.
- **Fair Fast Travel (Catspaw)** - in co-op you can fast-travel to any map mark, and a client's machine no longer redoes the mod's first-run setup.
- **Milspec PDA (Catspaw)** - a client's map shows the same squads the mod shows the host.
- **Toxic Air v2 REDUX (Priler)** - installed filters and tanks keep their state when an item changes hands.
- **Useful Idiots (bellyillish)** - a client can give companion orders from the wheel and keys, and NPCs treat a client as a player for bribes and losing track of an enemy.
- **G_FLAT's Remember Belt Items** - a client's per-outfit belt memory survives a rejoin.
- **Placeable Campfires (xcvb)** - placing a campfire no longer crashes a client.
- **Oleh's Miscellaneous Sound Improvements** - the host no longer hears a client's disassembly sounds.
- **Dynamic Anomalies Overhaul (Demonized)** - anomalies regenerate again after level changes in a hosted session.
- **NPCs Die in Anomalies** - clients are no longer immune to anomalies.
- **G.A.M.M.A. Sleep Balance** - a client's sleep gets the comfort rest rate and the early-wakeup roll.
- **Mags Redux (RavenAscendant)** - vest loadouts stay with the right player, and a failed ground eject no longer breaks the weapon.
- **Perk-Based Artefacts (Demonized)** - a client's bleed perk also works on invulnerable monsters such as lurkers and psysuckers.
- **Hideout Furniture (Aoldri) & Gadgets** - showcase displays show their addons on a client's machine, a client can no longer take a displayed weapon, furniture can't be picked up while its box holds items, and placing a radio no longer crashes when a station's sounds are missing.
- **Wearable Devices** - the bracer glowstick lights your character for others, and the Vektor and Promin devices point to a followed map mark.
- **Powered Exos (arti)** - recipe books are shared through the encyclopedia.
- **Custom PDA Taskboard** - a client's taskboard shows the same task text as the host's.
- **DRX quests** - a change-factions task changes the faction of the client who took it, even after a save load or reconnect.
- **Personal Adjustable Waypoint** - a waypoint task from a solo save no longer breaks in co-op.
- **Psy rework (arszi)** - in versions that keep the psy death scene, it ends when you're revived.
- **Skill System (Haruka)** - a client's scavenging bonus loot uses the client's own skill.
- **ZCP, Snipers Remover** - a client's machine no longer reruns their startup and cleanup sweeps.
- **GAMMA quick-use** - using an item that was just eaten, from the quick-use keys, the wheel or the inventory, no longer crashes a co-op session.
- **Ukrainian localization add-on** - NPC voices are mapped per profile, which also fixes a crash on GAMMA NPCs the add-on used to hide.

## Joining and the shared world
- A client joining during an emission or psi storm sees the weather blend in to match the host's.
- A host save load sends clients to the level the save actually loads.
- Clients get the host's campfire, survival, agony and warfare modes; Azazel, timer and ironman stay off for clients. Mods that read the difficulty at load, like GAMMA's carry weight, now use the host's setting.
- **New:** Level music is picked by the host, and a client joining mid-track hears the same track.
- Mods that change doors, buttons, campfires or instruments work in co-op again, and a campfire a client lights with a match lights for everyone.
- A client's map visits and spent rounds survive a rejoin, and their money is right after a host save load.
- Smashed boxes, arena fights and disguise time now count toward a client's own statistics.
- A client's weapons keep their fire mode and grenade-launcher mode across save loads and level changes.
- The host's silencer now shows on clients' screens, and NPCs on a client's screen keep their scopes, silencers and launchers.
- A loot window closes if the stash or body you were looting disappears, for example when another player picks up the stash.
- Client data in saves made with 1.0-1.2 is no longer read. Saves from 1.3 and 1.4 keep it.

## NPCs, monsters and combat
- NPCs on a client's screen move more smoothly, even with a lot going on.
- NPCs aim at a client's eyes and judge clients by the same rules as the host.
- A burer's weapon pull now works on clients, and every client sees and hears a pseudogiant's stomp.
- Monsters attack and move like vanilla again.
- On a client's screen, launcher rounds and rockets explode on monsters instead of flying through them.
- An anomaly near a client reacts in time, even when the host is far away.
- Helicopters that always treat the player as an enemy now shoot at clients too.
- A client's thrown grenade no longer comes back after a reload, and a client's grenades and launcher rounds damage creatures and objects once, not twice.
- A ceasefire you buy from a trader protects you, not just the host.
- On a client's machine, psy phantoms appear only when a monster is fighting that client or a psy field allows it, as in vanilla.

## Quests and rewards
- Quest rewards on a client's machine run your mods' versions of the reward effects, so a modded payout matches, and items connected clients carry count toward a turn-in.
- Fetch quests and multi-item lists show on clients' PDAs, and task markers follow the host's target.
- Pump station defense counts the whole party. Lost to the Zone and the briefcase tasks advance when a client holds the item.
- A client no longer gets back a repeatable task the host has already finished.
- The psi helmet Hernandez gives in the ISG storyline goes to every player in the session.

## Rescue
- **New:** Leer's first-person and kneeling rescue animations with updated hands. The rescue camera sits a little further back from the body.
- NPCs and monsters turn from a downed player to any other enemy they know of.

## Animations
- **New:** Changing outfits plays Leer's dressing animation.
- The bundled animation pack is now xAGNA 1.05 (Chemzs), replacing xrMPE VOL1.2. GAMMA installs also get xAGNA's GFY weapon placement fix.

## Interface
- xrRazom's own messages show in your game language.
- The party panel is cheaper to draw and only shows when you're in a party.
- A client's "Last save" is greyed out while the host doesn't allow client loads.
- Engine error messages open a window with text you can copy. Ordinary crashes still show the old box.

## Hosting
- A client asking for their PDA ranking no longer makes the host hitch.
- **Skip mod check** is no longer on the options page. It is still available from the console (`xrr_skip_mod_check`), at your own risk.
- Hosting on a LAN port that is already in use now reports an error instead of claiming the server started.

## Single player
These were bugs xrRazom caused in solo games too.
- A forced pass-out sleep advances the clock again.
- Lighting a campfire with a match uses up the match again.
- Poltergeists throw objects at the player again, as in vanilla.

## Engine updates from upstream
- Includes the upstream Anomaly engine changes up to its 2026.10.11 release, among them support for large AI maps (such as Pripyat Full's), R4 full-detail distance, a fix for lightning flashes stacking while paused, and NPCs able to unjam tri-state reload weapons.

## Crashes fixed
- Crash when joining or rejoining during an emission or psi storm.
- Crash on exit, after the log had already closed.
- Freeze and crash after the host died with the menu open and then loaded a save.
- Crash on a client's machine when the host lost connection mid-game.
- Stuck "Press any key" screen when a client was disconnected while loading.

## Credits
- Leer - for the rescue, outfit-change and car passenger animations.
- [Chemzs](https://www.moddb.com/members/chemzs) - for [xAGNA](https://www.moddb.com/mods/stalker-anomaly/addons/xagna), the animation pack that now ships with this mod.
- [Aphrodite_child](https://www.moddb.com/members/isaacc1), [Lassie](https://www.moddb.com/members/lassie1) and [Lizzardman](https://www.moddb.com/members/lizzardman) - for [S.T.A.L.K.E.R. 2 HoC Consumables & Meds Anims](https://www.moddb.com/mods/stalker-anomaly/addons/stalker-2-hoc-consumables-meds-anims), whose medkit models and animations Leer's rescue animations are built on.
