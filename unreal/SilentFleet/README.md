# Silent Fleet: Unreal project

The Unreal side of Silent Fleet (Unreal Engine 5.9, C++). The battle rules live in the plain C++ sim in
`../../textsim`. This project compiles that same code into the `SilentFleetSim` plugin, so the text simulator,
its tests and Unreal always run identical rules. Nothing is copied:

- `Plugins/SilentFleetSim/Source/SilentFleetSim/Private/SimCore` links to `textsim/src/core`
- `Plugins/SilentFleetSim/Source/SilentFleetSim/Private/SimReport` links to `textsim/src/report`
- `Plugins/SilentFleetSim/Data` links to `textsim/data` (class data, tuning, scenarios)

## What is here (step 2)

- `FSFSimSession`: loads class data and a scenario through Unreal's file system, runs one battle.
- `ASFBattleManager`: an actor to drop in a level. Runs the sim with time compression (pause to 600x, drops
  to 10x on notable reports), hands Blueprints the table picture (`GetMarkers`, `GetLog`, `GetClockText`) and
  takes orders (`OrderMove`, `OrderSpeed`). With `bDrawDebug` it sketches the table with debug lines.
- Automation test `SilentFleet.Sim.FirstContactHour`: loads First Contact, runs an hour of battle time.
- Table coordinates: +X is north, +Y is east, so compass headings equal Unreal yaw. 1 km = 100 units by default.

## The table view (step 3)

The `SilentFleet` game module draws the commander's table. It needs no map or other binary asset: the game
mode `ASFTableGameMode` (set as the default in `Config/DefaultEngine.ini`) runs on the engine's empty Entry map
and spawns the battle manager, an orthographic top-down camera, the controller and the HUD.

- Ships are silhouettes that stay the same size at any zoom, labelled by type code and hull number (`BB-1`).
- Escorts sitting on their unit leader fold into its marker (`BB-1 +4`, `TU 1.1.1 Alpha · with CA CLAA DD DD`).
- Contacts show as a yellow `?` until identified, then a red silhouette `K3 · BB`; lost contacts fade.
- Grid in spans with a scale bar; radar, gun, air radar and hearing rings for the selected ship.
- Top bar: pause, 1x to 600x, fit all, battle clock. Selected-ship card and plot log.
- Order menu (step 4): select one of your ships, pick Ship / Unit / Task group, open a category and pick an
  order. The list comes from the sim (`menuFor`), so it only offers orders that selection can give right now.
  Orders that need a target wait for a click on a contact, one of your ships or a point (Esc cancels).
  Orders run through the text simulator's own command handling (`sf::Console`), so crews answer, adapt or refuse
  exactly as in the text version; answers show under the top bar and in the plot log, with the speaker named
  as the table labels the ship ("BB-1 Resolute: aye."). The card's Hide button (or O) folds the panel to one strip.
- Mouse: drag pans, wheel zooms at the cursor, click selects, right-click is a quick course order.
  Keys: Space pause, 1-6 rates, Q/C/F quiet/cruise/flank, R/G all radar/gun rings, N names, O orders panel, Home fit.

Play it (uses the GPU): `./play.sh` opens Cruiser Clash in a normal window (`./play.sh first_contact` for another
scenario). In the game the Menu button or Esc opens the menu (Resume, Restart, Screenshot, Exit; Save, Load and
Settings are placeholders); Ctrl+Q quits at once.

Against the sim service (2026-12-23): `./play.sh --service first_contact` starts `textsim/build/sf-service` on port
7300 and the table joins it with `-SFService=127.0.0.1:7300`. The battle then runs in the service, which sends only
what your side knows; the table shows it, asks the service for the order menus, and its pause and rate keys drive
the service clock. `textsim/build/sf-client --port 7300` in another terminal joins the same battle. Without
`-SFService` the table runs the sim inside the game as before. Not over the link yet: the exact enemy status cheat.

Or run it by hand:

```sh
~/UnrealEngine/Engine/Binaries/Linux/UnrealEditor "$PWD/SilentFleet.uproject" -game -windowed -ResX=1600 -ResY=900 -log
# options: -SFScenario=carrier_duel  -SFRate=60  -SFShot=20 (save Saved/Screenshots/.../SFTable.png after 20 s, then quit)
# test hooks: -SFSelect=bb1  -SFOpen=Move  -SFOrder="move bb1 5 2"  -SFFold (start with the orders panel folded)  -SFMenu (start with the game menu open)
```

### Standing beside the table

The game opens standing at the south side of a table with the map on its glass; `V` switches to the straight-down plot
and back. `Z` / `X` walk around it, Alt + left drag looks about, and you lean in as you zoom in. Everything else
(click, box select, right-click, wheel, WASD, middle drag) works on the glass as it does in the plot.

- `ASFTableStage` builds the table from the engine's basic shapes and owns the glass picture (a render target).
- Each frame `ASFTableHUD::Tick` draws the marks (grid, symbols, rings, effects) onto the glass, and `DrawHUD` draws the
  labels straight at you. Both run the same `DrawPlot`, so the plot view and the glass can't drift apart.
- `FSFTableStand` (SFTableMap.h) maps glass to monitor and back; test `SilentFleet.Table.PointAtTheGlass`.
- For now ships stay flat outlines in this view; the 3D models show in the plot.
- Hooks: `-SFPlot` (start in the plot), `-SFAround=90` (degrees around the table), `-SFSpan=20` (km across the map),
  `-SFGlassGain=1` (brightness of the glass). `-SFTour`, `-SFZoom` and `-SFTilt` start in the plot.

## Build and test on Linux

```sh
cd unreal/SilentFleet
~/UnrealEngine/Engine/Build/BatchFiles/Linux/Build.sh SilentFleetEditor Linux Development -Project="$PWD/SilentFleet.uproject" -WaitMutex
# headless test run; -nullrhi means no GPU is used
~/UnrealEngine/Engine/Binaries/Linux/UnrealEditor-Cmd "$PWD/SilentFleet.uproject" -nullrhi -unattended -nopause -nosplash \
    -ExecCmds="Automation RunTests SilentFleet" -TestExit="Automation Test Queue Empty" -log
```

Tests (`SilentFleet.Sim.*`): FirstContactHour (an hour of battle, unique hull numbers), SpeakerNames (answers say
"BB-1 Resolute", not "bb1"), MenuOrdersUnderstood (every menu order at ship, unit and task group scope is a
command the crews understand), SameOrdersSameBattle (two runs with the same orders match exactly),
EscortsFoldIntoLeader. The text simulator's `counter_tests` (15 checks) covers the same core without Unreal.

Unreal Engine is governed by Epic's EULA (`~/UnrealEngine/LICENSE.txt`).
