# Linux:   make                 build/libsparkcore.so, build/libsparkretro.so, build/libspark3ds.so,
#                               build/libspark64.so, build/libsparkgc.so
# Windows: make (MSYS2 MinGW)   build/sparkcore.dll, build/sparkretro.dll, build/spark3ds.dll,
#                               build/spark64.dll, build/sparkgc.dll
#   or cross-compile from Linux: make TARGET=windows CC=x86_64-w64-mingw32-gcc
CC ?= gcc
ifeq ($(OS),Windows_NT)
TARGET ?= windows
else
TARGET ?= linux
endif

# Your own build is tuned for CPUs from 2013 on (AVX2); releases use ARCH=x86-64-v2 to run on older ones
ARCH ?= x86-64-v3
CFLAGS ?= -O2 -march=$(ARCH) -fno-strict-aliasing -Wall -Wextra -Wno-unused-parameter
CFLAGS += -std=gnu11 -Icore

ifeq ($(TARGET),windows)
LIB = build/sparkcore.dll
RETRO = build/sparkretro.dll
LIB3DS = build/spark3ds.dll
LIB64 = build/spark64.dll
LIBGC = build/sparkgc.dll
OBJDIR = build/obj-windows
# No MinGW runtime DLLs to ship next to them
LDFLAGS += -static-libgcc
LIBDL =
else
CFLAGS += -fPIC
LIB = build/libsparkcore.so
RETRO = build/libsparkretro.so
LIB3DS = build/libspark3ds.so
LIB64 = build/libspark64.so
LIBGC = build/libsparkgc.so
OBJDIR = build/obj
LIBDL = -ldl
endif

SRC = core/dispatch.c $(wildcard core/gb/*.c) $(wildcard core/gba/*.c)
OBJ = $(patsubst core/%.c,$(OBJDIR)/%.o,$(SRC))

all: $(LIB) $(RETRO) $(LIB3DS) $(LIB64) $(LIBGC)

$(LIB): $(OBJ)
	$(CC) -shared $(LDFLAGS) -o $@ $^ -lm

# The 3DS host: one file, no SDL or GL headers needed (see core/retro/host.c).
$(RETRO): core/retro/host.c core/retro/libretro.h
	@mkdir -p build
	$(CC) $(CFLAGS) -fvisibility=hidden -Icore/retro -shared $(LDFLAGS) -o $@ $< $(LIBDL)

$(OBJDIR)/%.o: core/%.c $(wildcard core/*.h core/gb/*.h core/gba/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# Our own 3DS core (core/n3ds). The VFP code switches the
# host's rounding mode, so the compiler must not fold or move float math across that.
# ARM rounds a multiply-accumulate twice, so no fused multiply-add either.
N3DS_SRC = $(wildcard core/n3ds/*.c)
# -O3 vectorizes the rasterizer's per-fragment loops: about 30% less CPU for the same pixels.
N3DS_OPT ?= -O3
N3DS_CFLAGS = $(CFLAGS) $(N3DS_OPT) -frounding-math -ffp-contract=off
# The rasterizer's helper threads: pthreads here, Windows threads under MinGW
ifneq ($(TARGET),windows)
N3DS_CFLAGS += -pthread
endif
N3DS_OBJ = $(patsubst core/%.c,$(OBJDIR)/%.o,$(N3DS_SRC) core/spark3ds.c)

# Our own 3DS core as its own library (spark3ds.h); only the s3_ functions are exported
$(LIB3DS): $(N3DS_OBJ)
	$(CC) -shared $(LDFLAGS) $(if $(filter-out windows,$(TARGET)),-pthread) -o $@ $^ -lm

$(OBJDIR)/n3ds/%.o: core/n3ds/%.c $(wildcard core/n3ds/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(N3DS_CFLAGS) -fvisibility=hidden -c -o $@ $<

$(OBJDIR)/spark3ds.o: core/spark3ds.c core/spark3ds.h $(wildcard core/n3ds/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(N3DS_CFLAGS) -fvisibility=hidden -c -o $@ $<

# Test build of the CPU for tests/n3ds/diff_cpu.py and vfp_vec.py
n3ds-shim: build/n3ds_cpu_shim.so
build/n3ds_cpu_shim.so: tests/n3ds/cpu_shim.c $(N3DS_SRC) $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -fPIC -shared -o $@ tests/n3ds/cpu_shim.c $(N3DS_SRC) -lm

# Reads a 3DS game image and checks the loader on it: build/n3ds_info game.3ds [-l]
n3ds-info: build/n3ds_info
build/n3ds_info: tests/n3ds/n3ds_info.c $(N3DS_SRC) $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/n3ds_info.c $(N3DS_SRC) -lm

# Runs a 3DS game with no screen and prints the kernel's log: build/n3ds_boot game.3ds [frames]
n3ds-boot: build/n3ds_boot
build/n3ds_boot: tests/n3ds/n3ds_boot.c $(N3DS_SRC) $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/n3ds_boot.c $(N3DS_SRC) -lm

# Renders the procedural texture unit with a few settings: build/n3ds_proctex outdir
n3ds-proctex: build/n3ds_proctex
build/n3ds_proctex: tests/n3ds/proctex_test.c core/n3ds/pica_proctex.c $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/proctex_test.c core/n3ds/pica_proctex.c -lm

# Checks the geometry shader's fixed and variable primitive modes: build/n3ds_gs
n3ds-gs: build/n3ds_gs
build/n3ds_gs: tests/n3ds/gs_test.c core/n3ds/pica.c core/n3ds/pica_shader.c $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/gs_test.c core/n3ds/pica_shader.c -lm

# Checks the YUV to RGB converter's rotations and layouts: build/n3ds_y2r
n3ds-y2r: build/n3ds_y2r
build/n3ds_y2r: tests/n3ds/y2r_test.c core/n3ds/y2r.c $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/y2r_test.c -lm

# Decodes an ADTS AAC file with the core's AAC decoder: build/n3ds_aac in.aac out.raw
n3ds-aac: build/n3ds_aac
build/n3ds_aac: tests/n3ds/aac_test.c core/n3ds/aac.c core/n3ds/aac_tables.c $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/aac_test.c core/n3ds/aac.c core/n3ds/aac_tables.c -lm

# Runs random code on the JIT and the interpreter side by side: build/n3ds_jit [rounds] [seed] [first]
n3ds-jit: build/n3ds_jit
build/n3ds_jit: tests/n3ds/jit_test.c core/n3ds/arm11.c core/n3ds/arm11_jit.c core/n3ds/vfp.c $(wildcard core/n3ds/*.h)
	@mkdir -p build
	$(CC) $(N3DS_CFLAGS) -o $@ tests/n3ds/jit_test.c core/n3ds/arm11.c core/n3ds/arm11_jit.c core/n3ds/vfp.c -lm

# Our own N64 core (core/n64) as its own library (spark64.h). The VR4300's FPU switches
# the host's rounding mode, and it rounds a multiply and an add separately.
N64_SRC = $(wildcard core/n64/*.c)
N64_CFLAGS = $(CFLAGS) -O3 -frounding-math -ffp-contract=off
N64_OBJ = $(patsubst core/%.c,$(OBJDIR)/%.o,$(N64_SRC) core/spark64.c)

$(LIB64): $(N64_OBJ)
	$(CC) -shared $(LDFLAGS) -o $@ $^ -lm $(LIBDL)

$(OBJDIR)/n64/%.o: core/n64/%.c $(wildcard core/n64/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(N64_CFLAGS) -fvisibility=hidden -c -o $@ $<

$(OBJDIR)/spark64.o: core/spark64.c core/spark64.h core/stretch.h $(wildcard core/n64/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(N64_CFLAGS) -fvisibility=hidden -c -o $@ $<

# Runs an N64 ROM with no screen: build/n64_boot game.z64 [frames] [out.ppm]
n64-boot: build/n64_boot
build/n64_boot: tests/n64/n64_boot.c core/spark64.c $(N64_SRC) $(wildcard core/n64/*.h) core/spark64.h
	@mkdir -p build
	$(CC) $(N64_CFLAGS) -o $@ tests/n64/n64_boot.c core/spark64.c $(N64_SRC) -lm $(LIBDL)

# Turns an N64 ROM's code into C and builds it (tools/n64rec/README.md):
# make n64rec ROM=game.z64 -> build/n64rec/<name>.so
N64REC_OUT = build/n64rec
n64rec:
	@test -n "$(ROM)" || { echo "usage: make n64rec ROM=game.z64"; exit 2; }
	python3 -I tools/n64rec/n64rec.py "$(ROM)" -o $(N64REC_OUT)/c --build $(N64REC_OUT)/$(basename $(notdir $(ROM))).so

# Runs the ROM in the interpreter and in the translation side by side and compares every 60 frames
n64-rec-test:
	sh tests/n64/rec/run.sh

# Reads a GameCube disc image (.iso, .rvz): build/gc_disc_dump game.rvz, or --sha1 for the whole-disc hash
gc-disc: build/gc_disc_dump
build/gc_disc_dump: tests/gc/disc_dump.c core/gc/disc.c core/gc/zstd.c core/gc/disc.h core/gc/zstd.h
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -Wall -Wextra -Icore -o $@ tests/gc/disc_dump.c core/gc/disc.c core/gc/zstd.c

# Our own GameCube core (core/gc, core/sparkgc.c). Boots a disc with no screen:
# build/gc_boot game.rvz [frames] [out.ppm]
GC_CFLAGS = -std=gnu11 -O3 -frounding-math -ffp-contract=off -Wall -Wextra -Wno-unused-parameter -Icore
GC_SRC = core/gc/gekko.c core/gc/disc.c core/gc/zstd.c core/gc/bus.c core/gc/ax.c core/gc/dsp_zelda.c core/gc/gx_cp.c core/gc/gx_xf.c core/gc/gx_raster.c core/gc/gx_copy.c core/gc/gx_gl.c core/gc/tp_enh.c core/gc/boot.c core/gc/gc.c core/sparkgc.c core/n3ds/workers.c
GC_OBJ = $(patsubst core/%.c,$(OBJDIR)/%.o,$(GC_SRC))
ifneq ($(TARGET),windows)
GC_CFLAGS += -pthread
endif

# The core as its own library (sparkgc.h). The Gekko FPU rounds a multiply and an add separately.
$(LIBGC): $(GC_OBJ)
	$(CC) -shared $(LDFLAGS) $(if $(filter-out windows,$(TARGET)),-pthread) -o $@ $^ -lm

$(OBJDIR)/gc/%.o: core/gc/%.c $(wildcard core/gc/*.h) core/sparkgc.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O3 -frounding-math -ffp-contract=off -fvisibility=hidden -c -o $@ $<

$(OBJDIR)/sparkgc.o: core/sparkgc.c core/sparkgc.h core/stretch.h $(wildcard core/gc/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -O3 -frounding-math -ffp-contract=off -fvisibility=hidden -c -o $@ $<

# The memory card's protocol: build/gc_card_test game.rvz
gc-card-test: build/gc_card_test
build/gc_card_test: tests/gc/card/card_test.c $(GC_SRC) $(wildcard core/gc/*.h) core/sparkgc.h
	@mkdir -p build
	$(CC) $(GC_CFLAGS) -o $@ tests/gc/card/card_test.c $(GC_SRC) -lm

gc-boot: build/gc_boot
build/gc_boot: tests/gc/boot_tool.c $(GC_SRC) $(wildcard core/gc/*.h) core/sparkgc.h
	@mkdir -p build
	$(CC) $(GC_CFLAGS) -o $@ tests/gc/boot_tool.c $(GC_SRC) -lm

clean:
	rm -rf build

.PHONY: all clean gc-disc gc-boot gc-card-test n64-boot n64rec n64-rec-test n3ds-shim n3ds-info n3ds-boot n3ds-aac n3ds-proctex n3ds-gs n3ds-y2r n3ds-jit
