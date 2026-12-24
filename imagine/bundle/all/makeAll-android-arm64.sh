#!/bin/bash

makefilesToRun='
	src/libcxx/android-arm64.mk

	src/libogg/android-arm64.mk
	
	src/libvorbis/android-arm64.mk
	
	src/flac/android-arm64.mk
		
	src/xz/android-arm64.mk
	
	src/libarchive/android-arm64.mk

	src/opus/android-arm64.mk

	src/speexdsp/android-arm64.mk
'

source runMakefiles.sh

runMakefiles $@

