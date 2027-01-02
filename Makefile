# Shelf — a phone-like launcher for the HiBy R1.
#
# The LVGL source (v9.5.0 with the framebuffer double-buffer patch) is kept in
# lvgl/ beside this Makefile; it is not part of this repository's own sources.
# tinyalsa and dr_libs are vendored under third_party/.

SHELL := /bin/bash

LVGL_DIR := lvgl
CJSON_DIR := src/cjson

# AAC/Opus libraries are vendored under third_party/ and built here for the
# target. The algorithm libraries stay external, but Shelf's wrappers,
# demuxers and build are its own.
FAAD2_DIR := third_party/faad2
OPUS_DIR := third_party/opus
OPUSFILE_DIR := third_party/opusfile
OGG_DIR := third_party/libogg
OGG_CONFIG_DIR := third_party/libogg_vendor_config
DBUS_DIR := third_party/dbus
DBUS_CONFIG_DIR := third_party/dbus_vendor_config
JPEG_DIR := third_party/jpeg
JPEG_CONFIG_DIR := third_party/jpeg_vendor_config
UMTPRD_DIR := third_party/umtprd
UMTPRD_SRCS := $(sort $(wildcard $(UMTPRD_DIR)/src/*.c) $(wildcard $(UMTPRD_DIR)/src/mtp_operations/*.c))
UMTPRD_CFLAGS := -O3 -Wall -I$(UMTPRD_DIR)/inc
CPYMO_DIR := third_party/cpymo
CPYMO_INC := -I$(CPYMO_DIR)/cpymo -I$(CPYMO_DIR)/cpymo-backends/include \
	-I$(CPYMO_DIR)/endianness.h -I$(CPYMO_DIR)/stb
ONS_DIR := third_party/onscripter
ONS_INC := -Isrc/emu/ons_shim -I$(ONS_DIR) -Isrc -Ithird_party/dr_libs \
	-Ithird_party/stb_vorbis -I$(CPYMO_DIR)/stb
FAAD2_INC := -I$(FAAD2_DIR)/include -I$(FAAD2_DIR)/libfaad
OPUS_INC := -I$(OPUS_DIR)/include -I$(OPUS_DIR)/celt -I$(OPUS_DIR)/silk -I$(OPUS_DIR)/silk/fixed
OPUSFILE_INC := -I$(OPUSFILE_DIR)/include -I$(OPUS_DIR)/include -I$(OGG_DIR)/include -I$(OGG_CONFIG_DIR)

HOST_CC ?= gcc
HOST_CXX ?= g++
CROSS ?= /opt/compas-tc/mipsel-linux-musl-cross/bin/mipsel-linux-musl-
TARGET_CC := $(CROSS)gcc
TARGET_CXX := $(CROSS)g++
TARGET_STRIP := $(CROSS)strip

BUILD_HOST := build_host
BUILD_TARGET := build_target
BUILD_TARGET_THIRD := $(BUILD_TARGET)/third_party
UMTPRD_TARGET_OBJS := $(patsubst $(UMTPRD_DIR)/src/%.c,$(BUILD_TARGET)/third_party/umtprd/%.o,$(UMTPRD_SRCS))

# Xiph source manifests keep the fixed-point Opus source lists consistent.
include $(OPUS_DIR)/opus_sources.mk
include $(OPUS_DIR)/celt_sources.mk
include $(OPUS_DIR)/silk_sources.mk

HOST_CFLAGS := -O2 -g -Wall -DLV_CONF_INCLUDE_SIMPLE -DHOST_PREVIEW \
	-I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src -Ithird_party/dr_libs -Ithird_party/stb_vorbis \
	-Ithird_party/alac -Ithird_party/lv_xml/src/others/xml \
	-I$(LVGL_DIR)/src/others/translation
TARGET_ARCH_CFLAGS := -O2 -g -Wall -march=mips32r2 -mabi=32 -mfp32 -mno-odd-spreg -ffp-contract=off
TARGET_CFLAGS := $(TARGET_ARCH_CFLAGS) -DLV_CONF_INCLUDE_SIMPLE -DSHELF_TARGET_AUDIO_DECODERS \
	-I. -I$(LVGL_DIR) -I$(LVGL_DIR)/src -Ithird_party/dr_libs -Ithird_party/stb_vorbis \
	-Ithird_party/alac -Ithird_party/tinyalsa/include -Ithird_party/tinyalsa/src \
	-Ithird_party/lv_xml/src/others/xml \
	-I$(LVGL_DIR)/src/others/translation \
	-I$(DBUS_CONFIG_DIR) -I$(DBUS_DIR) -I$(JPEG_CONFIG_DIR) -I$(JPEG_DIR) \
	$(FAAD2_INC) $(OPUS_INC) $(OPUSFILE_INC)

HOST_LDFLAGS := -lpthread -lm
TARGET_LDFLAGS := -static -no-pie -lpthread -lm

# PyMO (CPyMO) foreground helper: no SDL, no FFmpeg. Audio is decoded with
# dr_libs and streamed to shelf-audiod; video commands are skipped.
CPYMO_SRCS := $(filter-out $(CPYMO_DIR)/cpymo/cpymo_audio.c,$(sort $(wildcard $(CPYMO_DIR)/cpymo/*.c)))
CPYMO_HOST_OBJS := $(patsubst $(CPYMO_DIR)/cpymo/%.c,$(BUILD_HOST)/cpymo/%.o,$(CPYMO_SRCS))
CPYMO_TARGET_OBJS := $(patsubst $(CPYMO_DIR)/cpymo/%.c,$(BUILD_TARGET)/cpymo/%.o,$(CPYMO_SRCS))
CPYMO_COMMON_FLAGS := -w -DDISABLE_MOVIE -DDISABLE_FFMPEG_AUDIO -DCPYMO_BACKLOG_MAX_RECORDS=16 \
	$(CPYMO_INC)
CPYMO_HOST_CFLAGS := -O2 -g $(CPYMO_COMMON_FLAGS)
CPYMO_TARGET_CFLAGS := $(TARGET_ARCH_CFLAGS) $(CPYMO_COMMON_FLAGS)
PYMO_HOST_CFLAGS := -O2 -g -Wall $(CPYMO_COMMON_FLAGS) -Isrc -Ithird_party/dr_libs
PYMO_TARGET_CFLAGS := $(TARGET_ARCH_CFLAGS) -Wall $(CPYMO_COMMON_FLAGS) -Isrc -Ithird_party/dr_libs
PYMO_SRCS := src/emu/pymo_main.c src/emu/pymo_backend.c src/emu/pymo_audio.c src/emu/pymo_stb.c src/emu/emu_font.c
PYMO_HOST_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(PYMO_SRCS)) $(BUILD_HOST)/shelf_audioc.o
PYMO_TARGET_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(PYMO_SRCS)) $(BUILD_TARGET)/shelf_audioc.o

# ONScripter (ONS) foreground helper: ONScripter core compiled against a small
# SDL/TTF/IMG/Mixer shim backed by the R1 framebuffer, evdev and shelf-audiod.
ONS_CORE_SRCS := $(addprefix $(ONS_DIR)/, \
	ONScripter.cpp ONScripter_animation.cpp ONScripter_command.cpp \
	ONScripter_effect.cpp ONScripter_effect_breakup.cpp \
	ONScripter_effect_cascade.cpp ONScripter_event.cpp \
	ONScripter_file.cpp ONScripter_file2.cpp ONScripter_image.cpp \
	ONScripter_lut.cpp ONScripter_rmenu.cpp ONScripter_sound.cpp \
	ONScripter_text.cpp AnimationInfo.cpp FontInfo.cpp DirtyRect.cpp \
	Encoding.cpp resize_image.cpp DirectReader.cpp SarReader.cpp \
	NsaReader.cpp ScriptHandler.cpp ScriptParser.cpp \
	ScriptParser_command.cpp ons_encoding.cpp)
ONS_HOST_OBJS = $(patsubst $(ONS_DIR)/%.cpp,$(BUILD_HOST)/onscripter/%.o,$(ONS_CORE_SRCS)) \
	$(BUILD_HOST)/emu/ons_main.o $(BUILD_HOST)/emu/ons_sdl.o $(BUILD_HOST)/emu/emu_font.o \
	$(STB_VORBIS_OBJ_HOST) $(BUILD_HOST)/shelf_audioc.o
ONS_TARGET_OBJS = $(patsubst $(ONS_DIR)/%.cpp,$(BUILD_TARGET)/onscripter/%.o,$(ONS_CORE_SRCS)) \
	$(BUILD_TARGET)/emu/ons_main.o $(BUILD_TARGET)/emu/ons_sdl.o $(BUILD_TARGET)/emu/emu_font.o \
	$(STB_VORBIS_OBJ_TARGET) $(BUILD_TARGET)/shelf_audioc.o
ONS_COMMON_FLAGS := -w -DLINUX -DBPP16 -DPDA_WIDTH=640 $(ONS_INC)
ONS_HOST_CXXFLAGS := -O2 -g $(ONS_COMMON_FLAGS)
ONS_TARGET_CXXFLAGS := $(TARGET_ARCH_CFLAGS) -O2 -g $(ONS_COMMON_FLAGS)
ONS_HOST_CFLAGS := -O2 -g -w -Isrc -I$(ONS_DIR) $(ONS_INC)
ONS_TARGET_CFLAGS := $(TARGET_ARCH_CFLAGS) -O2 -g -w -Isrc -I$(ONS_DIR) $(ONS_INC)

# Third-party codec build flags (target only). The allocator overrides make
# libogg/libopusfile use the same bounded allocator as the Opus wrapper.
OPUSFILE_ALLOC_FLAGS := -Dmalloc=compas_opusfile_malloc -Dcalloc=compas_opusfile_calloc \
	-Drealloc=compas_opusfile_realloc -Dfree=compas_opusfile_free
FAAD2_CFLAGS := $(TARGET_ARCH_CFLAGS) -w -DHAVE_INTTYPES_H=1 -DHAVE_MEMCPY=1 \
	-DHAVE_STRING_H=1 -DHAVE_STRINGS_H=1 -DHAVE_SYS_STAT_H=1 -DHAVE_SYS_TYPES_H=1 \
	-DHAVE_LRINTF=1 -DAPPLY_DRC -DPACKAGE_VERSION=\"2.11.2\" $(FAAD2_INC)
OPUS_CFLAGS := $(TARGET_ARCH_CFLAGS) -w -DOPUS_BUILD -DVAR_ARRAYS -DHAVE_LRINTF=1 \
	-DHAVE_LRINT=1 -DFIXED_POINT=1 $(OPUS_INC)
OGG_CFLAGS := $(TARGET_ARCH_CFLAGS) -w $(OPUSFILE_ALLOC_FLAGS) \
	-I$(OGG_CONFIG_DIR) -I$(OGG_DIR)/include
OPUSFILE_CFLAGS := $(TARGET_ARCH_CFLAGS) -w -DOP_HAVE_LRINTF=1 $(OPUSFILE_ALLOC_FLAGS) \
	-I$(OPUSFILE_DIR)/include -I$(OPUS_DIR)/include -I$(OGG_CONFIG_DIR) -I$(OGG_DIR)/include

LVGL_SRCS := $(sort $(shell find $(LVGL_DIR)/src -name '*.c'))
HOST_LVGL_OBJS := $(patsubst $(LVGL_DIR)/src/%.c,$(BUILD_HOST)/lvgl/%.o,$(LVGL_SRCS))
TARGET_LVGL_OBJS := $(patsubst $(LVGL_DIR)/src/%.c,$(BUILD_TARGET)/lvgl/%.o,$(LVGL_SRCS))

# LVGL 9.5 removed the upstream XML engine. Compas's LVGL 9.4 backport is
# vendored under third_party/lv_xml (Expat is bundled inside it).
LV_XML_DIR := third_party/lv_xml
LV_XML_SRCS := $(sort $(filter-out %/lv_xml_test.c %/xmltok_impl.c %/xmltok_ns.c, \
	$(shell find $(LV_XML_DIR)/src -name '*.c')))
LV_XML_CFLAGS := -Os -I$(LVGL_DIR)/src/others/translation
HOST_LV_XML_OBJS := $(patsubst $(LV_XML_DIR)/src/%.c,$(BUILD_HOST)/lv_xml/%.o,$(LV_XML_SRCS))
TARGET_LV_XML_OBJS := $(patsubst $(LV_XML_DIR)/src/%.c,$(BUILD_TARGET)/lv_xml/%.o,$(LV_XML_SRCS))

TINYALSA_SRCS := $(sort $(shell find third_party/tinyalsa/src -name '*.c'))
TARGET_TINYALSA_OBJS := $(patsubst third_party/tinyalsa/src/%.c,$(BUILD_TARGET)/tinyalsa/%.o,$(TINYALSA_SRCS))

MPEG2_DIR := third_party/libmpeg2
MPEG2_SRCS := $(MPEG2_DIR)/decode.c $(MPEG2_DIR)/header.c $(MPEG2_DIR)/idct.c \
	$(MPEG2_DIR)/motion_comp.c $(MPEG2_DIR)/motion_comp_c.c $(MPEG2_DIR)/slice.c
MPEG2_HOST_CFLAGS := -O2 -g -w
MPEG2_TARGET_CFLAGS := $(TARGET_ARCH_CFLAGS) -w
MPEG2_HOST_OBJS := $(patsubst $(MPEG2_DIR)/%.c,$(BUILD_HOST)/third_party/libmpeg2/%.o,$(MPEG2_SRCS))
MPEG2_TARGET_OBJS := $(patsubst $(MPEG2_DIR)/%.c,$(BUILD_TARGET)/third_party/libmpeg2/%.o,$(MPEG2_SRCS))
VIDEO_HOST_OBJS := $(BUILD_HOST)/video/shelf_mpegps.o $(BUILD_HOST)/video/shelf_mpeg2_alloc.o \
	$(BUILD_HOST)/tools/test_video_mpeg1.o
VIDEO_TARGET_OBJS := $(BUILD_TARGET)/video/shelf_mpegps.o $(BUILD_TARGET)/video/shelf_mpeg2_alloc.o \
	$(BUILD_TARGET)/tools/test_video_mpeg1.o
VIDEO_PLAYER_SRCS := src/video/shelf_mpegps.c src/video/shelf_mpeg2_alloc.c \
	src/video/shelf_video_main.c src/emu/emu_font.c src/shelf_audioc.c src/shelf_log.c \
	src/shelf_ui_config.c src/shelf_i18n.c
HOST_VIDEO_PLAYER_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(VIDEO_PLAYER_SRCS))
TARGET_VIDEO_PLAYER_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(VIDEO_PLAYER_SRCS))

HOST_CJSON := $(BUILD_HOST)/cjson/cJSON.o
TARGET_CJSON := $(BUILD_TARGET)/cjson/cJSON.o

UI_COMMON_SRCS := src/shelf_log.c src/shelf_apps.c src/shelf_app_registry.c \
	src/shelf_storage.c src/shelf_audio.c src/shelf_sdb.c src/shelf_oobe.c src/shelf_audioc.c src/shelf_eq.c \
	src/shelf_artist.c src/shelf_database.c src/shelf_ui_config.c src/shelf_i18n.c src/shelf_persist.c src/shelf_services.c src/shelf_embedded.c src/shelf_lyrics.c src/shelf_lyrics_view.c \
	src/shelf_music_style.c src/shelf_blur.c src/shelf_drawer.c src/shelf_vol_hud.c src/shelf_widgets.c src/shelf_fx_ui.c \
	src/shelf_power.c src/shelf_battery.c src/shelf_keys.c src/shelf_ime.c \
	src/shelf_notes.c src/shelf_clock.c src/shelf_video_launcher.c src/shelf_wps.c src/shelf_wps_xml.c \
	src/shelf_cover.c src/shelf_cover_pak.c src/shelf_bt_avrcp.c src/shelf_image.c src/shelf_gallery.c src/shelf_wallpaper.c \
	src/shelf_lockscreen.c \
	src/shelf_net.c src/shelf_wifi.c src/shelf_bt.c src/shelf_otg.c \
	src/shelf_http.c src/shelf_pkg.c src/shelf_update.c src/shelf_uninstall.c src/shelf_multiboot.c src/shelf_airplay.c src/shelf_dlna.c src/shelf_media.c src/shelf_miniapp.c src/shelf_receivers.c src/shelf_adb.c src/shelf_mass_storage.c src/shelf_mtp.c src/shelf_usb_dac.c src/shelf_usb_hid.c src/shelf_timezone.c src/shelf_dlna_media.c \
	src/shelf_ui.c src/shelf_music_ui.c src/shelf_eq_ui.c src/shelf_icon.c \
	src/calculator_engine.c src/shelf_notify.c src/shelf_notify_ui.c \
	src/app_calculator.c src/app_notes.c src/app_settings.c \
	src/app_files.c src/app_clock.c src/app_video.c src/app_gallery.c \
	src/shelf_pymo.c src/app_pymo.c src/shelf_ons.c src/app_ons.c src/app_netsurf.c src/app_web.c src/app_store.c \
	src/app_notif_demo.c src/shelf_license_data.c src/shelf_tab_transition.c
HOST_UI_SRCS := $(UI_COMMON_SRCS) src/main_preview.c
TARGET_UI_SRCS := $(UI_COMMON_SRCS) src/main_target.c

AUDIOD_SRCS := src/shelf_log.c src/shelf_eq.c src/shelf_dsp.c src/shelf_audiod.c
HOST_AUDIOD_SRCS := $(AUDIOD_SRCS) src/shelf_aout_null.c
TARGET_AUDIOD_SRCS := $(AUDIOD_SRCS) src/shelf_aout_tinyalsa.c
TARGET_TEST_AUDIOD_SRCS := $(AUDIOD_SRCS) src/shelf_aout_null.c

MUSICD_SRCS := src/shelf_log.c src/shelf_audio.c src/shelf_sdb.c src/shelf_audioc.c src/shelf_tags.c \
	src/shelf_aiff.c src/shelf_library.c src/shelf_music.c src/vorbis_decoder.c \
	src/alac_decoder.c src/mp4_demux.c
TARGET_DECODER_SRCS := src/aac_decoder.c src/opus_decoder.c src/opusfile_alloc.c
HOST_MUSICD_SRCS := $(MUSICD_SRCS)
TARGET_MUSICD_SRCS := $(MUSICD_SRCS) $(TARGET_DECODER_SRCS)
TARGET_TEST_MUSICD_SRCS := $(TARGET_MUSICD_SRCS)
STB_VORBIS_SRC := third_party/stb_vorbis/stb_vorbis.c
STB_VORBIS_OBJ_HOST := $(BUILD_HOST)/stb_vorbis.o
STB_VORBIS_OBJ_TARGET := $(BUILD_TARGET)/stb_vorbis.o

FAAD2_SRCS := $(sort $(shell find $(FAAD2_DIR)/libfaad -name '*.c'))
OPUS_TARGET_SRCS := $(addprefix $(OPUS_DIR)/,$(OPUS_SOURCES) $(OPUS_SOURCES_FLOAT) \
	$(CELT_SOURCES) $(SILK_SOURCES) $(SILK_SOURCES_FIXED))
OGG_SRCS := $(OGG_DIR)/src/bitwise.c $(OGG_DIR)/src/framing.c
OPUSFILE_SRCS := $(addprefix $(OPUSFILE_DIR)/src/,info.c internal.c opusfile.c stream.c)
FAAD2_OBJS := $(patsubst $(FAAD2_DIR)/libfaad/%.c,$(BUILD_TARGET_THIRD)/faad2/%.o,$(FAAD2_SRCS))
OPUS_OBJS := $(patsubst $(OPUS_DIR)/%.c,$(BUILD_TARGET_THIRD)/opus/%.o,$(OPUS_TARGET_SRCS))
OGG_OBJS := $(patsubst $(OGG_DIR)/src/%.c,$(BUILD_TARGET_THIRD)/libogg/%.o,$(OGG_SRCS))
OPUSFILE_OBJS := $(patsubst $(OPUSFILE_DIR)/src/%.c,$(BUILD_TARGET_THIRD)/opusfile/%.o,$(OPUSFILE_SRCS))
TARGET_DECODER_LIBS := $(FAAD2_OBJS) $(OPUS_OBJS) $(OGG_OBJS) $(OPUSFILE_OBJS)

DBUS_SRCS := $(filter-out %-win.c %-win32.c %wince-glue.c $(DBUS_DIR)/dbus/dbus-server%.c \
	$(DBUS_DIR)/dbus/dbus-spawn-unix.c $(DBUS_DIR)/dbus/dbus-test%.c \
	$(DBUS_DIR)/dbus/dbus-uuidgen.c $(DBUS_DIR)/dbus/dbus-pollable-set-epoll.c \
	$(DBUS_DIR)/dbus/dbus-message-util.c, \
	$(sort $(shell find $(DBUS_DIR)/dbus -maxdepth 1 -name '*.c')))
DBUS_CFLAGS := $(TARGET_ARCH_CFLAGS) -O2 -w -D_GNU_SOURCE -DDBUS_COMPILATION \
	-DDBUS_STATIC_BUILD -I$(DBUS_CONFIG_DIR) -I$(DBUS_DIR)
TARGET_DBUS_OBJS := $(patsubst $(DBUS_DIR)/dbus/%.c,$(BUILD_TARGET)/third_party/dbus/%.o,$(DBUS_SRCS))

JPEG_SRCS := $(addprefix $(JPEG_DIR)/, jcapimin.c jcapistd.c jcarith.c jccoefct.c jccolor.c \
	jcdctmgr.c jchuff.c jcinit.c jcmainct.c jcmarker.c jcmaster.c jcparam.c \
	jcprepct.c jcsample.c jdapimin.c jdapistd.c jdatasrc.c jdcoefct.c jdcolor.c \
	jddctmgr.c jdhuff.c jdinput.c jdmainct.c jdmarker.c jdmaster.c jdmerge.c \
	jdpostct.c jdsample.c jdtrans.c jdarith.c jaricom.c jcomapi.c jerror.c jmemmgr.c jmemnobs.c \
	jutils.c jidctint.c jidctfst.c jidctflt.c jfdctint.c jfdctfst.c jfdctflt.c jquant1.c jquant2.c)
JPEG_CFLAGS := $(TARGET_ARCH_CFLAGS) -O2 -w -I$(JPEG_CONFIG_DIR) -I$(JPEG_DIR)
TARGET_JPEG_OBJS := $(patsubst $(JPEG_DIR)/%.c,$(BUILD_TARGET)/third_party/jpeg/%.o,$(JPEG_SRCS))

HOST_UI_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(HOST_UI_SRCS))
TARGET_UI_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_UI_SRCS))
HOST_AUDIOD_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(HOST_AUDIOD_SRCS))
TARGET_AUDIOD_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_AUDIOD_SRCS))
TARGET_TEST_AUDIOD_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_TEST_AUDIOD_SRCS))
HOST_MUSICD_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(HOST_MUSICD_SRCS))
TARGET_MUSICD_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_MUSICD_SRCS))
TARGET_TEST_MUSICD_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(TARGET_TEST_MUSICD_SRCS))
ALAC_SRCS := third_party/alac/alac.c third_party/alac/alacdec.c
HOST_ALAC_OBJS := $(patsubst third_party/alac/%.c,$(BUILD_HOST)/third_party/alac/%.o,$(ALAC_SRCS))
TARGET_ALAC_OBJS := $(patsubst third_party/alac/%.c,$(BUILD_TARGET)/third_party/alac/%.o,$(ALAC_SRCS))
HOST_SRC_DEPS := $(patsubst src/%.c,$(BUILD_HOST)/%.d,$(sort $(HOST_UI_SRCS) $(HOST_AUDIOD_SRCS) $(HOST_MUSICD_SRCS)))
TARGET_SRC_DEPS := $(patsubst src/%.c,$(BUILD_TARGET)/%.d,$(sort $(TARGET_UI_SRCS) $(TARGET_AUDIOD_SRCS) $(TARGET_TEST_AUDIOD_SRCS) $(TARGET_MUSICD_SRCS)))
-include $(HOST_SRC_DEPS) $(TARGET_SRC_DEPS)

.PHONY: all host target test-daemon video-test clean

all: host target

host: $(BUILD_HOST)/shelf_host $(BUILD_HOST)/shelf-audiod $(BUILD_HOST)/shelf-musicd $(BUILD_HOST)/shelf-video $(BUILD_HOST)/shelf-pymo $(BUILD_HOST)/shelf-ons
target: $(BUILD_TARGET)/shelf $(BUILD_TARGET)/shelf-audiod $(BUILD_TARGET)/shelf-musicd $(BUILD_TARGET)/shelf-video $(BUILD_TARGET)/shelf-pymo $(BUILD_TARGET)/shelf-ons $(BUILD_TARGET)/umtprd
test-daemon: $(BUILD_TARGET)/shelf-audiod_test $(BUILD_TARGET)/shelf-musicd_test
video-test: $(BUILD_HOST)/video_test $(BUILD_TARGET)/video_test

$(BUILD_HOST)/lvgl/%.o: $(LVGL_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/lvgl/%.o: $(LVGL_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/lv_xml/%.o: $(LV_XML_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $(LV_XML_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/lv_xml/%.o: $(LV_XML_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) $(LV_XML_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/tinyalsa/%.o: third_party/tinyalsa/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(STB_VORBIS_OBJ_HOST): $(STB_VORBIS_SRC)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(STB_VORBIS_OBJ_TARGET): $(STB_VORBIS_SRC)
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/third_party/libmpeg2/%.o: $(MPEG2_DIR)/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(MPEG2_HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/third_party/libmpeg2/%.o: $(MPEG2_DIR)/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(MPEG2_TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/tools/%.o: tools/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/tools/%.o: tools/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_TARGET_THIRD)/faad2/%.o: $(FAAD2_DIR)/libfaad/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(FAAD2_CFLAGS) -c $< -o $@

$(BUILD_TARGET_THIRD)/opus/%.o: $(OPUS_DIR)/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(OPUS_CFLAGS) -c $< -o $@

$(BUILD_TARGET_THIRD)/libogg/%.o: $(OGG_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(OGG_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/third_party/opusfile/%.o: $(OPUSFILE_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(OPUSFILE_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/third_party/dbus/%.o: $(DBUS_DIR)/dbus/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(DBUS_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/third_party/jpeg/%.o: $(JPEG_DIR)/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(JPEG_CFLAGS) -c $< -o $@

# uMTP-Responder: static userspace MTP responder (GPLv3, see third_party/umtprd).
$(BUILD_TARGET)/third_party/umtprd/%.o: $(UMTPRD_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(UMTPRD_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/umtprd: $(UMTPRD_TARGET_OBJS)
	@mkdir -p $(dir $@)
	$(TARGET_CC) -o $@ $^ -lpthread -lrt -static -s

$(BUILD_HOST)/cjson/cJSON.o: $(CJSON_DIR)/cJSON.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(BUILD_HOST)/third_party/alac/%.o: third_party/alac/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -w -Ithird_party/alac -c $< -o $@

$(BUILD_TARGET)/third_party/alac/%.o: third_party/alac/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -w -Ithird_party/alac -c $< -o $@

$(BUILD_TARGET)/cjson/cJSON.o: $(CJSON_DIR)/cJSON.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_TARGET)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -MMD -MP -c $< -o $@

$(BUILD_HOST)/cpymo/%.o: $(CPYMO_DIR)/cpymo/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(CPYMO_HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/cpymo/%.o: $(CPYMO_DIR)/cpymo/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(CPYMO_TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/emu/%.o: src/emu/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(PYMO_HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/emu/%.o: src/emu/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(PYMO_TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/shelf_http.o: src/shelf_http.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -DSHELF_HAVE_CURL -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_http.o: src/shelf_http.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -DSHELF_HAVE_CURL -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_image.o: src/shelf_image.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -DSHELF_HAVE_LIBPNG -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_image.o: src/shelf_image.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -DSHELF_HAVE_LIBPNG -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_miniapp.o: src/shelf_miniapp.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_miniapp.o: src/shelf_miniapp.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_pkg.o: src/shelf_pkg.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_pkg.o: src/shelf_pkg.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_update.o: src/shelf_update.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_update.o: src/shelf_update.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_uninstall.o: src/shelf_uninstall.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_uninstall.o: src/shelf_uninstall.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_multiboot.o: src/shelf_multiboot.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -I$(NS_DEPS_HOST)/include -MMD -MP -c $< -o $@

$(BUILD_TARGET)/shelf_multiboot.o: src/shelf_multiboot.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) -I$(NS_DEPS_MIPS)/include -MMD -MP -c $< -o $@

$(BUILD_HOST)/shelf_host: $(HOST_UI_OBJS) $(HOST_LVGL_OBJS) $(HOST_LV_XML_OBJS) $(HOST_CJSON)
	$(HOST_CC) -o $@ $^ -L$(NS_DEPS_HOST)/lib -lqjs -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lpng16 -lz $(HOST_LDFLAGS)

$(BUILD_HOST)/shelf-audiod: $(HOST_AUDIOD_OBJS)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_HOST)/shelf-musicd: $(HOST_MUSICD_OBJS) $(STB_VORBIS_OBJ_HOST) $(HOST_ALAC_OBJS)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf: $(TARGET_UI_OBJS) $(TARGET_LVGL_OBJS) $(TARGET_LV_XML_OBJS) $(TARGET_CJSON) $(TARGET_DBUS_OBJS) $(TARGET_JPEG_OBJS)
	$(TARGET_CC) -o $@ $^ -L$(NS_DEPS_MIPS)/lib -lqjs -latomic -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lpng16 -lz $(TARGET_LDFLAGS)

$(BUILD_TARGET)/shelf-audiod: $(TARGET_AUDIOD_OBJS) $(TARGET_TINYALSA_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_TARGET)/shelf-musicd: $(TARGET_MUSICD_OBJS) $(STB_VORBIS_OBJ_TARGET) $(TARGET_DECODER_LIBS) $(TARGET_ALAC_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_TARGET)/shelf-audiod_test: $(TARGET_TEST_AUDIOD_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_TARGET)/shelf-musicd_test: $(TARGET_TEST_MUSICD_OBJS) $(STB_VORBIS_OBJ_TARGET) $(TARGET_DECODER_LIBS) $(TARGET_ALAC_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_HOST)/video_test: $(VIDEO_HOST_OBJS) $(MPEG2_HOST_OBJS)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/video_test: $(VIDEO_TARGET_OBJS) $(MPEG2_TARGET_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_HOST)/shelf-video: $(HOST_VIDEO_PLAYER_OBJS) $(MPEG2_HOST_OBJS)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf-video: $(TARGET_VIDEO_PLAYER_OBJS) $(MPEG2_TARGET_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_HOST)/shelf-pymo: $(PYMO_HOST_OBJS) $(CPYMO_HOST_OBJS)
	$(HOST_CC) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf-pymo: $(PYMO_TARGET_OBJS) $(CPYMO_TARGET_OBJS)
	$(TARGET_CC) -o $@ $^ $(TARGET_LDFLAGS)

$(BUILD_HOST)/onscripter/%.o: $(ONS_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(ONS_HOST_CXXFLAGS) -c $< -o $@

$(BUILD_TARGET)/onscripter/%.o: $(ONS_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(TARGET_CXX) $(ONS_TARGET_CXXFLAGS) -c $< -o $@

$(BUILD_HOST)/emu/ons_main.o: src/emu/ons_main.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(ONS_HOST_CXXFLAGS) -c $< -o $@

$(BUILD_TARGET)/emu/ons_main.o: src/emu/ons_main.cpp
	@mkdir -p $(dir $@)
	$(TARGET_CXX) $(ONS_TARGET_CXXFLAGS) -c $< -o $@

$(BUILD_HOST)/emu/ons_sdl.o: src/emu/ons_sdl.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(ONS_HOST_CFLAGS) -c $< -o $@

$(BUILD_TARGET)/emu/ons_sdl.o: src/emu/ons_sdl.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(ONS_TARGET_CFLAGS) -c $< -o $@

$(BUILD_HOST)/shelf-ons: $(ONS_HOST_OBJS)
	$(HOST_CXX) -o $@ $^ $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf-ons: $(ONS_TARGET_OBJS)
	$(TARGET_CXX) -o $@ $^ $(TARGET_LDFLAGS)

# NetSurf for Shelf (standalone pure HTML/CSS browser with LVGL M3 chrome & IME)
NS_DEPS_HOST ?= /opt/r1-deps/host
NS_DEPS_MIPS ?= /opt/r1-deps/mips
NS_SRCS := src/browser/ns_shelf_main.c src/browser/ns_shelf_plot.c
NS_HOST_OBJS := $(patsubst src/%.c,$(BUILD_HOST)/%.o,$(NS_SRCS)) \
	$(BUILD_HOST)/shelf_log.o $(BUILD_HOST)/shelf_ui_config.o $(BUILD_HOST)/shelf_i18n.o $(BUILD_HOST)/shelf_ime.o $(BUILD_HOST)/shelf_icon.o
NS_TARGET_OBJS := $(patsubst src/%.c,$(BUILD_TARGET)/%.o,$(NS_SRCS)) \
	$(BUILD_TARGET)/shelf_log.o $(BUILD_TARGET)/shelf_ui_config.o $(BUILD_TARGET)/shelf_i18n.o $(BUILD_TARGET)/shelf_ime.o $(BUILD_TARGET)/shelf_icon.o
NS_INC_COMMON := -Isrc -Isrc/browser
NS_LIBS_COMMON := -Wl,--start-group -lnetsurfcore -lcss -ldom -lhubbub -lparserutils \
	-lwapcaplet -lnsutils -lnsbmp -lnsgif -lnspsl -lutf8proc -lcurl \
	-lmbedtls -lmbedx509 -lmbedcrypto -lfreetype -lpng16 -ljpeg -lexpat -lz -Wl,--end-group

$(BUILD_HOST)/browser/%.o: src/browser/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $(NS_INC_COMMON) \
		-I$(NS_DEPS_HOST)/include -I$(NS_DEPS_HOST)/include/netsurf-internal \
		-I$(NS_DEPS_HOST)/include/freetype2 -c $< -o $@

$(BUILD_TARGET)/browser/%.o: src/browser/%.c
	@mkdir -p $(dir $@)
	$(TARGET_CC) $(TARGET_CFLAGS) $(NS_INC_COMMON) \
		-I$(NS_DEPS_MIPS)/include -I$(NS_DEPS_MIPS)/include/netsurf-internal \
		-I$(NS_DEPS_MIPS)/include/freetype2 -c $< -o $@

$(BUILD_HOST)/shelf-netsurf: $(NS_HOST_OBJS) $(HOST_LVGL_OBJS)
	$(HOST_CC) -o $@ $^ -L$(NS_DEPS_HOST)/lib $(NS_LIBS_COMMON) $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf-netsurf: $(NS_TARGET_OBJS) $(TARGET_LVGL_OBJS)
	$(TARGET_CC) -o $@ $^ -L$(NS_DEPS_MIPS)/lib $(NS_LIBS_COMMON) $(TARGET_LDFLAGS)

# Shelf Web (LiteHTML 0.9 + QuickJS-NG reusable system WebView / light-app container)
WEB_SRCS := src/web/shelf_web_reader.cpp src/web/shelf_web_engine.cpp src/web/shelf_web_main.cpp
WEB_HOST_OBJS := $(patsubst src/%.cpp,$(BUILD_HOST)/%.o,$(WEB_SRCS)) \
	$(BUILD_HOST)/shelf_log.o $(BUILD_HOST)/shelf_ui_config.o $(BUILD_HOST)/shelf_i18n.o $(BUILD_HOST)/shelf_ime.o $(BUILD_HOST)/shelf_icon.o \
	$(BUILD_HOST)/shelf_keys.o $(BUILD_HOST)/shelf_audioc.o $(BUILD_HOST)/shelf_vol_hud.o
WEB_TARGET_OBJS := $(patsubst src/%.cpp,$(BUILD_TARGET)/%.o,$(WEB_SRCS)) \
	$(BUILD_TARGET)/shelf_log.o $(BUILD_TARGET)/shelf_ui_config.o $(BUILD_TARGET)/shelf_i18n.o $(BUILD_TARGET)/shelf_ime.o $(BUILD_TARGET)/shelf_icon.o \
	$(BUILD_TARGET)/shelf_keys.o $(BUILD_TARGET)/shelf_audioc.o $(BUILD_TARGET)/shelf_vol_hud.o
WEB_CXXFLAGS_COMMON := -std=c++17 -O2 -g -Wall -Wno-sign-compare -DLV_CONF_INCLUDE_SIMPLE \
	-I. -Ilvgl -Ilvgl/src -Isrc -Isrc/web
WEB_LIBS_COMMON := -Wl,--start-group -llitehtml -lgumbo -lqjs -lcurl \
	-lmbedtls -lmbedx509 -lmbedcrypto -lfreetype -lpng16 -ljpeg -lz -Wl,--end-group

$(BUILD_HOST)/web/%.o: src/web/%.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) $(WEB_CXXFLAGS_COMMON) -DHOST_PREVIEW \
		-I$(NS_DEPS_HOST)/include -I$(NS_DEPS_HOST)/include/litehtml -I$(NS_DEPS_HOST)/include/freetype2 -c $< -o $@

$(BUILD_TARGET)/web/%.o: src/web/%.cpp
	@mkdir -p $(dir $@)
	$(TARGET_CXX) $(TARGET_ARCH_CFLAGS) $(WEB_CXXFLAGS_COMMON) \
		-I$(NS_DEPS_MIPS)/include -I$(NS_DEPS_MIPS)/include/litehtml -I$(NS_DEPS_MIPS)/include/freetype2 -c $< -o $@

$(BUILD_HOST)/shelf-web: $(WEB_HOST_OBJS) $(HOST_LVGL_OBJS)
	$(HOST_CXX) -o $@ $^ -L$(NS_DEPS_HOST)/lib $(WEB_LIBS_COMMON) $(HOST_LDFLAGS)

$(BUILD_TARGET)/shelf-web: $(WEB_TARGET_OBJS) $(TARGET_LVGL_OBJS)
	$(TARGET_CXX) -o $@ $^ -L$(NS_DEPS_MIPS)/lib $(WEB_LIBS_COMMON) $(TARGET_LDFLAGS) -latomic

clean:
	rm -rf $(BUILD_HOST) $(BUILD_TARGET)
