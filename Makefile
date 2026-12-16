CC      := gcc
CFLAGS  := -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -g -MMD -MP
LDFLAGS := -lncurses -ltinfo

TARGET := weave
SRCS   := main.c node.c network.c merge.c tuimerge.c workspace.c
OBJS   := $(SRCS:.c=.o)
DEPS   := $(OBJS:.o=.d)

.PHONY: all clean install

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

install: $(TARGET)
	install -d $(HOME)/.local/bin
	install -m 755 $(TARGET) $(HOME)/.local/bin/$(TARGET)

clean:
	rm -f $(OBJS) $(DEPS) $(TARGETS)

-include $(DEPS)
