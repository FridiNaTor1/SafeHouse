# Sly 2 for the Wii U (Aroma): Sly2-Release built with devkitPPC and wut into sly2.wuhb.
#
#   wiiu/build.sh            (sets DEVKITPRO from the portable toolchain and runs this Makefile)
#
# Output: wiiu/out/sly2.rpx and wiiu/out/sly2.wuhb

.SUFFIXES:
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO")
endif

ROOT    := $(abspath $(CURDIR)/..)
OUT     := $(CURDIR)/out
OBJ     := $(CURDIR)/build
OBJM    := $(shell cygpath -m $(OBJ) 2>/dev/null || echo $(OBJ))
GEN     := $(OBJ)/generated

PREFIX  := $(DEVKITPRO)/devkitPPC/bin/powerpc-eabi-
CC      := $(PREFIX)gcc
CXX     := $(PREFIX)g++
WUT     := $(DEVKITPRO)/wut
ELF2RPL := $(DEVKITPRO)/tools/bin/elf2rpl
WUHBTOOL := $(DEVKITPRO)/tools/bin/wuhbtool
CMAKE   ?= cmake
PYTHON  ?= python

# (copies of up to 96 bytes, a 4x4 matrix or a vertex, inline: each was a call to memcpy)
MACHDEP := -mcpu=750 -meabi -mhard-float -ffunction-sections -fdata-sections -mblock-move-inline-limit=96
DEFINES := -D__WIIU__ -D__WUT__ -DESPRESSO -DGLFW_INCLUDE_NONE -DSLY2N_DEV_ROOT=\"fs:/vol/external01/wiiu/sly2\" \
           -DCANE_HAVE_PROMPT_ATLAS=1 -DCANE_HAVE_GAMECONTROLLERDB=1 \
           -DWANT_RAW_DATA_SECTOR=1 -DWANT_SUBCODE=1 -DVERIFY_BLOCK_CRC=1 -DLOWRAM_TARGET=0
# (FFmpeg's MPEG-2 decoder, for the movies: built by wiiu/ffmpeg.sh)
FFMPEG  ?= $(ROOT)/../sly2-ffmpeg/prefix
INCLUDES := -I$(ROOT)/platform/wiiu/include -I$(ROOT)/Sly2-Release -I$(ROOT)/Libraries/include -I$(ROOT)/platform \
            -I$(ROOT)/platform/render -I$(ROOT)/Libraries/miniz -I$(ROOT)/Libraries/lz4 -I$(ROOT)/Libraries/libchdr/include \
            -I$(ROOT)/assets/prompts -I$(GEN) -I$(GEN)/prompts -isystem $(WUT)/include -isystem $(FFMPEG)/include
OPT     ?= -O2
# (no debug info by default: with -g the objects and the ELF take about 1 GB; DEBUG=-g for a debuggable build)
DEBUG   ?=
# (no folder names of the PC in the program: __FILE__ counts from the root)
ROOTM   := $(shell cygpath -m $(ROOT) 2>/dev/null || echo $(ROOT))
COMMON  := -fmacro-prefix-map=$(ROOTM)/= -fmacro-prefix-map=$(ROOT)/= -include $(ROOT)/platform/wiiu/include/cane_wiiu_prelude.h $(DEBUG) $(OPT) $(MACHDEP) $(DEFINES) $(INCLUDES) -MMD -MP
CFLAGS  := $(COMMON) -std=gnu17 -w
CXXFLAGS := $(COMMON) -std=gnu++20 -fno-strict-aliasing -Wno-invalid-offsetof -ffp-contract=off -Wno-psabi
LDFLAGS := $(DEBUG) $(MACHDEP) -specs=$(WUT)/share/wut.specs -L$(WUT)/lib -Wl,-Map,$(OUT)/sly2.map -Wl,--gc-sections -Wl,--wrap=OSCreateThread
# (the SD card's file calls past Aroma's hooks: platform/wiiu/fsa_direct.cpp)
FSA_WRAPS := FSAOpenFileEx FSACloseFile FSAGetStatFile FSAGetStat FSAReadFile FSAWriteFile FSASetPosFile FSAFlushFile FSATruncateFile \
             FSAOpenDir FSAReadDir FSACloseDir FSAMakeDir FSARemove FSARename
LDFLAGS += $(foreach f,$(FSA_WRAPS),-Wl,--wrap=$(f))

# (the vertex lighting: fused multiply-adds, whose last bit the 8-bit colours do not show)
$(OBJ)/Sly2-Release/light.cpp.o: CXXFLAGS += -ffp-contract=fast

# ---- sources
# The graphics layer: GFX=gx2 (default) platform/wiiu/gl_gx2.cpp, the GL subset on GX2 with CafeGLSL compiling the
# shaders at run time; GFX=stub gl_gx2_stub.cpp, a context that draws nothing (headless tests of the game's logic).
GFX ?= gx2
ifeq ($(GFX),stub)
GFX_SKIP := $(ROOT)/platform/wiiu/gl_gx2.cpp
GFX_EXTRA :=
else
GFX_SKIP := $(ROOT)/platform/wiiu/gl_gx2_stub.cpp
GFX_EXTRA := $(ROOT)/platform/wiiu/gx2/shader_compat.cpp
endif
# (flacfile.cpp is FFmpeg's: platform/wiiu/flacfile_drflac.cpp stands in. cloudsave.cpp and speedrun.cpp are ShadowNet's:
# platform/wiiu/net_stub.cpp, no network)
SLY2_SKIP := flacfile.cpp cloudsave.cpp speedrun.cpp
SLY2_CPP := $(filter-out $(addprefix $(ROOT)/Sly2-Release/,$(SLY2_SKIP)),$(wildcard $(ROOT)/Sly2-Release/*.cpp))
PLATFORM_CPP := $(ROOT)/platform/render/fsr.cpp $(ROOT)/platform/render/texmod.cpp $(ROOT)/platform/render/gl_vertex_storage.cpp \
                $(ROOT)/platform/disc_image.cpp $(ROOT)/assets/prompts/prompt_data.cpp \
                $(filter-out $(GFX_SKIP),$(wildcard $(ROOT)/platform/wiiu/*.cpp)) $(GFX_EXTRA)
CHDR := $(ROOT)/Libraries/libchdr
CHDR_C := $(CHDR)/deps/lzma-26.02/src/LzmaDec.c $(CHDR)/deps/miniz-3.1.2/miniz.c $(CHDR)/deps/zstd-1.5.7/zstddeclib.c \
          $(foreach s,bitstream cdrom chd codec_avhuff codec_cdfl codec_cdlz codec_cdzl codec_cdzs codec_flac codec_huff codec_lzma \
          codec_zlib codec_zstd flac huffman,$(CHDR)/src/libchdr_$(s).c)
LIB_C := $(wildcard $(ROOT)/platform/wiiu/*.c) $(ROOT)/Libraries/glad/glad.c $(ROOT)/Libraries/miniz/miniz.c $(ROOT)/Libraries/lz4/lz4.c $(ROOT)/Libraries/lz4/lz4hc.c

# (object paths mirror the sources under build/)
obj = $(patsubst $(ROOT)/%,$(OBJ)/%.o,$(1))
OBJS := $(call obj,$(SLY2_CPP) $(PLATFORM_CPP) $(LIB_C) $(CHDR_C))

# libchdr's own miniz, renamed apart from Libraries/miniz (cmake/chd.cmake)
CHDR_RENAME := $(foreach s,miniz_def_alloc_func miniz_def_free_func miniz_def_realloc_func mz_adler32 mz_crc32 mz_error mz_free \
               mz_inflate mz_inflateEnd mz_inflateInit mz_inflateInit2 mz_inflateReset mz_uncompress mz_uncompress2 mz_version \
               tinfl_decompress tinfl_decompress_mem_to_callback tinfl_decompress_mem_to_heap tinfl_decompress_mem_to_mem \
               tinfl_decompressor_alloc tinfl_decompressor_free,-D$(s)=cane_chdr_$(s)) \
               -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_STDIO -DMINIZ_NO_TIME

PROMPT_FAMILIES := keyboard playstation xbox nintendo steamdeck steamcontroller ps4 ps5 steamcontroller2026 gamecube switch2 wii \
                   wiiu metaquest valveindex steamframe vivewand pico devices
PROMPT_HEADERS := $(foreach f,$(PROMPT_FAMILIES),$(GEN)/prompts/prompts_$(f)_png.h) $(GEN)/prompts/gamecontrollerdb_txt.h
GENERATED := $(GEN)/embedded_shaders.h $(GEN)/sly2_version.h $(GEN)/sly2n_logo.h $(GEN)/pad_idle.h $(GEN)/pad_idle_bentley.h $(GEN)/pad_idle_murray.h $(PROMPT_HEADERS)

.PHONY: all clean generated
all: $(OUT)/sly2.wuhb

generated: $(GENERATED)

$(GEN)/embedded_shaders.h: $(wildcard $(ROOT)/Sly2-Release/*.vert $(ROOT)/Sly2-Release/*.frag $(ROOT)/Sly2-Release/*.geom)
	@mkdir -p $(GEN)
	$(CMAKE) -DSOURCE=$(ROOT)/Sly2-Release -DOUTPUT=$@ -P $(ROOT)/cmake/embed-shaders.cmake
# (a release's number: the environment variable SAFEHOUSE_VERSION, as the other builds)
CANE_GIT_HASH ?= wiiu
$(GEN)/sly2_version.h:
	@mkdir -p $(GEN)
	$(CMAKE) -DROOT=$(ROOT) -DVERSION=0.6.0 -DHASH=$(CANE_GIT_HASH) -DOUTPUT=$@ -P $(ROOT)/cmake/sly2-version.cmake
$(GEN)/sly2n_logo.h: $(ROOT)/launcher/assets/games/sly2-logo.png
	@mkdir -p $(GEN)
	$(PYTHON) $(ROOT)/cmake/switch_embed.py $@ sly2n_logo_png $<
$(GEN)/pad_idle.h: $(CURDIR)/assets/pad-idle.png
	@mkdir -p $(GEN)
	$(PYTHON) $(ROOT)/cmake/switch_embed.py $@ pad_idle_png $<
$(GEN)/pad_idle_bentley.h: $(CURDIR)/assets/pad-idle-bentley.png
	@mkdir -p $(GEN)
	$(PYTHON) $(ROOT)/cmake/switch_embed.py $@ pad_idle_bentley_png $<
$(GEN)/pad_idle_murray.h: $(CURDIR)/assets/pad-idle-murray.png
	@mkdir -p $(GEN)
	$(PYTHON) $(ROOT)/cmake/switch_embed.py $@ pad_idle_murray_png $<

$(GEN)/prompts/prompts_%_png.h: $(ROOT)/assets/prompts/prompts_%.png
	@mkdir -p $(GEN)/prompts
	$(PYTHON) $(ROOT)/cmake/switch_embed.py $@ cane_prompts_$* $<
$(GEN)/prompts/gamecontrollerdb_txt.h: $(ROOT)/Libraries/gamecontrollerdb/gamecontrollerdb.txt
	@mkdir -p $(GEN)/prompts
	$(PYTHON) $(ROOT)/cmake/switch_embed.py $@ cane_gamecontrollerdb $<

# (on Windows the compiler writes C:/ in the .d files where make has /c/: without this a changed header rebuilt nothing)
ifneq ($(shell command -v cygpath 2>/dev/null),)
FIXDEP = @sed -i -E 's,(^|[[:space:]])([A-Za-z]):/,\1/\L\2/,g' $(@:.o=.d)
endif

$(OBJ)/Libraries/libchdr/%.c.o: $(ROOT)/Libraries/libchdr/%.c
	@mkdir -p $(dir $@)
	@echo CC $(notdir $<)
	@$(CC) $(CFLAGS) $(CHDR_RENAME) -c $< -o $@
	$(FIXDEP)

$(OBJ)/%.c.o: $(ROOT)/%.c
	@mkdir -p $(dir $@)
	@echo CC $(notdir $<)
	@$(CC) $(CFLAGS) -c $< -o $@
	$(FIXDEP)

$(OBJ)/%.cpp.o: $(ROOT)/%.cpp | $(GENERATED)
	@mkdir -p $(dir $@)
	@echo CXX $(notdir $<)
	@$(CXX) $(CXXFLAGS) -c $< -o $@
	$(FIXDEP)

# (the generated headers are order-only above; gl.cpp embeds the shaders, so it is rebuilt when they change)
$(OBJ)/Sly2-Release/gl.cpp.o: $(GEN)/embedded_shaders.h

$(OUT)/sly2.elf: $(OBJS)
	@mkdir -p $(OUT)
	@echo LD $(notdir $@)
	@# (the list in a file: with a long folder name it is too long for a Windows command line)
	$(file >$(OBJ)/objs.rsp,$(patsubst $(OBJ)/%,$(OBJM)/%,$(OBJS)))
	@$(CXX) $(LDFLAGS) @$(OBJ)/objs.rsp -L$(FFMPEG)/lib -lavcodec -lavutil -lwut -lm -o $@
	@$(PYTHON) $(ROOT)/tools/patch_stwcx.py $@ || (rm -f $@; false)

$(OUT)/sly2.rpx: $(OUT)/sly2.elf
	@echo RPX $(notdir $@)
	@$(ELF2RPL) $< $@

# (the icon and splash pictures: launcher/assets/steam/sly2's icon, and its hero picture with the logo on it)
WIIU_ART := $(CURDIR)/assets
$(OUT)/sly2.wuhb: $(OUT)/sly2.rpx $(WIIU_ART)/icon.png $(WIIU_ART)/splash-tv.png $(WIIU_ART)/splash-drc.png
	@echo WUHB $(notdir $@)
	@$(WUHBTOOL) $< $@ --name="Sly 2: Band of Thieves" --short-name="Sly 2" --author="SafeHouse Wii U port (unofficial)" \
		--icon=$(WIIU_ART)/icon.png --tv-image=$(WIIU_ART)/splash-tv.png --drc-image=$(WIIU_ART)/splash-drc.png

clean:
	rm -rf $(OBJ) $(OUT)

-include $(OBJS:.o=.d)
