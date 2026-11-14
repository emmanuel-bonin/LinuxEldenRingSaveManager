CC      := gcc
PKGS    := gtk4
CFLAGS  := -Wall -Wextra -O2 $(shell pkg-config --cflags $(PKGS))
LDLIBS  := $(shell pkg-config --libs $(PKGS))

BIN     := ersm
SRCS    := main.c config.c saves.c
OBJS    := $(SRCS:.c=.o)

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) -o $@ $^ $(LDLIBS)

%.o: %.c config.h saves.h
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(BIN)

.PHONY: all clean
