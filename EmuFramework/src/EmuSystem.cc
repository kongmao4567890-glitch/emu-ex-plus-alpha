/*  This file is part of EmuFramework.

	Imagine is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Imagine is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with EmuFramework.  If not, see <http://www.gnu.org/licenses/> */

#include <emuframework/EmuSystem.hh>
#include <emuframework/EmuApp.hh>
#include <unistd.h>
import pathUtils;
import imagine;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"EmuSystem"};

bool EmuSystem::stateExists(int slot) const
{
	return appContext().fileUriExists(statePath(slot));
}

std::string_view EmuSystem::stateSlotName(int slot)
{
	assume(slot >= 0 && slot < 10);
	static constexpr std::string_view str[]{"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
	return str[slot];
}

bool EmuApp::shouldOverwriteExistingState() const
{
	return !confirmOverwriteState || !system().stateExists(stateSlot());
}

void EmuSystem::loadState(EmuApp &app, CStringView uri)
{
	auto file = appContext().openFileUri(uri, {.accessHint = IOAccessHint::All});
	readState(app, file.buffer(IOBufferMode::Release));
}

void EmuSystem::saveState(CStringView uri)
{
	auto file = appContext().openFileUri(uri, OpenFlags::newFile());
	file.write(saveState().span());
}

DynArray<uint8_t> EmuSystem::saveState()
{
	auto stateArr = dynArrayForOverwrite<uint8_t>(stateSize());
	stateArr.trim(writeState(stateArr));
	return stateArr;
}

DynArray<uint8_t> EmuSystem::uncompressGzipState(std::span<uint8_t> buff, size_t expectedSize)
{
	assume(hasGzipHeader(buff));
	auto uncompSize = gzipUncompressedSize(buff);
	if(expectedSize && expectedSize != uncompSize)
		throw std::runtime_error("即时存档头部记录的大小无效");
	auto uncompArr = dynArrayForOverwrite<uint8_t>(uncompSize);
	auto size = uncompressGzip(uncompArr, buff);
	if(!size)
		throw std::runtime_error("即时存档解压失败");
	if(expectedSize && size != expectedSize)
		throw std::runtime_error("即时存档大小无效");
	return uncompArr;
}

void EmuSystem::setupContentUriPaths(CStringView uri, std::string_view displayName)
{
	contentFileName_ = displayName;
	contentName_ = withoutDotExtension(contentFileName_);
	contentLocation_ = uri;
	contentDirectory_ = FS::dirnameUri(uri);
	contentRealDirectory_ = realDirectoryOfUri(uri);
	updateContentSaveDirectory();
}

// Any app can hand over a game (file managers, "open with", the system
// picker) with a URI that names no folder, but the file it opens is almost
// always a real file on shared storage: the descriptor's /proc link names it
FS::PathString EmuSystem::realDirectoryOfUri(CStringView uri) const
{
	try
	{
		auto fd = appContext().openFileUriFd(uri, {.read = true, .test = true});
		if(int(fd) < 0)
			return {};
		std::array<char, 1024> buf{};
		auto link = std::format("/proc/self/fd/{}", int(fd));
		auto len = readlink(link.c_str(), buf.data(), buf.size() - 1);
		if(len <= 0)
			return {};
		std::string_view path{buf.data(), size_t(len)};
		if(!path.starts_with('/') || path.starts_with("/proc/") || path.find(" (deleted)") != path.npos)
			return {};
		// the FUSE view of shared storage is the same folder seen by other apps
		FS::PathString dir{FS::dirname(std::string{path})};
		if(dir.starts_with("/mnt/user/0/emulated/0"))
			{
			FS::PathString d{"/storage/emulated/0"};
			d += std::string_view{dir}.substr(22);
			dir = d;
		}
		log.info("real content directory:{}", dir);
		return dir;
	}
	catch(...)
	{
		return {};
	}
}

void EmuSystem::setupContentFilePaths(CStringView filePath, std::string_view displayName)
{
	contentFileName_ = displayName;
	contentName_ = withoutDotExtension(contentFileName_);
	contentRealDirectory_ = {};
	// find the realpath of the dirname portion separately in case the file is a symlink
	auto fileDir = FS::dirname(filePath);
	if(fileDir == ".")
	{
		// non-absolute path like bundled content name, don't set a content directory
		contentLocation_ = filePath;
	}
	else if(FS::PathStringArray realPath;
		!realpath(fileDir.data(), realPath.data()))
	{
		log.error("error in realpath() while setting content directory");
		contentDirectory_ = fileDir;
		contentLocation_ = filePath;
	}
	else
	{
		contentDirectory_ = realPath.data();
		contentLocation_ = FS::pathString(contentDirectory_, contentFileName_);
		log.info("set content directory:{}", contentDirectory_);
	}
	updateContentSaveDirectory();
}

// The system file picker hands over "content://com.android.externalstorage.documents/..."
// URIs. Their document id ("primary:ROMs/NES") names a real folder on shared
// storage, which the app can write to directly with "all files access".
static FS::PathString externalStoragePath(std::string_view uri)
{
	constexpr std::string_view provider{"content://com.android.externalstorage.documents/"};
	if(!uri.starts_with(provider))
		return {};
	auto idPos = uri.rfind("/document/");
	if(idPos == uri.npos)
	{
		idPos = uri.rfind("/tree/");
		if(idPos == uri.npos)
			return {};
		idPos += 6;
	}
	else
	{
		idPos += 10;
	}
	std::string id;
	auto enc = uri.substr(idPos);
	for(size_t i = 0; i < enc.size(); i++)
	{
		if(enc[i] == '%' && i + 2 < enc.size())
		{
			id += char(std::stoi(std::string{enc.substr(i + 1, 2)}, nullptr, 16));
			i += 2;
		}
		else
		{
			id += enc[i];
		}
	}
	auto colon = id.find(':');
	if(colon == id.npos)
		return {};
	auto volume = std::string_view{id}.substr(0, colon);
	auto rel = std::string_view{id}.substr(colon + 1);
	FS::PathString path{"/storage/"};
	if(volume == "primary")
		path = "/storage/emulated/0";
	else
		path += volume;
	if(rel.size())
	{
		path += '/';
		path += rel;
	}
	while(path.size() > 1 && path.back() == '/')
		path.pop_back();
	return path;
}

void EmuSystem::updateContentSaveDirectory()
{
	if(contentName_.empty())
		return;
	if(userSaveDirectory_.size())
	{
		if(userSaveDirectory_ == optionSavePathDefaultToken)
			contentSaveDirectory_ = fallbackSaveDirectory(true);
		else
			contentSaveDirectory_ = userSaveDirectory_;
	}
	else
	{
		// Saves go in the game's own folder
		contentSaveDirectory_ = {};
		if(contentDirectory_.empty() && contentRealDirectory_.size() && hasWriteAccessToDir(contentRealDirectory_))
			contentSaveDirectory_ = contentRealDirectory_;
		else if(contentDirectory_.size())
		{
			if(!isUri(contentDirectory_))
			{
				if(hasWriteAccessToDir(contentDirectory_))
					contentSaveDirectory_ = contentDirectory_;
			}
			else if(auto path = externalStoragePath(contentDirectory_); path.size() && hasWriteAccessToDir(path))
			{
				// a picked file's folder, as a plain path
				contentSaveDirectory_ = path;
			}
			else if(contentRealDirectory_.size() && hasWriteAccessToDir(contentRealDirectory_))
			{
				contentSaveDirectory_ = contentRealDirectory_;
			}
			else if(std::string_view{contentDirectory_}.find("/tree/") != std::string_view::npos)
			{
				// a folder the player granted access to
				contentSaveDirectory_ = contentDirectory_;
			}
		}
		// a game folder that can't be written (no "all files access", a
		// read-only card) would fail the game's load as soon as a core opens
		// its save file
		if(contentSaveDirectory_.empty())
		{
			contentSaveDirectory_ = fallbackSaveDirectory(true);
			// saves put next to the game by hand (or by another emulator) can
			// often still be read even when the folder can't be written
			if(isUri(contentDirectory_))
				syncSaves(externalStoragePath(contentDirectory_), contentSaveDirectory_);
			syncSaves(contentDirectory_, contentSaveDirectory_);
			syncSaves(contentRealDirectory_, contentSaveDirectory_);
		}
		else
		{
			syncSaves(fallbackSaveDirectory(false), contentSaveDirectory_);
		}
	}
	log.info("updated content save path:{}", contentSaveDirectory_);
}

static bool isBlankSave(std::span<const uint8_t> data)
{
	return data.empty() || std::ranges::all_of(data, [&](auto b){ return b == data[0]; });
}

// Saves made before they went in the game's folder (or while it couldn't be
// written) are in the app's own save folder, and the other way around. Copy
// this game's ones over when the other folder doesn't have them, has only a
// blank one (all bytes the same, as battery RAM starts out), or has an older
// one, which is kept as <name>.bak
void EmuSystem::syncSaves(CStringView fromDir, CStringView toDir)
{
	if(fromDir.empty() || toDir.empty() || contentName_.empty() || std::string_view{fromDir} == std::string_view{toDir})
		return;
	struct Ctx { EmuSystem *sys; std::string prefix; std::string_view toDir; int copied; } c{this, std::string{contentName_} + ".", toDir, 0};
	auto ctx = appContext();
	ctx.forEachInDirectoryUri(fromDir, [&c](const FS::directory_entry &e)
	{
		auto name = e.name();
		if(e.type() != FS::file_type::regular || !name.starts_with(c.prefix) || name.ends_with(".bak"))
			return true;
		auto ctx = c.sys->appContext();
		auto target = FS::uriString(c.toDir, name);
		try
		{
			auto buff = FileUtils::bufferFromUri(ctx, e.path(), {.test = true});
			if(!buff.size())
				return true;
			if(ctx.fileUriExists(target))
			{
				auto old = FileUtils::bufferFromUri(ctx, target, {.test = true});
				auto oldSpan = std::span<const uint8_t>{old.data(), old.size()};
				auto newSpan = std::span<const uint8_t>{buff.data(), buff.size()};
				if(std::ranges::equal(oldSpan, newSpan))
					return true;
				bool targetBlank = isBlankSave(oldSpan);
				if(isBlankSave(newSpan) && !targetBlank)
					return true;
				if(!targetBlank && ctx.fileUriLastWriteTime(e.path()) <= ctx.fileUriLastWriteTime(target))
					return true;
				if(!targetBlank)
					FileUtils::writeToUri(ctx, FS::uriString(c.toDir, std::string{name} + ".bak"), oldSpan);
			}
			if(FileUtils::writeToUri(ctx, target, buff.span()) == ssize_t(buff.size()))
			{
				log.info("copied save:{} to:{}", e.path(), target);
				c.copied++;
			}
		}
		catch(...) {}
		return true;
	}, {.test = true});
	if(c.copied)
		log.info("synced {} save file(s) from:{} to:{}", c.copied, fromDir, toDir);
}

FS::PathString EmuSystem::fallbackSaveDirectory(bool create)
{
	try
	{
		if(create)
			return FS::createDirectorySegments(appContext().storagePath(), "EmuEx", shortSystemName(), "saves");
		else
			return FS::pathString(appContext().storagePath(), "EmuEx", shortSystemName(), "saves");
	}
	catch(...)
	{
		log.error("error making fallback save dir");
		return {};
	}
}

void EmuSystem::clearGamePaths()
{
	contentName_ = {};
	contentDisplayName_ = {};
	contentFileName_ = {};
	contentDirectory_ = {};
	contentRealDirectory_ = {};
	contentLocation_ = {};
	contentSaveDirectory_ = {};
}

FS::PathString EmuSystem::contentSavePath(std::string_view name) const
{
	assume(!contentName_.empty());
	return FS::uriString(contentSaveDirectory(), name);
}

FS::PathString EmuSystem::contentSaveFilePath(std::string_view ext) const
{
	assume(!contentName_.empty());
	return FS::uriString(contentSaveDirectory(), contentNameExt(ext));
}

void EmuSystem::setUserSaveDirectory(CStringView path)
{
	log.info("set user save path:{}", path);
	userSaveDirectory_ = path;
	updateContentSaveDirectory();
	savePathChanged();
}

FS::FileString EmuSystem::stateFilename(std::string_view name) const
{
	FS::FileString filename{name};
	filename += stateFilenameExt();
	return filename;
}

FS::PathString EmuSystem::statePath(std::string_view filename, std::string_view basePath) const
{
	return FS::uriString(basePath, filename);
}

FS::PathString EmuSystem::statePath(std::string_view filename) const
{
	return statePath(filename, contentSaveDirectory());
}

FS::PathString EmuSystem::statePath(int slot, std::string_view path) const
{
	return statePath(stateFilename(slot), path);
}

FS::PathString EmuSystem::statePath(int slot) const
{
	return statePath(slot, contentSaveDirectory());
}

FS::PathString EmuSystem::userPath(std::string_view userDir, std::string_view filename) const
{
	return FS::uriString(userPath(userDir), filename);
}

FS::PathString EmuSystem::userPath(std::string_view userDir) const
{
	if(userDir.size())
	{
		if(userDir == optionUserPathContentToken)
			return contentDirectory();
		else
			return FS::PathString{userDir};
	}
	else
	{
		return contentSaveDirectory();
	}
}

FS::PathString EmuSystem::userFilePath(std::string_view userDir, std::string_view ext) const
{
	assume(!contentName_.empty());
	return userPath(userDir, contentNameExt(ext));
}

void EmuSystem::closeRuntimeSystem(EmuApp &app)
{
	if(hasContent())
	{
		app.video.clear();
		app.audio.flush();
		app.autosaveManager.save();
		app.saveSessionOptions();
		log.info("closing game:{}", contentName_);
		flushBackupMemory(app);
		closeSystem();
		app.autosaveManager.cancelTimer();
		app.rewindManager.clear();
		state = State::OFF;
	}
	clearGamePaths();
}

bool EmuSystem::hasContent() const
{
	return contentName_.size();
}

void EmuSystem::resetFrameTiming()
{
	timing.reset();
}

void EmuSystem::pause(EmuApp &app)
{
	if(isActive())
		state = State::PAUSED;
	app.audio.stop();
	app.autosaveManager.pauseTimer();
	app.rewindManager.pauseTimer();
	onStop();
}

void EmuSystem::start(EmuApp &app)
{
	state = State::ACTIVE;
	if(AppMeta::inputHasKeyboard)
		app.defaultVController().keyboard().setShiftActive(false);
	clearInputBuffers();
	app.netplay.onInputCleared();
	resetFrameTiming();
	onStart();
	app.startAudio();
	app.autosaveManager.startTimer();
	if(AppMeta::stateSizeChangesAtRuntime && app.rewindManager.maxStates)
	{
		auto newStateSize = stateSize();
		if(newStateSize != app.rewindManager.stateSize)
			app.rewindManager.reset(newStateSize);
	}
	app.rewindManager.startTimer();
}

SteadyClockDuration EmuSystem::benchmark(EmuVideo& video)
{
	auto before = SteadyClock::now();
	for(auto _: iotaCount(180))
	{
		runFrame({}, &video, nullptr);
	}
	return SteadyClock::now() - before;
}

void EmuSystem::configFrameRate(int outputRate, FrameDuration outputFrameDuration)
{
	if(!hasContent())
		return;
	if(frameRateMultiplier == 1.)
	{
		configAudioRate(outputFrameDuration, outputRate);
		audioFramesPerVideoFrameFloat = outputRate * duration_cast<FloatSeconds>(outputFrameDuration).count();
		audioFramesPerVideoFrame = std::ceil(audioFramesPerVideoFrameFloat);
		currentAudioFramesPerVideoFrame = audioFramesPerVideoFrameFloat;
	}
	timing.setFrameDuration(outputFrameDuration);
}

void EmuSystem::onFrameRateChanged()
{
	log.info("frame rate changed:{}", scaledFrameRate().hz());
	EmuApp::get(appContext()).updateFrameRate();
}

double EmuSystem::audioMixRate(int outputRate, FrameRate inputFrameRate, FrameRate outputFrameRate)
{
	assume(outputRate > 0);
	assume(inputFrameRate.hz() > 0);
	assume(outputFrameRate.hz() > 0);
	return (inputFrameRate.hz() / outputFrameRate.hz()) * outputRate;
}

int EmuSystem::updateAudioFramesPerVideoFrame()
{
	assume(currentAudioFramesPerVideoFrame < audioFramesPerVideoFrameFloat + 1.);
	double wholeFrames;
	currentAudioFramesPerVideoFrame = std::modf(currentAudioFramesPerVideoFrame, &wholeFrames) + audioFramesPerVideoFrameFloat;
	return wholeFrames;
}

[[gnu::weak]] FS::PathString EmuSystem::willLoadContentFromPath(std::string_view, std::string_view)
{
	return {};
}

void EmuSystem::closeAndSetupNew(CStringView path, std::string_view displayName)
{
	auto &app = EmuApp::get(appContext());
	closeRuntimeSystem(app);
	if(!isUri(path))
		setupContentFilePaths(path, displayName);
	else
		setupContentUriPaths(path, displayName);
	log.info("set content name:{} location:{}", contentName_, contentLocation_);
	app.loadSessionOptions();
}

void EmuSystem::createWithMedia(IO io, CStringView path, std::string_view displayName,
	EmuSystemCreateParams params, OnLoadProgressDelegate onLoadProgress)
{
	if(io)
		loadContentFromFile(std::move(io), path, displayName, params, onLoadProgress);
	else
		loadContentFromPath(path, displayName, params, onLoadProgress);
}

void EmuSystem::loadContentFromPath(CStringView pathStr, std::string_view displayNameStr, EmuSystemCreateParams params, OnLoadProgressDelegate onLoadProgress)
{
	FS::PathString path;
	FS::FileString displayName;
	if(auto altPath = willLoadContentFromPath(pathStr, displayName);
		altPath.size() && appContext().fileUriExists(altPath))
	{
		log.info("loading {} instead of {}", altPath, pathStr);
		path = altPath;
		displayName = appContext().fileUriDisplayName(altPath);
	}
	else
	{
		path = pathStr;
		displayName = displayNameStr;
	}
	if(!AppMeta::handlesGenericIO)
	{
		closeAndSetupNew(path, displayName);
		IO nullIO{};
		loadContent(nullIO, params, onLoadProgress);
		return;
	}
	log.info("load from {}:{}", isUri(path) ? "uri" : "path", path);
	loadContentFromFile(appContext().openFileUri(path, {.accessHint = IOAccessHint::Sequential}),
		path, displayName, params, onLoadProgress);
}

void EmuSystem::loadContentFromFile(IO file, CStringView path, std::string_view displayName, EmuSystemCreateParams params, OnLoadProgressDelegate onLoadProgress)
{
	if(!AppMeta::handlesArchiveFiles && EmuApp::hasArchiveExtension(displayName))
	{
		IO io{};
		FS::FileString originalName{};
		for(auto &entry : FS::ArchiveIterator{std::move(file)})
		{
			if(entry.type() == FS::file_type::directory)
			{
				continue;
			}
			auto name = entry.name();
			log.info("archive file entry:{}", name);
			if(AppMeta::defaultFsFilter(name))
			{
				originalName = name;
				io = std::move(entry);
				break;
			}
		}
		if(!io)
		{
			throw std::runtime_error("压缩包中没有可识别的文件扩展名");
		}
		closeAndSetupNew(path, displayName);
		contentFileName_ = originalName;
		loadContent(io, params, onLoadProgress);
	}
	else
	{
		closeAndSetupNew(path, displayName);
		loadContent(file, params, onLoadProgress);
	}
}

void EmuSystem::throwFileReadError()
{
	throw std::runtime_error("读取文件失败");
}

void EmuSystem::throwFileWriteError()
{
	throw std::runtime_error("写入文件失败");
}

void EmuSystem::throwMissingContentDirError()
{
	throw std::runtime_error("该游戏必须以文件夹方式打开，不支持“浏览文件”");
}

FS::PathString EmuSystem::contentDirectory(std::string_view name) const
{
	return FS::uriString(contentDirectory(), name);
}

FS::PathString EmuSystem::contentFilePath(std::string_view ext) const
{
	assume(!contentName_.empty());
	return contentDirectory(contentNameExt(ext));
}

std::string EmuSystem::contentDisplayName() const
{
	if(contentDisplayName_.size())
		return contentDisplayName_;
	return std::string{contentName_};
}

FS::FileString EmuSystem::contentFileName() const
{
	assume(contentFileName_.size());
	return contentFileName_;
}

void EmuSystem::setContentDisplayName(std::string_view name)
{
	log.info("set content display name:{}", name);
	contentDisplayName_ = name;
}

FS::FileString EmuSystem::contentDisplayNameForPathDefaultImpl(CStringView path) const
{
	return FS::FileString{withoutDotExtension(appContext().fileUriDisplayName(path))};
}

void EmuSystem::setInitialLoadPath(CStringView path)
{
	assume(contentName_.empty());
	if(!path)
		return;
	contentLocation_ = path;
}

char EmuSystem::saveSlotChar(int slot) const
{
	switch(slot)
	{
		case -1: return 'a';
		case 0 ... 9: return '0' + slot;
		default: unreachable();
	}
}

char EmuSystem::saveSlotCharUpper(int slot) const
{
	switch(slot)
	{
		case -1: return 'A';
		case 0 ... 9: return '0' + slot;
		default: unreachable();
	}
}

void EmuSystem::sessionOptionSet()
{
	if(!hasContent())
		return;
	sessionOptionsSet = true;
}

void EmuSystem::flushBackupMemory(EmuApp &app, BackupMemoryDirtyFlags flags)
{
	onFlushBackupMemory(app, flags);
	backupMemoryDirtyFlags = 0;
	backupMemoryCounter = 0;
}

void EmuSystem::onBackupMemoryWritten(BackupMemoryDirtyFlags flags)
{
	backupMemoryDirtyFlags |= flags;
	backupMemoryCounter = 127;
}

bool EmuSystem::updateBackupMemoryCounter()
{
	if(backupMemoryCounter) [[unlikely]]
	{
		backupMemoryCounter--;
		if(!backupMemoryCounter)
		{
			flushBackupMemory(EmuApp::get(appContext()), backupMemoryDirtyFlags);
			return true;
		}
	}
	return false;
}

FileIO EmuSystem::openStaticBackupMemoryFile(CStringView uri, size_t size, uint8_t initValue) const
{
	if(!size) [[unlikely]]
		return {};
	auto file = appContext().openFileUri(uri, OpenFlags::testCreateFile());
	if(!file) [[unlikely]]
		return {};
	auto fileSize = file.size();
	if(fileSize != size)
		file.truncate(size);
	// size is static so try to use a mapped file for writing
	bool isMapped = file.tryMap(OpenFlags::createFile());
	if(initValue && fileSize < size)
	{
		if(isMapped)
		{
			auto buff = file.map();
			std::fill(&buff[fileSize], &buff[size], initValue);
		}
		else
		{
			size_t fillSize = size - fileSize;
			uint8_t fillBuff[fillSize];
			std::memset(fillBuff, initValue, fillSize);
			log.info("padding {} bytes at offset {} with value:{:X}", fillSize, fileSize, initValue);
			file.write(fillBuff, fillSize, fileSize);
		}
	}
	return file;
}

void EmuSystem::runFrames(EmuSystemTaskContext taskCtx, EmuVideo *video, EmuAudio *audio, int frames)
{
	skipFrames(taskCtx, frames - 1, audio);
	runFrame(taskCtx, video, audio);
	updateBackupMemoryCounter();
}

void EmuSystem::skipFrames(EmuSystemTaskContext taskCtx, int frames, EmuAudio *audio)
{
	assume(hasContent());
	for(auto _: iotaCount(frames))
	{
		runFrame(taskCtx, nullptr, audio);
	}
}

bool EmuSystem::skipForwardFrames(EmuSystemTaskContext taskCtx, int frames)
{
	for(auto i: iotaCount(frames))
	{
		skipFrames(taskCtx, 1, nullptr);
		if(!shouldFastForward())
		{
			log.info("skip-forward ended early after {} frame(s)", i);
			return false;
		}
	}
	return true;
}

EmuSystem &gSystem() { return gApp().system(); }

}
