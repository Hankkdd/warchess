CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -g -O0
LDFLAGS ?=

# 一定要有的參數另外放，命令列覆寫 CFLAGS（例如開 sanitizer）時不會被蓋掉
REQ_CFLAGS  := -D_POSIX_C_SOURCE=200809L -Icommon -Iserver -MMD -MP
REQ_LDFLAGS := -pthread

BUILD   := build
BIN     := bin
COMMON_OBJ := $(BUILD)/common/game.o $(BUILD)/common/protocol.o
SERVER_OBJ := $(BUILD)/server/match.o $(BUILD)/server/main.o
CLIENT_OBJ := $(BUILD)/client/main.o
TEST_OBJ   := $(BUILD)/server/match.o $(BUILD)/tests/test_game.o

# raylib 還沒確認能不能用、也還沒裝；RAYLIB=1 時 client 才連 raylib
ifeq ($(RAYLIB),1)
CLIENT_CFLAGS := -DUSE_RAYLIB $(shell pkg-config --cflags raylib)
CLIENT_LIBS   := $(shell pkg-config --libs raylib) -lm
endif

.PHONY: all test asan clean

all: $(BIN)/server $(BIN)/client

$(BUILD)/client/%.o: client/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) $(CLIENT_CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) -c $< -o $@

$(BIN)/server: $(COMMON_OBJ) $(SERVER_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/client: $(COMMON_OBJ) $(CLIENT_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS) $(CLIENT_LIBS)

$(BIN)/test_game: $(COMMON_OBJ) $(TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

test: $(BIN)/test_game
	./$(BIN)/test_game

# 開 AddressSanitizer + UBSan 重新編譯並跑測試
asan:
	$(MAKE) clean
	$(MAKE) test CFLAGS="-std=c11 -Wall -Wextra -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer" \
	             LDFLAGS="-fsanitize=address,undefined"
	$(MAKE) clean

clean:
	rm -rf $(BUILD) $(BIN)

-include $(COMMON_OBJ:.o=.d) $(SERVER_OBJ:.o=.d) $(CLIENT_OBJ:.o=.d) $(TEST_OBJ:.o=.d)
