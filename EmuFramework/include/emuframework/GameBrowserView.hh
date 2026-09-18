#pragma once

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

#include <emuframework/EmuAppHelper.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gui/TableView.hh>
#include <imagine/gui/MenuItem.hh>
#include <imagine/gfx/Quads.hh>
#include <imagine/fs/FSDefs.hh>
#include <imagine/time/Time.hh>
#include <imagine/base/baseDefs.hh>
#endif

namespace EmuEx
{

using namespace IG;

class GameBrowserView : public TableView, public EmuAppHelper
{
public:
	GameBrowserView(ViewAttachParams attach);
	~GameBrowserView();
	void place() final;
	void draw(Gfx::RendererCommands&, ViewDrawParams) const final;
	void prepareDraw() final;
	void onShow() final;
	void onHide() final;
	void onAddedToController(ViewController*, const Input::Event&) final;
	bool inputEvent(const Input::Event&, ViewInputEventParams) final;
	std::u16string_view name() const final { return u"游戏列表"; }

	WRect previewBounds() const { return previewRect; }

private:
	struct GameEntry
	{
		std::string path;
		// File name on its own. This is also handed to createSystemWithMedia as
		// the content's display name, which decides save file names, so the
		// sub-folder must stay out of it.
		std::string name;
		// Folder holding the file, relative to the search root, with a trailing
		// separator; empty for files sitting directly in the root.
		std::string dir;
		TextMenuItem text;
		// The list shows the game's name only: the folder a recursive scan found
		// it in is bookkeeping for de-duplication, not something to read.
		GameEntry(ViewAttachParams attach, std::string p, std::string_view n, std::string d)
			: path{std::move(p)}, name{n}, dir{std::move(d)}, text{std::string{n}, attach} {}
		MenuItem &menuItem() { return text; }
	};

	// Scanning runs on the UI thread, and the first frame can't be drawn until
	// it returns, so it has to be bounded. The deadline is an emergency brake
	// against a folder nobody meant to scan, not a routine limit: a real games
	// folder finishes in a fraction of it, and cutting a real one short leaves
	// the user staring at a list that is missing games for no visible reason.
	struct ScanLimits
	{
		static constexpr int defaultMaxDepth = 4;
		// The storage volume as a whole isn't a games folder, but a games folder
		// one level inside it is a normal way to keep them.
		static constexpr int volumeRootMaxDepth = 1;
		static constexpr size_t maxGames = 5000;
		static constexpr size_t maxEntries = 30000;
		// How long one frame may spend listing. The scan is spread over frames
		// rather than run to completion, so this is what keeps the app drawing
		// and answering touches while a big folder is walked.
		static constexpr SteadyClockDuration frameSlice = Milliseconds{6};
		// Overall stop, so a folder nobody meant to scan can't keep the app
		// busy forever. Nothing is blocked while it runs, so it can be generous.
		static constexpr SteadyClockDuration budget = Milliseconds{20000};

		int maxDepth{defaultMaxDepth};
		SteadyClockTimePoint deadline{SteadyClock::now() + budget};
		size_t entriesSeen{};
		size_t dirsListed{};
		bool truncated{};

		bool spent() const { return SteadyClock::now() > deadline; }
	};

	struct PendingDir
	{
		std::string uri;
		std::string relDir;
		int depth{};
	};

	// What a listing finds, before it becomes a menu item. Building the
	// TextMenuItems is what costs (every glyph of every name), so that is left
	// until the whole list is known.
	struct ScannedFile
	{
		std::string path;
		std::string name;
		std::string dir;
	};

	std::vector<GameEntry> gameList{};
	// Live only while a scan is running
	std::vector<PendingDir> pendingDirs{};
	std::vector<ScannedFile> scannedFiles{};
	// What the last completed scan found, as restored from disk. Kept so the
	// re-scan can tell whether anything actually changed.
	std::vector<ScannedFile> cachedFiles{};
	ScanLimits scanLimits{};
	size_t nextPendingDir{};
	OnFrameDelegate scanFrame{};
	bool scanning{};
	TextMenuItem selectFolderBtn;
	TextMenuItem scanningItem;
	TextMenuItem titleItem;
	TextMenuItem fastForwardBtn;
	FS::PathString lastLoadedPath{};
	Gfx::IColQuads bgQuads;
	Gfx::IColQuads ffBtnQuads;
	WRect previewRect{};
	WRect listRect{};
	WRect fastForwardRect{};
	bool fastForwardActive{};

	void loadGameList();
	void beginScan();
	bool advanceScan();
	void finishScan();
	void endScan();
	void listDirectory(CStringView uri, std::string_view relDir, int depth);
	void buildGameList(std::vector<ScannedFile> &files);
	// Walking the folder is the slow part and its result rarely changes, so a
	// completed scan is written out and replayed on the next launch. The list
	// shows immediately from it while a fresh scan runs to catch any changes.
	FS::PathString listCachePath() const;
	std::vector<ScannedFile> loadListCache(std::string_view searchPath) const;
	void saveListCache(std::string_view searchPath, const std::vector<ScannedFile> &files) const;
	static bool sameScannedFiles(const std::vector<ScannedFile> &a, const std::vector<ScannedFile> &b);
	void dedupeGameList();
	void onGameClicked(int idx, const Input::Event &e);
};

}
