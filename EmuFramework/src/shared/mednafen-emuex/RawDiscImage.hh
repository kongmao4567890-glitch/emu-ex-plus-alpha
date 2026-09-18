#pragma once

/*  This file is part of EmuFramework.

	EmuFramework is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	EmuFramework is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with EmuFramework.  If not, see <http://www.gnu.org/licenses/> */

// Support for disc images that ship without a usable descriptor file -- .iso,
// .img, a bare .bin, and .mdf (whose .mds descriptor this does not parse).
//
// Nothing here decodes sectors. CDAccess_Image already reads both cooked
// 2048-byte tracks (re-encoding them to raw with encode_mode1_sector) and raw
// 2352-byte tracks; the only thing it is missing for these files is a CUE
// sheet describing the layout. So one is generated in memory and handed to it
// through a VirtualFS that serves that one path and passes everything else
// through to the real filesystem.
//
// A bare image carries no track table, so anything it cannot express is lost:
// a disc whose audio lived in separate CDDA tracks plays without its music.
// Those need a real .cue/.bin, .ccd or .chd.

#include <mednafen/VirtualFS.h>
#include <string>
#include <string_view>

namespace Mednafen
{

// Serves a generated CUE sheet for one image and forwards every other path to
// `parent`. Must outlive the CDInterface opened through it whenever that
// interface was opened without memory caching, since it then reads lazily.
class SyntheticCueVFS final : public VirtualFS
{
public:
	// `imagePath` is the bare image; the sheet is served next to it, at
	// `imagePath + ".synthetic.cue"`, so the FILE line resolves against the
	// directory the image actually lives in.
	SyntheticCueVFS(VirtualFS &parent, std::string imagePath, std::string cueText);
	Stream* open(const std::string& path, const uint32 mode, const int do_lock = false,
		const bool throw_on_noent = true, const CanaryType canary = CanaryType::open) final;
	FILE* openAsStdio(const std::string& path, const uint32 mode) final;
	int mkdir(const std::string& path, const bool throw_on_exist = false,
		const bool throw_on_noent = true) final;
	bool unlink(const std::string& path, const bool throw_on_noent = false,
		const CanaryType canary = CanaryType::unlink) final;
	void rename(const std::string& oldpath, const std::string& newpath,
		const CanaryType canary = CanaryType::rename) final;
	bool is_absolute_path(const std::string& path) final;
	void check_firop_safe(const std::string& path) final;
	bool finfo(const std::string& path, FileInfo*, const bool throw_on_noent = true) final;
	void readdirentries(const std::string& path, std::function<bool(const std::string&)> callb) final;
	std::string get_human_path(const std::string& path) final;
	void get_file_path_components(const std::string& file_path, std::string* dir_path_out,
		std::string* file_base_out = nullptr, std::string* file_ext_out = nullptr) final;

	// The path the sheet is served at; pass this to CDInterface::Open.
	const std::string& cueFilePath() const { return cuePath; }

private:
	VirtualFS &parent;
	std::string imagePath;
	std::string cuePath;
	std::string cueText;
};

// True for the extensions handled by generating a CUE sheet.
bool hasRawDiscImageExtension(std::string_view name);

// Builds the CUE sheet for a bare image, reading its first sector through
// `vfs` to tell a raw 2352-byte layout from a cooked 2048-byte one.
// Returns an empty string if the file does not look like a disc image.
std::string makeCueForRawDiscImage(VirtualFS &vfs, const std::string &imagePath);

}
