# QSentinel target Makefile — builds procmon, trace_config, rogue_attach, memhog, threadhog
# Requires QNX SDP 8.0 environment sourced (qcc in PATH)

CC = qcc
CFLAGS = -Wall -Wextra -O2 -std=c11 -D_POSIX_C_SOURCE=200809L
LDFLAGS =

# Default target
all: procmon trace_config rogue_attach memhog threadhog

# Version string
VERSION = "1.0.0"

procmon: src/procmon.c
	$(CC) $(CFLAGS) -DVERSION=\"$(VERSION)\" -o procmon src/procmon.c $(LDFLAGS)

trace_config: src/trace_config.c
	$(CC) $(CFLAGS) -DVERSION=\"$(VERSION)\" -o trace_config src/trace_config.c $(LDFLAGS)

rogue_attach: src/rogue_attach.c
	$(CC) $(CFLAGS) -DVERSION=\"$(VERSION)\" -o rogue_attach src/rogue_attach.c $(LDFLAGS)

memhog: src/memhog.c
	$(CC) $(CFLAGS) -DVERSION=\"$(VERSION)\" -o memhog src/memhog.c $(LDFLAGS)

threadhog: src/threadhog.c
	$(CC) $(CFLAGS) -DVERSION=\"$(VERSION)\" -o threadhog src/threadhog.c $(LDFLAGS)

clean:
	rm -f procmon trace_config rogue_attach memhog threadhog

.PHONY: all clean