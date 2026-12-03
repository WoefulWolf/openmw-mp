| File | Hooks |
| --- | --- |
| `CMakeLists.txt` | `BUILD_OPENMW_SERVER`, `BUILD_OPENMW_MP`: build the server and client (on); stock `BUILD_OPENMW` defaults to off<br>CPack: without stock `openmw` the package is `OpenMW-Multiplayer`, with an `openmw-mp` shortcut |
| `apps/launcher/CMakeLists.txt` | `OPENMW_GAME_EXECUTABLE`: `openmw-mp` when stock `openmw` isn't built |
| `apps/launcher/maindialog.cpp` | `MainDialog::play`: starts `OPENMW_GAME_EXECUTABLE` (default `openmw`) |
| `apps/openmw/CMakeLists.txt` | adds `mwphysics/physicsspace` |
| `apps/openmw/engine.cpp` | `FrameHook` calls: `startGame` instead of the main menu, `beforeSimulation`, `afterMechanics` |
| `apps/openmw/engine.hpp` | `OMW::FrameHook`, `Engine::setFrameHook`: client code runs inside the stock frame |
| `apps/openmw/mwbase/mechanicsmanager.hpp` | `setDeathCount`: a respawned NPC can be alive again<br>`getObjectsInRange`, `getActorsInRange`, `isAnyActorInRange`: take a worldspace, since interiors share coordinates<br>stolen goods kept per remote player |
| `apps/openmw/mwbase/scriptmanager.hpp` | `setGlobalScriptsOverride`: global scripts run for one character's story; `getProgram`: a script's compiled code |
| `apps/openmw/mwbase/windowmanager.hpp` | `isDraggingItem`, `finishDragging`, `consumeDraggedItem`: the item on the cursor, for server-side uses |
| `apps/openmw/mwbase/world.hpp` | `addRemotePlayer`, `removeRemotePlayer`, `getRemotePlayers`, `isRemotePlayer`: the world simulates around remote players<br>`setGlobalVariablesOverride`: one character's globals<br>`getClosestMarker` public, measured from the actor<br>`getRegionWeather`: a region's current weather |
| `apps/openmw/mwclass/container.cpp` | key-used message goes to the actor's player (`messageFor`)<br>tooltip extra line (respawn time) |
| `apps/openmw/mwclass/creature.cpp` | `hit`: decides nothing while local hits are off<br>remote players count as the player for hit attempts<br>tooltip extra line |
| `apps/openmw/mwclass/creaturelevlist.cpp` | `setSpawning`, `getSpawned`, `spawnAgain` |
| `apps/openmw/mwclass/creaturelevlist.hpp` | `setSpawning`: off, the client shows the server's creature instead of rolling its own<br>`getSpawned`, `spawnAgain`: a levelled spawn rolled again on respawn |
| `apps/openmw/mwclass/door.cpp` | remote players use load doors<br>key-used message goes to the actor's player<br>tooltip extra line (respawn time of the interior) |
| `apps/openmw/mwclass/npc.cpp` | `hit`: decides nothing while local hits are off; the health bar still shows<br>critical strike message and remote players' hit attempts as the player's<br>tooltip extra line |
| `apps/openmw/mwgui/alchemywindow.cpp` | brewing goes to the service hook<br>`alchemyReopening`: picks are kept and found again after the server's inventory update |
| `apps/openmw/mwgui/alchemywindow.hpp` | `onClose`, kept picks |
| `apps/openmw/mwgui/console.cpp` | `setCommandHook` |
| `apps/openmw/mwgui/console.hpp` | `Console::setCommandHook`: a command can be taken before it runs locally (`server LINE`) |
| `apps/openmw/mwgui/enchantingdialog.cpp` | enchanting goes to the service hook |
| `apps/openmw/mwgui/inventorywindow.cpp` | picking up with the cursor goes through the activation interceptor |
| `apps/openmw/mwgui/keyboardnavigation.cpp` | arrow keys measure from widget centres, so buttons of different widths stay in one column |
| `apps/openmw/mwgui/levelupdialog.cpp` | `setLevelUpHook` |
| `apps/openmw/mwgui/levelupdialog.hpp` | `LevelupDialog::setLevelUpHook`: the server raises the attributes and level |
| `apps/openmw/mwgui/mainmenu.cpp` | `setHooks`: buttons the hook adds are made in display order, so the arrow keys reach them |
| `apps/openmw/mwgui/mainmenu.hpp` | `MainMenu::setHooks`: change the button list and take clicks first (the Multiplayer button) |
| `apps/openmw/mwgui/merchantrepair.cpp` | repairs go to the service hook |
| `apps/openmw/mwgui/pickpocketitemmodel.cpp` | `setHooks` |
| `apps/openmw/mwgui/pickpocketitemmodel.hpp` | `PickpocketItemModel::setHooks`: the server rolls what is noticed, each take and the last look |
| `apps/openmw/mwgui/recharge.cpp` | recharging with a soul gem goes to the service hook |
| `apps/openmw/mwgui/repair.cpp` | repairing with one's own tool goes to the service hook<br>`onInventoryUpdate`: shows the server's result |
| `apps/openmw/mwgui/repair.hpp` | declares `onInventoryUpdate` |
| `apps/openmw/mwgui/servicehook.hpp` | `serviceHook`, `ServiceUse`: training, spells, repair, travel, spellmaking, enchanting, alchemy and recharging go to the server |
| `apps/openmw/mwgui/spellbuyingwindow.cpp` | buying a spell goes to the service hook |
| `apps/openmw/mwgui/spellcreationdialog.cpp` | spellmaking goes to the service hook |
| `apps/openmw/mwgui/tradewindow.cpp` | `setOfferHook`, `offerAnswered`: the server prices and haggles the trade<br>`setActorGoodsOnly`: goods are the merchant's own inventory |
| `apps/openmw/mwgui/tradewindow.hpp` | `getEffectiveValue`, `haggle` made public for the server<br>declares the offer hook and `setActorGoodsOnly` |
| `apps/openmw/mwgui/trainingwindow.cpp` | training goes to the service hook |
| `apps/openmw/mwgui/travelwindow.cpp` | travel goes to the service hook |
| `apps/openmw/mwgui/waitdialog.cpp` | `setRestHook` |
| `apps/openmw/mwgui/waitdialog.hpp` | `WaitDialog::setRestHook`: the server rests the character |
| `apps/openmw/mwgui/windowmanagerimp.hpp` | `isDraggingItem`, `finishDragging`, `consumeDraggedItem` |
| `apps/openmw/mwgui/worlditemmodel.hpp` | drops into the world are reported (`Player::notifyDropped`) |
| `apps/openmw/mwlua/animationbindings.cpp` | `addVfx`: skipped for a remote player's body that has no animation yet |
| `apps/openmw/mwlua/engineevents.cpp` | animation text key and animation-ended events skip an actor whose scripts have not started yet, instead of loading them at once |
| `apps/openmw/mwlua/luamanagerimp.cpp` | `setClientScriptsEnabled`: no PLAYER or MENU scripts on the server; a mod's PLAYER scripts (not `scripts/omw/`) go to player bodies instead<br>`setPlayerBodies`: remote player bodies run the player scripts (skill progression)<br>`useItem`: goes through the use interceptor<br>`addTeleportActorAction`: moves a body after the other delayed actions<br>`setAutoStartBudget`: objects entering the scene start or reactivate their scripts over several updates, each object's `onActive` after its scripts |
| `apps/openmw/mwlua/luamanagerimp.hpp` | declares `setClientScriptsEnabled`, `setPlayerBodies`, `addTeleportActorAction`, `setAutoStartBudget`, `mModPlayerScripts` |
| `apps/openmw/mwlua/magicbindings.cpp` | `pairs` over active spells steps by index in a Lua closure instead of building a C++ closure per call |
| `apps/openmw/mwlua/objectbindings.cpp` | `ShowMessage` sent to a remote player's body goes to that player |
| `apps/openmw/mwlua/types/actor.cpp` | `isInActorsProcessingRange`: measured to the nearest player |
| `apps/openmw/mwlua/worldbindings.cpp` | `getObjectsInRange`: any worldspace |
| `apps/openmw/mwmechanics/actors.cpp` | actors processing range measured to the nearest player<br>`engageCombat`: hostiles attack remote players on sight<br>`updateCrimePursuit`: guards pursue every wanted player within range<br>`setNoticeGate`: an actor that gave up a chase notices nobody<br>remote players keep combat targets; death interceptor; range queries per worldspace<br>head tracking skipped when switched off |
| `apps/openmw/mwmechanics/actors.hpp` | declares `setNoticeGate`, `setDeathCount`, worldspace range queries, `setHeadTracking` |
| `apps/openmw/mwmechanics/actorutil.cpp` | implements the hooks declared in `actorutil.hpp` |
| `apps/openmw/mwmechanics/actorutil.hpp` | `setPlayerContext`, `RemotePlayerScope`: `getPlayer()` becomes the character a story or crime is for<br>`isPlayerControlled`, `PlayerAnchors`: remote players treated as the player, processing range around every player<br>`setLocalHitsEnabled`: the client decides no hits<br>`setApart`, `areApart`: objects in different phases ignore each other<br>`messageFor`, `setActorMessageHook`: messages go to the actor's player<br>`setToolHooks`, `setMarkHooks`, `setCrimeWitnessesHook`, `PresentedSounds`, `getWorldspace` |
| `apps/openmw/mwmechanics/aiavoiddoor.cpp` | range query in the actor's worldspace |
| `apps/openmw/mwmechanics/aipursue.cpp` | arrest hook call |
| `apps/openmw/mwmechanics/aipursue.hpp` | `AiPursue::setArrestHook`: a guard reaching a remote player calls the server |
| `apps/openmw/mwmechanics/aisequence.cpp` | remote player bodies get no AI packages<br>navmesh queries for the actor's worldspace |
| `apps/openmw/mwmechanics/aiwander.cpp` | range queries in the actor's worldspace |
| `apps/openmw/mwmechanics/character.cpp` | remote players move and attack like the player<br>no Lua controls on a body is not an error<br>lockpick and probe through the tool hooks; landing and pick sounds marked as presented<br>skill uses count for every player |
| `apps/openmw/mwmechanics/character.hpp` | `isIdleObject`: nothing queued, skipped or playing |
| `apps/openmw/mwmechanics/combat.cpp` | players can hit any actor in reach; nothing apart is hit<br>`setFightTermHook`; range queries per worldspace; messages and skill uses per player |
| `apps/openmw/mwmechanics/combat.hpp` | `setFightTermHook`: disposition and Fight towards a target are that character's |
| `apps/openmw/mwmechanics/creaturestats.cpp` | `setKiller`; remote player bodies get the player's magicka multiplier |
| `apps/openmw/mwmechanics/creaturestats.hpp` | `getKiller`, `setKiller`: who killed an actor, also by spell |
| `apps/openmw/mwmechanics/disease.hpp` | remote players are told about diseases and pass none on |
| `apps/openmw/mwmechanics/mechanicsmanagerimp.cpp` | crimes are the offender's own: `RemotePlayerScope` in `itemTaken`, `commitCrime`, `actorAttacked`, `actorKilled`<br>witnesses use the offender's disposition (`setCrimeWitnessesHook`) and ignore what is apart<br>stolen goods per remote player; `setDeathCount`; `startCombat` skips player bodies<br>`buildCharacter`, `setChargenHook`; range queries per worldspace |
| `apps/openmw/mwmechanics/mechanicsmanagerimp.hpp` | `buildCharacter`: `buildPlayer` for any character<br>`setChargenHook`: each character creation choice is reported<br>declares `setDeathCount` and stolen goods per remote player<br>`setHeadTracking`: the server turns head tracking off |
| `apps/openmw/mwmechanics/objects.cpp` | range query in one worldspace<br>idle objects are not updated |
| `apps/openmw/mwmechanics/objects.hpp` | worldspace argument for range queries |
| `apps/openmw/mwmechanics/pathfinding.cpp` | straight line when there is no path |
| `apps/openmw/mwmechanics/pathfinding.hpp` | `PathFinder::setStraightWhenUnpathed`: AI near remote players without navmesh still moves |
| `apps/openmw/mwmechanics/spellcasting.cpp` | area effects in the caster's worldspace<br>cast messages go to the caster's player |
| `apps/openmw/mwmechanics/spelleffects.cpp` | only effects the HUD shows apply while local hits are off<br>Intervention and Recall move remote players; Mark per character (`setMarkHooks`)<br>kills by a remote player's spell are that player's |
| `apps/openmw/mwphysics/actorconvexcallback.cpp` | sweeps pass through what is apart |
| `apps/openmw/mwphysics/movementsolver.cpp` | contacts with what is apart are ignored |
| `apps/openmw/mwphysics/mtphysics.cpp` | actor movement queries run in the actor's space |
| `apps/openmw/mwphysics/physicsspace.cpp` | broadphase wrapper that hides objects in other spaces |
| `apps/openmw/mwphysics/physicsspace.hpp` | physics spaces: interiors share coordinates, so each worldspace's objects collide only with each other<br>player bodies pass through each other |
| `apps/openmw/mwphysics/physicssystem.cpp` | objects tagged with their space; rays cast for an object stay in its space<br>`setPlayerBody`; remote players move as the player does<br>`remove`: projectiles forget a target that left the scene<br>the broadphase keeps no overlapping pairs: nothing read them, and each removal scanned them all |
| `apps/openmw/mwphysics/physicssystem.hpp` | `setPlayerBody`: player bodies pass through each other<br>`mPairCache` |
| `apps/openmw/mwphysics/projectile.cpp` | `getTarget`: none once forgotten |
| `apps/openmw/mwphysics/projectile.hpp` | `forgetTarget`: the hit object left the scene before the hit was handled |
| `apps/openmw/mwphysics/projectileconvexcallback.cpp` | projectiles pass through what is apart from the caster |
| `apps/openmw/mwphysics/ptrholder.hpp` | reference number for `areApart` checks |
| `apps/openmw/mwrender/animation.cpp` | `setEffectListener`<br>`isAnimating` |
| `apps/openmw/mwrender/animation.hpp` | `Animation::setEffectListener`: the server forwards effects on actors<br>`isAnimating`: whether running the animation would change anything |
| `apps/openmw/mwrender/npcanimation.cpp` | parts only seen get no model when `setSeenPartsEnabled(false)`; the weapon always does |
| `apps/openmw/mwrender/npcanimation.hpp` | `NpcAnimation::setSeenPartsEnabled`: the server builds no body, clothing, armour or carried-light models |
| `apps/openmw/mwscript/aiextensions.cpp` | `AiEscort`, `AiFollow` bind their target when given<br>actors named by id resolve to the phase's copy |
| `apps/openmw/mwscript/containerextensions.cpp` | `AddItem`, `RemoveItem` on a container use the phase's own copy<br>inventory messages without MyGUI, for the script's player |
| `apps/openmw/mwscript/interpretercontext.cpp` | member locals, phase and action binding hooks<br>PC name, race and class follow `getPlayer()` |
| `apps/openmw/mwscript/interpretercontext.hpp` | `setMemberLocalsHook`: a character's copy of an NPC's script variables<br>`PhaseHook`: a character's own enable, disable, lock and copies of objects<br>`resolvePhase`, `setActionBindingHook` |
| `apps/openmw/mwscript/miscextensions.cpp` | `Enable`, `Disable`, `GetDisabled`, `Lock`, `Unlock`, `GetLocked` ask the phase hook<br>crime commands pay off the script's player |
| `apps/openmw/mwscript/ref.cpp` | an explicit reference gets the phase's copy |
| `apps/openmw/mwscript/scriptmanagerimp.cpp` | `getGlobalScripts` returns the override; `getProgram` |
| `apps/openmw/mwscript/scriptmanagerimp.hpp` | `setGlobalScriptsOverride`, `getProgram` |
| `apps/openmw/mwscript/soundextensions.cpp` | `setSayHook` |
| `apps/openmw/mwscript/soundextensions.hpp` | `MWScript::Sound::setSayHook`: the server sends voice lines with their subtitles |
| `apps/openmw/mwscript/statsextensions.cpp` | crime level commands act on the script's player |
| `apps/openmw/mwscript/transformationextensions.cpp` | `Position`, `PositionCell`, `SetPos` move the phase's copy<br>objects named by id resolve to the phase's copy |
| `apps/openmw/mwworld/actioneat.cpp` | eating counts for every player |
| `apps/openmw/mwworld/actionequip.cpp` | equip messages go to the actor's player |
| `apps/openmw/mwworld/actionharvest.cpp` | harvest messages without MyGUI, for the actor's player |
| `apps/openmw/mwworld/actionread.cpp` | a remote player's body reads for that player: no window, its own skill gain |
| `apps/openmw/mwworld/actiontake.cpp` | taking goes through the take interceptor |
| `apps/openmw/mwworld/actionteleport.cpp` | remote players face the destination's direction |
| `apps/openmw/mwworld/cellpreloader.cpp` | `isPreloaded` |
| `apps/openmw/mwworld/cellpreloader.hpp` | `CellPreloader::isPreloaded`: incremental loading waits for a cell's preload |
| `apps/openmw/mwworld/cellstore.cpp` | `writeReferences` skip predicate; respawn hook call |
| `apps/openmw/mwworld/cellstore.hpp` | `writeReferences`: leaves out player bodies when saving<br>`setRespawnHook`: the server's respawn rules after vanilla's |
| `apps/openmw/mwworld/class.cpp` | `setToolTipExtra`, `getToolTipExtra` |
| `apps/openmw/mwworld/class.hpp` | `Class::setToolTipExtra`: an extra tooltip line (respawn times) |
| `apps/openmw/mwworld/datetimemanager.cpp` | pause only without a game |
| `apps/openmw/mwworld/datetimemanager.hpp` | `setPausedOnlyWithoutGame`: the shared world doesn't stop for a message box or the console |
| `apps/openmw/mwworld/failedaction.cpp` | message goes to the actor's player |
| `apps/openmw/mwworld/player.cpp` | crime ids per remote offender: `recordCrimeId`, `isCrimePaid` |
| `apps/openmw/mwworld/player.hpp` | activation, use, take and death interceptors; drop listener: the client hands these to the server<br>crime ids per offender, so each player pays off only their own |
| `apps/openmw/mwworld/projectilemanager.cpp` | projectiles cleaned up far from every player<br>while local hits are off, a projectile just vanishes; the health bar still shows<br>range queries per worldspace |
| `apps/openmw/mwworld/refdata.cpp` | `setActivationState`, `withoutPendingActivation` |
| `apps/openmw/mwworld/refdata.hpp` | activation state as a whole, so each character's script run has its own |
| `apps/openmw/mwworld/scene.cpp` | incremental cell loading and unloading, one cell per update<br>remote players' cells stay active<br>navmesh for one worldspace, around every player |
| `apps/openmw/mwworld/scene.hpp` | `setIncrementalCellLoading`: a new grid loads over several ticks<br>`setRemoteCells`: cells around remote players |
| `apps/openmw/mwworld/weather.cpp` | `getRegionWeather`, `setChangesHeld` |
| `apps/openmw/mwworld/weather.hpp` | `getRegionWeather`: the server reads each region's weather<br>`setChangesHeld`: the client takes weather from the server |
| `apps/openmw/mwworld/worldimp.cpp` | remote player registry; `searchPtr("Player")` and dialogue globals follow `getPlayer()`<br>cast, bolt, transform, adjust, jail and effect hooks<br>`getClosestMarker` from the actor; `getRegionWeather` |
| `apps/openmw/mwworld/worldimp.hpp` | `setTransformHook`: objects moved by scripts are sent to clients<br>`setCastHook`, `setBoltHook`: the server decides casts<br>`setAdjustHook`, `setJailHook`, `setEffectListener`, `setGlobalVariablesOverride` |
| `apps/openmw/mwworld/worldmodel.cpp` | `getExteriorPtrs` searches only listed cells and those the reference index names, so finding markers doesn't list every exterior and slow each later lookup by id |
| `components/detournavigator/asyncnavmeshupdater.cpp` | jobs ordered by the nearest player |
| `components/detournavigator/asyncnavmeshupdater.hpp` | `PlayerTiles` overloads of `pop` and `update` |
| `components/detournavigator/makenavmesh.hpp` | `PlayerTiles`: tiles around each player, sharing the limit |
| `components/detournavigator/navigator.hpp` | `setCentres`: navmesh around several positions in one worldspace<br>`takesWorldspace`, `setQueriesFor`: other worldspaces get no navmesh |
| `components/detournavigator/navigatorimpl.cpp` | `setCentres`, `takesWorldspace`, `setQueriesFor` |
| `components/detournavigator/navigatorimpl.hpp` | declares `setCentres`, `takesWorldspace`, `setQueriesFor` |
| `components/detournavigator/navmeshmanager.cpp` | bounds and updates around each player, sharing the tiles; an update walks only the tiles around each player |
| `components/detournavigator/navmeshmanager.hpp` | `update` with several player positions |
| `components/lua/scriptscontainer.cpp` | `processTimers` skips a loaded container with no timer due without entering Lua |
| `components/lua/scriptscontainer.hpp` | `isLoaded`: the Lua manager reloads an object's unloaded scripts within its start budget |
