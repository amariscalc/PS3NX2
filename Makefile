# SPDX-License-Identifier: MIT
.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error Please set DEVKITPRO)
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules
TARGET := PS3NX2
APP_VERSION := 0.5.0-alpha.17
# Shown in the reports of every run. Packaging in a container without git passes it in.
COMMIT ?= $(shell git -c safe.directory='*' rev-parse --short=12 HEAD 2>/dev/null || echo unknown)
DEFINES += -DPS3NX2_VERSION=\"$(APP_VERSION)\" -DPS3NX2_COMMIT=\"$(COMMIT)\"
BUILD := build
SOURCES := source
DATA :=
INCLUDES := include
WITH_RPCS3 ?= 1
WITH_DRAKO3D ?= 0
WITH_UAM2 ?= 0
# libkaihen provides libounce's JIT mapping hooks. Without it jitCreate reports
# JitUnavailable (0x4759) and PS3NX2 uses the predecoded interpreter.
KAIHEN_LIB := $(DEVKITPRO)/portlibs/switch2/lib/libkaihen.a
WITH_KAIHEN ?= $(if $(wildcard $(KAIHEN_LIB)),1,0)
UAM2_LOCAL_ARCHIVE := $(TOPDIR)/third_party/uam2/build-switch2/source/libuam2rt.a
UAM2_ARCHIVE ?= $(if $(wildcard $(UAM2_LOCAL_ARCHIVE)),$(UAM2_LOCAL_ARCHIVE),$(DEVKITPRO)/portlibs/switch2/lib/libuam2rt.a)
# Decoders for cellAdec and cellVdec, built by tools/build_ffmpeg.sh. Without them only LPCM sound is decoded.
FFMPEG_DIR ?= $(TOPDIR)/third_party/ffmpeg-switch2
WITH_FFMPEG ?= $(if $(wildcard $(FFMPEG_DIR)/lib/libavcodec.a),1,0)
BUILD_CONFIG := version=$(APP_VERSION);commit=$(COMMIT);rpcs3=$(WITH_RPCS3);drako3d=$(WITH_DRAKO3D);uam2=$(WITH_UAM2);kaihen=$(WITH_KAIHEN);ffmpeg=$(WITH_FFMPEG);archive=$(if $(filter 1,$(WITH_UAM2)),$(UAM2_ARCHIVE))
ifeq ($(WITH_RPCS3),1)
INCLUDES += third_party/rpcs3 third_party/rpcs3/rpcs3
DEFINES += -DPS3NX2_RPCS3
endif
ifeq ($(WITH_KAIHEN),1)
DEFINES += -DPS3NX2_KAIHEN
endif
ifeq ($(WITH_DRAKO3D),1)
DEFINES += -DPS3NX2_DRAKO3D
ifneq ($(wildcard $(TOPDIR)/build/triangle_data.h),)
DEFINES += -DPS3NX2_SHADERS
endif
endif
ifeq ($(WITH_UAM2),1)
INCLUDES += third_party/uam2/include
DEFINES += -DPS3NX2_UAM2
endif
ifeq ($(WITH_FFMPEG),1)
DEFINES += -DPS3NX2_FFMPEG -I$(FFMPEG_DIR)/include
endif
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
# Guest rounding must not depend on host contraction.
CFLAGS := -std=gnu11 -O2 -ffp-contract=off -g -Wall -Wextra -ffunction-sections $(ARCH) $(DEFINES) $(INCLUDE) -D__SWITCH__
CXXFLAGS := $(filter-out -std=gnu11,$(CFLAGS)) -std=gnu++23 -fno-rtti -fno-exceptions
ASFLAGS := -g $(ARCH)
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS := -lnx -lm
LIBDIRS := $(PORTLIBS) $(LIBNX)
ifeq ($(WITH_DRAKO3D),1)
LIBDIRS := $(TOPDIR)/third_party/drako3d $(LIBDIRS)
LIBS := -ldrako3dd -lnx -lm
DRAKO_DEP := drako3d-static
DRAKO_LINK_DEP := $(TOPDIR)/third_party/drako3d/lib/libdrako3dd.a
endif
ifeq ($(WITH_UAM2),1)
LIBS := $(UAM2_ARCHIVE) $(LIBS)
UAM2_LINK_DEP := $(UAM2_ARCHIVE)
endif
ifeq ($(WITH_FFMPEG),1)
LIBS := $(FFMPEG_DIR)/lib/libavcodec.a $(FFMPEG_DIR)/lib/libavutil.a $(LIBS)
endif
ifeq ($(WITH_KAIHEN),1)
# Named before libounce, whose weak hooks it implements.
LIBS := -lkaihen $(LIBS)
LIBDIRS := $(DEVKITPRO)/portlibs/switch2 $(LIBDIRS)
endif
APP_TITLE := PS3NX2
APP_AUTHOR := @amariscalc
ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT := $(CURDIR)/$(TARGET)
export TOPDIR := $(CURDIR)
export VPATH := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)
CFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
ifneq ($(WITH_RPCS3),1)
CPPFILES := $(filter-out rpcs3_spu.cpp rpcs3_ppu.cpp rpcs3_platform.cpp,$(CPPFILES))
CFILES := $(filter-out rpcs3_platform_tid.c,$(CFILES))
endif
ifneq ($(WITH_DRAKO3D),1)
CFILES := $(filter-out drako_transfer.c,$(CFILES))
endif
ifneq ($(WITH_UAM2),1)
CFILES := $(filter-out uam2_shader.c dksh_validate.c,$(CFILES))
endif
export LD := $(if $(or $(strip $(CPPFILES)),$(filter 1,$(WITH_DRAKO3D) $(WITH_UAM2))),$(CXX),$(CC))
export OFILES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_TITLE APP_AUTHOR APP_VERSION
export NROFLAGS += --icon=$(TOPDIR)/assets/icon.jpg --nacp=$(CURDIR)/$(TARGET).nacp
.PHONY: all clean $(BUILD) drako3d-static
all: $(BUILD)
drako3d-static:
	@test -f third_party/drako3d/Makefile || { echo "Initialize Drako3D submodule first"; exit 1; }
	$(MAKE) --no-print-directory -C third_party/drako3d GPU_ARCH=ampere lib/libdrako3dd.a
$(BUILD): $(DRAKO_DEP)
ifeq ($(WITH_RPCS3),1)
	@test -f third_party/rpcs3/rpcs3/Emu/Cell/PPUOpcodes.h || { echo "Initialize RPCS3 submodule first"; exit 1; }
endif
ifeq ($(WITH_UAM2),1)
	@test -f third_party/uam2/include/uam2rt.h || { echo "Initialize UAM2 submodule first"; exit 1; }
	@test -f "$(UAM2_ARCHIVE)" || { echo "Build libuam2rt first (see docs/UAM2.md): $(UAM2_ARCHIVE)"; exit 1; }
endif
ifneq ($(WITH_KAIHEN),1)
	@echo "libkaihen not found: building without native JIT (sudo dkp-pacman -S libkaihen)"
endif
	@rm -f $(TARGET).nro $(TARGET).nacp # a failed build must not leave an old NRO behind
	@mkdir -p $@
	@if ! test -f $@/.ps3nx2-config || [ "$$(cat $@/.ps3nx2-config)" != "$(BUILD_CONFIG)" ]; then \
		rm -f $@/*.o $@/*.d $(TARGET).nro $(TARGET).elf $(TARGET).nacp; \
		printf '%s\n' "$(BUILD_CONFIG)" > $@/.ps3nx2-config; \
	fi
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	@rm -rf $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf
else
.PHONY: all
all: $(OUTPUT).nro
$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp $(TOPDIR)/assets/icon.jpg
$(OUTPUT).elf: $(OFILES) $(DRAKO_LINK_DEP) $(UAM2_LINK_DEP)
-include $(OFILES:.o=.d)
endif
