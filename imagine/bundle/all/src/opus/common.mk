ifndef CHOST
 CHOST := $(shell $(CC) -dumpmachine)
endif

# 「联机对战」's voice chat codec
opusVer := 1.4
opusSrcDir := $(tempDir)/opus-$(opusVer)
opusSrcArchive := opus-$(opusVer).tar.xz

# opus refuses -ffast-math (NaN and such could crash it), it's fast without;
# and its configure adds _FORTIFY_SOURCE unless set, which needs __memcpy_chk, missing
# from the old sysroot armv7 links with
CFLAGS += -fno-fast-math -D_FORTIFY_SOURCE=0

makeFile := $(buildDir)/Makefile
outputLibFile := $(buildDir)/.libs/libopus.a
installIncludeDir := $(installDir)/include/opus

all : $(outputLibFile)

install : $(outputLibFile)
	@echo "Installing opus to: $(installDir)"
	@mkdir -p $(installIncludeDir) $(installDir)/lib/pkgconfig
	cp $(outputLibFile) $(installDir)/lib/
	cp $(opusSrcDir)/include/*.h $(installIncludeDir)/
	cp $(buildDir)/opus.pc $(installDir)/lib/pkgconfig/

.PHONY : all install

$(opusSrcDir)/configure : | $(opusSrcArchive)
	@echo "Extracting opus..."
	@mkdir -p $(opusSrcDir)
	# the release's own file times: extracted "now", make may think configure's
	# outputs are out of date and want automake to remake them
	tar -xJf $| -C $(opusSrcDir)/..
	cp ../gnuconfig/config.* $(opusSrcDir)

$(outputLibFile) : $(makeFile)
	@echo "Building opus..."
	$(MAKE) -C $(<D) libopus.la

$(makeFile) : $(opusSrcDir)/configure
	@echo "Configuring opus..."
	@mkdir -p $(@D)
	dir=`pwd` && cd $(@D) && $(toolchainEnvParams) CFLAGS="$(CPPFLAGS) $(CFLAGS)" LDFLAGS="$(LDFLAGS) $(LDLIBS)" \
	$(opusSrcDir)/configure --prefix='$${pcfiledir}/../..' --disable-shared --disable-maintainer-mode --disable-doc --disable-extra-programs \
	--host=$(CHOST) $(buildArg)
