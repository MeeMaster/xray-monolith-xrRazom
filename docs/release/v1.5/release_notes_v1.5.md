# xrRazom 1.5

**Everyone in a co-op session must update to this version.**

**Updating an existing install:** three scripts were removed in this release, and old copies left behind would replace the game's quest scripts with outdated ones. Delete `tasks_pump_station_defense.script`, `tasks_stash.script` and `xrr_patch_quest_spawns.script` from `gamedata\scripts` - in the game folder on a direct install, or inside your xrRazom Co-op mod folder on MO2. On MO2, if it says the mod already exists, choose Replace: Merge keeps the old version's files. Coming from 1.2 or older, xrRazom's own settings start at their defaults, so set them again in Options.

## Cars, with passengers
Cars now work in co-op. Until now only the driver saw a car move; now everyone sees it drive, hears its engine and watches it take damage, and if it blows up, it blows up for everyone. Friends can ride along: press F on a driven car to take a free seat. Drive through a level changer and the car comes with you, passengers included.
- Most vanilla cars have a passenger seat, and the UAZ and the ZAZ have a back seat too.
- Passengers sit in proper seated poses, and you see your own body in the chase camera.
- A player who goes down in a seat is thrown out, so a friend can reach them.
- Mounted guns, and guns on mod cars, turn and fire the same on every screen, and each shot hits once.
- Getting out of a car no longer shoves it away, in solo too: you leave by the nearest door with room to stand.
- On GAMMA, Darkasleif's Cars Fixes still puts everyone out of the car at a level changer, as it does in solo.

## Map marks, pings and player colours
You can now put your own marks on the PDA map, with an icon, a note and a colour: right-click the map to place one, and right-click a mark to edit or remove it. In co-op the whole party shares one set of marks, saved in the host's game. Left-click a mark to follow it, and your arrow leads there, just like a task. Pings show up on the map and minimap too, with the name of whoever pinged.
- The ping key is unbound by default: set it in Settings -> Control -> Keybinds, under xrRazom Co-op.
- A left-click follows a stash or any other map spot without a task the same way. People, traders and squads can't be followed.
- You can ping from the PDA map, and a ping on another level shows on that level's map.
- Each player has their own colour, kept across rejoins and saves. Other players' arrows use it, and whatever they follow gets a pulsing frame in their colour, unless you're following it too.
- With Fair Fast Travel installed, a mark's menu can offer the mod's travel and guide trips, at its usual price and cooldown.
- Map spot descriptions that a mod changes later now update on clients' maps too.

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
- **New Tasks (iTheon)** - a client's kills count in Brain Game, Gambling with Life and Vengeance Amplified, The Keepsake and its sibling tasks advance and survive a level change when a client holds the box, and in Skyfall every player's hits count and the attack helicopter hunts clients too.
- **Fair Autocomplete Tasks (Priler)** - a client joining no longer cancels the host's tasks.
- **Fair Fast Travel (Catspaw)** - in co-op you can fast-travel to any map mark, and a client's machine no longer redoes the mod's first-run setup.
- **Milspec PDA (Catspaw)** - a client's map shows the same squads the mod shows the host.
- **Toxic Air v2 REDUX (Priler)** - installed filters and tanks keep their state when an item changes hands.
- **Useful Idiots (bellyillish)** - a client can give companion orders from the wheel and keys, and NPCs treat a client as a player for bribes and losing track of an enemy.
- **G_FLAT's Remember Belt Items** - a client's per-outfit belt memory survives a rejoin.
- **Placeable Campfires (xcvb)** - placing a campfire no longer crashes a client.
- **Oleh's Miscellaneous Sound Improvements** - the host no longer hears a client's disassembly sounds, and you hear other players' car doors.
- **Dynamic Anomalies Overhaul (Demonized)** - anomalies regenerate again after level changes in a hosted session, and its moving artefacts no longer drift and snap on a client's screen.
- **NPCs Die in Anomalies** - clients are no longer immune to anomalies.
- **G.A.M.M.A. Sleep Balance** - a client's sleep gets the comfort rest rate and the early-wakeup roll.
- **Body Health System (Grokitach)** - a client's limb health no longer reverts after a level changer.
- **Mags Redux (RavenAscendant)** - vest loadouts stay with the right player, and a failed ground eject no longer breaks the weapon.
- **Perk-Based Artefacts (Demonized)** - a client's bleed perk also works on invulnerable monsters such as lurkers and psysuckers.
- **Hideout Furniture (Aoldri)** - furniture can't be picked up while its box holds items, the stove's stash opens on the first click, and placing a radio no longer crashes when a station's sounds are missing.
- **Hideout Furniture Gadgets** - showcase displays show their addons on a client's machine, a client can no longer take a displayed weapon, a quick unmount works, and the artifact harvester's display copy can't be picked up while a client's inserts follow its rules.
- **Wearable Devices** - the bracer glowstick lights your character for others, the Vektor and Promin devices point to a followed map mark, and a client keeps an installed Promin module after a host reload.
- **Powered Exos (arti)** - recipe books are shared through the encyclopedia.
- **Custom PDA Taskboard** - a client's taskboard shows the same task text as the host's.
- **DRX quests** - a change-factions task changes the faction of the client who took it, even after a save load or reconnect, and a task giver's squad mates no longer offer a client a second job while the squad's task is open.
- **Personal Adjustable Waypoint** - switched off during co-op sessions, since map marks replace it; your pins come back when you play the save solo.
- **Psy rework (arszi)** - in versions that keep the psy death scene, it ends when you're revived.
- **Skill System (Haruka)** - a client's scavenging bonus loot uses the client's own skill.
- **Skills Expansion** - starting a trade no longer crashes a client, nor do other mods that read an NPC's squad.
- **Gunslinger Controller Suicide** - a controller's mind control works on clients too, and a client made to shoot themselves goes down and can be revived.
- **Weapon Cover Tilt** - treats hostile NPCs as hostile on a client too.
- **BaS laser settings** - a client's laser toggle is kept across reloads and level changes.
- **GAMMA ammo merging** - picking up a bad ammo box on a client no longer leaves a phantom box that comes back after every reload.
- **Quick Release** - a client picking up the host's backpack stash also removes its map marker.
- **Craft From Stashes (tetrider)** - leftover ammo from a client's craft lands in the workshop stash instead of vanishing.
- **Painter of the Zone** - gore dropped from a body lands on the ground on clients too.
- **RPG-XP-Redux** - its task completion bonuses work again in co-op.
- **G.A.M.M.A. Economy** - psi helmets keep the mod's prices again, in solo too.
- **ZCP, Snipers Remover** - a client's machine no longer reruns their startup and cleanup sweeps.
- **GAMMA quick-use** - using an item that was just eaten, from the quick-use keys, the wheel or the inventory, no longer crashes a co-op session.
- **Ukrainian localization add-on** - NPC voices are mapped per profile, which also fixes a crash on GAMMA NPCs the add-on used to hide.

## Joining and saves
- A client joining during an emission or psi storm sees the weather blend in to match the host's.
- A host save load sends clients to the level the save actually loads.
- A slow host save load no longer drops clients from the session.
- A host save load while a client is dead no longer wipes that client's inventory.
- Clients get the host's campfire, survival, agony and warfare modes; Azazel, timer and ironman stay off for clients. Mods that read the difficulty at load, like GAMMA's carry weight, now use the host's setting.
- A client running in debug mode no longer costs the host its hardcore achievement.
- A client's map visits and spent rounds survive a rejoin, and their money is right after a host save load.
- A client keeps their guitar, harmonica, hand radio and spare torch across rejoins and host save loads.
- A client's weapons keep their fire mode and grenade-launcher mode across save loads and level changes.
- A client no longer loses a newly made item right after a level change.
- Client data in saves made with 1.0-1.2 is no longer read. Saves from 1.3 and 1.4 keep it.

## Shared world
- **New:** Level music is picked by the host, and a client joining mid-track hears the same track.
- Other players move smoothly instead of stepping back when the connection reorders packets.
- During an emission or psi storm, a client's hide task points to their own nearest cover and tracks their own shelter.
- Mods that change doors, buttons, campfires or instruments work in co-op again, and a campfire a client lights with a match lights for everyone.
- The Pripyat laundromat base doors open and close for everyone again.
- Ragdolls and moving physics objects move smoothly on clients' screens instead of jumping.
- When an object breaks apart, such as a car door or a lamp, clients see the same piece come off instead of a whole second copy.
- A destroyed object no longer leaves an invisible wall on a client's machine, such as a broken door still blocking a doorway.
- Objects that the game or a mod moves, such as hidden stashes, now move for clients too.
- An anomaly near a client reacts in time, even when the host is far away.
- The host's silencer now shows on clients' screens, and NPCs on a client's screen keep their scopes, silencers and launchers.
- Screen and camera effects reach clients every time.
- A dead client no longer holds a warfare capture.

## Looting and items
- A dead player's body holds only their own gear, with no extra generated loot.
- A body has the same ammo on a client's screen as on the host's.
- A looted RF-receiver stash disappears for everyone.
- A loot window closes if the stash or body you were looting disappears, for example when another player picks up the stash.
- An item the host creates and hands to a client straight away now actually arrives.
- Boxes open a little faster for a client.

## NPCs, monsters and combat
- NPCs on a client's screen move more smoothly, even with a lot going on.
- NPCs aim at a client's eyes and judge clients by the same rules as the host.
- NPCs on a client's screen look at the player they actually see, and lip-sync their voice lines.
- A client joining mid-animation sees what an NPC holds in hand.
- Controllers, poltergeists, bloodsuckers and other monsters use their abilities on whichever player they fight, not the host first.
- A burer's weapon pull now works on clients, and every client sees and hears a pseudogiant's stomp.
- On a client's screen, a burer's gravity wave no longer shows claw marks, and monster bites use each monster's own hit effect.
- Monsters attack and move like vanilla again.
- On a client's screen, launcher rounds and rockets explode on monsters instead of flying through them.
- Helicopters that always treat the player as an enemy now shoot at clients too, and their shots and rockets no longer hit a client twice.
- A client's thrown grenade no longer comes back after a reload, and a client's grenades and launcher rounds damage creatures and objects once, not twice.
- Grenades and rockets from an NPC who dies before they explode no longer deal double damage on a client's screen.
- Crows a client shoots die for everyone.
- A scope's zoom range no longer picks up another weapon's magnification after a join or level change.
- A ceasefire you buy from a trader protects you, not just the host.
- Being exposed while disguised costs a client no goodwill or reputation, as in solo.
- On a client's machine, psy phantoms appear only when a monster is fighting that client or a psy field allows it, as in vanilla.

## Quests and rewards
- Quest rewards on a client's machine run your mods' versions of the reward effects, so a modded payout matches, and items connected clients carry count toward a turn-in.
- A quest reward with a choice of items no longer crashes a client, and clients get the items the host's roll picked.
- Clients no longer get a free copy of items that quest scripts give to an NPC.
- Quest dialogs a client talks through now spawn their objects, such as Fanatic's training Medusa, the Lab X8 documents and Hernandez's ISG squad.
- A client talking to quest NPCs and companions gets their proper opening dialog, not just the generic greeting.
- Fetch quests and multi-item lists show on clients' PDAs, and task markers follow the host's target.
- When a task giver dies, a client can hand the task in to whoever takes it over.
- Pump station defense counts the whole party. Lost to the Zone and the briefcase tasks advance when a client holds the item.
- A client no longer gets back a repeatable task the host has already finished.
- The psi helmet Hernandez gives in the ISG storyline goes to every player in the session.

## PDA, news and statistics
- Clients get goodwill-change messages.
- Opening a batch of routes no longer floods a client with one news message per route.
- Notes unlocked by reading items reach a client who joins later.
- Smashed boxes, arena fights and disguise time now count toward a client's own statistics.
- Emptying a treasure stash counts for the client who found it, not the host.
- Another player's encyclopedia article no longer adds to your own article count and rank.
- Clients now appear in the host's PDA ranking, and a client's own place is right straight after joining.
- PDA rankings give other players a stalker rank, not a monster rank.
- A client asking for their PDA ranking no longer makes the host hitch.

## Rescue
- **New:** Leer's first-person and kneeling rescue animations with updated hands. The rescue camera sits a little further back from the body and turns to follow a downed player who crawls.
- A player downed while crouching now crawls properly instead of sliding in the idle pose.
- NPCs and monsters turn from a downed player to any other enemy they know of.

## Animations
- **New:** Changing outfits plays Leer's dressing animation.
- The bundled animation pack is now xAGNA 1.05 (Chemzs), replacing xrMPE VOL1.2. GAMMA installs also get xAGNA's GFY weapon placement fix.
- OWA: Other players hold a mod's actor PDA properly in their hand.

## Interface
- xrRazom's own messages show in your game language.
- The party panel is cheaper to draw and only shows when you're in a party.
- A client's "Last save" is greyed out while the host doesn't allow client loads.
- An open chat no longer sticks across a level change.
- Engine error messages open a window with text you can copy. Ordinary crashes still show the old box.

## Hosting
- Session settings and teleport limits always follow the host's, and a client's quick-load key obeys the host's load rule.
- Joining with different map packs or spawn overlays than the host is now refused at connect.
- Starting a new game while hosting no longer leaves a joining client stuck at Connecting.
- **Skip mod check** is no longer on the options page. It is still available from the console (`xrr_skip_mod_check`), at your own risk.
- Hosting on a LAN port that is already in use now reports an error instead of claiming the server started.

## Single player
These were bugs xrRazom caused in solo games too.
- A forced pass-out sleep advances the clock again.
- Lighting a campfire with a match uses up the match again.
- Poltergeists throw objects at the player again, as in vanilla.
- An anomaly that loads switched off no longer shows its idle particles.
- Loading a save keeps your saved money even when a mod sets money during the load.
- Mods that turn the two-hits-death protection back on keep it.
- Solo games no longer show the send-money button, rename your character on load, or run co-op work every frame.

## Engine updates from upstream
- Includes the upstream Anomaly engine changes up to its 2026.10.11 release, among them support for large AI maps (such as Pripyat Full's), R4 full-detail distance, a fix for lightning flashes stacking while paused, and NPCs able to unjam tri-state reload weapons.

## Crashes fixed
- Crash when joining or rejoining during an emission or psi storm.
- Crash on a client rejoining after the host loaded a quicksave on the same level.
- Crash on exit, after the log had already closed.
- Freeze and crash after the host died with the menu open and then loaded a save.
- Crash on a client's machine when the host lost connection mid-game.
- Crash on a client's machine when opening some stashes on GAMMA.
- Crash on a client's machine when hovering over a trader's weapon on GAMMA.
- Stuck "Press any key" screen when a client was disconnected while loading.

## Credits
- Leer - for the rescue, outfit-change and car passenger animations.
- [Chemzs](https://www.moddb.com/members/chemzs) - for [xAGNA](https://www.moddb.com/mods/stalker-anomaly/addons/xagna), the animation pack that now ships with this mod.
- [Aphrodite_child](https://www.moddb.com/members/isaacc1), [Lassie](https://www.moddb.com/members/lassie1) and [Lizzardman](https://www.moddb.com/members/lizzardman) - for [S.T.A.L.K.E.R. 2 HoC Consumables & Meds Anims](https://www.moddb.com/mods/stalker-anomaly/addons/stalker-2-hoc-consumables-meds-anims), whose medkit models and textures Leer's rescue animations use.
