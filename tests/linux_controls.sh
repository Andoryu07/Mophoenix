#!/bin/sh
# Uses the menu and changes a key in the Linux program, the way a user would, and
# plays a game. Needs xvfb, xdotool and imagemagick.
# Usage: xvfb-run -s "-screen 0 1024x768x24" tests/linux_controls.sh PROGRAM GAME.mpn PICTURES
set -eu
program=$1 game=$2 pictures=$3
export MOPHOENIX_HOME="$(mktemp -d)" SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy
mkdir -p "$pictures"
"$program" &
pid=$!
trap 'kill $pid 2>/dev/null || true' EXIT
window=$(timeout 20 xdotool search --sync --onlyvisible --name '^Mophoenix$' | head -n 1)
xdotool windowfocus "$window"
sleep 1
click() { xdotool mousemove --window "$window" "$1" "$2"; sleep 0.2; xdotool click 1; sleep 0.4; }
press() { xdotool keydown "$1"; sleep 0.2; xdotool keyup "$1"; sleep 0.4; }
shot() { import -window "$window" "$pictures/$1.png"; }
expect() { grep -qx "$1" "$MOPHOENIX_HOME/settings.ini" || { echo "Expected $1, but the settings are:"; cat "$MOPHOENIX_HOME/settings.ini"; exit 1; }; }

shot library
press F3
shot menu
press 1 # backlight
press 2 # ice blue
expect 'backlight=1'
press Escape
click 440 704 # Keys
shot controls
click 198 359 # the middle of the phone's joystick
shot waiting
press k
expect 'key.fire=13,32,122,107'
xdotool keydown k
sleep 0.4
shot pressed
xdotool keyup k
click 198 310 # up
press k
expect 'key.fire=13,32,122'
expect 'key.up=1073741906,107'
shot moved
press Escape
shot closed
press Escape # leaves the program
wait $pid
trap - EXIT

# The keys are still there the next time, and in a game
"$program" "$game" &
pid=$!
trap 'kill $pid 2>/dev/null || true' EXIT
window=$(timeout 20 xdotool search --sync --onlyvisible --name ' - Mophoenix$' | head -n 1)
xdotool windowfocus "$window"
sleep 1
press F2
shot in-game
press Escape
expect 'key.up=1073741906,107'
kill -0 $pid
press Escape
press Escape
wait $pid
trap - EXIT
echo "The controls screen works"
