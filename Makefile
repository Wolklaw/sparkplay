# Linux:   make                 build/libsparkcore.so, build/libsparkretro.so, build/libspark3ds.so
# Windows: make (MSYS2 MinGW)   build/sparkcore.dll, build/sparkretro.dll, build/spark3ds.dll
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
OBJDIR = build/obj-windows
# No MinGW runtime DLLs to ship next to them
LDFLAGS += -static-libgcc
LIBDL =
else
CFLAGS += -fPIC
LIB = build/libsparkcore.so
RETRO = build/libsparkretro.so
LIB3DS = build/libspark3ds.so
OBJDIR = build/obj
LIBDL = -ldl
endif

SRC = core/dispatch.c $(wildcard core/gb/*.c) $(wildcard core/gba/*.c)
OBJ = $(patsubst core/%.c,$(OBJDIR)/%.o,$(SRC))

all: $(LIB) $(RETRO) $(LIB3DS)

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

clean:
	rm -rf build

.PHONY: all clean n3ds-shim n3ds-info n3ds-boot n3ds-aac n3ds-proctex n3ds-gs n3ds-y2r n3ds-jit
