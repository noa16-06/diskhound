CC      = gcc
CFLAGS  = -Wall -Wextra -Wno-unused-parameter -O2 $(shell pkg-config --cflags gtk4)
LIBS    = $(shell pkg-config --libs gtk4)

SRC := $(wildcard src/*.c)
OBJ := $(SRC:.c=.o)
HDR := $(wildcard src/*.h)

diskhound: $(OBJ)
	$(CC) -o $@ $(OBJ) $(LIBS)

src/%.o: src/%.c $(HDR)
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f diskhound src/*.o

.PHONY: clean
