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
	// it returns, so it has to be bounded rather than merely slow. The entry and
	// game caps bound a wide tree; the deadline is the backstop that holds no
	// matter how slow the provider answering each listing is -- a second of
	// delay on a huge folder is a bad first frame, a minute of it is a bug
	// report about the app being dead.
	struct ScanLimits
	{
		static constexpr int defaultMaxDepth = 4;
		static constexpr size_t maxGames = 5000;
		static constexpr size_t maxEntries = 20000;
		static constexpr SteadyClockDuration budget = Milliseconds{1000};

		// 0 lists the folder without descending into it at all.
		int maxDepth{defaultMaxDepth};
		SteadyClockTimePoint deadline{SteadyClock::now() + budget};
		size_t entriesSeen{};
		bool truncated{};

		bool spent() const { return SteadyClock::now() > deadline; }
	};

	std::vector<GameEntry> gameList{};
	TextMenuItem selectFolderBtn;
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
	void scanDirectory(CStringView uri, std::string_view relDir, int depth, ScanLimits &limits);
	void dedupeGameList();
	void onGameClicked(int idx, const Input::Event &e);
};

}
