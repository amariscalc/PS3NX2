# SPDX-License-Identifier: MIT
.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error Please set DEVKITPRO)
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules
TARGET := PS3NX2
BUILD := build
SOURCES := source
DATA :=
INCLUDES := include
WITH_RPCS3 ?= 1
WITH_DRAKO3D ?= 0
BUILD_CONFIG := rpcs3=$(WITH_RPCS3);drako3d=$(WITH_DRAKO3D)
ifeq ($(WITH_RPCS3),1)
INCLUDES += third_party/rpcs3 third_party/rpcs3/rpcs3
DEFINES += -DPS3NX2_RPCS3
endif
ifeq ($(WITH_DRAKO3D),1)
DEFINES += -DPS3NX2_DRAKO3D
endif
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
CFLAGS := -std=c11 -O2 -g -Wall -Wextra -ffunction-sections $(ARCH) $(DEFINES) $(INCLUDE) -D__SWITCH__
CXXFLAGS := $(filter-out -std=c11,$(CFLAGS)) -std=gnu++23 -fno-rtti -fno-exceptions
ASFLAGS := -g $(ARCH)
LDFLAGS := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS := -lnx
LIBDIRS := $(PORTLIBS) $(LIBNX)
ifeq ($(WITH_DRAKO3D),1)
LIBDIRS := $(TOPDIR)/third_party/drako3d $(LIBDIRS)
LIBS := -ldrako3dd -lnx
DRAKO_DEP := drako3d-static
endif
NO_ICON := 1
APP_TITLE := PS3NX2
APP_AUTHOR := @amariscalc
APP_VERSION := 0.1.4
ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT := $(CURDIR)/$(TARGET)
export TOPDIR := $(CURDIR)
export VPATH := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)
CFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
ifneq ($(WITH_RPCS3),1)
CPPFILES := $(filter-out rpcs3_ppu.cpp,$(CPPFILES))
endif
ifneq ($(WITH_DRAKO3D),1)
CFILES := $(filter-out drako_transfer.c,$(CFILES))
endif
export LD := $(if $(or $(strip $(CPPFILES)),$(filter 1,$(WITH_DRAKO3D))),$(CXX),$(CC))
export OFILES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_TITLE APP_AUTHOR APP_VERSION NO_ICON
export NROFLAGS += --nacp=$(CURDIR)/$(TARGET).nacp
.PHONY: all clean $(BUILD) drako3d-static
all: $(BUILD)
drako3d-static:
	@test -f third_party/drako3d/Makefile || { echo "Initialize Drako3D submodule first"; exit 1; }
	$(MAKE) --no-print-directory -C third_party/drako3d GPU_ARCH=ampere lib/libdrako3dd.a
$(BUILD): $(DRAKO_DEP)
ifeq ($(WITH_RPCS3),1)
	@test -f third_party/rpcs3/rpcs3/Emu/Cell/PPUOpcodes.h || { echo "Initialize RPCS3 submodule first"; exit 1; }
endif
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
$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf: $(OFILES)
-include $(OFILES:.o=.d)
endif
