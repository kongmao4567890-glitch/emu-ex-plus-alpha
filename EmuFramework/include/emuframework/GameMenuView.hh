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
#include <imagine/util/rectangle2.h>
#include <array>
#include <memory>
#include <string_view>

namespace EmuEx
{

using namespace IG;

namespace GM
{
class CanvasView;
class Painter;
class Labels;
}

// Shared between the view's title and the ViewStack lookups that find it by name
inline constexpr std::u16string_view gameMenuViewName{u"游戏菜单"};

enum class GameMenuTab : uint8_t
{
	General, Cheats, Saves, Rewind, VControls, Gamepad, Translate
};

inline constexpr int gameMenuTabCount = 7;

// Second-level pages that open inside the panel in place of the tab's page
enum class GameMenuPage : uint8_t
{
	none, basicSettings, quickSettings, touchSettings, floatSettings, systemInfo, translate
};

// The in-game menu: tabs over a rounded panel drawn on top of the paused game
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
	void openPage(GameMenuPage, const Input::Event &);
	void closePage();
	// re-lays out the tab's page (e.g. its labels changed)
	void refreshPage();
	// redraws the panel and tab bar (e.g. 「菜单透明度」 changed), pages untouched
	void refreshPanel();

private:
	std::array<std::unique_ptr<GM::CanvasView>, gameMenuTabCount> pages;
	std::unique_ptr<GM::CanvasView> subPage;
	// a closed page lives until the event that closed it is over
	std::unique_ptr<GM::CanvasView> retiredPage;
	std::unique_ptr<GM::Painter> panelPainter, barPainter, tabPainter;
	std::unique_ptr<GM::Labels> labels;
	std::array<WRect, gameMenuTabCount> tabRects{};
	WRect leftRect{}, rightRect{}, tabsArea{}, barRect{}, panelRect{};
	int tabScroll{};
	int tabDragFrom{-1}, tabDragScroll{};
	bool tabDragging{};
	bool revealTab{true};
	GameMenuTab tab;
	int pressedTab{-1}; // tabs, then -2 = L, -3 = R
	bool keyNavOnAdd{};

	GM::CanvasView &page(GameMenuTab, const Input::Event &);
	GM::CanvasView *currentPage() const;
	void layoutPage(GM::CanvasView &);
	void buildBar();
	void step(int dir, const Input::Event &);
};

}
