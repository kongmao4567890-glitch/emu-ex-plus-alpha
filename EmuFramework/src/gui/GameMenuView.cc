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

#include <emuframework/GameMenuView.hh>
#include <emuframework/EmuApp.hh>
#include "GameMenuPages.hh"
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Renderer.hh>
#include <imagine/input/Event.hh>
#include <imagine/logger/SystemLogger.hh>
#include <algorithm>
import imagine;

namespace EmuEx
{

using namespace GM;

[[maybe_unused]] constexpr SystemLogger log{"GameMenuView"};

static constexpr std::array<std::string_view, gameMenuTabCount> tabNames{"常规", "金手指", "存档", "倒带", "虚拟按键", "手柄映射", "翻译"};

GameMenuView::GameMenuView(ViewAttachParams attach, GameMenuTab tab_):
	View{attach},
	panelPainter{std::make_unique<Painter>(attach.rendererTask)},
	barPainter{std::make_unique<Painter>(attach.rendererTask)},
	tabPainter{std::make_unique<Painter>(attach.rendererTask)},
	labels{std::make_unique<Labels>(attach.rendererTask)},
	tab{tab_} {}

GameMenuView::~GameMenuView() = default;

CanvasView *GameMenuView::currentPage() const
{
	if(subPage)
		return subPage.get();
	return pages[size_t(tab)].get();
}

CanvasView &GameMenuView::page(GameMenuTab t, const Input::Event &e)
{
	auto &p = pages[size_t(t)];
	if(!p)
	{
		p = makeGameMenuTabPage(attachParams(), *this, t);
		if(controller())
			p->setController(controller(), e);
	}
	return *p;
}

void GameMenuView::layoutPage(CanvasView &p)
{
	if(panelRect.xSize() <= 0)
		return;
	p.setViewRect(panelRect, displayRect());
	p.place();
}

void GameMenuView::onAddedToController(ViewController *c, const Input::Event &e)
{
	keyNavOnAdd = bool(e.keyEvent());
	page(tab, e).setController(c, e);
}

void GameMenuView::selectTab(GameMenuTab t, const Input::Event &e)
{
	if(subPage)
	{
		subPage->onHide();
		retiredPage = std::move(subPage);
	}
	if(t == tab && pages[size_t(t)])
	{
		buildBar();
		postDraw();
		return;
	}
	if(auto *old = pages[size_t(tab)].get())
	{
		old->onHide();
		old->resetInputState();
	}
	tab = t;
	revealTab = true;
	auto &p = page(t, e);
	layoutPage(p);
	p.onShow();
	buildBar();
	postDraw();
}

void GameMenuView::openPage(GameMenuPage id, const Input::Event &e)
{
	if(id == GameMenuPage::none)
	{
		closePage();
		return;
	}
	if(subPage)
	{
		subPage->onHide();
		retiredPage = std::move(subPage);
	}
	else if(auto *p = pages[size_t(tab)].get())
	{
		p->onHide();
	}
	subPage = makeGameMenuSubPage(attachParams(), *this, id);
	if(controller())
		subPage->setController(controller(), e);
	layoutPage(*subPage);
	subPage->onShow();
	postDraw();
}

void GameMenuView::closePage()
{
	if(!subPage)
		return;
	subPage->onHide();
	// the page may be the caller, delete it once its event is done
	auto old = std::move(subPage);
	if(auto *p = pages[size_t(tab)].get())
	{
		layoutPage(*p);
		p->onShow();
	}
	postDraw();
	retiredPage = std::move(old);
}

void GameMenuView::refreshPage()
{
	if(auto *p = currentPage())
		p->rebuild();
}

void GameMenuView::step(int dir, const Input::Event &e)
{
	int next = (int(tab) + dir + gameMenuTabCount) % gameMenuTabCount;
	selectTab(GameMenuTab(next), e);
}

void GameMenuView::onShow()
{
	retiredPage.reset();
	if(auto *p = currentPage())
	{
		// labels like 「加速」 may have changed while the game ran
		layoutPage(*p);
		p->onShow();
	}
}

void GameMenuView::onHide()
{
	if(auto *p = currentPage())
		p->onHide();
}

void GameMenuView::place()
{
	auto r = viewRect();
	auto fonts = faces(app(), attachParams());
	auto m = screenMetrics(window());
	// the reference's margins: a little at the sides, more above and below when upright
	bool portrait = r.ySize() > r.xSize();
	int mx = m.px(portrait ? 20 : 24), my = m.px(portrait ? 50 : 16);
	int maxW = std::max(m.px(600), r.ySize() * 2);
	int w = std::min(r.xSize() - mx * 2, maxW);
	int x = r.xCenter() - w / 2;
	int barH = fonts.normal->nominalHeight() + m.px(22);
	barRect = {{x, r.y + my}, {x + w, r.y + my + barH}};
	panelRect = {{x, barRect.y2}, {x + w, r.y2 - my}};
	buildBar();
	for(auto &p : pages)
	{
		if(p)
			layoutPage(*p);
	}
	if(subPage)
		layoutPage(*subPage);
}

void GameMenuView::refreshPanel()
{
	buildBar();
	postDraw();
}

void GameMenuView::buildBar()
{
	if(barRect.xSize() <= 0)
		return;
	auto fonts = faces(app(), attachParams());
	auto m = screenMetrics(window());
	auto &bp = *barPainter;
	auto &tp = *tabPainter;
	bp.clear();
	tp.clear();
	panelPainter->clear();
	// see-through as far as 「菜单透明度」 says, to keep an eye on the game
	panelPainter->round(panelRect, rgb(0x030811, app().gameMenu.menuAlpha / 100.f), m.px(15));
	labels->reset();
	int gap = m.px(6);
	int lrW = m.px(52);
	leftRect = {{barRect.x, barRect.y}, {barRect.x + lrW, barRect.y2}};
	rightRect = {{barRect.x2 - lrW, barRect.y}, {barRect.x2, barRect.y2}};
	tabsArea = {{leftRect.x2 + gap, barRect.y}, {rightRect.x - gap, barRect.y2}};
	// tabs size to their text, and scroll when they don't all fit
	std::array<int, gameMenuTabCount> widths;
	int total = 0;
	for(int i = 0; i < gameMenuTabCount; i++)
	{
		auto &l = labels->add(tabNames[i], Font::normal, *fonts.normal, {{0, 0}, {10000, 1}}, Colors::tabText);
		widths[i] = std::max(l.text.width() + m.px(30), m.px(80));
		total += widths[i] + (i ? gap : 0);
	}
	labels->reset();
	int spare = tabsArea.xSize() - total;
	if(spare > 0)
		tabScroll = 0;
	int x = tabsArea.x;
	for(int i = 0; i < gameMenuTabCount; i++)
	{
		tabRects[i] = {{x, barRect.y + m.px(4)}, {x + widths[i], barRect.y2}};
		x += widths[i] + gap;
	}
	if(spare <= 0)
	{
		// a newly picked tab scrolls into view, otherwise they stay where dragged
		if(std::exchange(revealTab, false))
		{
			auto sel = tabRects[size_t(tab)];
			if(sel.x - tabScroll < tabsArea.x)
				tabScroll = sel.x - tabsArea.x;
			else if(sel.x2 - tabScroll > tabsArea.x2)
				tabScroll = sel.x2 - tabsArea.x2;
		}
		tabScroll = std::clamp(tabScroll, 0, std::max(0, total - tabsArea.xSize()));
		for(auto &r : tabRects)
			r -= WPt{tabScroll, 0};
	}
	int radius = m.px(12);
	for(int i = 0; i < gameMenuTabCount; i++)
	{
		bool sel = i == int(tab);
		bool pressed = i == pressedTab;
		auto r = tabRects[i];
		tp.shape(r, Shape::topRoundFill, sel ? Colors::tabSelFill : Colors::tabFill, radius);
		tp.shape(r, Shape::topRoundStroke, pressed ? Colors::text : (sel ? Colors::tabSelStroke : Colors::tabStroke), radius);
		labels->add(tabNames[i], Font::normal, *fonts.normal, r, sel ? Colors::text : Colors::tabText, C2DO, true);
	}
	for(int side = 0; side < 2; side++)
	{
		auto r = side ? rightRect : leftRect;
		bool pressed = pressedTab == (side ? -3 : -2);
		bp.shape(r, Shape::topRoundFill, Colors::black, m.px(14));
		bp.shape(r, Shape::topRoundStroke, pressed ? Colors::text : rgb(0x2E2E2E), m.px(14));
		labels->add(side ? "R" : "L", Font::normal, *fonts.normal, r, Colors::white, C2DO);
	}
	auto &task = rendererTask();
	bp.upload(task);
	tp.upload(task);
	panelPainter->upload(task);
}

void GameMenuView::prepareDraw()
{
	labels->prepareDraw();
	if(auto *p = currentPage())
		p->prepareDraw();
}

void GameMenuView::draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams) const
{
	auto tex = atlas(app());
	// the panel itself first, the page draws inside it
	panelPainter->draw(cmds, tex);
	if(auto *p = currentPage())
		p->draw(cmds);
	cmds.setClipRect(renderer().makeClipRect(window(), tabsArea));
	cmds.setClipTest(true);
	tabPainter->draw(cmds, tex);
	labels->draw(cmds, true);
	cmds.setClipTest(false);
	barPainter->draw(cmds, tex);
	labels->draw(cmds, false);
}

bool GameMenuView::inputEvent(const Input::Event &e, ViewInputEventParams)
{
	if(auto key = e.keyEvent())
	{
		if(key->pushed(Input::DefaultKey::CANCEL))
		{
			// pages with their own dialogs/handling get first go
			if(auto *p = currentPage(); p && p->inputEvent(e))
				return true;
			if(subPage)
			{
				closePage();
				return true;
			}
			app().showEmulation();
			return true;
		}
		if(key->pushed(Input::Keycode::GAME_L1))
		{
			step(-1, e);
			return true;
		}
		if(key->pushed(Input::Keycode::GAME_R1))
		{
			step(1, e);
			return true;
		}
	}
	else if(auto m = e.motionEvent(); m && m->isPointer() && (barRect.overlaps(m->pos()) || pressedTab != -1 || tabDragFrom != -1))
	{
		auto hitAt = [&](WPt pos)
		{
			if(leftRect.overlaps(pos))
				return -2;
			if(rightRect.overlaps(pos))
				return -3;
			if(!tabsArea.overlaps(pos))
				return -1;
			for(int i = 0; i < gameMenuTabCount; i++)
			{
				if(tabRects[i].overlaps(pos))
					return i;
			}
			return -1;
		};
		if(m->pushed())
		{
			pressedTab = hitAt(m->pos());
			// the tabs scroll along with a finger dragged across them
			tabDragging = false;
			tabDragFrom = tabsArea.overlaps(m->pos()) ? m->pos().x : -1;
			tabDragScroll = tabScroll;
			buildBar();
			postDraw();
			return true;
		}
		if(tabDragFrom != -1)
		{
			int dx = m->pos().x - tabDragFrom;
			if(!tabDragging && std::abs(dx) > screenMetrics(window()).px(8))
			{
				tabDragging = true;
				pressedTab = -1;
			}
			if(tabDragging)
			{
				tabScroll = tabDragScroll - dx;
				buildBar();
				postDraw();
			}
			if(m->isOff())
			{
				tabDragFrom = -1;
				if(std::exchange(tabDragging, false))
					return true;
			}
		}
		if(m->isOff())
		{
			int p = std::exchange(pressedTab, -1);
			buildBar();
			postDraw();
			if(p != -1 && !m->canceled() && hitAt(m->pos()) == p)
			{
				if(p == -2)
					step(-1, e);
				else if(p == -3)
					step(1, e);
				else
					selectTab(GameMenuTab(p), e);
			}
			return true;
		}
		return true;
	}
	// may close this view, so nothing after it
	if(auto *p = currentPage())
		return p->inputEvent(e, {.parentPtr = p});
	return false;
}

}
