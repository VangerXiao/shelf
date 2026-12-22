# Shelf — a phone-like launcher for the HiBy R1.
#
# The LVGL source (v9.5.0 with the framebuffer double-buffer patch) is kept in
# lvgl/ beside this Makefile; it is not part of this repository's own sources.
# tinyalsa and dr_libs are vendored under third_party/.

SHELL := /bin/bash

LVGL_DIR := lvgl
CJSON_DIR := src/cjson

HOST_CC ?= gcc
CROSS ?= /opt/compas-tc/mipsel-linux-musl-cross/bin/mipsel-linux-musl-
TARGET_CC := $(CROSS)gcc
TARGET_STRIP := $(CROSS)strip

BUILD_HOST := build_host
BUILD_TARGET := build_target

HOST_CFLAGS := -O2 -g -Wall -DLV_CONF_INCLUDE_SIMPLE -DHOST_PREVIEW \
	-I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src -Ithird_party/dr_libs
TARGET_CFLAGS := -O2 -g -Wall -DLV_CONF_INCLUDE_SIMPLE \
	-march=mips32r2 -mabi=32 -mfp32 -mno-odd-spreg -ffp-contract=off \
	-I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src -Ithird_party/dr_libs \
	-Ithird_party/tinyalsa/include -Ithird_party/tinyalsa/src

HOST_LDFLAGS := -lpthread -lm
TARGET_LDFLAGS := -static -no-pie -lpthread -lm

LVGL_SRCS := $(sort $(shell find $(LVGL_DIR)/src -name '*.c'))
HOST_LVGL_OBJS := $(patsubst $(LVGL_DIR)/src/%.c,$(BUILD_HOST)/lvgl/%.o,$(LVGL_SRCS))
TARGET_LVGL_OBJS := $(patsubst $(LVGL_DIR)/src/%.c,$(BUILD_TARGET)/lvgl/%.o,$(LVGL_SRCS))

TINYALSA_SRCS := $(sort $(shell find third_party/tinyalsa/src -name '*.c'))
TARGET_TINYALSA_OBJS := $(patsubst third_party/tinyalsa/src/%.c,$(BUILD_TARGET)/tinyalsa/%.o,$(TINYALSA_SRCS))

HOST_CJSON := $(BUILD_HOST)/cjson/cJSON.o
TARGET_CJSON := $(BUILD_TARGET)/cjson/cJSON.o

UI_COMMON_SRCS := src/shelf_log.c src/shelf_apps.c src/shelf_audio.c src/shelf_ui.c src/shelf_music_ui.c
HOST_UI_SRCS := $(UI_COMMON_SRCS) src/main_preview.c
TARGET_UI_SRCS := $(UI_COMMON_SRCS) src/main_target.c

DAEMON_COMMON_SRCS := src/shelf_log.c src/shelf_audio.c src/shelfd.c
HOST_DAEMON_SRCS := $(DAEMON_COMMON_SRCS) src/shelf_aout_null.c
TARGET_DAEMON_SRCS := $(DAEMON_COMMON_SRCS) src/shelf_aout_tinyalsa.c

HOST_UI_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(HOST_UI_SRCS))
TARGET_UI_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_UI_SRCS))
HOST_DAEMON_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(HOST_DAEMON_SRCS))
TARGET_DAEMON_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_DAEMON_SRCS))

.PHONY: all host target clean

all: host target

host: $(BUILD_HOST)/shelf_host $(BUILD_HOST)/shelfd
target: $(BUILD_TARGET)/shelf $(BUILD_TARGET)/shelfd

$(BUILD_HOST)/lvgl/%.o: $(LVGL_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/lvgl/%.o: $(LVGL_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/tinyalsa/%.o: third_party/tinyalsa/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/cjson/cJSON.o: $(CJSON_DIR)/cJSON.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/cjson/cJSON.o: $(CJSON_DIR)/cJSON.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/shelf_host: $(HOST_UI_OBJS) $(HOST_LVGL_OBJS) $(HOST_CJSON)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_HOST)/shelfd: $(HOST_DAEMON_OBJS)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf: $(TARGET_UI_OBJS) $(TARGET_LVGL_OBJS) $(TARGET_CJSON)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_TARGET)/shelfd: $(TARGET_DAEMON_OBJS) $(TARGET_TINYALSA_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

clean:
	rm -rf $(BUILD_HOST) $(BUILD_TARGET)
