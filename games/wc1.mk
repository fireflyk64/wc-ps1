# Wing Commander: what the Makefile builds of games/wc1-re and of ps1/.
GAME = games/wc1-re
OUT = out/wc1

# The original game's units, as its SDL2 port builds them.
GAME_UNITS = fl cutscene mission auto barracks brains winsys eject cmpgn \
	cockpt comm damage view dib disk ending eventmgr fade geom gr globals \
	init input joycal launch install joystick killbrd logic main targ \
	select timer mathfp mathutil mono music nav nearheap objdata gameflow \
	title pload screen screens ship smart data spc strdos trainsim game \
	version video winmain
# Its three C++ units; sound.c is one under a C name.
GAME_CXX_SRCS = src/debug.cpp src/pilot.cpp src/sound.c
# The SDL2 port's files that need no SDL.
GAME_PORT_UNITS = game/resources game/campaign game/data_patches \
	game/hazards graphics/text_writer
PORT_UNITS = platform files card video pad bot fixedmath raster \
	sound split stubs interpose menu script
# The port's own inner loops are worth their size.
FAST_UNITS = raster split fixedmath platform
PORT_CXX_UNITS = ixstub
