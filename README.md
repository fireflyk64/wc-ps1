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
- One player has a 320x240 display, with the game's 200 lines shown one for
  one between black bars. With a second controller plugged in when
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

`-k` in `ARGS` keeps the pilot's ship from being destroyed, to see more of a
mission. The test build also prints what a finished game must not do: a
pointer freed that is no block of the game's (`WC1 FREE`) and a write to the
kernel's tables (`WC1 KERNEL`). `WC1 ODD` counts the words read at odd
addresses, which the processor refuses and `ps1/except.c` does by bytes.
DuckStation does not refuse them unless its settings say
`RecompilerMemoryExceptions = true` and `FastmemMode = Disabled`, under `[CPU]`.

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
| `ps1/runtime.c` | The C runtime the SDK lacks or has wrong, for every game |
| `ps1/weak.h`, `interpose.c` | The game's functions the port replaces or wraps, at link time |
| `ps1/platform.c` | Entry, clock, timers, the C runtime and Win32 names the game calls |
| `ps1/except.c` | Words at odd addresses, and a screen that says where a fault was |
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
on the same terms: a submodule, built as it is. `make GAME_NAME=wc2 disc
DATA=path/to/WC2` builds it for one player: the scenes, the rooms and the
flight. It has no sound and no split screen yet. In its flight tests use
`ARGS="wc2 Origin e v1 t0"`: mission 0 of series 1, or `so1` and `so2` for the
Special Operations. `games/wc1.mk` and
`games/wc2.mk` say what is built of each.

## RetroVega

`games/retrovega` is [RetroVega](https://github.com/fireflyk64/retrovega), a
new DOS space-combat game set in Vega Strike's universe, as a third
submodule built as it is. It makes a disc of its own:

```sh
git submodule update --init games/retrovega
(cd games/retrovega && ./build.sh)      # the game's own data: its README
make GAME_NAME=rv PSN00BSDK=...
make GAME_NAME=rv data                  # out/rv/data: the console's files
make GAME_NAME=rv disc PSN00BSDK=... DATA=out/rv/data
```

What it does: the carrier's rooms and the talking heads at the game's own
640x400 on the console's 640x480 interlaced display, the flight with its
cockpits, asteroid fields and the debriefing, one player or two. With a
second controller in when a flight with a wingman starts, each player has
a cockpit, one above the other at half height, and the second flies the
wingman's ship: steering, roll, guns, throttle and afterburner.

What it does not do yet: music and sound effects, saving to the memory
card (untested), the planets' ground, the sky's nebulae, the engines'
flames and a wreck's debris; the second player has no missiles, target
brackets or communications.

How it fits. The game is a 16-bit DOS program that takes 32 MB of extended
memory or more; its own native build (`host/` there) compiles the same
sources for a 32-bit machine and answers DOS's calls in C, and `ps1/rv` is
that for the console:

| Path | What it is |
| --- | --- |
| `ps1/rv/hle.c` | What the game asks of DOS, the BIOS, the mouse and the PC's ports |
| `ps1/rv/arena.c` | The game's extended memory: 8 MB of it in pages, of which those read straight from a file are dropped when room is short and read from the disc again when wanted, so only what the game made itself has to fit in the console's memory |
| `ps1/rv/video.c` | The game moves bands of its picture to a VESA card; here they go to video memory as a texture and are drawn from there, so the picture is never in main memory |
| `ps1/rv/pad.c` | The controllers as the game's keys and mouse |
| `ps1/rv/split.c`, `split_state.txt` | Two players in one flight |
| `ps1/rv/interpose.c`, `stubs.c` | The game's calls the port wraps, and what the console leaves out |
| `tools/rvdisc.py` | The disc's files: the ships' views repacked (a fighter's 5 to 10 MB to some 200 KB: views every 30 degrees at half size, drawn turned and scaled as the game's block mode does), the asteroids' biggest sizes left out |
| `tools/rvsplit.py`, `rvslots.py` | The split screen's tables |

The game steps its world thirty times a second, a step a frame; the
console draws some twelve pictures a second alone and six for each of two
players, so steps whose time has passed go without a picture and the
world keeps its pace. The controls are the Wing Commander discs' (above),
with the direction pad as the pointer's arrow keys in the rooms and Cross
as the mouse's button.

`make GAME_NAME=rv BOT=1 DEBUG=1` prints the game's log on the console's
TTY, with each block of its memory, the frame time and a profile of each
flight. `ARGS="/fly 0 /flight 60"` starts in mission 0 and lands after a
minute; the game's own test scripts (`/script NAME.TXT`, its `tests/`)
run from the disc's `RVDATA` folder.

## License

The port's own files are under the BSD 2-Clause License (`LICENSE`). wc1-re,
the submodule, is under the GNU General Public License, version 3, and so is
a program built from the two together. RetroVega is BSD 2-Clause but for its
spaceship pictures, which derive from Vega Strike's and are under the GNU
General Public License, version 2 (its `LICENSE`). Wing Commander is a trademark of Electronic Arts; this project is
not affiliated with or endorsed by Electronic Arts or Origin Systems.
