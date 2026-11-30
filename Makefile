CC      := gcc
PKGS    := gtk4
CFLAGS  := -Wall -Wextra -O2 -Iheaders $(shell pkg-config --cflags $(PKGS))
LDLIBS  := $(shell pkg-config --libs $(PKGS))

BIN     := ersm
SRCS    := src/main.c src/config.c src/saves.c src/game.c
HDRS    := headers/config.h headers/saves.h headers/game.h
OBJS    := $(SRCS:.c=.o)

TESTS   := test/test_config test/test_saves test/test_main test/test_game

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) -o $@ $^ $(LDLIBS)

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) -c -o $@ $<

# test_main includes src/main.c to reach its static helpers, so it links only
# the other objects.
test/%: test/%.c test/test_util.c test/test_util.h src/config.o src/saves.o src/game.o $(HDRS)
	$(CC) $(CFLAGS) -o $@ $< test/test_util.c src/config.o src/saves.o src/game.o $(LDLIBS)

test: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

clean:
	rm -f $(OBJS) $(BIN) $(TESTS)

.PHONY: all clean test
