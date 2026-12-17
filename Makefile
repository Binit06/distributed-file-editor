CC      := gcc
CFLAGS  := -Wall -Wextra -Werror -Iinclude -std=c11 -D_POSIX_C_SOURCE=200809L -g -MMD -MP
LDFLAGS := -lncurses -ltinfo

PREFIX ?= /usr/local
BUILD_DIR := build
BIN_DIR := $(PREFIX)/bin
TARGET := $(BUILD_DIR)/weave
SRCS   := src/main.c src/core/node.c src/network/network.c src/merge/merge.c src/merge/tuimerge.c src/core/workspace.c
OBJS   := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SRCS))
DEPS   := $(OBJS:.o=.d)

.PHONY: all clean install uninstall

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(BUILD_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

install: $(TARGET)
	install -d $(BIN_DIR)
	install -m 755 $(TARGET) $(BIN_DIR)/weave

uninstall:
	rm -rf $(BIN_DIR)/weave

clean:
	rm -rf $(BUILD_DIR)

-include $(DEPS)
