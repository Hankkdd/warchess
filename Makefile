CC      ?= gcc
CFLAGS  ?= -std=c11 -Wall -Wextra -g -O0
LDFLAGS ?=

# 一定要有的參數另外放，命令列覆寫 CFLAGS（例如開 sanitizer）時不會被蓋掉
REQ_CFLAGS  := -D_POSIX_C_SOURCE=200809L -Icommon -Iserver -Iclient -Itests -MMD -MP
REQ_LDFLAGS := -pthread

BUILD   := build
BIN     := bin
COMMON_OBJ := $(BUILD)/common/game.o $(BUILD)/common/protocol.o
SERVER_OBJ := $(BUILD)/server/match.o $(BUILD)/server/outbox.o $(BUILD)/server/lobby.o $(BUILD)/server/ws.o $(BUILD)/client/bot.o $(BUILD)/server/main.o
CLIENT_CORE := $(BUILD)/client/conn.o $(BUILD)/client/session.o $(BUILD)/client/app.o $(BUILD)/client/bot.o
CLIENT_OBJ := $(CLIENT_CORE) $(BUILD)/client/tui.o $(BUILD)/client/main.o
TEST_OBJ   := $(BUILD)/server/match.o $(BUILD)/client/bot.o $(BUILD)/tests/test_game.o
NET_TEST_OBJ := $(BUILD)/client/bot.o $(BUILD)/tests/spawn.o $(BUILD)/tests/test_server.o
CLI_TEST_OBJ := $(CLIENT_CORE) $(BUILD)/tests/spawn.o $(BUILD)/tests/test_client.o
WS_TEST_OBJ := $(BUILD)/server/ws.o $(BUILD)/tests/spawn.o $(BUILD)/tests/test_ws.o
SIM_OBJ := $(BUILD)/server/match.o $(BUILD)/client/bot.o $(BUILD)/tests/sim.o

# 圖形版 client（bin/client_gui）要有 raylib：
#   - 有 third_party/raylib-src/src/libraylib.a（自己編的）就自動用它
#   - 或系統裝了 raylib（有 raylib.pc）時用 make RAYLIB=1
#   - 或用 RAYLIB_DIR 指到別的 raylib/src
# 文字版 bin/client 永遠會編，不需要 raylib。
LOCAL_RAYLIB := third_party/raylib-src/src
ifneq ($(wildcard $(LOCAL_RAYLIB)/libraylib.a),)
RAYLIB_DIR ?= $(LOCAL_RAYLIB)
endif
ifdef RAYLIB_DIR
RAYLIB := 1
GUI_CFLAGS := -I$(RAYLIB_DIR)
GUI_LIBS   := $(RAYLIB_DIR)/libraylib.a -lGL -lm -ldl -lrt -lX11
# third_party/lib 放指向系統 libGL／libX11 的連結（沒裝 -dev 套件時用），見 README
ifneq ($(wildcard third_party/lib),)
GUI_LIBS   += -Lthird_party/lib
endif
else ifeq ($(RAYLIB),1)
GUI_CFLAGS := $(shell pkg-config --cflags raylib)
GUI_LIBS   := $(shell pkg-config --libs raylib) -lm
endif
GUI_OBJ := $(CLIENT_CORE) $(BUILD)/client/tui.o $(BUILD)/client/gui.o $(BUILD)/client/sfx.o $(BUILD)/client/voxel.o $(BUILD)/client/sprites.o $(BUILD)/client/main_gui.o

.PHONY: all test asan tsan clean web

ifeq ($(RAYLIB),1)
all: $(BIN)/server $(BIN)/client $(BIN)/client_gui
else
all: $(BIN)/server $(BIN)/client
endif

# 圖形版另外編一份 main（-DUSE_RAYLIB），跟文字版的 main.o 分開，切換時不會用到舊的
$(BUILD)/client/main_gui.o: client/main.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) -DUSE_RAYLIB $(GUI_CFLAGS) -c $< -o $@

$(BUILD)/client/gui.o: client/gui.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) $(GUI_CFLAGS) -c $< -o $@

$(BUILD)/client/sfx.o: client/sfx.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) $(GUI_CFLAGS) -c $< -o $@

$(BUILD)/client/voxel.o: client/voxel.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) $(GUI_CFLAGS) -c $< -o $@

$(BUILD)/client/sprites.o: client/sprites.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) $(GUI_CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(REQ_CFLAGS) -c $< -o $@

$(BIN)/server: $(COMMON_OBJ) $(SERVER_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/client_gui: $(COMMON_OBJ) $(GUI_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS) $(GUI_LIBS)

$(BIN)/client: $(COMMON_OBJ) $(CLIENT_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/test_game: $(COMMON_OBJ) $(TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/test_server: $(COMMON_OBJ) $(NET_TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/test_client: $(COMMON_OBJ) $(CLI_TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

# 平衡模擬：./bin/sim [每個組合幾場]
$(BIN)/sim: $(COMMON_OBJ) $(SIM_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

$(BIN)/test_ws: $(COMMON_OBJ) $(WS_TEST_OBJ)
	@mkdir -p $(BIN)
	$(CC) $^ -o $@ $(LDFLAGS) $(REQ_LDFLAGS)

# 單元測試 + 啟動真的 server 跑整合測試
test: $(BIN)/test_game $(BIN)/test_server $(BIN)/test_client $(BIN)/test_ws $(BIN)/server
	./$(BIN)/test_game
	./$(BIN)/test_server
	./$(BIN)/test_client
	./$(BIN)/test_ws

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

# ---- 網頁版：用 Emscripten 把 client 編成 WebAssembly，輸出到 web/ ----
# 先 source ~/emsdk/emsdk_env.sh，raylib 也要先用 PLATFORM=PLATFORM_WEB 編過（見 README）
EMCC        ?= emcc
RAYLIB_WEB  := $(LOCAL_RAYLIB)/libraylib.web.a
WEB_SRC     := common/game.c common/protocol.c client/session.c client/app.c client/bot.c client/gui.c client/sfx.c client/voxel.c client/sprites.c \
               client/conn_web.c client/main_web.c
WEB_ASSETS  := $(BUILD)/web_assets
FONT_CJK    ?= /usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf
FONT_LATIN  ?= /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf

web: web/warchess.js

web/warchess.js: $(WEB_SRC) $(wildcard common/*.h client/*.h) maps/map01.txt $(wildcard assets/sprites/*/*.png) $(RAYLIB_WEB) Makefile
	@mkdir -p $(WEB_ASSETS)/assets $(WEB_ASSETS)/maps
	cp maps/map01.txt $(WEB_ASSETS)/maps/
	rm -rf $(WEB_ASSETS)/assets/sprites && mkdir -p $(WEB_ASSETS)/assets/sprites
	for d in assets/sprites/*/; do mkdir -p $(WEB_ASSETS)/$$d && cp $$d*.png $(WEB_ASSETS)/$$d; done
	cp $(FONT_CJK) $(WEB_ASSETS)/assets/font_cjk.ttf
	cp $(FONT_LATIN) $(WEB_ASSETS)/assets/font_latin.ttf
	$(EMCC) -std=c11 -O2 -Wall -Wextra -D_POSIX_C_SOURCE=200809L -DPLATFORM_WEB -DUSE_RAYLIB \
	    -Icommon -Iclient -I$(LOCAL_RAYLIB) $(WEB_SRC) $(RAYLIB_WEB) -o $@ \
	    -sUSE_GLFW=3 -sASYNCIFY -sALLOW_MEMORY_GROWTH=1 -lwebsocket.js --preload-file $(WEB_ASSETS)@/

# ---- demo 用的打包：git 追蹤的原始碼 + 編好的網頁版，輸出 build/warchess-demo.tar.gz ----
# 教室 LAN 連不到外網，不能 git clone、也沒有 emsdk，所以網頁版要先在這裡編好一起帶過去。
# 只包已 commit 的內容；raylib（third_party/）不包，教室電腦用網頁版和文字版就好。
DIST := $(BUILD)/warchess-demo.tar.gz

.PHONY: dist
dist: web/warchess.js
	@mkdir -p $(BUILD)
	git archive --format=tar --prefix=warchess/ -o $(BUILD)/warchess-demo.tar HEAD
	tar --transform 's,^,warchess/,' -rf $(BUILD)/warchess-demo.tar web/warchess.js web/warchess.wasm web/warchess.data
	gzip -f $(BUILD)/warchess-demo.tar
	@echo "已產生 $(DIST)（$$(du -h $(DIST) | cut -f1)），步驟見 docs/demo.md"

clean:
	rm -rf $(BUILD) $(BIN)

-include $(COMMON_OBJ:.o=.d) $(SERVER_OBJ:.o=.d) $(CLIENT_OBJ:.o=.d) $(TEST_OBJ:.o=.d) $(NET_TEST_OBJ:.o=.d) $(CLI_TEST_OBJ:.o=.d) $(WS_TEST_OBJ:.o=.d) $(SIM_OBJ:.o=.d) $(BUILD)/client/gui.d $(BUILD)/client/sfx.d $(BUILD)/client/voxel.d $(BUILD)/client/sprites.d $(BUILD)/client/main_gui.d
