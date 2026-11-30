CC ?= gcc
CFLAGS ?= -O2 -march=x86-64-v3 -fno-strict-aliasing -Wall -Wextra -Wno-unused-parameter
CFLAGS += -std=gnu11 -fPIC -Icore
LIB = build/libsparkcore.so

SRC = core/dispatch.c $(wildcard core/gb/*.c) $(wildcard core/gba/*.c)
OBJ = $(patsubst core/%.c,build/obj/%.o,$(SRC))

all: $(LIB)

$(LIB): $(OBJ)
	$(CC) -shared -o $@ $^ -lm

build/obj/%.o: core/%.c $(wildcard core/*.h core/gb/*.h core/gba/*.h)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -rf build

.PHONY: all clean
