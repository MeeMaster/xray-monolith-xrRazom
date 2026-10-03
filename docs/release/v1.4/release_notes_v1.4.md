# xrRazom 1.4

**Everyone in a co-op session must update to this version.**

## Joining and rejoining, rebuilt
When you join or rejoin, your character now arrives complete before the world starts. That covers your gear, your mod data (skills, XP, magazine contents etc) and the host's clock, so mods that check things on your first frame see the real you instead of a blank new-game character. On GAMMA this fixes several bugs: joiners going down from psy about 20 seconds after entering a northern level, meat rotting on the first transition after a join, and skill points vanishing after the host saved and reloaded. Your items also keep the same identity across rejoins, save loads and level changes, so quest targets that point at an item you carry keep working.

## Story triggers run on the host, for everyone
Scripted zones like ambushes, spawns, arena teleports and cutscene triggers are now decided by the host for all players. A friend who reaches a trigger first no longer quietly cancels it for everyone. The Yantar tunnel giant and the X-16 ambushes now happen again. Effects from those zones (teleports, gear, sounds, screen fades) reach the player they belong to.

## New player animations
Other players are more readable now. A player looting a body, a stash or a mutant kneels down while they loot, with a separate action when skinning. You see this on their avatar and on your own body in third person. Glowsticks and hand flashlights have their own hold animations and light up in the other player's hand. The light goes out when the device is switched off or dead.

## New session options
Two new host rules sit on the Session rules tab, and both are on by default. **Rescue** can be switched off, so there is no wounded state and a lethal hit kills, as in single player. **Rescue needs a medkit** can be switched off to make picking up a teammate free. Under Hosting there is also **Skip mod check** in the danger zone. It lets in a friend with a different mod set, at your own risk: such sessions are marked unsupported in both logs.

## Tags fade while you aim
A ping tag sits on the target's head, which used to hide the very thing you were aiming at. While you aim through a scope, iron sights or binoculars, a tag near the centre of the screen now fades almost out and comes back as your aim moves away.

## Mods
- **Zone Customization Project (Diphenhydramine-HCl)** - a friend opening a box no longer crashes, and the bonus loot is rolled on the host so everyone finds the same thing.
- **Autolooter (iTheon)** - now works for a friend, including "delete leftovers", which follows the host's settings.
- **Weapon Parts Overhaul (arti)** - field stripping and swapping parts on a corpse's or a box's weapon no longer duplicates parts. A strip is refused while a magazine is loaded, and no longer refused after the magazine was ejected.
- **Mags Redux (RavenAscendant) / Mags Reloaded** - magazine contents survive rejoins and hand-overs. Ground ejects, starter magazines and the loadout now work for a friend.
- **Guitar Animation (Daiviey)** - everyone hears the guitar and the harmonica, not just the player holding it.
- **Dark Signal Amplified Footsteps Extended (Shrike & oleh5230)** - other players' footsteps, jumps and exo servos are audible again instead of silent.
- **Stealth Kill Detection Fix (Catspaw)** - a friend can silent-kill. The kill and its rank go to them, not the host, and a friend's screen no longer counts silent kills that never happened.
- **Body Health System (Grokitach) / G.A.M.M.A. Psy rework** - a rescued player is no longer knocked down again a second later. Bullets fired by a friend now reach your limbs, not just main health.
- **G.A.M.M.A. AI Rework / Useful Idiots (bellyillish)** - NPCs now count more than one player. They react to a friend's gunfire, take cover and camp against them, investigate corpses they left, and one player's shots no longer give away the other.
- **Night Mutants (xcvb)** - night squads no longer spawn right on top of a friend.
- **Squad Filler (xcvb)** - no longer crashes a joined player about a day into every session.
- **Military not attacked by Duty at Rostok (GhenTuong)** - only the player who shot someone loses the Bar's protection, not the host.
- **G.A.M.M.A. Killing Friends Reduces Goodwill** - the goodwill penalty goes to the player who did the killing.
- **Items Model Drop After Usage (Kute)** - everyone sees the debris a friend's used consumables leave behind.
- **New Tasks (iTheon)** - accepting a stash task no longer crashes a friend (reported on 1.3-fixed). Stash tasks also advance when any player holds the documents.
- **New Tasks: The Living Fire** - fixed a friend's crash on the first swamp mutant and after shooting Prometheus. The fire ring, the earthquake and the quest's explosions now show for everyone, and a friend's shots can no longer kill the quest NPC by accident.
- **New Storylines (Demonized)** - Hidden Threat cutscenes (teleport, fade, camera) now play for the players in the scene.
- **Ashot and Yar Special Delivery Quest (FreeStalkerLhan)** - a friend's cash reward is paid, and the quest stage stays in step.
- **Perk-Based Artefacts (Demonized)** - your own belt perks and melee skill apply to your hits. The host's Dragon's Eye or Miser's Skull no longer fires on a friend's shots.
- **Hideout Furniture (Aoldri)** - a placed radio plays the same programme for everyone, and a weapon on a showcase rack stays on the rack for a friend.
- **Stash Overhaul (Grokitach)** - a friend checking a body can now find a stash, rolled on the host.
- **Encyclopedia Messages Restored (RavenAscendant)** - joining no longer floods you with one news line per unlocked note.
- **Experience Framework (Orleon) / Quick Action Wheel (HarukaSai) / Wearable Devices** - a friend's XP, wheel layout and worn devices survive rejoins and level changes.
- **Skill System (Haruka)** - a friend skinning a mutant now gets their own survival XP.
- **Craft From Stashes (tetrider)** - crafting, repair, upgrades and the artefact melter respect the co-op workbench rules again.
- **3DSS** - an installed canted sight and magnifier state stay with the weapon.
- **MAS** - a weapon's chosen optic no longer changes at random on a friend's copy.
- **GAMMA traders** - a friend standing at the counter now triggers the restock, without the host having to walk over.
- **FDDA** - the eating and drinking gesture starts when the animation does, not seconds later.
- **GAMMA weapon packs** - other players hold binoculars like binoculars, not like a rifle.
- And probably some others I forgot about.

## Combat and survival
- When a friend shoots an NPC, the enemy health bar now shows up on their screen and hit effects, perks and XP fire for them, as they do for the host.
- NPCs react to a friend's gunfire, and a kill is credited to whoever made it.
- An NPC killed by a friend is no longer recorded as a suicide, which affected revenge and loot rules.
- Kills and rank are no longer counted twice for a friend.
- Belt artefacts, outfit and helmet restore health and stamina again while another player is online. Before, it silently stopped working.
- NPC health on a friend's screen updates right away instead of lagging up to several seconds.
- NPCs replayed on a friend's screen fire from where they stand. Before, shots could come from one fixed spot on the map.
- Grenade launcher rounds fired from a zoomed sight fly where the shooter aimed, not flat.
- Pseudogiant stomp: jumping dodges it for everyone, friends 15-20 m away are hit, a standing-by host takes it too, and modded giant settings apply to all.
- Everyone sees the burer's gravity wave, not just its target.
- Mounted guns aim at a friend's body properly instead of their feet.
- **New:** friends see and hear mounted guns turn and fire.
- Claw overlay and stagger now come only from monsters, not from a knife or an anomaly.
- The rat and tushkano kick (F) works for joined players.
- A rescue now also caps radiation, so a radiation down doesn't put you straight back down.
- A host who goes down no longer shows as dead on a friend's screen while still alive.

## Joining, saves and your character
- When the host loads a save, a friend now waits for their gear instead of loading in empty-handed. If the host takes too long, the friend returns to the menu with a message.
- The host waits until a joining friend is fully in before changing level. Before, the friend's autosave could end up with 1 money and nothing equipped.
- Friends arrive facing the way the level changer points instead of back toward the exit.
- A joining avatar that gets moved aside no longer lands on the floor below.
- Faction goodwill stays in step between host and friends, including losses and the random side effects of quest rewards.
- Loading a save on the same level no longer leaves stale leftovers that broke some objects' scripts afterwards.
- Fixed a message storm after level transitions that could block everything else sent to a friend.
- A mod mismatch now names the actual file that differs.

## Looting, trading and items
- Trader stock has one owner, the host. A friend no longer sees stock that differs from what the host sees.
- Items lying in the world show the same condition for everyone before anyone picks them up.
- Changes a friend makes to items in a box or stash (a used toolkit, swapped parts) now reach the host.
- A friend's open stash window refreshes properly. Clicking a stale entry no longer gets stuck.
- Mods that unload weapons or merge ammo boxes on bodies and stashes no longer create rounds that exist only for one player.
- NPCs killed out of a friend's range now leave their body where they fell instead of vanishing.
- Fixed duplicated weapons and lost loot when an NPC died just as a friend came into range.
- Fixed several cases of items duplicating or going missing between host and friends.
- Swapping a weapon into an occupied slot no longer leaves the old one in a broken state.

## World and quests
- The host's personal tips stay on the host's screen, and news both of you raise no longer shows twice. Shared radio, gossip and task news still reach everyone.
- Weather effects started by a script on the host now reach friends.
- Moving anomalies line up with the host's instead of trailing behind.
- Explosives spawned by scripts now explode for everyone.
- NPCs sitting or posing in a looped animation show that pose to a friend who arrives later.
- Rain, radio and other looping sounds no longer go silent when a level finishes loading while the game window is unfocused. This affected single player too.

## Players and interface
- **New:** other players show on the PDA map and minimap as an orange arrow that shows which way they face.
- Typing a value in the settings and clicking Apply keeps it.
- Typing in a settings box and then switching tab no longer crashes. This affected single player too.
- Setting hints point at the real menu names.

## Performance
- Hosting costs less per frame: the co-op layer creates far less script garbage, and the quest checks only look at your inventory when a friend actually holds something needed.
- Less network traffic when mods keep making small changes to item data.

## For modders
- New callbacks and tools: a named event channel between players, footstep/jump/land callbacks for other players' avatars, a new-character callback to grant starter items, and applying an item's effects from Lua without the item.
- Script rewrites at load time, set up in config.
- Sound and camera relays for patches, and the in-game attachment tuner, are built in.

## Engine and install
- The engine is updated to the Anomaly modded exes 2026.9.12.
- **New:** the archive now includes an installer for Mod Organizer 2, in English and Ukrainian. The Full Bundle add-ons sit in their own `options` folder.
- Updating from v1.3 or older: first delete `00_modded_exes_gamedata.db0` and `12_xrmpe_anims_gamedata.db0` from `db\mods`. Those files now ship as loose files.

## Crashes fixed
- A joined player crashing on a same-level reload by the host. This was a hard crash.
- The host crashing on a save load to another level with a friend connected.
- Quitting the game sometimes crashing on the way out.
- A friend crashing on certain monster animations.
- A rare crash while loading models during a trader restock.
- A crash around a mirrored NPC's torch.
