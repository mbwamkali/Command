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

Step 3 (the real table view: top-down camera, constant-size ship markers, rings, panels) goes in the
`SilentFleet` game module.

## Build and test on Linux

```sh
cd silent-fleet/unreal/SilentFleet
~/UnrealEngine/Engine/Build/BatchFiles/Linux/Build.sh SilentFleetEditor Linux Development -Project="$PWD/SilentFleet.uproject" -WaitMutex
# headless test run; -nullrhi means no GPU is used
~/UnrealEngine/Engine/Binaries/Linux/UnrealEditor-Cmd "$PWD/SilentFleet.uproject" -nullrhi -unattended -nopause -nosplash \
    -ExecCmds="Automation RunTests SilentFleet; Quit" -log
```

Unreal Engine is governed by Epic's EULA (`~/UnrealEngine/LICENSE.txt`).
