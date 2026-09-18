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

#include "RawDiscImage.hh"
#include <mednafen/MemoryStream.h>
#include <cstring>
#include <memory>
import imagine;

namespace Mednafen
{

using namespace IG;
constexpr SystemLogger log{"RawDiscImage"};

constexpr std::string_view cueSuffix{".synthetic.cue"};

SyntheticCueVFS::SyntheticCueVFS(VirtualFS &parent, std::string imagePath, std::string cueText):
	VirtualFS('/', "/"),
	parent{parent},
	imagePath{std::move(imagePath)},
	cuePath{this->imagePath + std::string{cueSuffix}},
	cueText{std::move(cueText)} {}

Stream* SyntheticCueVFS::open(const std::string &path, const uint32 mode, const int do_lock,
	const bool throw_on_noent, const CanaryType canary)
{
	if(path != cuePath)
		return parent.open(path, mode, do_lock, throw_on_noent, canary);
	auto stream = std::make_unique<MemoryStream>(cueText.size(), true);
	std::memcpy(stream->map(), cueText.data(), cueText.size());
	return stream.release();
}

FILE* SyntheticCueVFS::openAsStdio(const std::string &path, const uint32 mode)
{
	if(path != cuePath)
		return parent.openAsStdio(path, mode);
	return nullptr;
}

int SyntheticCueVFS::mkdir(const std::string &path, const bool throw_on_exist, const bool throw_on_noent)
{
	return parent.mkdir(path, throw_on_exist, throw_on_noent);
}

bool SyntheticCueVFS::unlink(const std::string &path, const bool throw_on_noent, const CanaryType canary)
{
	if(path == cuePath)
		return false;
	return parent.unlink(path, throw_on_noent, canary);
}

void SyntheticCueVFS::rename(const std::string &oldpath, const std::string &newpath, const CanaryType canary)
{
	parent.rename(oldpath, newpath, canary);
}

bool SyntheticCueVFS::is_absolute_path(const std::string &path)
{
	return parent.is_absolute_path(path);
}

void SyntheticCueVFS::check_firop_safe(const std::string &path)
{
	if(path == cuePath)
		return;
	parent.check_firop_safe(path);
}

bool SyntheticCueVFS::finfo(const std::string &path, FileInfo *fi, const bool throw_on_noent)
{
	if(path != cuePath)
		return parent.finfo(path, fi, throw_on_noent);
	if(fi)
	{
		*fi = FileInfo{};
		fi->size = cueText.size();
		fi->is_regular = true;
	}
	return true;
}

void SyntheticCueVFS::readdirentries(const std::string &path, std::function<bool(const std::string&)> callb)
{
	parent.readdirentries(path, std::move(callb));
}

std::string SyntheticCueVFS::get_human_path(const std::string &path)
{
	return parent.get_human_path(path == cuePath ? imagePath : path);
}

void SyntheticCueVFS::get_file_path_components(const std::string &file_path, std::string *dir_path_out,
	std::string *file_base_out, std::string *file_ext_out)
{
	if(file_path != cuePath)
	{
		parent.get_file_path_components(file_path, dir_path_out, file_base_out, file_ext_out);
		return;
	}
	// The synthetic path names no real file, and on Android the base
	// implementation resolves the name through the content provider, so ask
	// about the image instead and swap in the extension the sheet pretends to
	// have. The directory is the image's, which is exactly what the FILE line
	// needs to resolve against.
	std::string base;
	parent.get_file_path_components(imagePath, dir_path_out, &base, nullptr);
	if(file_base_out)
		*file_base_out = std::move(base);
	if(file_ext_out)
		*file_ext_out = ".cue";
}

// ---------------------------------------------------------------- detection

bool hasRawDiscImageExtension(std::string_view name)
{
	return endsWithAnyCaseless(name, ".iso", ".img", ".bin", ".mdf");
}

namespace
{

// A raw 2352-byte sector opens with the CD sync pattern, and byte 15 of its
// header names the mode. Cooked images have no sync pattern at all, so this
// distinguishes the two reliably -- far better than guessing from whether the
// file size divides evenly, which many images satisfy for both sizes.
constexpr uint8 syncPattern[12]{0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};

const char *detectTrackMode(Stream &stream, uint64 size)
{
	uint8 head[16]{};
	if(size < sizeof(head))
		return {};
	stream.seek(0, SEEK_SET);
	if(stream.read(head, sizeof(head), false) != sizeof(head))
		return {};
	if(!std::memcmp(head, syncPattern, sizeof(syncPattern)))
	{
		// Raw sector: byte 15 is the mode.
		return head[15] == 2 ? "MODE2/2352" : "MODE1/2352";
	}
	// No sync pattern, so the user data is stored on its own.
	if(!(size % 2048))
		return "MODE1/2048";
	if(!(size % 2336))
		return "MODE2/2336";
	return {};
}

// CUE file names are quoted, so a quote inside one would end the string early.
std::string quoteForCue(std::string_view name)
{
	std::string out;
	out.reserve(name.size());
	for(auto c : name)
	{
		if(c != '"')
			out.push_back(c);
	}
	return out;
}

}

std::string makeCueForRawDiscImage(VirtualFS &vfs, const std::string &imagePath)
{
	std::unique_ptr<Stream> stream;
	try
	{
		stream.reset(vfs.open(imagePath, VirtualFS::MODE_READ));
	}
	catch(std::exception &)
	{
		log.error("can't open image:{}", imagePath);
		return {};
	}
	auto size = stream->size();
	auto trackMode = detectTrackMode(*stream, size);
	if(!trackMode)
	{
		log.error("unrecognised raw image layout, size:{}", size);
		return {};
	}
	std::string fileBase, fileExt;
	vfs.get_file_path_components(imagePath, nullptr, &fileBase, &fileExt);
	log.info("synthesising cue for {} ({}, {} bytes)", imagePath, trackMode, size);
	// CDAccess_Image resolves FILE relative to the sheet's own directory, and
	// the sheet is served from the image's directory, so the bare name is right.
	return std::string{"FILE \""} + quoteForCue(fileBase + fileExt) + "\" BINARY\r\n"
		"  TRACK 01 " + trackMode + "\r\n"
		"    INDEX 01 00:00:00\r\n";
}

}
