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
	along with EmuFramework. If not, see <http://www.gnu.org/licenses/> */

#include <emuframework/GameBrowserView.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/AppMeta.hh>
#include <emuframework/FilePicker.hh>
#include <emuframework/viewUtils.hh>
#include <imagine/gui/MenuItem.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Mat4.hh>
#include <imagine/base/Window.hh>
#include <imagine/logger/SystemLogger.hh>
#include <imagine/input/TextField.hh>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <atomic>
#include <memory>
import imagine;

namespace EmuEx
{

using namespace IG;

static SystemLogger log{"GameBrowserView"};

GameBrowserView::GameBrowserView(ViewAttachParams attach):
	TableView
	{
		u"游戏列表", attach,
		[this](TableView::ItemMessage msg)
		{
			return msg.visit(overloaded
			{
				// Row 0 is always the folder button: it is the only way to set
				// the games folder, and it has to stay reachable after a folder
				// has been set so it can be changed.
				[&](const ItemsMessage&) -> ItemReply
				{
					if(gameList.empty())
						return scanning ? 3uz : 2uz;
					// a search that matches nothing still shows a row saying so
					return headerRows() + std::max(visibleCount(), searchActive() ? 1uz : 0uz);
				},
				[&](const GetItemMessage& m) -> ItemReply
				{
					size_t idx = m.idx;
					if(!idx)
						return static_cast<MenuItem*>(&selectFolderBtn);
					if(idx == 1)
						return static_cast<MenuItem*>(&openFileBtn);
					if(gameList.empty())
						return static_cast<MenuItem*>(&scanningItem);
					size_t row = idx - headerRows();
					if(row >= visibleCount())
						return static_cast<MenuItem*>(&noMatchItem);
					return static_cast<MenuItem*>(&gameList[gameIndex(row)].text);
				},
			});
		}
	},
	scanPollTimer
	{
		{.debugLabel = "GameBrowserView::scanPollTimer"}, [this]{ return pollScan(); }
	},
	selectFolderBtn
	{
		"选择游戏文件夹", attach,
		[this](const Input::Event &e)
		{
			auto picker = makeView<FilePicker>(FSPicker::Mode::DIR, NameFilterFunc{}, e);
			// Starts empty, the same whether or not a folder is set: listing the
			// current one underneath ran its own thread against the scan still
			// walking it, and on Android could first send the app off to the
			// "all files access" settings page, which crashed changing folders
			// after a restart
			picker->setEmptyPath();
			auto &pickerRef = *picker;
			picker->setOnSelectPath(
				[this](FSPicker &picker, CStringView path, std::string_view, const Input::Event &)
				{
					// This is the only place a games folder gets chosen. The
					// picker's own last-visited folder is a separate setting and
					// is never treated as one.
					app().gameListPath = path;
					app().contentSearchPath = path;
					loadGameList();
					picker.dismiss();
				});
			pushAndShowModal(std::move(picker), e);
			// open on 「文件位置」 (browse a folder, storage, ...) rather than on an
			// empty picker with nothing to tap
			pickerRef.pushFileLocationsView(e);
		}
	},
	openFileBtn
	{
		"打开单个游戏（浏览文件）", attach,
		[this](const Input::Event &e)
		{
			// The system document picker sees every file on Android 11+, where
			// the built-in browser only lists other apps' files once "all files
			// access" is granted. Its result comes back in onDocumentPicked().
			app().onDocumentPick = {}; // a pick another view gave up on isn't waiting for this one
			if(appContext().hasSystemDocumentPicker() && appContext().showSystemDocumentPicker())
				return;
			pushAndShow(FilePicker::forLoading(attachParams(), e), e, false);
		}
	},
	searchBarText{"搜索游戏…", attach},
	searchCountText{"", attach},
	clearSearchBtn{"清除", attach},
	noMatchItem{"没有找到匹配的游戏", attach},
	scanningItem{"正在扫描游戏文件夹…", attach},
	fastForwardBtn
	{
		">>", attach,
		[this](const Input::Event &)
		{
			fastForwardActive = !fastForwardActive;
			if(fastForwardActive)
			{
				app().setRunSpeed(app().altSpeedAsDouble(AltSpeedMode::fast));
			}
			else
			{
				app().setRunSpeed(1.0);
			}
			fastForwardBtn.prepareDraw();
			fastForwardBtn.place();
			auto ffColor = fastForwardActive
				? Gfx::PackedColor::format.build(0.9, 0.2, 0.2, 0.5)
				: Gfx::PackedColor::format.build(0.2, 0.5, 0.9, 0.5);
			ffBtnQuads.write(0, {.bounds = fastForwardRect.as<int16_t>(), .color = ffColor});
			postDraw();
		}
	},
	bgQuads{attach.rendererTask, {.size = 2}},
	ffBtnQuads{attach.rendererTask, {.size = 1}}
{
	setOnSelectElement(
		[this](const Input::Event &e, int i, MenuItem &item)
		{
			size_t row = i;
			if(gameList.empty() || row < headerRows() || row - headerRows() >= visibleCount())
			{
				item.inputEvent(e, {.parentPtr = this});
				return;
			}
			onGameClicked(gameIndex(row - headerRows()), e);
		});
	// Keep the tapped game highlighted until another game is tapped.
	// Long-presses (and scrolls) must not move or clear this highlight.
	setPersistentSelection(true);
}

GameBrowserView::~GameBrowserView()
{
	closeSearchField();
	// A scan may still be walking a folder on its own thread; it holds the job
	// alive by itself and drops out once it sees the cancel flag.
	endScan();
	// while the app shuts down, the view stack goes away together with the app
	// itself, whose emulation state is no longer there to stop
	if(!appContext().isExiting())
		app().stopPreviewEmulation();
}

// One game is often present as several files: a disc dump can ship a .cue and
// a .ccd describing the same disc, someone converts to .chd and keeps the
// original, or a multi-disc set has an .m3u next to its per-disc sheets. All of
// those are the same game, so the list shows whichever file is the best one to
// launch and hides the rest.

// Lower ranks win. A playlist covers every disc, a .chd needs no side files,
// and a loose descriptor beats an archive of the same name.
static int contentRank(std::string_view name)
{
	if(endsWithAnyCaseless(name, ".m3u"))
		return 0;
	if(endsWithAnyCaseless(name, ".chd"))
		return 1;
	if(endsWithAnyCaseless(name, ".cue"))
		return 2;
	if(endsWithAnyCaseless(name, ".ccd"))
		return 3;
	if(endsWithAnyCaseless(name, ".toc"))
		return 4;
	if(EmuApp::hasArchiveExtension(name))
		return 6;
	return 5;
}

static std::string_view stemOf(std::string_view name)
{
	auto dot = name.rfind('.');
	return dot == std::string_view::npos ? name : name.substr(0, dot);
}

// True if `stem` is `playlistStem` followed by a disc marker, e.g. the sheets
// "Game (Disc 1)" and "Game - Disc 2" alongside the playlist "Game". A bare
// prefix test would also swallow unrelated titles -- "Sonic Jam" next to a
// "Sonic" playlist -- so the remainder has to actually name a disc.
static bool isDiscOfPlaylist(std::string_view stem, std::string_view playlistStem)
{
	if(stem.size() <= playlistStem.size())
		return false;
	if(!std::ranges::equal(stem.substr(0, playlistStem.size()), playlistStem, equalsToLower))
		return false;
	auto rest = stem.substr(playlistStem.size());
	while(rest.size() && (rest.front() == ' ' || rest.front() == '_' || rest.front() == '-'
		|| rest.front() == '(' || rest.front() == '['))
	{
		rest = rest.substr(1);
	}
	for(std::string_view word : {std::string_view{"disc"}, std::string_view{"disk"},
		std::string_view{"cd"}})
	{
		if(rest.size() <= word.size())
			continue;
		if(!std::ranges::equal(rest.substr(0, word.size()), word, equalsToLower))
			continue;
		auto after = rest.substr(word.size());
		while(after.size() && after.front() == ' ')
			after = after.substr(1);
		if(after.size() && after.front() >= '0' && after.front() <= '9')
			return true;
	}
	return false;
}

// A descriptor names the tracks of a disc; a bare image is only sector data.
static bool isDiscDescriptor(std::string_view name)
{
	return endsWithAnyCaseless(name, ".cue", ".ccd", ".toc", ".m3u");
}

static bool isBareDiscImage(std::string_view name)
{
	return endsWithAnyCaseless(name, ".bin", ".img", ".iso", ".mdf");
}

// A scan in progress. The worker thread owns every field until it publishes
// `done`; the view holds a reference only so it can cancel and collect, and
// never reaches in while the worker is running.
struct GameBrowserView::ScanJob
{
	struct PendingDir
	{
		std::string uri;
		std::string relDir;
		int depth{};
	};

	ApplicationContext ctx;
	std::string searchPath;
	int maxDepth{ScanLimits::defaultMaxDepth};
	SteadyClockTimePoint deadline{SteadyClock::now() + ScanLimits::budget};
	// Set by the UI thread when the result is no longer wanted
	std::atomic<bool> cancelled{};
	// Release-stored by the worker once everything below is final
	std::atomic<bool> done{};

	// Worker-thread only until `done` is published
	std::vector<ScannedFile> files;
	size_t entriesSeen{};
	size_t dirsListed{};
	bool truncated{};
	std::vector<PendingDir> pendingDirs;
	size_t nextPendingDir{};

	ScanJob(ApplicationContext ctx, std::string searchPath, int maxDepth):
		ctx{ctx}, searchPath{std::move(searchPath)}, maxDepth{maxDepth} {}

	bool spent() const { return SteadyClock::now() > deadline; }
	bool isCancelled() const { return cancelled.load(std::memory_order_relaxed); }

	void listDirectory(CStringView uri, std::string_view relDir, int depth);
	void run();
};

// Android's own per-app data tree lives here. It holds tens of thousands of
// files, never holds a user's games, and is the single biggest reason a scan of
// a whole storage volume takes minutes.
static bool isSystemDirectory(std::string_view name, int depth)
{
	return depth == 0 && (name == "Android" || name == "LOST.DIR");
}

void GameBrowserView::ScanJob::listDirectory(CStringView uri, std::string_view relDir, int depth)
{
	dirsListed++;
	// DirectoryEntryDelegate stores the callable inline in 3 pointers' worth of
	// space, so the lambda may capture at most `this` plus one more reference.
	// Everything else it needs is bundled here and passed by reference.
	struct ScanContext
	{
		std::string_view relDir;
		int depth;
	} sc{relDir, depth};
	try
	{
		ctx.forEachInDirectoryUri(uri,
			[this, &sc](auto &entry)
			{
				// Checked per entry, not just per directory: one listing can
				// itself run long, and a closed view shouldn't be waited on.
				if(++entriesSeen > ScanLimits::maxEntries
					|| files.size() >= ScanLimits::maxGames
					|| spent())
				{
					truncated = true;
					return false;
				}
				if(isCancelled())
					return false;
				auto name = entry.name();
				if(name.starts_with('.'))
					return true;
				if(entry.type() == FS::file_type::directory)
				{
					if(sc.depth < maxDepth && !isSystemDirectory(name, sc.depth))
					{
						pendingDirs.emplace_back(std::string{entry.path()},
							std::string{sc.relDir} + std::string{name} + "/", sc.depth + 1);
					}
					return true;
				}
				if(!AppMeta::defaultFsFilter(name) && !EmuApp::hasArchiveExtension(name))
					return true;
				files.emplace_back(std::string{entry.path()}, std::string{name},
					std::string{sc.relDir});
				return true;
			});
	}
	catch(std::system_error &)
	{
		log.error("can't open directory:{}", uri);
	}
}

// Breadth-first: a folder nobody meant to scan can hold more entries than the
// whole budget allows, and depth-first would spend all of it inside that one
// branch and come back with nothing.
void GameBrowserView::ScanJob::run()
{
	pendingDirs.emplace_back(searchPath, std::string{}, 0);
	while(nextPendingDir < pendingDirs.size())
	{
		if(truncated || isCancelled())
			break;
		if(spent())
		{
			truncated = true;
			break;
		}
		// Sub-directories are appended while this walks the queue, so the vector
		// may reallocate; take copies of what the call needs before making it.
		auto i = nextPendingDir++;
		auto uri = pendingDirs[i].uri;
		auto relDir = pendingDirs[i].relDir;
		auto depth = pendingDirs[i].depth;
		listDirectory(uri, relDir, depth);
	}
	pendingDirs = {};
	nextPendingDir = 0;
	done.store(true, std::memory_order_release);
}

// ---------------------------------------------------------------- list cache

// Little-endian, app-private, and rewritten whole, so the only thing it has to
// survive is a truncated write: every length is bounds-checked against what is
// actually left in the buffer before it's used.
constexpr std::string_view listCacheMagic{"EXGLIST1"};

static void appendU32(std::vector<unsigned char> &out, uint32_t v)
{
	out.push_back(v & 0xff);
	out.push_back((v >> 8) & 0xff);
	out.push_back((v >> 16) & 0xff);
	out.push_back((v >> 24) & 0xff);
}

static void appendString(std::vector<unsigned char> &out, std::string_view s)
{
	appendU32(out, uint32_t(s.size()));
	out.insert(out.end(), s.begin(), s.end());
}

struct CacheReader
{
	std::span<const unsigned char> buff;
	size_t pos{};

	bool readU32(uint32_t &v)
	{
		if(buff.size() - pos < 4)
			return false;
		v = uint32_t(buff[pos]) | (uint32_t(buff[pos + 1]) << 8)
			| (uint32_t(buff[pos + 2]) << 16) | (uint32_t(buff[pos + 3]) << 24);
		pos += 4;
		return true;
	}

	bool readString(std::string &s)
	{
		uint32_t size;
		if(!readU32(size) || buff.size() - pos < size)
			return false;
		s.assign(reinterpret_cast<const char*>(buff.data()) + pos, size);
		pos += size;
		return true;
	}
};

FS::PathString GameBrowserView::listCachePath() const
{
	return FS::pathString(appContext().supportPath(), "gameList.cache");
}

std::vector<GameBrowserView::ScannedFile> GameBrowserView::loadListCache(std::string_view searchPath) const
{
	auto buff = FileUtils::bufferFromPath(listCachePath(), {.test = true});
	if(!buff.size())
		return {};
	CacheReader r{{buff.data(), buff.size()}};
	if(buff.size() < listCacheMagic.size()
		|| std::string_view{reinterpret_cast<const char*>(buff.data()), listCacheMagic.size()} != listCacheMagic)
	{
		log.info("ignoring game list cache with unknown format");
		return {};
	}
	r.pos = listCacheMagic.size();
	std::string cachedSearchPath;
	uint32_t count;
	if(!r.readString(cachedSearchPath) || !r.readU32(count))
		return {};
	if(cachedSearchPath != searchPath)
	{
		log.info("game list cache is for a different folder");
		return {};
	}
	if(count > ScanLimits::maxGames)
		return {};
	std::vector<ScannedFile> files;
	files.reserve(count);
	for(uint32_t i = 0; i < count; i++)
	{
		ScannedFile f;
		if(!r.readString(f.path) || !r.readString(f.name) || !r.readString(f.dir))
		{
			log.warn("game list cache is truncated, ignoring it");
			return {};
		}
		files.emplace_back(std::move(f));
	}
	log.info("restored {} entries from the game list cache", files.size());
	return files;
}

void GameBrowserView::saveListCache(std::string_view searchPath, const std::vector<ScannedFile> &files) const
{
	std::vector<unsigned char> out;
	out.insert(out.end(), listCacheMagic.begin(), listCacheMagic.end());
	appendString(out, searchPath);
	appendU32(out, uint32_t(files.size()));
	for(auto &f : files)
	{
		appendString(out, f.path);
		appendString(out, f.name);
		appendString(out, f.dir);
	}
	if(FileUtils::writeToPath(listCachePath(), out) == -1)
		log.error("can't write the game list cache");
}

// True when two scans found the same files. Paths alone decide it: the name and
// folder are just parts of the path.
bool GameBrowserView::sameScannedFiles(const std::vector<ScannedFile> &a, const std::vector<ScannedFile> &b)
{
	if(a.size() != b.size())
		return false;
	std::vector<std::string_view> pathsA, pathsB;
	pathsA.reserve(a.size());
	pathsB.reserve(b.size());
	for(auto &f : a) pathsA.emplace_back(f.path);
	for(auto &f : b) pathsB.emplace_back(f.path);
	std::ranges::sort(pathsA);
	std::ranges::sort(pathsB);
	return pathsA == pathsB;
}

void GameBrowserView::loadGameList()
{
	beginScan();
}

void GameBrowserView::beginScan()
{
	auto suspendCtx = app().suspendPreviewDrawing(); // replaces the rows, see setSearch()
	endScan();
	gameList.clear();
	visibleGames.clear();
	auto &searchPath = app().gameListPath;
	selectFolderBtn.setName(searchPath.size() ? "更换游戏文件夹" : "选择游戏文件夹");
	// Nothing is scanned until a folder is picked with that button. Walking
	// storage the user never pointed at costs minutes and produces a list nobody
	// asked for; with no folder set, the button is the whole screen.
	if(searchPath.empty())
	{
		place();
		postDraw();
		return;
	}
	// Set before laying anything out: with no list yet this is what decides
	// whether the "scanning" row exists, and place() has to measure it.
	scanning = true;
	// The folder usually holds what it held last time, so show that straight
	// away and let the scan below confirm it. Nothing is trusted blindly: if the
	// scan disagrees the list is rebuilt from what it actually found.
	cachedFiles = loadListCache(std::string_view{searchPath});
	if(cachedFiles.size())
	{
		auto files = cachedFiles;
		buildGameList(files);
	}
	// Listing a folder is blocking I/O and on Android it's a call into the
	// system's storage provider, so it runs on its own thread. Slicing it across
	// frames wasn't enough: a single listing can outlast a frame several times
	// over, and every one of them landed on the thread that has to draw.
	auto job = std::make_shared<ScanJob>(appContext(),
		std::string{searchPath.data(), searchPath.size()}, ScanLimits::defaultMaxDepth);
	scanJob = job;
	makeDetachedThread([job]{ job->run(); });
	scanPollTimer.runIn(ScanLimits::pollInterval, ScanLimits::pollInterval);
	place();
	postDraw();
}

bool GameBrowserView::pollScan()
{
	if(!scanJob)
		return false;
	if(!scanJob->done.load(std::memory_order_acquire))
	{
		// deadline is fixed before the worker starts, so reading it here is safe
		if(SteadyClock::now() <= scanJob->deadline + ScanLimits::overrun)
			return true; // keep polling
		log.error("giving up on a scan that ran past its deadline");
		endScan();
		place();
		postDraw();
		return false;
	}
	finishScan();
	return false;
}

void GameBrowserView::buildGameList(std::vector<ScannedFile> &files)
{
	gameList.clear();
	gameList.reserve(files.size());
	for(auto &f : files)
	{
		gameList.emplace_back(attachParams(), std::move(f.path), f.name, std::move(f.dir));
	}
	// Group by folder first so a sub-folder's games stay together.
	std::ranges::sort(gameList,
		[](const GameEntry &a, const GameEntry &b)
		{
			if(a.dir != b.dir)
				return caselessLexCompare(a.dir, b.dir);
			return caselessLexCompare(a.name, b.name);
		});
	dedupeGameList();
	allRowsPlaced = false;
	// a rescan replaces the entries the filter pointed at
	applySearch();
}

// At most `chars` characters of a UTF-8 string, with "…" if it was cut
static std::string utf8Prefix(std::string_view s, size_t chars)
{
	size_t pos = 0;
	for(size_t n = 0; pos < s.size() && n < chars; n++)
	{
		pos++;
		while(pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
			pos++;
	}
	if(pos >= s.size())
		return std::string{s};
	return std::string{s.substr(0, pos)} + "…";
}

static std::string lowerAscii(std::string_view s)
{
	std::string out{s};
	for(auto &c : out)
	{
		if(c >= 'A' && c <= 'Z')
			c = char(c - 'A' + 'a');
	}
	return out;
}

void GameBrowserView::setSearch(std::string_view query)
{
	// the preview's emulation thread draws this list: hold it while the rows change
	auto suspendCtx = app().suspendPreviewDrawing();
	// surrounding spaces are noise, not something to match
	while(query.size() && query.front() == ' ')
		query.remove_prefix(1);
	while(query.size() && query.back() == ' ')
		query.remove_suffix(1);
	if(query == searchQuery)
		return;
	searchQuery = query;
	applySearch();
	// rows shift under the filter, so the old highlight would mark another game
	clearSelection();
	resetScroll();
	// both texts changed: drawing one without laying it out again reuses the
	// old string's glyph positions (the count came out mismatched)
	searchBarText.place();
	searchCountText.place();
	// This runs on every key typed. Only the row count changed and every row's
	// text was laid out when the list was built, so re-laying out all of them
	// (place()) would make typing lag on a big list.
	if(yCellSize && allRowsPlaced)
		setYCellSize(yCellSize);
	else
		place();
	postDraw();
}

void GameBrowserView::applySearch()
{
	visibleGames.clear();
	if(!searchActive())
	{
		searchBarText.setName("搜索游戏…");
		searchCountText.setName(std::format("{} 个", gameList.size()));
		return;
	}
	// every space-separated word must appear; ASCII compares without case,
	// Chinese matches as typed
	std::vector<std::string> words;
	auto query = lowerAscii(searchQuery);
	// Chinese keyboards type a full-width space between words
	for(size_t p; (p = query.find("\xE3\x80\x80")) != std::string::npos;)
		query.replace(p, 3, " ");
	for(size_t pos = 0; pos < query.size();)
	{
		auto end = query.find(' ', pos);
		if(end == std::string::npos)
			end = query.size();
		if(end > pos)
			words.emplace_back(query.substr(pos, end - pos));
		pos = end + 1;
	}
	for(size_t i = 0; i < gameList.size(); i++)
	{
		auto haystack = lowerAscii(gameList[i].dir + gameList[i].name);
		if(std::ranges::all_of(words, [&](auto &w){ return haystack.find(w) != std::string::npos; }))
			visibleGames.push_back(i);
	}
	// the bar has room for a short query; the field shows all of it while typing
	searchBarText.setName(std::format("{}（{} 个）", utf8Prefix(searchQuery, 10), visibleGames.size()));
	// shown next to the edit box while typing, which has the query itself
	searchCountText.setName(std::format("{} 个", visibleGames.size()));
}

void GameBrowserView::openSearchField([[maybe_unused]] const Input::Event &e)
{
	closeSearchField();
	#ifdef __ANDROID__
	// An edit box laid over the bar itself: the list below narrows as each key
	// is typed and stays in view with the preview, nothing is pushed over them
	searchField = std::make_unique<Input::TextField>(appContext(),
		[this](const char *str)
		{
			// Confirmed (str) or closed with Back (null): either way the live
			// filter already holds what was typed. The field itself is released
			// later, never from inside its own callback.
			if(str)
				setSearch(str);
			postDraw();
		},
		searchQuery.c_str(), "搜索", attachParams().viewManager.defaultFace.fontSettings().pixelHeight());
	searchField->setOnTextChange([this](const char *str){ setSearch(str); });
	searchFieldRect = searchEditRect();
	searchFieldLayout = fullRect;
	searchField->place(searchFieldRect);
	postDraw(); // the bar now leaves its text to the edit box
	#else
	pushAndShowNewCollectTextInputView(attachParams(), e, "输入游戏名（中文或英文，多个词用空格分隔）",
		searchQuery.c_str(),
		[this](CollectTextInputView &, const char *str)
		{
			if(str)
				setSearch(str);
			return true;
		});
	#endif
}

// Main thread only: follow a layout change with the edit box
void GameBrowserView::syncSearchField()
{
	if(!searchField)
		return;
	// The screen turned (or the window otherwise changed): put the keyboard away
	// instead of chasing the bar with the edit box. The filter stays; a tap on
	// the bar opens the box again.
	if(fullRect != searchFieldLayout || searchEditRect().xSize() <= 0)
	{
		closeSearchField();
	}
	else if(searchFieldRect != searchEditRect())
	{
		searchFieldRect = searchEditRect();
		#ifdef __ANDROID__ // the edit box only exists there, see openSearchField()
		searchField->place(searchFieldRect);
		#endif
	}
}

void GameBrowserView::closeSearchField()
{
	if(!searchField)
		return;
	searchField.reset();
	postDraw();
}

// While typing: the edit box takes the bar up to the match count, which sits
// left of 「清除」
WRect GameBrowserView::searchEditRect() const
{
	int inset = searchBarRect.ySize() / 10;
	return {{searchBarRect.x + searchBarRect.ySize() / 3, searchBarRect.y + inset},
		{searchCountRect.x, searchBarRect.y2 - inset}};
}

void GameBrowserView::finishScan()
{
	auto suspendCtx = app().suspendPreviewDrawing(); // replaces the rows, see setSearch()
	auto job = std::move(scanJob);
	scanning = false;
	log.info("scanned {} directories, {} entries, found {} files{}",
		job->dirsListed, job->entriesSeen, job->files.size(),
		job->truncated ? " (truncated)" : "");
	bool unchanged = cachedFiles.size() && sameScannedFiles(cachedFiles, job->files);
	// A partial scan would cache a list that's missing games, and every later
	// launch would start from it. An unchanged folder already has its cache on
	// disk, so rewriting the same bytes every launch buys nothing.
	if(!job->truncated && !unchanged)
		saveListCache(std::string_view{app().gameListPath}, job->files);
	if(unchanged)
	{
		// The list on screen is already right, and rebuilding it would throw
		// away every menu item just to make the same ones again.
		log.info("folder is unchanged since the last scan");
	}
	else
	{
		buildGameList(job->files);
		place();
	}
	cachedFiles = {};
	if(job->truncated)
	{
		// Saying "the first 0 games" when nothing was found is useless; that
		// case needs to tell the user what to do instead.
		if(gameList.empty())
			app().postErrorMessage(8, "扫描超时：这个文件夹太大。请用「选择游戏文件夹」直接指向存放游戏的文件夹");
		else
			app().postMessage(6, false, std::format("文件夹内容过多，只列出了前 {} 个游戏", gameList.size()));
	}
	postDraw();
}

void GameBrowserView::endScan()
{
	scanPollTimer.cancel();
	if(scanJob)
	{
		// The worker holds its own reference and drops out as soon as it sees
		// this, so nothing here has to wait for it.
		scanJob->cancelled.store(true, std::memory_order_relaxed);
		scanJob = {};
	}
	scanning = false;
	cachedFiles = {};
}

void GameBrowserView::dedupeGameList()
{
	if(gameList.size() < 2)
		return;
	auto before = gameList.size();
	// Pass 1: for each stem keep the best-ranked file. A folder can hold
	// thousands of entries, so this groups by a lowercased stem rather than
	// comparing every pair.
	std::unordered_map<std::string, size_t> bestOfStem;
	bestOfStem.reserve(gameList.size());
	std::vector<bool> drop(gameList.size(), false);
	for(size_t i = 0; i < gameList.size(); i++)
	{
		// The folder is part of the key: two sub-folders may legitimately hold
		// same-named files, and those are different entries.
		auto stem = stemOf(gameList[i].name);
		std::string key = gameList[i].dir;
		key.reserve(key.size() + stem.size());
		for(auto c : stem)
			key.push_back(toLower(c));
		auto [it, inserted] = bestOfStem.try_emplace(std::move(key), i);
		if(inserted)
			continue;
		auto &best = it->second;
		// On a tie the earlier entry wins, so exactly one survives.
		if(contentRank(gameList[i].name) < contentRank(gameList[best].name))
		{
			drop[best] = true;
			best = i;
		}
		else
		{
			drop[i] = true;
		}
	}
	// Pass 2: drop the per-disc sheets of any playlist that survived. Playlists
	// are rare, so this only walks the ones actually present.
	std::vector<size_t> playlists;
	for(auto &[_key, idx] : bestOfStem)
	{
		if(!drop[idx] && endsWithAnyCaseless(gameList[idx].name, ".m3u"))
			playlists.push_back(idx);
	}
	if(playlists.size())
	{
		for(size_t i = 0; i < gameList.size(); i++)
		{
			if(drop[i])
				continue;
			auto stem = stemOf(gameList[i].name);
			for(auto p : playlists)
			{
				if(p != i && gameList[p].dir == gameList[i].dir
					&& isDiscOfPlaylist(stem, stemOf(gameList[p].name)))
				{
					drop[i] = true;
					break;
				}
			}
		}
	}
	// Pass 3: a folder holding a descriptor hides the bare images in it. The
	// descriptor already covers the whole disc, and the image next to it is the
	// data the descriptor points at -- often under a completely different name
	// ("LANGRISSER_3.cue" beside "梦幻模拟战三.bin"), so matching on the name
	// isn't enough. Disc dumps live one game to a folder, which is what makes
	// the folder a safe unit here.
	std::unordered_set<std::string_view> dirsWithDescriptor;
	for(size_t i = 0; i < gameList.size(); i++)
	{
		if(!drop[i] && isDiscDescriptor(gameList[i].name))
			dirsWithDescriptor.insert(gameList[i].dir);
	}
	if(dirsWithDescriptor.size())
	{
		for(size_t i = 0; i < gameList.size(); i++)
		{
			if(drop[i] || !isBareDiscImage(gameList[i].name))
				continue;
			if(dirsWithDescriptor.contains(gameList[i].dir))
				drop[i] = true;
		}
	}
	if(std::ranges::none_of(drop, [](bool b) { return b; }))
		return;
	std::vector<GameEntry> deduped;
	deduped.reserve(gameList.size());
	for(size_t i = 0; i < gameList.size(); i++)
	{
		if(!drop[i])
			deduped.emplace_back(std::move(gameList[i]));
	}
	gameList = std::move(deduped);
	log.info("hid {} duplicate entries, {} games listed", before - gameList.size(), gameList.size());
}

void GameBrowserView::resumePreview()
{
	if(!app().system().hasContent())
		return;
	app().startPreviewEmulation();
	if(fastForwardActive)
		app().setRunSpeed(app().altSpeedAsDouble(AltSpeedMode::fast));
}

bool GameBrowserView::onDocumentPicked(const DocumentPickerEvent &e)
{
	// a picked folder goes the usual way: browse it in the file picker
	if(appContext().fileUriType(e.uri) == FS::file_type::directory)
		return false;
	// A game from outside the list starts right away instead of in the preview
	app().stopPreviewEmulation();
	lastLoadedPath = FS::PathString{e.uri};
	app().onSelectFileFromPicker({}, e.uri, e.displayName, appContext().defaultInputEvent(), {}, attachParams());
	return true;
}

void GameBrowserView::onGameClicked(int idx, const Input::Event &e)
{
	if(idx < 0 || idx >= (int)gameList.size())
		return;
	// tapped while still typing: the filter stays, the keyboard goes
	closeSearchField();
	auto &entry = gameList[idx];
	auto path = std::string{entry.path};
	if(app().system().hasContent() &&
		path == std::string_view{lastLoadedPath})
	{
		app().enterGameFromPreview(e);
		return;
	}
	auto &name = entry.name;
	lastLoadedPath = FS::PathString{path};
	app().stopPreviewEmulation();
	app().createSystemWithMedia({}, path, name, e, {}, attachParams(),
		[this](const Input::Event &)
		{
			app().startPreviewEmulation();
			if(fastForwardActive)
			{
				app().setRunSpeed(app().altSpeedAsDouble(AltSpeedMode::fast));
			}
		}, this);
}

void GameBrowserView::place()
{
	// place() shrinks this view's rect to the table, so only a rect that differs
	// from that came from the controller and is the whole area to lay out in;
	// re-placing from inside (scan progress etc.) keeps the last one
	if(viewRect() != tableRect)
		fullRect = viewRect();
	if(fullRect.xSize() > fullRect.ySize())
	{
		// Landscape: preview on the left at full height (stacked, it would only
		// get 40% of an already short screen), list in a column on the right
		int listW = fullRect.xSize() * 42 / 100;
		listRect = WRect{{fullRect.x2 - listW, fullRect.y}, {fullRect.x2, fullRect.y2}};
		previewRect = WRect{{fullRect.x, fullRect.y}, {listRect.x, fullRect.y2}};
	}
	else
	{
		int previewH = fullRect.ySize() * 40 / 100;
		previewRect = WRect{{fullRect.x, fullRect.y}, {fullRect.x2, fullRect.y + previewH}};
		listRect = WRect{{fullRect.x, previewRect.y2}, {fullRect.x2, fullRect.y2}};
	}

	searchBarText.place();
	searchCountText.place();
	clearSearchBtn.place();
	noMatchItem.place();
	// as tall as a list row, so it's as easy to hit
	auto barH = IG::makeEvenRoundedUp(searchBarText.ySize() * 2);
	searchBarRect = WRect{{listRect.x, listRect.y}, {listRect.x2, listRect.y + barH}};
	int clearW = clearSearchBtn.xSize() + barH;
	clearSearchRect = WRect{{searchBarRect.x2 - clearW, searchBarRect.y}, {searchBarRect.x2, searchBarRect.y2}};
	// room for "1234 个" (清除 is two characters wide)
	int countW = clearSearchBtn.xSize() * 2;
	searchCountRect = WRect{{clearSearchRect.x - countW, searchBarRect.y}, {clearSearchRect.x, searchBarRect.y2}};

	fastForwardBtn.place();
	auto btnW = std::max(fastForwardBtn.xSize(), 80);
	auto btnH = std::max(fastForwardBtn.ySize(), 32);
	int margin = 8;
	fastForwardRect = WRect{
		{previewRect.x + margin, previewRect.y + margin},
		{previewRect.x + margin + btnW, previewRect.y + margin + btnH}
	};
	auto ffColor = fastForwardActive
		? Gfx::PackedColor::format.build(0.9, 0.2, 0.2, 0.5)
		: Gfx::PackedColor::format.build(0.2, 0.5, 0.9, 0.5);
	ffBtnQuads.write(0, {.bounds = fastForwardRect.as<int16_t>(), .color = ffColor});

	tableRect = WRect{{listRect.x, searchBarRect.y2}, {listRect.x2, listRect.y2}};
	// TableView::place() lays out the rows that exist now, so only an unfiltered
	// list gets every game laid out
	allRowsPlaced = !searchActive();

	setViewRect(tableRect, tableRect);
	app().viewController().setPreviewDisplayRect(previewRect);
	if(searchField && (fullRect != searchFieldLayout || searchFieldRect != searchEditRect()))
	{
		// While the preview runs, the emulation thread draws the window and a
		// rotation's re-layout runs on it too (Window::draw() dispatches the
		// resize). The system's edit box can only be touched from the main
		// thread -- doing it from here crashed -- so hand it over.
		auto &task = app().systemTask;
		if(task.isStarted() && thisThreadId() == task.threadId())
			appContext().runOnMainThread([this](ApplicationContext){ syncSearchField(); });
		else
			syncSearchField();
	}

	auto bgColor = Gfx::PackedColor::format.build(0.08, 0.08, 0.08, 1.0);
	bgQuads.write(0, {.bounds = listRect.as<int16_t>(), .color = bgColor});
	auto barColor = Gfx::PackedColor::format.build(0.2, 0.2, 0.2, 1.0);
	int barInset = std::max(2, barH / 10);
	auto barBox = WRect{{searchBarRect.x + barInset, searchBarRect.y + barInset},
		{searchBarRect.x2 - barInset, searchBarRect.y2 - barInset}};
	bgQuads.write(1, {.bounds = barBox.as<int16_t>(), .color = barColor});

	TableView::place();
}

void GameBrowserView::prepareDraw()
{
	TableView::prepareDraw();
	searchBarText.prepareDraw();
	searchCountText.prepareDraw();
	clearSearchBtn.prepareDraw();
	fastForwardBtn.prepareDraw();
}

void GameBrowserView::draw(Gfx::RendererCommands &cmds, ViewDrawParams params) const
{
	using namespace Gfx;
	if(bgQuads)
	{
		cmds.set(BlendMode::OFF);
		cmds.basicEffect().disableTexture(cmds);
		cmds.basicEffect().setModelView(cmds, Mat4::ident());
		cmds.setColor(ColorName::WHITE);
		cmds.setVertexArray(bgQuads);
		cmds.setVertexBuffer(bgQuads);
		cmds.drawQuads(0, 2);
	}
	if(app().viewController().isPreviewMode() && ffBtnQuads)
	{
		cmds.set(BlendMode::ALPHA);
		cmds.basicEffect().disableTexture(cmds);
		cmds.basicEffect().setModelView(cmds, Mat4::ident());
		cmds.setColor(ColorName::WHITE);
		cmds.setVertexArray(ffBtnQuads);
		cmds.setVertexBuffer(ffBtnQuads);
		cmds.drawQuads(0, 1);
		fastForwardBtn.draw(cmds, {.rect = fastForwardRect, .color = Color(ColorName::WHITE), .align = {Origin::center, Origin::center}});
	}
	if(searchField)
	{
		// the edit box over the bar shows the query; the bar adds the count
		searchCountText.draw(cmds, {.rect = searchCountRect, .color = Color{.6f, .6f, .6f}, .align = C2DO});
		clearSearchBtn.draw(cmds, {.rect = clearSearchRect, .color = Color{0.f, .8f, 1.f}, .align = C2DO});
	}
	else
	{
		auto textRect = searchBarRect;
		if(searchActive())
			textRect.x2 = clearSearchRect.x;
		// grey placeholder until something is typed
		searchBarText.draw(cmds, {.rect = textRect, .xIndent = searchBarRect.ySize() / 3,
			.color = searchActive() ? Color(ColorName::WHITE) : Color{.6f, .6f, .6f}, .align = LC2DO});
		if(searchActive())
			clearSearchBtn.draw(cmds, {.rect = clearSearchRect, .color = Color{0.f, .8f, 1.f}, .align = C2DO});
	}
	TableView::draw(cmds, params);
}

void GameBrowserView::onShow()
{
	TableView::onShow();
	if(gameList.empty() && !scanning)
		loadGameList();
}

void GameBrowserView::onHide()
{
	// Nothing is shown while hidden, and an in-flight scan would keep asking the
	// screen for frames; onShow starts it again if the list is still empty.
	endScan();
	closeSearchField();
	TableView::onHide();
}

void GameBrowserView::onAddedToController(ViewController *, const Input::Event &e)
{
	TableView::onAddedToController(nullptr, e);
}

bool GameBrowserView::inputEvent(const Input::Event &e, ViewInputEventParams p)
{
	if(auto motionEv = e.motionEvent();
		motionEv && motionEv->isPointer() && motionEv->pushed() && searchBarRect.overlaps(motionEv->pos()))
	{
		if((searchActive() || searchField) && clearSearchRect.overlaps(motionEv->pos()))
		{
			closeSearchField();
			setSearch({});
		}
		else
		{
			openSearchField(e);
		}
		return true;
	}
	if(app().viewController().isPreviewMode())
	{
		if(auto motionEv = e.motionEvent())
		{
			if(motionEv->isPointer() && motionEv->pushed() &&
				fastForwardRect.overlaps(motionEv->pos()))
			{
				fastForwardBtn.inputEvent(e, {.parentPtr = this});
				return true;
			}
		}
	}
	return TableView::inputEvent(e, p);
}

}
