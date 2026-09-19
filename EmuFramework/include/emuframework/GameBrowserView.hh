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
#include <imagine/base/Timer.hh>
#endif
#include <memory>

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

	// Walking a folder is blocking I/O, and on Android it goes through the
	// system's storage provider: a single listing can take hundreds of
	// milliseconds and can't be interrupted part-way. Slicing it across frames
	// still put that I/O on the UI thread, which is why startup stayed slow, so
	// the walk now runs on its own thread and the UI only collects the result.
	struct ScanLimits
	{
		static constexpr int defaultMaxDepth = 4;
		// The search path is the config's "last browsed folder", and on a first
		// run nothing has been browsed yet, so it gets filled in with the whole
		// storage volume. That is not a folder the user pointed at, so it gets
		// listed once and never descended into: walking a whole volume the user
		// never chose is minutes of work for a list they didn't ask for.
		static constexpr int volumeRootMaxDepth = 0;
		// How long past its own deadline a scan may go before the view stops
		// waiting on it. The worker checks the deadline between entries, so this
		// only matters if a single listing wedges in the system's storage
		// provider -- better to offer the folder button than spin forever.
		static constexpr SteadyClockDuration overrun = Milliseconds{5000};
		static constexpr size_t maxGames = 5000;
		static constexpr size_t maxEntries = 30000;
		// Overall stop, so a folder nobody meant to scan can't keep a thread
		// busy forever. Nothing on screen waits for it, so it can be generous.
		static constexpr SteadyClockDuration budget = Milliseconds{20000};
		// How often the UI thread looks at the worker. Nothing blocks on this,
		// so it only decides how soon a finished scan shows up.
		static constexpr SteadyClockDuration pollInterval = Milliseconds{50};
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

	// Everything the worker thread touches lives here, not in the view: the view
	// can be closed while a scan is still running, so the job is shared and the
	// worker only ever writes to it.
	struct ScanJob;

	std::vector<GameEntry> gameList{};
	// What the last completed scan found, as restored from disk. Kept so the
	// re-scan can tell whether anything actually changed.
	std::vector<ScannedFile> cachedFiles{};
	std::shared_ptr<ScanJob> scanJob{};
	Timer scanPollTimer;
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
	void pollScan();
	void finishScan();
	void endScan();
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
