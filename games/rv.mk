# RetroVega: what the Makefile builds of games/retrovega and of ps1/.
#
# The game is a DOS program; its own native build (host/game.sh there)
# compiles the same sources for a 32-bit machine with DOS's services
# answered in C. This is that build for the console: the engine's units as
# they are, the host build's stand-ins for the assembly, and the port's
# answers to DOS in ps1/rv.
GAME = games/retrovega
OUT = out/rv
# The game's files, made for the console by tools/rvdisc.py.
DISC_FOLDER = RVDATA
GAME_FILE = build.sh
CPPFLAGS_GAME = -Ips1/rv -DPS1_CARD_NAME='"RV"' -DPS1_SAVED_FILES='"BUNK"' -DPS1_SAVED_FILES_TOO='"RVSETUP"' \
	-DPS1_CARD_MAXIMUM_BLOCKS=1 -DPS1_READ_STREAM=16 \
	-DPS1_CARD_TITLE='"RETROVEGA"'
# Watcom's plain char has no sign, and the game counts on it.
CHAR_FLAG = -funsigned-char
# The engine's units see DOS's words through the host build's header.
GAME_FLAGS = -std=gnu99 -DRV_HOST=1 -DRV_HOST_GAME=1 -DRV_SHARP_SHIPS=0 \
	-include $(GAME)/host/rvhost.h -I$(GAME)/host/dos -I$(GAME)/host

# The engine (build.sh's ENGINE list there), and the C twins of its
# assembly.
GAME_UNITS = mem freeze util rvio xms gx video dat gfx input room lipsync \
	music score campaign lightfield ships lasers bolts balls rocks \
	missiles sky planet bake pview collide flames comms panel vdu cockpit \
	world shots hud explode fx damage logic simulator flight game main \
	twins
GAME_CXX_SRCS =
GAME_PORT_UNITS =
# Of the host build: the fixed block, the assembly's twins, the Watcom
# formats. (Its flight loop is split.c's here.)
GAME_HOST_UNITS = fixed asm_twins fmt
# What the game's tools write: the hook sites' default bodies.
GENERATED_UNITS = thunks stubs
PORT_UNITS = runtime except files card rv/platform rv/arena rv/hle rv/video rv/pad rv/interpose rv/stubs rv/split rv/sound rv/songs rv/fast rv/sparse rv/stars rv/bot
PORT_CXX_UNITS =
FAST_UNITS = runtime rv/platform rv/video rv/arena rv/sparse rv/stars
# The game's inner loops: its pictures' rows, the stars, the flight's
# step. Worth their size.
GAME_FAST_UNITS = twins gfx video xms dat lightfield logic world collide \
	panel shots
GAME_FAST_HOST_UNITS = asm_twins
# The port's units that see the game's own headers.
PORT_GAME_UNITS = rv/hle rv/interpose rv/split rv/fast rv/bot
LINK_WRAPS = strchr strrchr strncmp memcpy memset calloc xms_alloc xms_shrink \
	xms_free_level xms_get vid_row rv_blit_row rv_blit_row_rev rv_lines_draw \
	rv_pass_draw rv_balls_draw rv_rocks_xms rv_rocks_copy vsprintf $(if $(BOT),fread Ps1Read clock240)

WEAK_HEADER = ps1/rv/weak.h
WEAK_UNITS =
WRAPS = main:xms_init:RvStartMemory \
	flames:xms_alloc:RvRefuseBlock \
	cockpit:gfx_image:RvCockpitImage \
	cockpit:gfx_sprite:RvCockpitSprite \
	cockpit:panel_draw:RvPanelDraw \
	panel:gfx_sprite:RvCockpitSprite \
	ships:rv_host_fopen:RvShipOpen \
	ships:_dos_read:RvShipRead \
	ships:xms_put:RvShipPut \
	music:rv_host_fopen:RvSongOpen \
	main:music_init:RvMusicInit \
	flight:scene_draw:RvFlightPicture \
	flight:cockpit_draw:RvCockpitDraw \
	flight:cockpit_dirty:RvCockpitDirty \
	flight:ships_draw_as:RvShipDraw \
	flight:explode_draw_to:RvExplodeDrawTo \
	flight:explode_draw_rest:RvExplodeDrawRest \
	flight:rocks_draw_small:RvRocksDrawSmall \
	flight:rocks_draw_to:RvRocksDrawTo \
	flight:rocks_draw_rest:RvRocksDrawRest \
	flight:shots_draw_far:RvShotsDrawFar \
	flight:shots_draw_near:RvShotsDrawNear \
	flight:missiles_draw:RvMissilesDraw \
	flight:rv_stars_place:RvStarsPlace \
	room:vid_flip:RvFlip \
	room:gfx_image:RvRoomImage \
	room:gfx_image_dither:RvRoomImageDither \
	room:gfx_sprite:RvRoomSprite \
	room:gfx_sprite_dither:RvRoomSpriteDither \
	room:vid_dirty_band:RvRoomDirtyBand \
	room:vid_dirty:RvRoomDirty \
	game:gfx_image:RvGameImage \
	game:gfx_sprite:RvGameSprite \
	game:xms_alloc:RvGameAlloc \
	cockpit:vid_dirty:RvDirty \
	panel:vid_dirty:RvDirty \
	fx:vid_dirty:RvFxDirty \
	flight:fx_cockpit_draw:RvFxCockpitDraw \
	missiles:vid_run:RvRunWhole \
	flight:ships_stipple:RvStipple \
	flight:logic_frame:RvLogicFrame \
	flight:explode_frame:RvExplodeFrame \
	flight:fx_frame:RvFxFrame \
	flight:rocks_frame:RvRocksFrame \
	flight:planet_frame:RvPlanetFrame \
	flight:shots_place:RvShotsPlace \
	input:fgets:RvScriptLine \
	flight:comms_say:RvCommsSay \
	flight:comms_tick:RvCommsTick \
	flight:music_poll:RvMusicPoll \
	flight:camp_line:RvCampLine \
	game:flight_fly:RvFlightFly \
	dat:xms_get:RvDatGet \
	dat:Ps1Read:RvDatRead \
	dat:xms_put:RvDatPut \
	dat:memcpy:RvDatCopy \
	flight:ships_present:RvWindowShips \
	flight:ships_size_of:RvShipSize \
	flight:ships_drawn:RvShipDrawn \
	flight:ships_load_blocks:RvShipsLoadBlocks \
	score:music_cue_at:RvMusicCueAt \
	score:music_cue_body:RvMusicCueBody \
	score:music_sting:RvMusicSting \
	shots:balls_place:RvBallsPlace
INTERPOSE_OBJECT = $(OUT)/ps1/rv/interpose.o
GONE =
SPLIT_STATE = ps1/rv/split_state.txt
SPLIT_TOOL = tools/rvsplit.py
SPLIT_CAPACITY = 400
SPLIT_MAPS = 1

DISC_TOOLS =
DISC_EXTRAS =
DISC_SOUND =

# The generated sources, as the game's own builds make them.
$(OUT)/gen/thunks.c: $(GAME)/tools/rvabi.py $(GAME)/abi/rvabi.def
	@mkdir -p $(OUT)/gen/stubs
	python3 $(GAME)/tools/rvabi.py --host-thunks > $@
$(OUT)/gen/stubs.c: $(GAME)/tools/rvabi.py $(GAME)/abi/rvabi.def
	@mkdir -p $(OUT)/gen/stubs
	rm -f $(OUT)/gen/stubs/*.c
	python3 $(GAME)/tools/rvabi.py --stubs $(OUT)/gen/stubs
	cat $(OUT)/gen/stubs/*.c | sed -E 's/^([a-z0-9_]+ __far __cdecl [A-Za-z0-9_]+_impl\()/__attribute__((weak)) \1/' > $@
# The formats' unit is the one that reaches the C library's own printf:
# it is built without the header that renames those calls to it.
$(OUT)/game/host/fmt.o: GAME_FLAGS =

# The split screen's lists of the game's fixed block, from its header.
$(OUT)/gen/rvslots.h: $(GAME)/src/rvhooks.h tools/rvslots.py
	@mkdir -p $(OUT)/gen
	python3 tools/rvslots.py --header $< --slots $@ \
		--player $(OUT)/gen/rvplayer.h
$(OUT)/ps1/rv/split.o: $(OUT)/gen/rvslots.h

# The disc's files, from the game's own build: `make GAME_NAME=rv data`,
# then `make GAME_NAME=rv disc DATA=out/rv/data`.
.PHONY: data
data:
	@test -f $(GAME)/build/dos/RV.DAT || \
		(echo "Error: no $(GAME)/build/dos/RV.DAT; run $(GAME)/build.sh first." >&2 && exit 1)
	python3 tools/rvdisc.py --game $(GAME) --output $(OUT)/data
