#!/bin/bash

makefilesToRun='
	src/libpng/linux-x86_64.mk
	
	src/libarchive/linux-x86_64.mk

	src/opus/linux-x86_64.mk

	src/speexdsp/linux-x86_64.mk
'
source runMakefiles.sh

runMakefiles $@

