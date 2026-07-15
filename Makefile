CC      = gcc
CFLAGS  = -Wall -Wextra -Wno-unused-parameter -O2 $(shell pkg-config --cflags gtk4)
LIBS    = $(shell pkg-config --libs gtk4)

diskhound: main.c
	$(CC) $(CFLAGS) -o $@ $< $(LIBS)

clean:
	rm -f diskhound

.PHONY: clean
