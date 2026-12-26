#!/usr/bin/env bash
# Opens the command table in a normal desktop window.
#   ./play.sh                    Cruiser Clash
#   ./play.sh first_contact      any scenario in Plugins/SilentFleetSim/Data/scenarios (name without .scn)
#   ./play.sh carrier_duel -SFRate=60
#   ./play.sh --service first_contact   the battle runs in sf-service (textsim/build/sf-service, port 7300) and the
#                                      table connects to it; other clients (sf-client) can join the same battle.
#                                      Both stop when the table closes. Build the service first:
#                                      (cd ../../textsim && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j)
# Runs through X11 (XWayland on a Wayland desktop): Unreal's native Wayland window in game mode has no
# title bar, so it can't be moved or closed. In the game: Menu button or Esc for the menu, Ctrl+Q quits.
cd "$(dirname "$0")"
SERVICE=0; if [ "${1:-}" = "--service" ]; then SERVICE=1; shift; fi
SCN="${1:-cruiser_clash}"; shift || true
UE="${UE_ROOT:-$HOME/UnrealEngine}"
GAME=("$UE/Engine/Binaries/Linux/UnrealEditor" "$PWD/SilentFleet.uproject" -game -windowed -ResX=1600 -ResY=900 -SFScenario="$SCN")
# FParse takes the first -SFRate= it finds, so add the default only when the caller gave none
case " $* " in *" -SFRate="*) ;; *) GAME+=(-SFRate=1) ;; esac
if [ "$SERVICE" = 0 ]; then
    SDL_VIDEODRIVER=x11 SDL_VIDEO_DRIVER=x11 exec "${GAME[@]}" "$@"
fi
TS="$(cd ../../textsim && pwd)"; PORT="${SF_PORT:-7300}"
if [ ! -x "$TS/build/sf-service" ]; then echo "sf-service isn't built: (cd $TS && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j)"; exit 1; fi
"$TS/build/sf-service" "$TS/data/scenarios/$SCN.scn" --data "$TS/data/classes.cfg" --port "$PORT" &
SVC=$!
trap 'kill $SVC 2>/dev/null' EXIT
sleep 0.5
echo "sim service running on 127.0.0.1:$PORT (another terminal: $TS/build/sf-client --port $PORT)"
SDL_VIDEODRIVER=x11 SDL_VIDEO_DRIVER=x11 "${GAME[@]}" -SFService="127.0.0.1:$PORT" "$@"
