#!/bin/bash
# tests/pilots.sh [GAME ...]: the three test pilots flown in each game's first mission, on DuckStation, and each
# flight's end held against what it must be:
#   pilot 0  fights, keeps clear of rocks, comes home      landed
#   pilot 1  fights, then afterburns at the nearest rock   dead
#   pilot 2  faces the enemy and never fires               dead
# A flight is the same every time it is flown: seed=1 on the disc's line of arguments is the clock's answer the
# games seed their random numbers with, and makes the games' clock a steady one (so much a frame shown, whatever
# the frame took), so a build that draws faster or slower, or another emulator, flies the same flight.
#
# Needs test builds: make GAME_NAME=<game> DEBUG=1 BOT=1 (wc1 and wc2 with `disc`; rv with `data` first).
# The environment says where things are:
#   PSN00BSDK     the SDK (its bin/mkpsxiso makes the discs)
#   DUCKSTATION   a folder holding DuckStation's AppRun and usr/bin/settings.ini (copied, not changed)
#   WC1_DATA, WC2_DATA   the games' own files (as for `make disc DATA=...`)
#   MEMORY_EXCEPTIONS=1  the emulator stops at unaligned reads as a console does (slower)
#   SECONDS_EACH  a flight's time limit on the wall (default 420)
# Prints a line a flight and the table; exits 1 if any flight ended otherwise than it must.
set -u
cd "$(dirname "$0")/.."
: "${PSN00BSDK:?set PSN00BSDK}" "${DUCKSTATION:?set DUCKSTATION}"
GAMES=${*:-rv wc1 wc2}
LIMIT=${SECONDS_EACH:-420}
WORK=${WORK:-out/pilots}
mkdir -p "$WORK"
declare -A ARGS=( [rv]="/fly 0" [wc1]="Origin l m0 s1" [wc2]="wc2 Origin e v1 t0" )
WANT=(landed dead dead)
failed=0
table=""
slot=0
run_one() {   # game pilot slot
    local game=$1 pilot=$2 n=$3 dir="$WORK/$1-$2" data extra="" folder=()
    rm -rf "$dir"; mkdir -p "$dir/disc"
    cp -r "$DUCKSTATION" "$dir/emu"
    local ini="$dir/emu/usr/bin/settings.ini"
    sed -i 's/^EmulationSpeed.*/EmulationSpeed = 0/; s/^EnableGDBServer.*/EnableGDBServer = false/; s/^Card1Type.*/Card1Type = None/' "$ini"
    python3 - "$ini" "${MEMORY_EXCEPTIONS:-0}" <<'PY'
import re, sys
path, exceptions = sys.argv[1], sys.argv[2] == "1"
text = open(path).read()
text = re.sub(r"(\[Pad2\]\nType = )\w+", r"\1None", text)
for key, value in (("RecompilerMemoryExceptions", "true" if exceptions else "false"),
                   ("FastmemMode", "Disabled" if exceptions else None)):
    if value is None:
        continue
    if re.search(r"^%s\s*=.*$" % key, text, re.M):
        text = re.sub(r"^%s\s*=.*$" % key, "%s = %s" % (key, value), text, flags=re.M)
    else:
        text = text.replace("[CPU]\n", "[CPU]\n%s = %s\n" % (key, value))
open(path, "w").write(text)
PY
    case $game in
        rv)  data=out/rv/data; folder=(--folder RVDATA);;
        wc1) data=${WC1_DATA:?set WC1_DATA};;
        wc2) data=${WC2_DATA:?set WC2_DATA};;
    esac
    if [ $game != rv ]; then
        extra=$(grep -A3 DISC_EXTRAS games/$game.mk | grep -o '[A-Z]*\.BNK' | sort -u | sed "s|^|--extra out/$game/|")
    fi
    python3 tools/disc.py --mkpsxiso "$PSN00BSDK/bin/mkpsxiso" --program out/$game/$game.exe --system tools/system.cnf \
        --name $game --data "$data" "${folder[@]}" --arguments "${ARGS[$game]} bot=$pilot seed=1" $extra \
        --output "$dir/disc" > "$dir/disc.log" 2>&1 || { echo "$game pilot $pilot: no disc (see $dir/disc.log)"; return 2; }
    Xvfb :7$n -screen 0 640x480x24 > /dev/null 2>&1 &
    local xvfb=$!
    sleep 0.5
    ( cd "$dir/emu" && DISPLAY=:7$n QT_QPA_PLATFORM=xcb exec setsid ./AppRun -batch -fullscreen -fastboot "$OLDPWD/$dir/disc/$game.cue" ) \
        > "$dir/log" 2>&1 &
    local emu=$!
    for ((i = 0; i < LIMIT * 2; i++)); do
        sleep 0.5
        grep -aqE 'flight ended|FAULT|Out of memory|The game ended|Fatal' "$dir/log" && break
    done
    # (on a while after the flight: what follows a landing or a death must come up too)
    sleep 8
    kill -9 -- -$emu 2> /dev/null; kill $xvfb 2> /dev/null; wait 2> /dev/null
    sed -i 's/\x1b\[[0-9;]*m//g' "$dir/log"
}
for game in $GAMES; do
    for pilot in 0 1 2; do
        run_one $game $pilot $((slot % 6)) &
        slot=$((slot + 1))
        # (three at a time: the emulator's own clock, so a loaded machine changes nothing but the wait)
        [ $((slot % 3)) = 0 ] && wait
    done
done
wait
for game in $GAMES; do
    for pilot in 0 1 2; do
        log="$WORK/$game-$pilot/log"
        line=$(grep -aoE 'flight ended [a-z ]*' "$log" 2> /dev/null | head -1)
        ended=$(echo "$line" | sed 's/flight ended //; s/ after.*//; s/ (.*//; s/ *$//')
        [ -n "$ended" ] || ended="did not end"
        grep -aqE 'FAULT|Fatal|Out of memory' "$log" 2> /dev/null && ended="$ended, with a fault"
        grep -aq 'to and fro' "$log" 2> /dev/null && ended="$ended (drive to and fro)"
        verdict=ok
        case "$ended" in "${WANT[$pilot]}"*) ;; *) verdict=FAILED; failed=1;; esac
        case "$ended" in *fault*) verdict=FAILED; failed=1;; esac
        table+=$(printf '%-4s pilot %d  wanted %-7s got %-28s %s' $game $pilot "${WANT[$pilot]}" "$ended" $verdict)$'\n'
    done
done
printf '%s' "$table"
[ $failed = 0 ] && echo "pilots: all as they must be" || { echo "pilots: FAILED"; exit 1; }
