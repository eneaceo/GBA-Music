#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

include $(DEVKITARM)/gba_rules

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# INCLUDES is a list of directories containing extra header files
# DATA is a list of directories containing binary data
# GRAPHICS is a list of directories containing files to be processed by grit
#
# All directories are specified relative to the project directory where
# the makefile is found
#
#---------------------------------------------------------------------------------
TARGET		:= GBA-Music
BUILD		:= build
SOURCES		:= source aas/include
INCLUDES	:= aas/include $(DEVKITPRO)/libtonc/include
DATA		:= data
GRAPHICS	:= graphics

#---------------------------------------------------------------------------------
# Album options
# Put the songs (mp3, flac, wav, ogg, m4a...) and the cover image in the Album
# folder: make converts them into AAS_Data and graphics/background.png with ffmpeg.
#
# Album title and group name, from the command line:
#     make TITLE="My album" GROUP="My group"
# or written here to keep them for every build (the command line wins).
# Empty: the album and artist tags of the songs, or the group name as title.
#---------------------------------------------------------------------------------
TITLE		?=
GROUP		?=

# Extra options for Scripts/Album2GBA.py, which make runs before every build to
# import the Album folder and regenerate source/Album.h from the songs in AAS_Data
ALBUM_ARGS	:=

# The values go between single quotes for the shell (a ' inside is escaped)
shell_quote = '$(subst ','\'',$(1))'
ALBUM_ARGS	+= $(if $(strip $(TITLE)),--title $(call shell_quote,$(TITLE)))
ALBUM_ARGS	+= $(if $(strip $(GROUP)),--group $(call shell_quote,$(GROUP)))

# ffmpeg converts the Album folder. Found automatically (PATH and the usual Windows
# install folders), override it with make FFMPEG=/path/to/ffmpeg
FFMPEG		?=

# Python used to run the scripts. Found automatically, override it with
# make PYTHON=/path/to/python if it isn't in the PATH of your shell.
# conv2aas converts the songs, use the Windows build on Windows
# (the devkitPro MSYS2 shell doesn't always define OS, so check uname too)
UNAME_S := $(shell uname -s 2>/dev/null)
WINDOWS :=
ifeq ($(OS),Windows_NT)
	WINDOWS := 1
else ifneq ($(filter MINGW% MSYS% CYGWIN%,$(UNAME_S)),)
	WINDOWS := 1
endif

CONV2AAS_FILE := conv2aas
ifdef WINDOWS
	CONV2AAS_FILE := conv2aas.exe
endif

ifeq ($(origin PYTHON),undefined)
PYTHON := $(firstword $(foreach cmd,py python3 python,$(shell command -v $(cmd) 2>/dev/null)))
# The devkitPro MSYS2 shell doesn't see the Windows PATH: look in the default install folders
ifeq ($(strip $(PYTHON)),)
ifdef WINDOWS
WIN_USER := $(shell whoami 2>/dev/null)
PYTHON := $(firstword $(wildcard /c/Windows/py.exe \
			/c/Users/$(WIN_USER)/AppData/Local/Programs/Python/Launcher/py.exe \
			/c/Users/$(WIN_USER)/AppData/Local/Programs/Python/Python3*/python.exe))
endif
endif
endif

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH	:=	-mthumb -mthumb-interwork

ifeq ($(DEBUG),1)
	CFLAGS := -gdwarf-2 -Wall -mcpu=arm7tdmi -mtune=arm7tdmi $(ARCH)
else
	CFLAGS:= -g -Wall -O3 -mcpu=arm7tdmi -mtune=arm7tdmi -fomit-frame-pointer -ffast-math $(ARCH)
endif

CFLAGS	+=	$(INCLUDE)

CXXFLAGS	:=	$(CFLAGS) -fno-rtti -fno-exceptions

ASFLAGS	:=	-g $(ARCH)
LDFLAGS	=	-g $(ARCH) -Wl,-Map,$(notdir $*.map)

#---------------------------------------------------------------------------------
# any extra libraries we wish to link with the project
#---------------------------------------------------------------------------------
LIBS := -ltonc -lAAS


#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS	:=	$(DEVKITPRO)/libtonc $(CURDIR)/aas

#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------


ifneq ($(BUILDDIR), $(CURDIR))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
					$(foreach dir,$(DATA),$(CURDIR)/$(dir)) \
					$(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))
PNGFILES	:=	$(foreach dir,$(GRAPHICS),$(notdir $(wildcard $(dir)/*.png)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
#---------------------------------------------------------------------------------
	export LD	:=	$(CC)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
	export LD	:=	$(CXX)
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

export OFILES_BIN := $(addsuffix .o,$(BINFILES))

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)

export OFILES_GRAPHICS := $(PNGFILES:.png=.o)

export OFILES := $(OFILES_BIN) $(OFILES_GRAPHICS) $(OFILES_SOURCES) $(CURDIR)/AAS_Data.o

export HFILES := $(PNGFILES:.png=.h) $(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-iquote $(CURDIR)/$(dir)) \
					$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
					-I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

# Songs: conv2aas reads every .raw/.wav/.mod in AAS_Data. The folder itself is a
# dependency too, so adding, removing or renaming a song also rebuilds them.
SONG_FILES := $(wildcard AAS_Data/*.raw AAS_Data/*.wav AAS_Data/*.mod)

.PHONY: $(BUILD) clean album compile

#---------------------------------------------------------------------------------
# album runs first: it can create, rename or remove songs and create
# graphics/background.png. This make listed AAS_Data and graphics before that, so
# the songs and the program are built by new makes, which list them again.
$(BUILD): album
	@$(MAKE) --no-print-directory AAS_Data.o
	@$(MAKE) --no-print-directory compile

compile:
	@[ -d $(BUILD) ] || mkdir -p $(BUILD)
	@$(MAKE) BUILDDIR=`cd $(BUILD) && pwd` --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).elf $(TARGET).gba $(TARGET).sav AAS_Data.o AAS_Data.s AAS_Data.h

#---------------------------------------------------------------------------------
# Regenerates source/Album.h (the script only rewrites it when something changed)
album:
ifeq ($(strip $(PYTHON)),)
	@echo "[WARNING]: Python not found, source/Album.h was not updated."
	@echo "           Run 'py Scripts/Album2GBA.py' by hand or use 'make PYTHON=<path to python>'."
	@test -f source/Album.h || { echo "[ERROR]: source/Album.h doesn't exist"; exit 1; }
else
	@$(PYTHON) Scripts/Album2GBA.py $(ALBUM_ARGS) $(if $(strip $(FFMPEG)),--ffmpeg "$(FFMPEG)")
endif

#---------------------------------------------------------------------------------
# Only converts the songs again when they change
AAS_Data.o: AAS_Data $(SONG_FILES)
	$(CURDIR)/$(CONV2AAS_FILE) $(CURDIR)/AAS_Data
	$(AS) $(ASFLAGS) -o $@ AAS_Data.s

#---------------------------------------------------------------------------------
else

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------

$(OUTPUT).gba	:	$(OUTPUT).elf

$(OUTPUT).elf	:	$(OFILES)

$(OFILES_SOURCES) : $(HFILES)

#---------------------------------------------------------------------------------
# grit converts every graphics/<name>.png into <name>.s + <name>.h using the
# options in graphics/<name>.grit
#---------------------------------------------------------------------------------
# Keep the generated .s/.h, otherwise make deletes them and rebuilds everything every time
.PRECIOUS: %.s %.h

%.s %.h	: %.png %.grit
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@grit $< -fts -o$*

#---------------------------------------------------------------------------------
# The bin2o rule should be copied and modified
# for each extension used in the data directories
#---------------------------------------------------------------------------------

#---------------------------------------------------------------------------------
# This rule links in binary data with the .bin extension
#---------------------------------------------------------------------------------
%.bin.o	%_bin.h :	%.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)



-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------