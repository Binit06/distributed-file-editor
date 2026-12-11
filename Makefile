CC      := gcc
CFLAGS  := -Wall -Wextra -Werror -std=c11 -D_POSIX_C_SOURCE=200809L -g -MMD -MP
LDFLAGS :=

NODE_TARGET := node
NODE_SRCS   := node.c network.c
NODE_OBJS   := $(NODE_SRCS:.c=.o)

CLI_TARGET  := node-cli
CLI_SRCS    := node-cli.c
CLI_OBJS    := $(CLI_SRCS:.c=.o)

TARGETS     := $(NODE_TARGET) $(CLI_TARGET)
OBJS        := $(NODE_OBJS) $(CLI_OBJS)
DEPS        := $(OBJS:.o=.d)

.PHONY: all clean run run-cli

all: $(TARGETS)

$(NODE_TARGET): $(NODE_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(CLI_TARGET): $(CLI_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

run: $(NODE_TARGET)
	./$(NODE_TARGET)

run-cli: $(CLI_TARGET)
	./$(CLI_TARGET)

clean:
	rm -f $(OBJS) $(DEPS) $(TARGETS)

-include $(DEPS)
