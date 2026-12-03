# Host-compiled unit tests for the pure, hardware-independent modules.
# Requires only plain gcc (no ARM toolchain, no pico-sdk).

CC      ?= gcc
CFLAGS  ?= -std=c11 -I../src/include -Wall -Wextra -O2

LEADER_SRC = ../src/leader.c test_leader.c
LEADER_BIN = test_leader

CHORD_SRC = ../src/chord.c test_chord.c
CHORD_BIN = test_chord

INJECT_SRC = ../src/inject.c test_inject.c
INJECT_BIN = test_inject

HUMANIZE_SRC = ../src/humanize.c test_humanize.c
HUMANIZE_BIN = test_humanize

DARK_SRC = ../src/led_dark.c test_led_dark.c
DARK_BIN = test_led_dark

ROUTING_SRC = ../src/key_routing.c test_key_routing.c
ROUTING_BIN = test_key_routing
ROUTING_HDR = generated/key_routing_config.h
ROUTING_GEN = ../misc/key_routing/gen_key_routing.py

.PHONY: test clean

test: $(LEADER_BIN) $(CHORD_BIN) $(INJECT_BIN) $(HUMANIZE_BIN) $(DARK_BIN) $(ROUTING_BIN)
	./$(LEADER_BIN)
	./$(CHORD_BIN)
	./$(INJECT_BIN)
	./$(HUMANIZE_BIN)
	./$(DARK_BIN)
	./$(ROUTING_BIN)
	./test_key_routing_gen.sh

$(LEADER_BIN): $(LEADER_SRC) ../src/include/leader.h
	$(CC) $(CFLAGS) -o $(LEADER_BIN) $(LEADER_SRC)

$(CHORD_BIN): $(CHORD_SRC) ../src/include/chord.h
	$(CC) $(CFLAGS) -o $(CHORD_BIN) $(CHORD_SRC)

$(INJECT_BIN): $(INJECT_SRC) ../src/include/inject.h
	$(CC) $(CFLAGS) -o $(INJECT_BIN) $(INJECT_SRC)

$(HUMANIZE_BIN): $(HUMANIZE_SRC) ../src/include/humanize.h
	$(CC) $(CFLAGS) -o $(HUMANIZE_BIN) $(HUMANIZE_SRC) -lm

$(DARK_BIN): $(DARK_SRC) ../src/include/led_dark.h
	$(CC) $(CFLAGS) -o $(DARK_BIN) $(DARK_SRC)

# The routing tests use the repository's key_routing.conf, like the firmware.
$(ROUTING_HDR): ../key_routing.conf $(ROUTING_GEN)
	mkdir -p generated
	python3 -B $(ROUTING_GEN) ../key_routing.conf $(ROUTING_HDR)

$(ROUTING_BIN): $(ROUTING_SRC) ../src/include/key_routing.h $(ROUTING_HDR)
	$(CC) $(CFLAGS) -Igenerated -o $(ROUTING_BIN) $(ROUTING_SRC)

clean:
	rm -f $(LEADER_BIN) $(CHORD_BIN) $(INJECT_BIN) $(HUMANIZE_BIN) $(DARK_BIN) $(ROUTING_BIN)
	rm -rf generated
