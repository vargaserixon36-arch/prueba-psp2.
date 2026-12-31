TARGET = sombra_kronos
OBJS = main.o

INCDIR =
CFLAGS = -O2 -G0 -Wall -fno-exceptions -fno-rtti
CXXFLAGS = $(CFLAGS)
ASFLAGS = $(CFLAGS)

LIBDIR =
LDFLAGS =
LIBS = -lpspgum -lpspgu -lpspge -lpspdisplay -lpspctrl -lpsprtc -lpspdebug -lm

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Sombra de Kronos (Action/Mystery)

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
