# Shelf — a phone-like launcher for the HiBy R1.
#
# The LVGL source (v9.5.0 with the framebuffer double-buffer patch) is kept in
# lvgl/ beside this Makefile; it is not part of this repository's own sources.

SHELL := /bin/bash

LVGL_DIR := lvgl
CJSON_DIR := src/cjson

HOST_CC ?= gcc
CROSS ?= /opt/compas-tc/mipsel-linux-musl-cross/bin/mipsel-linux-musl-
TARGET_CC := $(CROSS)gcc
TARGET_AR := $(CROSS)ar

BUILD_HOST := build_host
BUILD_TARGET := build_target

HOST_CFLAGS := -O2 -g -Wall -DLV_CONF_INCLUDE_SIMPLE -DHOST_PREVIEW -I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src
TARGET_CFLAGS := -O2 -g -Wall -DLV_CONF_INCLUDE_SIMPLE \
	-march=mips32r2 -mabi=32 -mfp32 -mno-odd-spreg -ffp-contract=off \
	-I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src

HOST_LDFLAGS := -lpthread -lm
TARGET_LDFLAGS := -static -no-pie -lpthread -lm

LVGL_SRCS := $(sort $(shell find $(LVGL_DIR)/src -name '*.c'))
HOST_LVGL_OBJS := $(patsubst $(LVGL_DIR)/src/%.c,$(BUILD_HOST)/lvgl/%.o,$(LVGL_SRCS))
TARGET_LVGL_OBJS := $(patsubst $(LVGL_DIR)/src/%.c,$(BUILD_TARGET)/lvgl/%.o,$(LVGL_SRCS))

HOST_CJSON := $(BUILD_HOST)/cjson/cJSON.o
TARGET_CJSON := $(BUILD_TARGET)/cjson/cJSON.o

HOST_SRCS := $(sort $(wildcard src/*.c))
TARGET_SRCS := $(sort $(wildcard src/*.c))
# Host and target share the UI code; each has its own entry point.
HOST_SRCS := $(filter-out src/main_target.c,$(HOST_SRCS))
TARGET_SRCS := $(filter-out src/main_preview.c,$(TARGET_SRCS))

HOST_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(HOST_SRCS))
TARGET_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_SRCS))

.PHONY: all host target clean

all: host target

host: $(BUILD_HOST)/shelf_host
target: $(BUILD_TARGET)/shelf

$(BUILD_HOST)/lvgl/%.o: $(LVGL_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/lvgl/%.o: $(LVGL_DIR)/src/%.c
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

$(BUILD_HOST)/shelf_host: $(HOST_OBJS) $(HOST_LVGL_OBJS) $(HOST_CJSON)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf: $(TARGET_OBJS) $(TARGET_LVGL_OBJS) $(TARGET_CJSON)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

clean:
	rm -rf $(BUILD_HOST) $(BUILD_TARGET)
