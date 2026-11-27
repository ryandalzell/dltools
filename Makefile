# Makefile for dltools
# Ryan Dalzell, 13th Sep 2010

# Build options
LIBYUV = 1
FFMPEG = 1
FREETYPE = 1

# Build configuration
PREFIX ?= /usr/local
SDKDIR = /usr/local/decklink/include
PLATFORM = $(shell uname -p)

# Targets
APPS = dlskel dlinfo dlcap dlcard dlsync

# Common files
OBJS = dlutil.o dlterm.o dlconv.o dlts.o dlalloc.o dlsource.o dlformat.o DeckLinkAPIDispatch.o

# Flags
CXXFLAGS = -Wall -g -I $(SDKDIR)
ifeq ($(PLATFORM),i686)
CXXFLAGS += -D_FILE_OFFSET_BITS=64
endif

# optimised unless the goals include debug or DEBUG=1 is given, decided here rather than
# per target so that a single tool or object is built the same way as all
ifeq ($(DEBUG)$(filter debug,$(MAKECMDGOALS)),)
CXXFLAGS += -O2 -ffast-math -fomit-frame-pointer
endif
ifneq ($(filter depend,$(MAKECMDGOALS)),)
CXXFLAGS += -MMD
endif
LFLAGS = -lm -ldl -lpthread

# Options
ifeq ($(LIBYUV),1)
CXXFLAGS += -DHAVE_LIBYUV
LFLAGS += -lyuv -ljpeg
endif
ifeq ($(FFMPEG),1)
CXXFLAGS += -DHAVE_FFMPEG
LFLAGS += -lavcodec -lavformat -lavutil -lswresample
endif
ifeq ($(FREETYPE),1)
CXXFLAGS += -DHAVE_FREETYPE $(shell pkg-config --cflags freetype2 fontconfig)
dlcard dlsync: LFLAGS += $(shell pkg-config --libs freetype2 fontconfig)
endif

# Targets
all   : $(APPS) dlplay
debug : $(APPS) dlplay
depend: $(APPS) dlplay
clean :
	rm -f $(APPS) $(foreach i,$(APPS),$i.o) dlplay dlplay.o dldecode.o $(OBJS) .cxxflags

.PHONY: all debug depend clean install dist FORCE

# every object depends on the compiler flags, which are only rewritten when they change,
# so switching between a release and a debug build recompiles without a clean
.cxxflags: FORCE
	@echo '$(CXX) $(CXXFLAGS)' | cmp -s - $@ || echo '$(CXX) $(CXXFLAGS)' > $@
FORCE:

install: all
	[ -d $(PREFIX)/bin ] || install -d $(PREFIX)/bin
	install --strip $(filter-out dlskel,$(APPS) dlplay) $(PREFIX)/bin

$(APPS):
	$(CXX) -o $@ $^ $(LFLAGS)

$(APPS): % : %.o $(OBJS)

DeckLinkAPIDispatch.o: $(SDKDIR)/DeckLinkAPIDispatch.cpp .cxxflags
	$(CXX) -c -o $@ $(CXXFLAGS) $<

%.o: %.cpp .cxxflags
	$(CXX) -c -o $@ $(CXXFLAGS) $<

dlplay: dlplay.o dldecode.o $(OBJS)
	$(CXX) -o $@ $^ $(LFLAGS) -lmpeg2 -lmpg123 -la52

dist: dltools.tar.gz

dltools.tar.gz: Makefile *.cpp *.h BUGS COPYING INSTALL
	tar zcf $@ -C .. $(foreach i,$^,dltools/$i)

# dependencies
DeckLinkAPIDispatch.o: \
 /usr/local/decklink/include/DeckLinkAPIDispatch.cpp \
 /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h
dlalloc.o: dlalloc.cpp dlutil.h /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlalloc.h
dlcap.o: dlcap.cpp /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlutil.h
dlcard.o: dlcard.cpp /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlutil.h dlterm.h \
 dlalloc.h
dlconv.o: dlconv.cpp dlutil.h /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlconv.h
dldecode.o: dldecode.cpp dldecode.h dlutil.h \
 /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlformat.h \
 dlsource.h dlts.h dlconv.h
dlformat.o: dlformat.cpp dlformat.h dlutil.h \
 /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlsource.h dlts.h
dlinfo.o: dlinfo.cpp dlutil.h /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h
dlplay.o: dlplay.cpp /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlutil.h dlterm.h \
 dldecode.h dlformat.h dlsource.h dlts.h dlalloc.h
dlskel.o: dlskel.cpp /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlutil.h
dlsource.o: dlsource.cpp dlutil.h \
 /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlsource.h
dlsync.o: dlsync.cpp /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlutil.h dlterm.h \
 dlalloc.h
dlterm.o: dlterm.cpp dlterm.h dlutil.h \
 /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h
dlts.o: dlts.cpp dlutil.h /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h dlts.h dlsource.h
dlutil.o: dlutil.cpp dlutil.h /usr/local/decklink/include/DeckLinkAPI.h \
 /usr/local/decklink/include/LinuxCOM.h \
 /usr/local/decklink/include/DeckLinkAPITypes.h \
 /usr/local/decklink/include/DeckLinkAPIModes.h \
 /usr/local/decklink/include/DeckLinkAPIDiscovery.h \
 /usr/local/decklink/include/DeckLinkAPIConfiguration.h \
 /usr/local/decklink/include/DeckLinkAPIDeckControl.h
