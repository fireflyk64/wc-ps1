# Wing Commander: what the Makefile builds of games/wc1-re and of ps1/.
GAME = games/wc1-re
OUT = out/wc1

# The original game's units, as its SDL2 port builds them.
# Pointers into packed vectors, fixed upstream in a pull request to
# neuromancer/wc1-re: until the submodule has it, these units are built
# with it.
PATCHES = patches/wc1-re/packed-vectors.patch
PATCHED_UNITS = eventmgr winmain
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
PORT_UNITS = platform runtime except boot files card video pad bot fixedmath raster \
	sound split stubs interpose menu script
# The port's own inner loops are worth their size.
FAST_UNITS = raster split fixedmath platform runtime
PORT_CXX_UNITS = ixstub

# What interpose.c replaces and wraps (see the Makefile).
WEAK_HEADER = ps1/weak.h
WEAK_UNITS = mathfp winmain gr screens
WRAPS = spc:rotate_object_to_goal:Ps1RotateObjectToGoal \
	trainsim:WaitForStreamInputKey:Ps1WaitForTextKey \
	barracks:WaitForStreamInputKey:Ps1WaitForAnswerKey
INTERPOSE_OBJECT = $(OUT)/ps1/interpose.o
GONE = abShapeRLEBuffer
# The game's state that the split screen divides between its players.
SPLIT_STATE = ps1/split_state.txt

# The disc's sample bank, from the player's AdLib timbres and scores.
DISC_TOOLS = $(SOUNDBANK)
DISC_EXTRAS = $(OUT)/SOUND.BNK
DISC_SOUND = $(SOUNDBANK) --timbres "$(DATA)/GAMEDAT/WINGLDR.TIM" \
	--music "$(DATA)/GAMEDAT/MUSIC.MID" --output $(OUT)/SOUND.BNK \
	--budget $$(( $(SPU_ROOM) - $$(wc -c < "$(DATA)/GAMEDAT/MUSIC.MID") ))
