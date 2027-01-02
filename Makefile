# Wing Commander for the PlayStation, built from the wc1-re source
# reconstruction (games/wc1-re, a submodule) and the port in ps1/.
#
#   make                the program, out/wc1/wc1.exe
#   make disc           a disc image, out/wc1/wc1.bin and wc1.cue, with the
#                       DOS release's game data (DATA) on it
#   make objects        the units compiled and not linked
#   make check          the tests that run on this machine
#   make check-sound    the port's sound driver against the game's own, on
#                       this machine, with the scores and effects in DATA
#
#   GAME_NAME   wc1 (the default), wc2 or rv (RetroVega: games/rv.mk)
#   PSN00BSDK   a PSn00bSDK installation (its bin/ has the MIPS compiler)
#   DATA        the DOS game's folder, with GAMEDAT in it
#   ARGS        the game's command line, for the disc's ARGS.TXT
#   DEBUG=1     the game's developer messages on the console's TTY
#   BOT=1       a test pilot at each controller in flight (ps1/bot.c)
#   SCRIPT=file a script for the first controller in the rooms and menus,
#               with BOT=1 (ps1/script.c)

comma := ,
PSN00BSDK ?= /usr/local
DATA ?= data/dos
ARGS ?=
# The game: wc1, or wc2 (games/wc2.mk says how far that one is).
GAME_NAME ?= wc1
.DEFAULT_GOAL := all
include games/$(GAME_NAME).mk
PREFIX = $(PSN00BSDK)/bin/mipsel-none-elf-
CC = $(PREFIX)gcc
CXX = $(PREFIX)g++
LIB_DIR = $(PSN00BSDK)/lib/libpsn00b

CPPFLAGS = -DPS1_PORT=1 -DSDL_PORT=1 -DNDEBUG=1 -DPSN00BSDK=1 \
	-Ips1/include -I$(PSN00BSDK)/include/libpsn00b -I. -I$(OUT)/gen \
	$(CPPFLAGS_GAME) -I$(GAME)/include -I$(GAME)/src/port -I$(GAME)/src
ifeq ($(DEBUG),1)
CPPFLAGS += -DSDL_PORT_LEGACY_DEBUG_OUTPUT
endif
# TRACE=1: each read of the disc and the time it took, on the TTY.
ifeq ($(TRACE),1)
CPPFLAGS += -DPS1_DISC_TRACE
endif
ifeq ($(BOT),1)
CPPFLAGS += -DPS1_BOT
endif
MACHINE_FLAGS = -msoft-float -march=r3000 -mtune=r3000 -mabi=32 \
	-mno-mt -mno-llsc -G0 -fno-pic -mno-abicalls
COMMON_FLAGS = $(MACHINE_FLAGS) -g -Wa,--strip-local-absolute \
	-ffreestanding -fno-builtin -nostdlib -fdata-sections \
	-ffunction-sections $(CHAR_FLAG) -fno-strict-overflow \
	-fno-strict-aliasing -fwrapv
OPTIMIZE ?= -Os
# The folder of DATA that holds the game's files.
DISC_FOLDER ?= GAMEDAT
# A file the game's source has, to tell a submodule that is not there.
GAME_FILE ?= Makefile
# The games' own units may need more than the port's (GAME_FLAGS), and a
# game says whether its plain char has a sign.
CHAR_FLAG ?= -fsigned-char
GAME_FLAGS ?=
C_FLAGS = $(COMMON_FLAGS) $(OPTIMIZE) -std=gnu11 -w
CXX_FLAGS = $(COMMON_FLAGS) $(OPTIMIZE) -std=gnu++11 -w \
	-fno-exceptions -fno-rtti -fno-threadsafe-statics

OBJS = \
	$(patsubst %,$(OUT)/game/%.o,$(GAME_UNITS)) \
	$(patsubst src/%,$(OUT)/game/%.cxx.o,$(GAME_CXX_SRCS)) \
	$(patsubst %,$(OUT)/game/port/%.o,$(GAME_PORT_UNITS)) \
	$(patsubst %,$(OUT)/game/host/%.o,$(GAME_HOST_UNITS)) \
	$(patsubst %,$(OUT)/gen/%.o,$(GENERATED_UNITS)) \
	$(patsubst %,$(OUT)/ps1/%.o,$(PORT_UNITS)) \
	$(patsubst %,$(OUT)/ps1/%.cxx.o,$(PORT_CXX_UNITS))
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
# The options the objects were built with: DEBUG and BOT change them,
# and so do the game's lists of wrapped and renamed calls.
OPTIONS = $(OUT)/.options

.PHONY: all objects disc check check-sound check-sdk clean
all: $(OUT)/$(GAME_NAME).exe
# The units compiled and not linked.
objects: $(OBJS)

check-sdk:
	@test -x "$(CC)" || \
		(echo "Error: no PSn00bSDK at $(PSN00BSDK); set PSN00BSDK." >&2 && exit 1)
	@test -f $(GAME)/$(GAME_FILE) || \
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
	@echo '$(subst ',,$(CPPFLAGS) $(WRAPS) $(RENAMES))' | cmp -s - $@ || \
		echo '$(subst ',,$(CPPFLAGS) $(WRAPS) $(RENAMES))' > $@

$(patsubst %,$(OUT)/ps1/%.o,$(FAST_UNITS)): OPTIMIZE = -O2
# The same for units of the game itself (GAME_FAST_UNITS, of its src;
# GAME_FAST_HOST_UNITS, of its host folder).
$(patsubst %,$(OUT)/game/%.o,$(GAME_FAST_UNITS)): OPTIMIZE = -O2
$(patsubst %,$(OUT)/game/host/%.o,$(GAME_FAST_HOST_UNITS)): OPTIMIZE = -O2
$(patsubst %,$(OUT)/ps1/%.o,$(PORT_GAME_UNITS)): C_FLAGS += $(GAME_FLAGS)

# The game's source is built as it is. Where the port needs something
# else, the linker gives it (interpose.c): the functions it replaces are
# made weak in the units that define them (WEAK_UNITS, with WEAK_HEADER
# before them), and a call it wraps is renamed in the one unit that makes
# it (WRAPS, each unit:function:wrapper). The game's .mk file lists them,
# and the renames the game's own SDL2 build makes (RENAMES, the same way).
$(patsubst %,$(OUT)/game/%.o,$(WEAK_UNITS)): CPPFLAGS += -include $(WEAK_HEADER)
$(patsubst %,$(OUT)/game/%.o,$(WEAK_UNITS)): $(WEAK_HEADER)
define WRAP_RULE
$(OUT)/game/$(word 1,$(1)).o: CPPFLAGS += -D$(word 2,$(1))=$(word 3,$(1))
endef
$(foreach wrap,$(WRAPS) $(RENAMES),$(eval $(call WRAP_RULE,$(subst :, ,$(wrap)))))
# Checked on the linked program, since a replacement that no longer
# applies is no error to the compiler.
INTERPOSE_CHECK = python3 tools/interpose_check.py --nm $(PREFIX)nm \
	--objects $(OUT) --weak $(WEAK_HEADER) --interpose $(INTERPOSE_OBJECT) \
	$(foreach wrap,$(WRAPS),--wrap $(word 1,$(subst :, ,$(wrap)))=$(word 3,$(subst :, ,$(wrap)))) \
	$(addprefix --gone ,$(GONE))

# A game's units that wait on a fix upstream (PATCHED_UNITS, with the
# fix in PATCHES): built from a copy with the patches applied, the
# submodule itself untouched. When the fix is in the game's own source
# the patch no longer applies, the build stops and says so: drop it from
# the game's .mk then.
$(OUT)/patched/stamp: $(PATCHES) $(patsubst %,$(GAME)/src/%.c,$(PATCHED_UNITS))
	@rm -rf $(OUT)/patched && mkdir -p $(OUT)/patched/src
	@cp $(patsubst %,$(GAME)/src/%.c,$(PATCHED_UNITS)) $(OUT)/patched/src/
	@for patch in $(PATCHES); do \
		patch -s -N -d $(OUT)/patched -p1 < $$patch || \
		{ echo "Error: $$patch does not apply to $(GAME): is the fix upstream now?" >&2; exit 1; }; \
	done
	@touch $@

$(patsubst %,$(OUT)/patched/src/%.c,$(PATCHED_UNITS)): $(OUT)/patched/stamp ;

$(patsubst %,$(OUT)/game/%.o,$(PATCHED_UNITS)): $(OUT)/game/%.o: $(OUT)/patched/src/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) $(GAME_FLAGS) -I$(GAME)/src -MMD -MP -c $< -o $@

$(OUT)/game/%.o: $(GAME)/src/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) $(GAME_FLAGS) -MMD -MP -c $< -o $@

# `make GAME_NAME=... check-packed`: the game's units compiled for the
# one warning that says a pointer is made into a packed structure (its
# word may then be at an odd address, which stops the console's CPU and
# is read wrong by an emulator that does not stop). None is allowed.
.PHONY: check-packed
check-packed: $(if $(PATCHED_UNITS),$(OUT)/patched/stamp) | check-sdk
	@found=0; for unit in $(GAME_UNITS); do \
		source=$(GAME)/src/$$unit.c; \
		case " $(PATCHED_UNITS) " in *" $$unit "*) source=$(OUT)/patched/src/$$unit.c;; esac; \
		$(CC) $(CPPFLAGS) $(filter-out -w,$(C_FLAGS)) $(GAME_FLAGS) -I$(GAME)/src \
			-Waddress-of-packed-member -fsyntax-only $$source 2>&1 | \
			grep -A3 'Waddress-of-packed-member' && found=1; \
	done; \
	if [ $$found = 1 ]; then echo "Error: pointers into packed structures (above)" >&2; exit 1; fi; \
	echo "check-packed: no pointer is made into a packed structure"

# A game's units beside its source (RetroVega's host/), and those its
# tools write (GENERATED_UNITS, in $(OUT)/gen).
$(OUT)/game/host/%.o: $(GAME)/host/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) $(GAME_FLAGS) -MMD -MP -c $< -o $@

$(OUT)/gen/%.o: $(OUT)/gen/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) $(GAME_FLAGS) -MMD -MP -c $< -o $@

$(OUT)/game/%.cxx.o: $(GAME)/src/% $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXX_FLAGS) -x c++ -MMD -MP -c $< -o $@

$(OUT)/ps1/%.o: ps1/%.c $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(C_FLAGS) -MMD -MP -c $< -o $@

$(OUT)/ps1/%.cxx.o: ps1/%.cpp $(OPTIONS) | check-sdk
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXX_FLAGS) -MMD -MP -c $< -o $@

# The SDK's functions the port has its own of (platform.c).
LINK_WRAPS ?= strchr strrchr strncmp memcpy memset calloc malloc
LINK = $(CC) -T$(LIB_DIR)/ldscripts/exe.ld -nostdlib -static -G0 \
	-Wl,-gc-sections $(addprefix -Wl$(comma)--wrap=,$(LINK_WRAPS))
LINK_LIBS = -Wl,--start-group $(LIBS) -lgcc -Wl,--end-group
# The tool that makes it, and its table's capacity; a game's own tool may
# want the links' maps.
SPLIT_TOOL ?= tools/split_table.py
SPLIT_CAPACITY ?= 320
SPLIT_TABLE = python3 $(SPLIT_TOOL) --capacity $(SPLIT_CAPACITY) \
	--state $(SPLIT_STATE)
SPLIT_COMPILE = $(CC) $(CPPFLAGS) $(C_FLAGS) -c

# The split screen's table of the game's state holds addresses of the
# linked program. A first link, with the table empty, finds them; the
# table is the same size filled, so the second link moves nothing, which
# the last step checks.
$(OUT)/$(GAME_NAME).elf: $(OBJS) $(SPLIT_STATE) $(SPLIT_TOOL) \
		tools/interpose_check.py
	@mkdir -p $(OUT)/split
	$(SPLIT_TABLE) --output $(OUT)/split/empty.c
	$(SPLIT_COMPILE) $(OUT)/split/empty.c -o $(OUT)/split/empty.o
	$(LINK) -Wl,-Map=$(OUT)/split/first.map $(OBJS) $(OUT)/split/empty.o \
		$(LINK_LIBS) -o $(OUT)/split/first.elf
	$(SPLIT_TABLE) --nm $(PREFIX)nm --elf $(OUT)/split/first.elf \
		$(if $(SPLIT_MAPS),--map $(OUT)/split/first.map) \
		--output $(OUT)/split/table.c $(OBJS)
	$(SPLIT_COMPILE) $(OUT)/split/table.c -o $(OUT)/split/table.o
	$(LINK) -Wl,-Map=$(OUT)/$(GAME_NAME).map $(OBJS) $(OUT)/split/table.o \
		$(LINK_LIBS) -o $@
	$(SPLIT_TABLE) --nm $(PREFIX)nm --elf $@ \
		$(if $(SPLIT_MAPS),--map $(OUT)/$(GAME_NAME).map) \
		--output $(OUT)/split/check.c $(OBJS)
	@$(INTERPOSE_CHECK) --elf $@ || (mv $@ $(OUT)/split/failed.elf && exit 1)
	@cmp -s $(OUT)/split/table.c $(OUT)/split/check.c || \
		(echo "Error: the split screen's table moved the program." >&2 && rm -f $@ && exit 1)

$(OUT)/$(GAME_NAME).exe: $(OUT)/$(GAME_NAME).elf
	$(PSN00BSDK)/bin/elf2x -q $< $@

# The disc: the program, and the player's own game data, which is never
# in this repository.
disc: $(OUT)/$(GAME_NAME).exe $(DISC_TOOLS)
	@test -d "$(DATA)/$(DISC_FOLDER)" || \
		(echo "Error: no $(DISC_FOLDER) in $(DATA); set DATA to the game's folder." >&2 && exit 1)
	$(DISC_SOUND)
	python3 tools/disc.py --mkpsxiso "$(PSN00BSDK)/bin/mkpsxiso" \
		--program $(OUT)/$(GAME_NAME).exe --system tools/system.cnf \
		--name $(GAME_NAME) --data "$(DATA)" --arguments "$(ARGS)" \
		--folder "$(DISC_FOLDER)" \
		$(addprefix --extra ,$(DISC_EXTRAS)) $(if $(SCRIPT),--extra $(SCRIPT)) \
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
