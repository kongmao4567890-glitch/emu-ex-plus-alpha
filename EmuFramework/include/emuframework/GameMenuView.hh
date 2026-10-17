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
	along with EmuFramework.  If not, see <http://www.gnu.org/licenses/> */

#include <emuframework/EmuAppHelper.hh>
#include <imagine/gui/View.hh>
#include <imagine/gui/MenuItem.hh>
#include <imagine/gfx/GfxText.hh>
#include <imagine/gfx/Quads.hh>
#include <imagine/util/rectangle2.h>
#include <memory>
#include <vector>
#include <array>
#include <functional>
#include <string>

namespace EmuEx
{

using namespace IG;

// Shared between the view's title and the ViewStack lookups that find it by name
inline constexpr std::u16string_view gameMenuViewName{u"游戏菜单"};
inline constexpr std::u16string_view quickMenuViewName{u"快捷菜单"};

enum class GameMenuTab : uint8_t
{
	General, Cheats, Saves, Rewind, VControls
};

inline constexpr int gameMenuTabCount = 5;

// A grid of large buttons (the game menu's 「常规」 page, the quick menu)
class TileGridView : public View, public EmuAppHelper
{
public:
	using Action = std::function<void(const Input::Event &)>;

	TileGridView(ViewAttachParams attach, int maxColumns = 3);
	void addTile(std::string label, Action action);
	void setTileLabel(size_t idx, std::string label);
	void setHeader(std::string text);
	void place() override;
	void prepareDraw() override;
	void draw(Gfx::RendererCommands &__restrict__, ViewDrawParams p = {}) const override;
	bool inputEvent(const Input::Event &, ViewInputEventParams p = {}) override;
	void onAddedToController(ViewController *, const Input::Event &) override;
	int preferredHeight(int width) const;

private:
	struct Tile
	{
		TextMenuItem text;
		Action action;
		WRect rect{};
	};
	std::vector<std::unique_ptr<Tile>> tiles;
	Gfx::Text header;
	Gfx::IColQuads quads;
	WRect headerRect{};
	int maxColumns;
	int selected{-1};
	int pressed{-1};
	bool hasHeader{};

	void writeQuads();
	int tileAt(WPt pos) const;
	void activate(int idx, const Input::Event &);
};

// The in-game menu: a strip of tabs over the paused game, each tab a page
class GameMenuView : public View, public EmuAppHelper
{
public:
	GameMenuView(ViewAttachParams attach, GameMenuTab tab = GameMenuTab::General);
	~GameMenuView() override;
	void place() override;
	void prepareDraw() override;
	void draw(Gfx::RendererCommands &__restrict__, ViewDrawParams p = {}) const override;
	bool inputEvent(const Input::Event &, ViewInputEventParams p = {}) override;
	void onShow() override;
	void onHide() override;
	void onAddedToController(ViewController *, const Input::Event &) override;
	std::u16string_view name() const override { return gameMenuViewName; }
	void selectTab(GameMenuTab, const Input::Event &);
	GameMenuTab currentTab() const { return tab; }

private:
	std::array<TextMenuItem, gameMenuTabCount> tabText;
	TextMenuItem leftBtn;
	TextMenuItem rightBtn;
	std::array<std::unique_ptr<View>, gameMenuTabCount> pages;
	TileGridView *generalPage{};
	Gfx::IColQuads quads;
	std::array<WRect, gameMenuTabCount> tabRects{};
	WRect leftRect{}, rightRect{}, barRect{}, contentRect{};
	GameMenuTab tab;
	int pressedTab{-1}; // tabs, then -2 = L, -3 = R

	View &page(GameMenuTab, const Input::Event &);
	View *currentPage() const { return pages[size_t(tab)].get(); }
	std::unique_ptr<View> makePage(GameMenuTab);
	std::unique_ptr<TileGridView> makeGeneralPage();
	std::unique_ptr<TileGridView> makeRewindPage();
	void refreshGeneralLabels();
	void writeQuads();
	void step(int dir, const Input::Event &);
};

// Small panel the in-game floating button opens
class QuickMenuView : public View, public EmuAppHelper
{
public:
	QuickMenuView(ViewAttachParams attach);
	void place() override;
	void prepareDraw() override;
	void draw(Gfx::RendererCommands &__restrict__, ViewDrawParams p = {}) const override;
	bool inputEvent(const Input::Event &, ViewInputEventParams p = {}) override;
	void onAddedToController(ViewController *, const Input::Event &) override;
	std::u16string_view name() const override { return quickMenuViewName; }

private:
	TileGridView grid;
	Gfx::IColQuads quads;
	WRect panelRect{};

	void openTab(GameMenuTab, const Input::Event &);
	void close();
};

}
