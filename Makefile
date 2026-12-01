CC ?= gcc
CFLAGS ?= -O2 -march=x86-64-v3 -fno-strict-aliasing -Wall -Wextra -Wno-unused-parameter
CFLAGS += -std=gnu11 -fPIC -Icore
LIB = build/libsparkcore.so
RETRO = build/libsparkretro.so

SRC = core/dispatch.c $(wildcard core/gb/*.c) $(wildcard core/gba/*.c)
OBJ = $(patsubst core/%.c,build/obj/%.o,$(SRC))

all: $(LIB) $(RETRO)

$(LIB): $(OBJ)
	$(CC) -shared -o $@ $^ -lm

# The 3DS host: one file, no SDL or GL headers needed (see core/retro/host.c).
$(RETRO): core/retro/host.c core/retro/libretro.h
	@mkdir -p build
	$(CC) $(CFLAGS) -fvisibility=hidden -Icore/retro -shared -o $@ $< -ldl

build/obj/%.o: core/%.c $(wildcard core/*.h core/gb/*.h core/gba/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -rf build

.PHONY: all clean
