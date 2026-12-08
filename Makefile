#---------------------------------------------------------------------------------
# Gangstar: West Coast Hustle (Gameloft) -- Nintendo Switch wrapper (32-bit / AArch32)
#
# Ships NO game code and NO game assets: the game's own APK (the user's copy,
# any file name) is read at run time; its library is unpacked from it on the
# first launch, and its data folder (gameloft/games/gangstar) is the player's own.
#
# The build is the android32 runtime's (runtime/runtime.mk: devkitARM +
# libnx32 + mesa32 from portlibs32/); ./build.sh (or build.ps1 on Windows) runs
# it in the toolchain container. Output: gangstarwch_nx.nsp, which the launcher NRO
# carries (launcher/).
#---------------------------------------------------------------------------------
TARGET               := gangstarwch_nx
PORT_NPDM_PROGRAM_ID := 0x0100C3A2D0D2E000
PORT_NPDM_VERSION    := 0.1.0
PORT_NPDM_MAIN_STACK := 0x400000
# The movies (the intro): FFmpeg's MP4 demuxer and MPEG-4 / AAC decoders, built by
# ffmpeg32's build.sh (LGPL) and copied into portlibs32/. Without them
# gw_video.c builds without pictures (the game skips its movies).
DCR_VIDEO := $(if $(wildcard portlibs32/lib/libavcodec.a),1,0)
ifeq ($(DCR_VIDEO),1)
PORT_LIBS := -L$(CURDIR)/portlibs32/lib -lavformat -lavcodec -lavutil
endif
include runtime/runtime.mk

# FFmpeg is built with int-sized enums (-fno-short-enums), and so is its one
# user here, whose own interface has no enums.
$(BUILD)/gw_video.o: $(SOURCES)/gw_video.c $(RENDERER_STAMP) | $(BUILD)
	@echo $(notdir $<)
	@$(CC) -MMD -MP $(CFLAGS) -fno-short-enums -DDCR_VIDEO=$(DCR_VIDEO) -c $< -o $@
