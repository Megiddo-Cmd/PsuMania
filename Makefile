TARGET = PsuMania
OBJS = \
	src/main.o \
	src/fs_osz.o \
	src/osu_parser.o \
	src/cache.o \
	src/audio.o \
	src/audio_decode.o \
	src/audio_decode_mp3.o \
	src/audio_decode_ogg.o \
	src/input.o \
	src/judge.o \
	src/render.o

INCDIR = include third_party
CFLAGS = -O2 -G0 -Wall -Wextra -std=c11
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LDFLAGS =
LIBS = -lpspgu -lpspgum -lpspaudio -lpsprtc -lpspctrl -lpspdisplay -lpspge -lpspkernel -lm

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Psu!Mania
PSP_EBOOT_ICON =
PSP_EBOOT_PIC1 =

PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
