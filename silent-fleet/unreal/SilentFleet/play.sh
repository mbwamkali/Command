#!/usr/bin/env bash
# Opens the command table in a normal desktop window.
#   ./play.sh                    Cruiser Clash
#   ./play.sh first_contact      any scenario in Plugins/SilentFleetSim/Data/scenarios (name without .scn)
#   ./play.sh carrier_duel -SFRate=60
# Runs through X11 (XWayland on a Wayland desktop): Unreal's native Wayland window in game mode has no
# title bar, so it can't be moved or closed. In the game: Menu button or Esc for the menu, Ctrl+Q quits.
cd "$(dirname "$0")"
SCN="${1:-cruiser_clash}"; shift || true
UE="${UE_ROOT:-$HOME/UnrealEngine}"
SDL_VIDEODRIVER=x11 SDL_VIDEO_DRIVER=x11 exec "$UE/Engine/Binaries/Linux/UnrealEditor" "$PWD/SilentFleet.uproject" \
    -game -windowed -ResX=1600 -ResY=900 -SFScenario="$SCN" -SFRate=1 "$@"
