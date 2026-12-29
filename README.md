# Wing Commander for the PlayStation

A PlayStation port of *Wing Commander* (1990), built from
[wc1-re](https://github.com/neuromancer/wc1-re), the reconstruction of the
game's source, with a split screen for two controllers.

This repository holds only the port: a platform layer for the console
(`ps1/`) and the tools that make a disc (`tools/`). The game's source is the
`games/wc1-re` submodule, at a commit of its own repository and built as it
is: nothing of it is copied or patched here. No game data is here or in
wc1-re: the disc is made from your own copy of the DOS release.

## What it does

- Plays the DOS release of Wing Commander on a stock 2 MB console: the title,
  the rooms of the Tiger's Claw, briefings, flight, landing.
- One player has a 320x240 display. With a second controller plugged in when
  a flight starts, the display becomes 640x480 interlaced and each player has
  a cockpit: the second player flies the wingman's ship.
- Plays the game's music and sound effects (see *Sound* below).
- Saves the game to the memory card in slot 1.
- Controls for a pad with one direction pad and no sticks.

What it does not do yet: the Secret Missions and the Kilrathi Saga's data.

## Building

You need [PSn00bSDK](https://github.com/Lameguy64/PSn00bSDK) 0.24 (its release
archive has the MIPS compiler and `mkpsxiso`), Python 3, a C++ compiler for
this machine (`c++`, for the sample bank's tool), and the DOS game: a folder
with `GAMEDAT` in it, as GOG's *Wing Commander 1+2* installs.

```sh
git submodule update --init games/wc1-re
make PSN00BSDK=/path/to/PSn00bSDK-0.24-Linux
make disc PSN00BSDK=/path/to/PSn00bSDK-0.24-Linux DATA=/path/to/wing-commander
```

`make disc` writes `out/wc1/wc1.bin` and `wc1.cue`, which DuckStation,
PCSX-ReARMed (the Miyoo Mini's emulator) and other emulators play.

Where the console needs something other than what the game's source does,
the linker supplies it. A function the port replaces (the floating-point
math, the debug heap, the prepared copies of sprites) is made weak in the
unit that defines it, by `ps1/weak.h`, and `ps1/interpose.c` defines it
again. A call the port wraps is renamed in the one unit that makes it, on
that unit's command line. The split screen follows the flight through
calls the game already makes to its SDL2 port. The build checks on the
linked program that each of these still applies.

`make check` runs the tests that need no console: the port's integer
arithmetic against the game's floating point. `make check-sound DATA=...`
plays every score and sound effect through the port's sound driver and
through the game's own, on this machine, and compares the notes.

## Sound

The DOS game's music is MIDI scores (`MUSIC.MID`) for an AdLib, with the
AdLib's instruments in `WINGLDR.TIM`; its sound effects are single notes of
those instruments. The console has no FM synthesizer: its sound chip plays
samples. So `make disc` plays each instrument once on an emulated AdLib
(ymfm, which the game's source tree carries) and puts the notes on the disc
as a sample bank, `SOUND.BNK`, made from your own data and not part of this
repository. `ps1/sound.c` is then the game's driver over again, for the
chip's 24 voices: the MIDI sequencer with the scores' loops and exits, the
instruments' pitch envelopes and vibrato, and the sound effects, sixty
times a second in the vertical blank interrupt.

The samples and the packed scores live in the sound chip's own half
megabyte, so music costs the game's 2 MB only the score that is playing.
The bank's sample rate is whatever fits beside the scores: about 14.5 kHz
with the DOS release's data.

What differs from an AdLib: each instrument is one recording, played faster
or slower for other notes, so its attack and decay shorten as notes rise;
the chip's vibrato and tremolo are left out of held tones; and a held tone
that the AdLib would let fade over many seconds stays at its level.

## Controls

The layout follows the Super NES release's: Select shifts the face buttons
to the less urgent controls.

In flight:

| Button | Does |
| --- | --- |
| Direction pad | Steer. The turn builds up while it is held, as with the arrow keys |
| Cross | Guns |
| Circle | Fire a missile |
| Square | Next target |
| Triangle | Communications |
| L1, R1 | Roll left and right |
| L2 | Afterburner on and off |
| R2 held, with the direction pad | The throttle: up faster, down slower, left stop, right full speed |
| Select + Cross | Next gun |
| Select + Circle | Next missile |
| Select + Square | Lock the target |
| Select + Triangle | Damage display |
| Select + up | Autopilot |
| Select + down | Navigation map |
| Start | Pause |
| Select + Start | Leave the flight |
| Select + L1 + R1 | Eject |
| Select + L2 + R2 | Split screen: the next layout |

With the communications menu open, up and down pick a line, Cross or
Triangle sends it and Circle closes it. To land: target the Tiger's Claw
(Square), open communications, pick her and then "Request landing", and fly
into her bay from ahead.

In the rooms and menus the direction pad moves the pointer; Cross and Circle
are its two buttons, Start is Enter and Select is Escape. Where the barracks
asks yes or no (awaken, replace, transfer, quit), Cross is yes and Circle is
no. Where the game asks
for a name, up and down turn the letter under the cursor (a capital with L1
or R1 held), right keeps it, left rubs one out, and Cross or Start ends the
name.

## Campaigns and saves

When the disc holds the Secret Missions' files, the console asks which
campaign to start before the game does: Wing Commander, The Secret Missions
or The Secret Missions 2, and for each of the two a pilot's transfer to it,
as the game's transfer program made. Up and down choose and Cross starts.
A disc made from the first game alone goes straight to it.

The game's saves, as it writes them in the barracks, go to the memory card
in slot 1 as one save of one block, and are read from it at the start. The
music stops for the moment a save is written or read: the card's routines
and the sound driver's clock share an interrupt, and the card's fail while
the clock works.

## The split screen

The game flies one ship from one cockpit. Here the world is simulated once,
as the first player's game, and the second player flies the wingman's ship:
around their controls and their view each frame, the two ships change places
among the game's objects and each player's own state (controls, view,
cockpit, dashboard) is put where the game keeps it, so the game's own code
flies and draws for both. `ps1/split_state.txt` lists which of the game's
variables are which; `tools/split_table.py` turns it into addresses at the
link.

- The second player has every flight control but those that stop the flight
  for both: communications, autopilot, the map, pause, leaving and ejecting.
- When the wingman's ship is lost, the display returns to the first player's
  alone. When the first player's is lost, the mission ends as it does alone.
- The two players' ships do each other no harm by bumping; their guns do.
- A mission the first player flies alone has no second player.
- Select + L2 + R2 cycles the layout: two 320x240 views side by side (each
  at its own shape), side by side at full height, stacked at full width, or
  stacked at their own shape.

## Testing with the bot

`make BOT=1 DEBUG=1` builds a test pilot into the program (`ps1/bot.c`): in
flight it presses each controller's buttons, so a mission flown by it goes
through the same bindings a person's does. It fights, takes the autopilot or
flies through a field itself, asks the Tiger's Claw to land and lands. The
console's TTY says how each flight ended. `ARGS="Origin l m0 s1"` on the
`make disc` line starts the disc in a mission: mission 0 of series 1.

The pilot is a test of the port, not a good pilot: it flies the first
mission to its landing every time, and has flown the second and the first
of the second series to theirs, but loses some flights to the Kilrathi.

The rooms and menus are tested with a script for the first controller, in
the same build: `SCRIPT=path/to/script.txt` puts the file on the disc, and
`ps1/script.c` plays it wherever the test pilot is not flying. Its words move
the pointer (`p 137 103`), press a button (`x`, `o`, `s`, `u`...), wait a
number of fields (`w 300`), print a marker to the console's output (`m
saved`) and print the campaign's pilot (`i`). The save, load and pilot
transfer flows of the three campaigns were checked this way.

## Layout

| Path | What it is |
| --- | --- |
| `games/wc1-re` | The game: neuromancer/wc1-re, a submodule |
| `ps1/weak.h`, `interpose.c` | The game's functions the port replaces or wraps, at link time |
| `ps1/platform.c` | Entry, clock, timers, the C runtime and Win32 names the game calls |
| `ps1/files.c`, `card.c` | The game's files, from the disc and the memory card |
| `ps1/video.c` | Frames as textures on the GPU; the split screen's layouts |
| `ps1/pad.c` | The controllers as the game's keyboard and mouse |
| `ps1/sound.c` | Music and sound effects on the console's sound chip |
| `ps1/split.c`, `split_state.txt` | Two players in one flight |
| `ps1/fixedmath.c`, `raster.c` | The game's fixed-point arithmetic and sprite scaling without floating point or 64-bit division |
| `ps1/stubs.c`, `ixstub.cpp` | What the SDL2 port offers that this one leaves out |
| `ps1/bot.c` | The test pilot |
| `ps1/script.c` | The test build's script for the first controller in the rooms and menus |
| `ps1/menu.c` | The choice of campaign before the game starts |
| `ps1/include/` | The C library headers the SDK lacks, and the few SDL names the game's headers spell |
| `tools/` | The disc builder, the sample bank's tool and the split screen's table generator |
| `tests/` | The checks that run on this machine: the arithmetic, and the sound driver on a model of the sound chip |

## Wing Commander II

`games/wc2-re` is the second game's source, [wc2-re](https://github.com/neuromancer/wc2-re),
on the same terms: a submodule, built as it is. `make GAME_NAME=wc2 objects`
compiles its units for the console. It does not link yet: the parts of the
port that know the game (the controls, the split screen with the second
player in the turret, the game's own calls into its SDL2 port, the scores)
are written for the first game only so far. `games/wc1.mk` and
`games/wc2.mk` say what is built of each.

## License

The port's own files are under the BSD 2-Clause License (`LICENSE`). wc1-re,
the submodule, is under the GNU General Public License, version 3, and so is
a program built from the two together. Wing Commander is a trademark of Electronic Arts; this project is
not affiliated with or endorsed by Electronic Arts or Origin Systems.
