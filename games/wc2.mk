# Wing Commander II: what the Makefile builds of games/wc2-re and of ps1/.
#
# The port's own units for this game are in ps1/wc2.
GAME = games/wc2-re
OUT = out/wc2
# The port's units that say "wc1.h" for the game's headers find this
# game's there.
# The card keeps the saved games of the three campaigns, 15 KB each.
CPPFLAGS_GAME = -Ips1/wc2 -I$(GAME)/src/ix -DPS1_CARD_NAME='"WC2"' \
	-DPS1_SAVED_FILES='"SAVEGAME."' -DPS1_CARD_MAXIMUM_BLOCKS=7

# The original game's units, as its SDL2 port builds them.
GAME_UNITS = auto brains campaign campglob carrier clock cockpt comm \
	config damage datafile death destroy disk eject eventmgr fade fields fl \
	fleetvw fltsetup fstrcat gameflow geom getmode globals gr grdriver hexnum \
	hotspot hugemove iffindex iffload input intro joycal joypres joystick \
	jump kbmouse loadmisn logic main memapi memfree message midscene mission \
	mono mousepos music nav nearheap optmenu orders packet palalloc palette \
	palfade pan parsenum personnel pktsize pload replay resread screen select \
	ship shpext smart spc speech starfld startup strwidth suffix taperec \
	target text textfmt timer titlemnu turret usedcols version viewrect \
	vpalloc vpfree waitkey winmain wipe
# Reads at odd addresses, and pointers into packed vectors, fixed
# upstream in neuromancer/wc2-re pull request 91: until the submodule
# has it, these units are built with it.
PATCHES = patches/wc2-re/unaligned-reads.patch \
	patches/wc2-re/packed-vectors.patch
PATCHED_UNITS = gr target eventmgr fields spc
# Its C++ units; sound.c is one under a C name.
GAME_CXX_SRCS = src/console.cpp src/debug.cpp src/dib.cpp src/stream.cpp \
	src/sound.c
# The SDL2 port's files that need no SDL.
GAME_PORT_UNITS = game/resources game/data_patches game/campaign \
	game/fixes game/saves game/difficulty game/cutscene game/towns_text \
	game/fmtowns game/pilot_import graphics/raster graphics/space_positions \
	input/flight_input
# The SDL2 port keeps personnel.c's own body under another name and
# links the one in game/saves.c.
RENAMES = personnel:HasSavedPilotCampaign:SdlRetailHasSavedPilotCampaign
# The port's units that serve both games, and this game's own.
PORT_UNITS = platform runtime except files card video pad fixedmath raster menu \
	wc2/boot wc2/interpose wc2/stubs wc2/nosound wc2/split bot script
PORT_CXX_UNITS = ixstub
FAST_UNITS = fixedmath raster platform runtime

# What wc2/interpose.c replaces and wraps (see the Makefile).
WEAK_HEADER = ps1/wc2/weak.h
WEAK_UNITS = eventmgr winmain gr port/graphics/raster dib.cpp.cxx
WRAPS = startup:InitializeSoundBlaster:Ps1InitializeSoundBlaster \
	gameflow:LoadNamedPacket:Ps1LoadNamedPacket \
	mission:calloc:Ps1AllocateReleased \
	mission:FreePacketAndClear:Ps1FreeMissionPacket \
	fltsetup:FreePacketAndClear:Ps1FreeMissionPacket \
	death:FreePacketAndClear:Ps1FreeMissionPacket \
	mission:FetchDiskPacketRetrying:Ps1FetchMissionPacket \
	campglob:calloc:Ps1AllocateReleased
INTERPOSE_OBJECT = $(OUT)/ps1/wc2/interpose.o
GONE = g_13_abShapeRLEScratch
# The game's state that the split screen divides between its players.
SPLIT_STATE = ps1/wc2/split_state.txt

DISC_TOOLS =
DISC_EXTRAS =
DISC_SOUND =
