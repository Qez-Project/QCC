CC       ?= cc
CSTD     ?= -std=c11
WARN     ?= -Wall -Wextra -Wpedantic
CFLAGS   ?= $(CSTD) $(WARN) -O2 -g
CPPFLAGS ?= -Isrc

BUILD := build
BIN   := $(BUILD)/qcc
QEZVM_DIR ?= ../QezVM
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
LIBDIR ?= $(PREFIX)/lib
CPPFLAGS += -I$(QEZVM_DIR)/include
SRC   := $(wildcard src/*.c src/*/*.c)
OBJ   := $(patsubst src/%.c,$(BUILD)/obj/%.o,$(SRC))
DEP   := $(OBJ:.o=.d)
SANFLAGS := $(CSTD) $(WARN) -O1 -g -fsanitize=address,undefined

.PHONY: all clean test integration-test sanitize install

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^

$(BUILD)/obj/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

-include $(DEP)

test: $(BIN)
	@./tests/run.sh
	@$(MAKE) integration-test

integration-test: $(BIN)
	@$(MAKE) -C "$(QEZVM_DIR)" test
	@QEZVM="$(abspath $(QEZVM_DIR))/qezvm" sh ./tests/run_vm_integration.sh

install: $(BIN)
	@$(MAKE) -C "$(QEZVM_DIR)" all
	install -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(LIBDIR)/qora"
	install -m 755 "$(BIN)" "$(DESTDIR)$(BINDIR)/qcc"
	install -m 755 "$(QEZVM_DIR)/qezvm" "$(DESTDIR)$(BINDIR)/qezvm"
	cp -R stdlib/. "$(DESTDIR)$(LIBDIR)/qora/"

sanitize:
	@$(MAKE) clean
	@$(MAKE) CFLAGS="$(SANFLAGS)" all

clean:
	rm -rf $(BUILD)
