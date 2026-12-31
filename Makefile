HOST_BUILD_DIR := build/host
HOST_BIN := $(HOST_BUILD_DIR)/switch_newpipe_host
HOST_CXX := g++
HOST_CC := gcc
HOST_CXXFLAGS := -std=c++17 -O2 -Wall -Wextra -Iinclude -Ivendor/third_party -Ivendor/quickjs
HOST_LDLIBS := -lssl -lcrypto -pthread

HOST_CXX_SRCS := \
	src/common/auth_store.cpp \
	src/common/log.cpp \
	src/common/http_client.cpp \
	src/common/settings_store.cpp \
	src/common/youtube_catalog_service.cpp \
	src/common/youtube_resolver.cpp \
	src/common/throttling_decrypter.cpp \
	src/common/ump.cpp \
	src/host/main.cpp

# QuickJS powers the throttling (n-parameter) transform. It is C, so it must be
# built with the C compiler and linked into the C++ host binary.
QJS_DIR := vendor/quickjs
QJS_OBJS := \
	$(HOST_BUILD_DIR)/qjs/quickjs.o \
	$(HOST_BUILD_DIR)/qjs/dtoa.o \
	$(HOST_BUILD_DIR)/qjs/libregexp.o \
	$(HOST_BUILD_DIR)/qjs/libunicode.o

.PHONY: host test-ump test-hls clean-host

host: $(HOST_BIN)

test-ump: $(HOST_BUILD_DIR)/ump_test
	$(HOST_BUILD_DIR)/ump_test

test-hls: $(HOST_BUILD_DIR)/hls_test
	$(HOST_BUILD_DIR)/hls_test

$(HOST_BUILD_DIR)/hls_test: tests/hls_test.cpp include/newpipe/webvtt.hpp include/newpipe/youtube_resolver.hpp $(filter-out src/host/main.cpp,$(HOST_CXX_SRCS)) $(QJS_OBJS)
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(filter-out %.hpp,$^) -o $@ $(HOST_LDLIBS)

$(HOST_BUILD_DIR)/ump_test: tests/ump_test.cpp src/common/ump.cpp include/newpipe/ump.hpp
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) tests/ump_test.cpp src/common/ump.cpp -o $@

$(HOST_BUILD_DIR)/qjs/%.o: $(QJS_DIR)/%.c
	mkdir -p $(HOST_BUILD_DIR)/qjs
	$(HOST_CC) -O2 -w -I$(QJS_DIR) -c $< -o $@

$(HOST_BIN): $(HOST_CXX_SRCS) $(QJS_OBJS)
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(HOST_CXX_SRCS) $(QJS_OBJS) -o $(HOST_BIN) $(HOST_LDLIBS)

clean-host:
	rm -rf $(HOST_BUILD_DIR)

.PHONY: test-playback
test-playback: $(HOST_BUILD_DIR)/playback_test
	$(HOST_BUILD_DIR)/playback_test

$(HOST_BUILD_DIR)/playback_test: tests/playback_test.cpp src/common/runtime.cpp src/common/settings_store.cpp include/newpipe/play_queue.hpp src/common/library_store.cpp src/common/log.cpp \
		include/newpipe/switch_player.hpp include/newpipe/playback_helper.hpp include/newpipe/library_store.hpp \
		include/newpipe/models.hpp include/newpipe/runtime.hpp
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(filter %.cpp,$^) -o $@ -pthread

.PHONY: test-storyboard test-controls
test-storyboard: $(HOST_BUILD_DIR)/storyboard_test
	$<

$(HOST_BUILD_DIR)/storyboard_test: tests/storyboard_test.cpp src/common/storyboard.cpp include/newpipe/storyboard.hpp
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(filter %.cpp,$^) -o $@

test-controls: $(HOST_BUILD_DIR)/playback_controls_test
	$<

$(HOST_BUILD_DIR)/playback_controls_test: tests/playback_controls_test.cpp include/newpipe/playback_controls.hpp include/newpipe/player_options.hpp
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $< -o $@

.PHONY: test-segments test-updater
test-segments: $(HOST_BUILD_DIR)/segments_test
	$<

test-updater: $(HOST_BUILD_DIR)/updater_test
	$<

$(HOST_BUILD_DIR)/segments_test: tests/segments_test.cpp src/common/segments.cpp include/newpipe/segments.hpp
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(filter %.cpp,$^) -o $@ -lcrypto

$(HOST_BUILD_DIR)/updater_test: tests/updater_test.cpp src/common/updater.cpp include/newpipe/updater.hpp
	mkdir -p $(HOST_BUILD_DIR)
	$(HOST_CXX) $(HOST_CXXFLAGS) $(filter %.cpp,$^) -o $@ -lcrypto
