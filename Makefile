CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -g -O0
CFLAGS  += -D_POSIX_C_SOURCE=200809L -Icommon
LDFLAGS += -pthread

BUILD   := build
BIN     := bin
COMMON  := common/game.c common/protocol.c
COMMON_OBJ := $(COMMON:%.c=$(BUILD)/%.o)

# raylib 還沒確認能不能用、也還沒裝；RAYLIB=1 時 client 才連 raylib
ifeq ($(RAYLIB),1)
CLIENT_CFLAGS := -DUSE_RAYLIB $(shell pkg-config --cflags raylib)
CLIENT_LIBS   := $(shell pkg-config --libs raylib) -lm
endif

.PHONY: all test clean

all: $(BIN)/server $(BIN)/client

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN)/server: $(COMMON_OBJ) $(BUILD)/server/main.o
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS)

$(BUILD)/client/main.o: client/main.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CLIENT_CFLAGS) -c $< -o $@

$(BIN)/client: $(COMMON_OBJ) $(BUILD)/client/main.o
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(CLIENT_LIBS)

$(BIN)/test_game: $(COMMON_OBJ) $(BUILD)/tests/test_game.o
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS)

test: $(BIN)/test_game
	./$(BIN)/test_game

clean:
	rm -rf $(BUILD) $(BIN)
