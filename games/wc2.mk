# Wing Commander II: what the Makefile builds of games/wc2-re and of ps1/.
#
# So far its units compile for the console (make GAME_NAME=wc2 objects).
# The parts of the port that know the game are still to be written for
# this one: the controls, the game's own calls into its SDL2 port, the
# split screen with the turret, the sound driver's score format. Until
# then there is nothing to link.
GAME = games/wc2-re
OUT = out/wc2
# The port's units that say "wc1.h" for the game's headers find this
# game's there.
CPPFLAGS_GAME = -Ips1/wc2 -I$(GAME)/src/ix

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
# Its C++ units; sound.c is one under a C name. dib.cpp waits for the
# port's video names.
GAME_CXX_SRCS = src/console.cpp src/debug.cpp src/stream.cpp src/sound.c
# The SDL2 port's files that need no SDL.
GAME_PORT_UNITS = game/resources game/data_patches game/campaign \
	game/fixes game/saves game/difficulty game/cutscene graphics/raster \
	input/flight_input
# The port's units that do not know which game they serve.
PORT_UNITS = files card video fixedmath
PORT_CXX_UNITS =
FAST_UNITS = fixedmath
