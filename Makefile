CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -g -O0
LDFLAGS ?=

# 一定要有的參數另外放，命令列覆寫 CFLAGS（例如開 sanitizer）時不會被蓋掉
REQ_CFLAGS  := -D_POSIX_C_SOURCE=200809L -Icommon -Iserver -Iclient -Itests -MMD -MP
REQ_LDFLAGS := -pthread

BUILD   := build
BIN     := bin
COMMON_OBJ := $(BUILD)/common/game.o $(BUILD)/common/protocol.o
SERVER_OBJ := $(BUILD)/server/match.o $(BUILD)/server/outbox.o $(BUILD)/server/lobby.o $(BUILD)/server/main.o
CLIENT_CORE := $(BUILD)/client/conn.o $(BUILD)/client/session.o $(BUILD)/client/app.o $(BUILD)/client/bot.o
CLIENT_OBJ := $(CLIENT_CORE) $(BUILD)/client/tui.o $(BUILD)/client/main.o
TEST_OBJ   := $(BUILD)/server/match.o $(BUILD)/client/bot.o $(BUILD)/tests/test_game.o
NET_TEST_OBJ := $(BUILD)/client/bot.o $(BUILD)/tests/spawn.o $(BUILD)/tests/test_server.o
CLI_TEST_OBJ := $(CLIENT_CORE) $(BUILD)/tests/spawn.o $(BUILD)/tests/test_client.o

# RAYLIB=1 時 client 連 raylib、開圖形視窗；否則只有文字模式。
# raylib 裝在系統（有 raylib.pc）就用 pkg-config；不然用 RAYLIB_DIR 指到自己編的 raylib/src。
ifeq ($(RAYLIB),1)
ifdef RAYLIB_DIR
CLIENT_CFLAGS := -DUSE_RAYLIB -I$(RAYLIB_DIR) $(RAYLIB_EXTRA_CFLAGS)
CLIENT_LIBS   := $(RAYLIB_DIR)/libraylib.a -lGL -lm -ldl -lrt -lX11 $(RAYLIB_EXTRA_LIBS)
else
CLIENT_CFLAGS := -DUSE_RAYLIB $(shell pkg-config --cflags raylib)
CLIENT_LIBS   := $(shell pkg-config --libs raylib) -lm
endif
CLIENT_OBJ += $(BUILD)/client/gui.o
endif

.PHONY: all test asan tsan clean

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

$(BIN)/test_server: $(COMMON_OBJ) $(NET_TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/test_client: $(COMMON_OBJ) $(CLI_TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

# 單元測試 + 啟動真的 server 跑整合測試
test: $(BIN)/test_game $(BIN)/test_server $(BIN)/test_client $(BIN)/server
	./$(BIN)/test_game
	./$(BIN)/test_server
	./$(BIN)/test_client

# 開 AddressSanitizer + UBSan 重新編譯並跑測試
asan:
	$(MAKE) clean
	$(MAKE) test CFLAGS="-std=c11 -Wall -Wextra -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer" \
	             LDFLAGS="-fsanitize=address,undefined"
	$(MAKE) clean

# 開 ThreadSanitizer 檢查 server 的 race condition
tsan:
	$(MAKE) clean
	# setarch -R 關掉位址隨機化；有些機器（例如 aarch64）不關的話 TSan 會直接拒絕執行
	setarch $$(uname -m) -R $(MAKE) test CFLAGS="-std=c11 -Wall -Wextra -g -O1 -fsanitize=thread" LDFLAGS="-fsanitize=thread"
	$(MAKE) clean

clean:
	rm -rf $(BUILD) $(BIN)

-include $(COMMON_OBJ:.o=.d) $(SERVER_OBJ:.o=.d) $(CLIENT_OBJ:.o=.d) $(TEST_OBJ:.o=.d) $(NET_TEST_OBJ:.o=.d) $(CLI_TEST_OBJ:.o=.d)
