ifndef CHOST
 CHOST := $(shell $(CC) -dumpmachine)
endif

# 「联机对战」's voice chat processing: noise suppression, gain, echo cancelling, resampling
speexdspVer := 1.2.1
speexdspSrcDir := $(tempDir)/speexdsp-$(speexdspVer)
speexdspSrcArchive := speexdsp-$(speexdspVer).tar.xz

makeFile := $(buildDir)/Makefile
outputLibFile := $(buildDir)/libspeexdsp/.libs/libspeexdsp.a
installIncludeDir := $(installDir)/include/speex

all : $(outputLibFile)

install : $(outputLibFile)
	@echo "Installing speexdsp to: $(installDir)"
	@mkdir -p $(installIncludeDir) $(installDir)/lib/pkgconfig
	cp $(outputLibFile) $(installDir)/lib/
	cp $(speexdspSrcDir)/include/speex/speex_*.h $(installIncludeDir)/
	cp $(speexdspSrcDir)/include/speex/speexdsp_types.h $(installIncludeDir)/
	cp $(buildDir)/include/speex/speexdsp_config_types.h $(installIncludeDir)/
	cp $(buildDir)/speexdsp.pc $(installDir)/lib/pkgconfig/

.PHONY : all install

$(speexdspSrcDir)/configure : | $(speexdspSrcArchive)
	@echo "Extracting speexdsp..."
	@mkdir -p $(speexdspSrcDir)
	# the release's own file times: extracted "now", make may think configure's
	# outputs are out of date and want automake to remake them
	tar -xJf $| -C $(speexdspSrcDir)/..
	cp ../gnuconfig/config.* $(speexdspSrcDir)

$(outputLibFile) : $(makeFile)
	@echo "Building speexdsp..."
	$(MAKE) -C $(<D)/libspeexdsp libspeexdsp.la

$(makeFile) : $(speexdspSrcDir)/configure
	@echo "Configuring speexdsp..."
	@mkdir -p $(@D)
	dir=`pwd` && cd $(@D) && $(toolchainEnvParams) CFLAGS="$(CPPFLAGS) $(CFLAGS)" LDFLAGS="$(LDFLAGS) $(LDLIBS)" \
	$(speexdspSrcDir)/configure --prefix='$${pcfiledir}/../..' --disable-shared --disable-maintainer-mode --disable-examples \
	--host=$(CHOST) $(buildArg)
