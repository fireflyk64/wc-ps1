# Wing Commander for the PlayStation, built from the wc1-re source
# reconstruction (games/wc1-re, a submodule) and the port in ps1/.
#
#   make                the program, out/wc1/wc1.exe
#   make disc           a disc image, out/wc1/wc1.bin and wc1.cue, with the
#                       DOS release's game data (DATA) on it
#   make check          the tests that run on this machine
#   make check-sound    the port's sound driver against the game's own, on
#                       this machine, with the scores and effects in DATA
#
#   PSN00BSDK   a PSn00bSDK installation (its bin/ has the MIPS compiler)
#   DATA        the DOS game's folder, with GAMEDAT in it
#   ARGS        the game's command line, for the disc's ARGS.TXT
#   DEBUG=1     the game's developer messages on the console's TTY
#   BOT=1       a test pilot at each controller in flight (ps1/bot.c)
#   SCRIPT=file a script for the first controller in the rooms and menus,
#               with BOT=1 (ps1/script.c)

PSN00BSDK ?= /usr/local
DATA ?= data/dos
ARGS ?=
GAME = games/wc1-re
OUT = out/wc1
PREFIX = $(PSN00BSDK)/bin/mipsel-none-elf-
CC = $(PREFIX)gcc
CXX = $(PREFIX)g++
LIB_DIR = $(PSN00BSDK)/lib/libpsn00b

CPPFLAGS = -DPS1_PORT=1 -DSDL_PORT=1 -DNDEBUG=1 -DPSN00BSDK=1 \
	-Ips1/include -I$(PSN00BSDK)/include/libpsn00b -I. -I$(OUT)/gen \
	-I$(GAME)/include -I$(GAME)/src/port -I$(GAME)/src
ifeq ($(DEBUG),1)
CPPFLAGS += -DSDL_PORT_LEGACY_DEBUG_OUTPUT
endif
ifeq ($(BOT),1)
CPPFLAGS += -DPS1_BOT
endif
MACHINE_FLAGS = -msoft-float -march=r3000 -mtune=r3000 -mabi=32 \
	-mno-mt -mno-llsc -G0 -fno-pic -mno-abicalls
COMMON_FLAGS = $(MACHINE_FLAGS) -g -Wa,--strip-local-absolute \
	-ffreestanding -fno-builtin -nostdlib -fdata-sections \
	-ffunction-sections -fsigned-char -fno-strict-overflow \
	-fno-strict-aliasing -fwrapv
OPTIMIZE ?= -Os
C_FLAGS = $(COMMON_FLAGS) $(OPTIMIZE) -std=gnu11 -w
CXX_FLAGS = $(COMMON_FLAGS) $(OPTIMIZE) -std=gnu++11 -w \
	-fno-exceptions -fno-rtti -fno-threadsafe-statics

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

OBJS = \
	$(patsubst %,$(OUT)/game/%.o,$(GAME_UNITS)) \
	$(patsubst src/%,$(OUT)/game/%.cxx.o,$(GAME_CXX_SRCS)) \
	$(patsubst %,$(OUT)/game/port/%.o,$(GAME_PORT_UNITS)) \
	$(patsubst %,$(OUT)/ps1/%.o,$(PORT_UNITS)) \
	$(OUT)/ps1/ixstub.cxx.o
LIBS = $(addprefix $(LIB_DIR)/release/lib,$(addsuffix _exe_nogprel.a,\
	psxgpu psxcd psxspu psxetc psxapi c))
# The game's sound tables, read out of its source for the port's driver
# and the sample bank tool.
SOUND_TABLES = $(OUT)/gen/originfx_tables.h
YMFM = $(GAME)/third_party/ymfm
SOUNDBANK = out/tools/soundbank
# The sound chip's half megabyte, less its capture buffers, the packed
# scores and a little air.
SPU_ROOM = 518144
# The options the objects were built with: DEBUG and BOT change them.
OPTIONS = $(OUT)/.options

.PHONY: all disc check check-sound check-sdk clean
all: $(OUT)/wc1.exe

check-sdk:
	@test -x "$(CC)" || \
		(echo "Error: no PSn00bSDK at $(PSN00BSDK); set PSN00BSDK." >&2 && exit 1)
	@test -f $(GAME)/Makefile || \
		(echo "Error: $(GAME) is empty; run 'git submodule update --init'." >&2 && exit 1)

$(SOUND_TABLES): $(GAME)/src/port/audio/originfx.cpp tools/originfx_tables.py | check-sdk
	@mkdir -p $(dir $@)
	python3 tools/originfx_tables.py --source $< --output $@

$(OUT)/ps1/sound.o: $(SOUND_TABLES)

# The sample bank's tool runs on this machine, with the AdLib emulator
# that the game's source tree carries.
$(SOUNDBANK): tools/soundbank.cpp $(SOUND_TABLES)
	@mkdir -p $(dir $@)
	c++ -O2 -std=c++14 -I$(OUT)/gen -I$(YMFM) tools/soundbank.cpp \
		$(YMFM)/ymfm_opl.cpp $(YMFM)/ymfm_adpcm.cpp $(YMFM)/ymfm_pcm.cpp \
		-o $@

.PHONY: FORCE
$(OPTIONS): FORCE
	@mkdir -p $(OUT)
	@echo '$(CPPFLAGS)' | cmp -s - $@ || echo '$(CPPFLAGS)' > $@

$(patsubst %,$(OUT)/ps1/%.o,$(FAST_UNITS)): OPTIMIZE = -O2

# The game's source is built as it is. Where the port needs something
# else, the linker gives it (interpose.c): the functions it replaces are
# made weak in the units that define them, and a call it wraps is renamed
# in the one unit that makes it.
WEAK_UNITS = mathfp winmain gr screens
$(patsubst %,$(OUT)/game/%.o,$(WEAK_UNITS)): CPPFLAGS += -include ps1/weak.h
$(patsubst %,$(OUT)/game/%.o,$(WEAK_UNITS)): ps1/weak.h
$(OUT)/game/spc.o: CPPFLAGS += -Drotate_object_to_goal=Ps1RotateObjectToGoal
$(OUT)/game/trainsim.o: CPPFLAGS += -DWaitForStreamInputKey=Ps1WaitForTextKey
$(OUT)/game/barracks.o: CPPFLAGS += -DWaitForStreamInputKey=Ps1WaitForAnswerKey
# Checked on the linked program, since a replacement that no longer
# applies is no error to the compiler.
INTERPOSE_CHECK = python3 tools/interpose_check.py --nm $(PREFIX)nm \
	--objects $(OUT) --weak ps1/weak.h \
	--wrap spc=Ps1RotateObjectToGoal --wrap trainsim=Ps1WaitForTextKey \
	--wrap barracks=Ps1WaitForAnswerKey \
	--gone abShapeRLEBuffer

$(OUT)/game/%.o: $(GAME)/src/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) -MMD -MP -c $< -o $@

$(OUT)/game/%.cxx.o: $(GAME)/src/% $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXX_FLAGS) -x c++ -MMD -MP -c $< -o $@

$(OUT)/ps1/%.o: ps1/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) -MMD -MP -c $< -o $@

$(OUT)/ps1/%.cxx.o: ps1/%.cpp $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXX_FLAGS) -MMD -MP -c $< -o $@

LINK = $(CC) -T$(LIB_DIR)/ldscripts/exe.ld -nostdlib -static -G0 \
	-Wl,-gc-sections -Wl,--wrap=strchr -Wl,--wrap=strrchr \
	-Wl,--wrap=memcpy -Wl,--wrap=memset
LINK_LIBS = -Wl,--start-group $(LIBS) -lgcc -Wl,--end-group
SPLIT_TABLE = python3 tools/split_table.py --capacity 320 \
	--state ps1/split_state.txt
SPLIT_COMPILE = $(CC) $(CPPFLAGS) $(C_FLAGS) -c

# The split screen's table of the game's state holds addresses of the
# linked program. A first link, with the table empty, finds them; the
# table is the same size filled, so the second link moves nothing, which
# the last step checks.
$(OUT)/wc1.elf: $(OBJS) ps1/split_state.txt tools/split_table.py \
		tools/interpose_check.py
	@mkdir -p $(OUT)/split
	$(SPLIT_TABLE) --output $(OUT)/split/empty.c
	$(SPLIT_COMPILE) $(OUT)/split/empty.c -o $(OUT)/split/empty.o
	$(LINK) $(OBJS) $(OUT)/split/empty.o $(LINK_LIBS) -o $(OUT)/split/first.elf
	$(SPLIT_TABLE) --nm $(PREFIX)nm --elf $(OUT)/split/first.elf \
		--output $(OUT)/split/table.c $(OBJS)
	$(SPLIT_COMPILE) $(OUT)/split/table.c -o $(OUT)/split/table.o
	$(LINK) -Wl,-Map=$(OUT)/wc1.map $(OBJS) $(OUT)/split/table.o \
		$(LINK_LIBS) -o $@
	$(SPLIT_TABLE) --nm $(PREFIX)nm --elf $@ \
		--output $(OUT)/split/check.c $(OBJS)
	@$(INTERPOSE_CHECK) --elf $@ || (mv $@ $(OUT)/split/failed.elf && exit 1)
	@cmp -s $(OUT)/split/table.c $(OUT)/split/check.c || \
		(echo "Error: the split screen's table moved the program." >&2 && rm -f $@ && exit 1)

$(OUT)/wc1.exe: $(OUT)/wc1.elf
	$(PSN00BSDK)/bin/elf2x -q $< $@

# The disc: the program, and the player's own game data, which is never
# in this repository.
disc: $(OUT)/wc1.exe $(SOUNDBANK)
	@test -d "$(DATA)/GAMEDAT" || \
		(echo "Error: no GAMEDAT in $(DATA); set DATA to the DOS game's folder." >&2 && exit 1)
	$(SOUNDBANK) --timbres "$(DATA)/GAMEDAT/WINGLDR.TIM" \
		--music "$(DATA)/GAMEDAT/MUSIC.MID" --output $(OUT)/SOUND.BNK \
		--budget $$(( $(SPU_ROOM) - $$(wc -c < "$(DATA)/GAMEDAT/MUSIC.MID") ))
	python3 tools/disc.py --mkpsxiso "$(PSN00BSDK)/bin/mkpsxiso" \
		--program $(OUT)/wc1.exe --system tools/system.cnf \
		--data "$(DATA)" --arguments "$(ARGS)" --extra $(OUT)/SOUND.BNK $(if $(SCRIPT),--extra $(SCRIPT)) \
		--output $(OUT)

# The port's sound driver, on a model of the console's sound chip, beside
# the game's own driver on an emulated AdLib: every score and every sound
# effect has to come out with the same notes.
SOUND_TEST = out/tests/sound_test
SOUND_TEST_RUN = $(SOUND_TEST) --data "$(DATA)/GAMEDAT" --bank $(OUT)/SOUND.BNK
$(SOUND_TEST): tests/sound_test.cpp ps1/sound.c $(SOUND_TABLES) \
		$(wildcard tests/sound_host/*.h)
	@mkdir -p out/tests
	cc -O2 -c -Itests/sound_host -I$(OUT)/gen -Ips1 ps1/sound.c \
		-o out/tests/sound.o
	c++ -O2 -std=c++14 -Itests/sound_host -I$(GAME)/src/port -I$(YMFM) \
		tests/sound_test.cpp out/tests/sound.o \
		$(GAME)/src/port/audio/originfx.cpp $(YMFM)/ymfm_opl.cpp \
		$(YMFM)/ymfm_adpcm.cpp $(YMFM)/ymfm_pcm.cpp -o $@

check-sound: $(SOUND_TEST) $(SOUNDBANK)
	@test -d "$(DATA)/GAMEDAT" || \
		(echo "Error: no GAMEDAT in $(DATA); set DATA to the DOS game's folder." >&2 && exit 1)
	$(SOUNDBANK) --timbres "$(DATA)/GAMEDAT/WINGLDR.TIM" \
		--music "$(DATA)/GAMEDAT/MUSIC.MID" --output $(OUT)/SOUND.BNK \
		--budget $$(( $(SPU_ROOM) - $$(wc -c < "$(DATA)/GAMEDAT/MUSIC.MID") )) \
		> /dev/null
	@failed=0; \
	for song in $$(seq 0 40); do \
		$(SOUND_TEST_RUN) --song $$song --seconds 15 --least 0.85 || failed=1; \
	done; \
	for effect in $$(seq 1 36); do \
		$(SOUND_TEST_RUN) --effect $$effect --seconds 3 --least 0.7 || failed=1; \
	done; \
	test $$failed = 0 && echo "The scores and the effects match."

# The integer fixed-point arithmetic against the game's floating point.
check:
	@mkdir -p out
	cc -O1 -I. tests/fixedmath_test.c ps1/fixedmath.c -lm -o out/fixedmath_test
	out/fixedmath_test

clean:
	rm -rf out

-include $(OBJS:.o=.d)
