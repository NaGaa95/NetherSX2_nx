#---------------------------------------------------------------------------------
# NetherSX2 launcher -- standalone SDL2 GUI .nro that writes nethersx2.ini and
# chainloads the chosen emulator binary (NetherSX2_nx_dk.nro / _gl.nro / _vk.nro) via
# envSetNextLoad. Kept OUT of the emulator source tree so its SDL2/Mesa link
# never touches libemucore. Based on the devkitPro switch sdl2-demo template.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET		:=	NetherSX2
BUILD		:=	build
SOURCES		:=	source ../source/switch
DATA		:=	data
INCLUDES	:=	include ../source/switch \
			dependencies/build/_deps/libsmb2-src/include \
			dependencies/build/_deps/libusbhsfs-src/include
ROMFS		:=	romfs		# bundles the emulator cores (cores/emucore_*.so)

APP_TITLE	:=	NetherSX2
APP_AUTHOR	:=	naga
APP_VERSION	:=	1.4.3
RELEASE_VERSION	?=	$(APP_VERSION)

#---------------------------------------------------------------------------------
ARCH	:=	-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
LTOFLAGS := -flto=auto -fuse-linker-plugin

PKGS	:=	sdl2 SDL2_ttf SDL2_image libcurl

CFLAGS	:=	`$(PREFIX)pkg-config --cflags $(PKGS)` -Wall -Wextra -O3 -DNDEBUG $(LTOFLAGS) \
			-ffunction-sections -fdata-sections -fno-ident \
			-ffile-prefix-map=$(CURDIR)=. -fmacro-prefix-map=$(CURDIR)=. \
			$(ARCH) $(DEFINES)
CFLAGS	+=	$(INCLUDE) -D__SWITCH__ -D_GNU_SOURCE -D_LARGEFILE64_SOURCE -D_FILE_OFFSET_BITS=64 \
			-DNETHERSX2_VERSION='"$(APP_VERSION)"' \
			-DNETHERSX2_RELEASE_VERSION='"$(RELEASE_VERSION)"'

CXXFLAGS	:= $(CFLAGS) -fno-rtti -std=gnu++20

ASFLAGS	:=	$(ARCH)
LDFLAGS	=	-specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) $(LTOFLAGS) -Wl,-Map,$(notdir $*.map) \
			-Wl,--gc-sections -Wl,--build-id=none

# SDL2_image (covers) + libcurl (SteamGridDB; libnx TLS backend, no cacert needed) +
# turbojpeg (forwarder NACP icon encoding).
STORAGE_LIBS := $(TOPDIR)/dependencies/build/_deps/libsmb2-build/lib/libsmb2.a \
				$(TOPDIR)/dependencies/build/_deps/libusbhsfs-build/liblibusbhsfs.a \
				$(PORTLIBS)/lib/libntfs-3g.a
LIBS	:=	$(STORAGE_LIBS) `$(PREFIX)pkg-config --libs $(PKGS)` -lturbojpeg -lz -lGLESv2 -lnx

#---------------------------------------------------------------------------------
# The launcher links stock switch-mesa 20.1.0, the EGL that devkitPro's SDL2 is built against: build_all.sh stages it
# from the pacman cache, so a unified Mesa SDK installed over portlibs/switch never reaches the launcher.
STAGED_MESA20 := $(TOPDIR)/../out/launcher_mesa20/opt/devkitpro/portlibs/switch
ifneq ($(wildcard $(STAGED_MESA20)/lib/libGLESv2.a),)
LAUNCHER_MESA20_ROOT ?= $(STAGED_MESA20)
else
LAUNCHER_MESA20_ROOT ?= $(PORTLIBS)
endif

LIBDIRS	:= $(LAUNCHER_MESA20_ROOT) $(PORTLIBS) $(LIBNX)

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(filter-out SwitchStorageBridge.cpp,$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp))))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ and libEGL dependent projects
#---------------------------------------------------------------------------------
export LD	:=	$(CXX)

export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES))
export OFILES_SRC	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES 	:=	$(OFILES_BIN) $(OFILES_SRC)
export HFILES_BIN	:=	$(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

ifeq ($(strip $(ICON)),)
	icons := $(wildcard *.jpg)
	ifneq (,$(findstring $(TARGET).jpg,$(icons)))
		export APP_ICON := $(TOPDIR)/$(TARGET).jpg
	else
		ifneq (,$(findstring icon.jpg,$(icons)))
			export APP_ICON := $(TOPDIR)/icon.jpg
		endif
	endif
else
	export APP_ICON := $(TOPDIR)/$(ICON)
endif

ifeq ($(strip $(NO_ICON)),)
	export NROFLAGS += --icon=$(APP_ICON)
endif

ifeq ($(strip $(NO_NACP)),)
	export NROFLAGS += --nacp=$(CURDIR)/$(TARGET).nacp
endif

ifneq ($(strip $(ROMFS)),)
	export NROFLAGS += --romfsdir=$(CURDIR)/$(ROMFS)
endif

ifneq ($(APP_TITLEID),)
	export NACPFLAGS += --titleid=$(APP_TITLEID)
endif

.PHONY: $(BUILD) clean all forwarder-assets

#---------------------------------------------------------------------------------
all: forwarder-assets $(BUILD)

forwarder-assets:
	@$(MAKE) --no-print-directory -C $(TOPDIR)/fwd

$(TOPDIR)/romfs/forwarder-icon.jpg: $(APP_ICON)
	@cp "$<" "$@"

$(BUILD): forwarder-assets $(TOPDIR)/romfs/forwarder-icon.jpg
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf

#---------------------------------------------------------------------------------
else
.PHONY:	all

DEPENDS	:=	$(OFILES:.o=.d)

#---------------------------------------------------------------------------------
all	:	$(OUTPUT).nro

ifeq ($(strip $(NO_NACP)),)
$(OUTPUT).nro	:	$(OUTPUT).elf $(OUTPUT).nacp
else
$(OUTPUT).nro	:	$(OUTPUT).elf
endif

romfs_dependencies = $(foreach entry,$(wildcard $(1)/*),$(entry) $(call romfs_dependencies,$(entry)))
ifneq ($(strip $(ROMFS)),)
$(OUTPUT).nro : $(TOPDIR)/$(strip $(ROMFS)) $(call romfs_dependencies,$(TOPDIR)/$(strip $(ROMFS)))
endif
$(OUTPUT).nro : $(TOPDIR)/Makefile

# Relink when the prebuilt storage archives change, not only on source edits.
$(OUTPUT).elf	:	$(OFILES) $(STORAGE_LIBS)

$(OFILES_SRC)	: $(HFILES_BIN) $(TOPDIR)/Makefile

%.bin.o	%_bin.h :	%.bin
	@echo $(notdir $<)
	@$(bin2o)

-include $(DEPENDS)

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------
