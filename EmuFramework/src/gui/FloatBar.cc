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

#include "FloatBar.hh"
#include "GameMenuPages.hh"
#include <emuframework/EmuApp.hh>
#include <emuframework/EmuInputView.hh>
#include <emuframework/EmuViewController.hh>
#include <emuframework/GameMenuView.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/input/Event.hh>
#include <algorithm>
#include <optional>
import imagine;

namespace EmuEx
{

using namespace GM;

static Icon itemIcon(FloatItemId id)
{
	switch(id)
	{
		case FloatItemId::cheats: return Icon::pointer;
		case FloatItemId::saves: return Icon::archive;
		case FloatItemId::rewind: return Icon::rewind;
		case FloatItemId::speed: return Icon::zap;
		case FloatItemId::screenshot: return Icon::crop;
		case FloatItemId::translate: return Icon::translate;
		case FloatItemId::settings: return Icon::navigation;
		case FloatItemId::quickSave: return Icon::save;
		case FloatItemId::quickLoad: return Icon::history;
		case FloatItemId::reload: return Icon::refresh;
		case FloatItemId::sound: return Icon::volume;
		case FloatItemId::gameMenu: return Icon::grid;
		case FloatItemId::exitGame: return Icon::power;
	}
	return Icon::settings;
}

FloatBar::FloatBar(ViewAttachParams attach, EmuInputView &view):
	view{view},
	painter{attach.rendererTask},
	labels{attach.rendererTask} {}

EmuApp &FloatBar::app() const { return view.appContext().applicationAs<EmuApp>(); }

bool FloatBar::isVisible() const
{
	// only over the game being played, not its preview in the game list
	return app().showFloatButton && app().system().hasContent() && app().viewController().isShowingEmulation();
}

void FloatBar::collapse()
{
	if(!expanded && pressedCell == -2)
		return;
	expanded = false;
	pressedCell = -2;
	rebuild();
	view.postDraw();
}

void FloatBar::place(WRect r)
{
	area = r;
	rebuild();
}

std::string FloatBar::label(FloatItemId id) const
{
	switch(id)
	{
		case FloatItemId::speed: return GameActions::speedLabel(app());
		case FloatItemId::sound: return app().audio.isEnabled() ? "声音:开" : "声音:关";
		default: return std::string{floatItemName(id)};
	}
}

// Text layout makes glyph textures and the quads go in GPU buffers, so this
// runs on the thread drawing the frame (the emulation thread while a game
// runs), never on the main thread, which would wait on that thread.
void FloatBar::layout()
{
	painter.clear();
	labels.reset();
	cells.clear();
	if(area.xSize() <= 0 || area.ySize() <= 0)
		return;
	auto fonts = faces(app(), view.attachParams());
	auto m = metrics(*fonts.normal);
	auto &settings = app().gameMenu;
	bool right = app().floatButtonOnRight;
	float alpha = settings.floatAlpha;
	int bw = m.px(48), bh = m.px(64);
	int cy = dragging ? dragPos.y : area.y + area.ySize() * settings.floatY / 1000;
	cy = std::clamp(cy, area.y + bh / 2, area.y2 - bh / 2);
	int x = dragging ? std::clamp(dragPos.x - bw / 2, area.x, area.x2 - bw) : (right ? area.x2 - bw : area.x);
	buttonRect = {{x, cy - bh / 2}, {x + bw, cy + bh / 2}};
	if(!expanded)
	{
		bool pressed = pressedCell == -3;
		painter.round(buttonRect, rgb(0x030811, (pressed ? .8f : .45f) * alpha), m.px(12));
		int ic = m.px(30);
		WRect iconRect{{buttonRect.xCenter() - ic / 2, cy - ic / 2}, {buttonRect.xCenter() + ic / 2, cy + ic / 2}};
		painter.icon(iconRect, right ? Icon::chevronLeft : Icon::chevronRight, rgb(0x8095AA, alpha));
	}
	else
	{
		std::vector<FloatItemId> items;
		for(auto &i : settings.floatItems)
		{
			if(i.shown)
				items.push_back(FloatItemId(i.id));
		}
		int count = items.size();
		int cols = std::clamp(count, 1, 4);
		int rows = std::max(1, (count + cols - 1) / cols);
		int cellW = m.px(86);
		for(auto id : items)
		{
			auto &l = labels.add(label(id), Font::normal, *fonts.normal, {{0, 0}, {10000, 1}}, Colors::text);
			cellW = std::max(cellW, l.text.width() + m.px(14));
		}
		labels.reset();
		int circle = m.px(46);
		int lineH = fonts.normal->nominalHeight();
		int cellH = m.px(16) + circle + m.px(10) + lineH + m.px(14);
		int padX = m.px(10), padY = m.px(6);
		int panelW = (cols + 1) * cellW + padX * 2;
		int panelH = rows * cellH + padY * 2;
		int px = right ? area.x2 - m.px(8) - panelW : area.x + m.px(8);
		px = std::clamp(px, area.x, std::max(area.x, area.x2 - panelW));
		int py = std::clamp(cy - cellH / 2 - padY, area.y + m.px(8), std::max(area.y, area.y2 - panelH - m.px(8)));
		panelRect = {{px, py}, {px + panelW, py + panelH}};
		painter.round(panelRect, Colors::floatPanel, m.px(10));
		int backCol = right ? cols : 0;
		auto cellRect = [&](int col, int row)
		{
			WRect r{{panelRect.x + padX + col * cellW, panelRect.y + padY + row * cellH}, {}};
			r.x2 = r.x + cellW;
			r.y2 = r.y + cellH;
			return r;
		};
		auto drawCell = [&](WRect r, Icon icon, std::string_view text, int item)
		{
			bool pressed = pressedCell == int(cells.size());
			int ccx = r.xCenter();
			WRect circleRect{{ccx - circle / 2, r.y + m.px(16)}, {ccx + circle / 2, r.y + m.px(16) + circle}};
			painter.circle(circleRect, pressed ? Colors::accent : rgb(0x8C9DB5));
			int ic = circle * 11 / 20;
			painter.icon({{ccx - ic / 2, circleRect.yCenter() - ic / 2}, {ccx + ic / 2, circleRect.yCenter() + ic / 2}}, icon, rgb(0x0E1C35));
			if(text.size())
			{
				labels.add(text, Font::normal, *fonts.normal, {{r.x, circleRect.y2 + m.px(10)}, {r.x2, circleRect.y2 + m.px(10) + lineH}},
					pressed ? Colors::accent : Colors::text, C2DO);
			}
			cells.push_back({r, item});
		};
		drawCell(cellRect(backCol, 0), right ? Icon::chevronRight : Icon::chevronLeft, "", -1);
		int itemCol = 0, row = 0;
		for(auto id : items)
		{
			if(itemCol == backCol)
				itemCol++;
			if(itemCol > cols)
			{
				itemCol = backCol == 0 ? 1 : 0;
				row++;
			}
			drawCell(cellRect(itemCol, row), itemIcon(id), label(id), int(id));
			itemCol++;
		}
	}
	painter.upload(view.rendererTask());
	labels.prepareDraw();
}

void FloatBar::rebuild()
{
	dirty = true;
}

void FloatBar::draw(Gfx::RendererCommands &__restrict__ cmds) const
{
	if(!isVisible())
		return;
	auto &self = const_cast<FloatBar&>(*this);
	std::scoped_lock lock{self.layoutMutex};
	if(dirty)
	{
		self.dirty = false;
		self.layout();
	}
	if(!painter.size())
		return;
	painter.draw(cmds, atlas(app()));
	labels.draw(cmds, false);
}

void FloatBar::run(FloatItemId id, const Input::Event &e)
{
	auto &emuApp = app();
	auto &vc = emuApp.viewController();
	switch(id)
	{
		case FloatItemId::cheats:
			collapse();
			vc.showGameMenu(GameMenuTab::Cheats, e);
			return;
		case FloatItemId::saves:
			collapse();
			vc.showGameMenu(GameMenuTab::Saves, e);
			return;
		case FloatItemId::rewind:
			collapse();
			vc.showGameMenu(GameMenuTab::Rewind, e);
			return;
		case FloatItemId::speed:
			GameActions::cycleSpeed(emuApp);
			rebuild();
			view.postDraw();
			return;
		case FloatItemId::screenshot:
			collapse();
			GameActions::screenshot(emuApp);
			return;
		case FloatItemId::translate:
			collapse();
			emuApp.translateScreen();
			return;
		case FloatItemId::settings:
			collapse();
			vc.showGameMenu(GameMenuTab::General, e, GameMenuPage::quickSettings);
			return;
		case FloatItemId::quickSave:
			collapse();
			emuApp.quickSave();
			return;
		case FloatItemId::quickLoad:
			collapse();
			emuApp.quickLoad();
			return;
		case FloatItemId::reload:
			collapse();
			vc.showGameMenu(GameMenuTab::General, e);
			GameActions::confirmReload(vc.top(), e);
			return;
		case FloatItemId::sound:
			GameActions::toggleSound(emuApp);
			rebuild();
			view.postDraw();
			return;
		case FloatItemId::gameMenu:
			collapse();
			vc.showGameMenu({}, e);
			return;
		case FloatItemId::exitGame:
			collapse();
			vc.showGameMenu(GameMenuTab::General, e);
			GameActions::confirmExit(vc.top(), e);
			return;
	}
}

bool FloatBar::pointerEvent(const Input::MotionEvent &m, const Input::Event &e)
{
	std::optional<FloatItemId> action;
	bool handled;
	{
		std::scoped_lock lock{layoutMutex};
		handled = handlePointer(m, action);
	}
	// actions may leave the game view, so they run last and unlocked
	if(action)
		run(*action, e);
	return handled;
}

bool FloatBar::handlePointer(const Input::MotionEvent &m, std::optional<FloatItemId> &action)
{
	if(!isVisible())
	{
		expanded = false;
		pressedCell = -2;
		return false;
	}
	auto pos = m.pos();
	if(m.pushed())
	{
		if(!expanded && buttonRect.overlaps(pos))
		{
			pressedCell = -3;
			downPos = dragPos = pos;
			rebuild();
			view.postDraw();
			return true;
		}
		if(expanded)
		{
			for(auto &&[i, c] : enumerate(cells))
			{
				if(c.rect.overlaps(pos))
				{
					pressedCell = i;
					rebuild();
					view.postDraw();
					return true;
				}
			}
			if(panelRect.overlaps(pos))
				return true;
			// a touch elsewhere folds the bar and is used up doing so
			expanded = false;
			pressedCell = -4;
			rebuild();
			view.postDraw();
			return true;
		}
		return false;
	}
	if(pressedCell == -3)
	{
		auto m_ = metrics(*faces(app(), view.attachParams()).normal);
		if(!dragging && (std::abs(pos.x - downPos.x) > m_.px(14) || std::abs(pos.y - downPos.y) > m_.px(14)))
			dragging = true;
		if(dragging)
		{
			dragPos = pos;
			rebuild();
			view.postDraw();
		}
		if(m.isOff())
		{
			pressedCell = -2;
			if(dragging)
			{
				dragging = false;
				app().floatButtonOnRight = pos.x > area.xCenter();
				app().gameMenu.floatY = std::clamp((pos.y - area.y) * 1000 / std::max(1, area.ySize()), 0, 1000);
			}
			else if(!m.canceled())
			{
				expanded = true;
			}
			rebuild();
			view.postDraw();
		}
		return true;
	}
	if(pressedCell >= 0)
	{
		if(m.isOff())
		{
			int c = std::exchange(pressedCell, -2);
			if(c < int(cells.size()) && !m.canceled() && cells[c].rect.overlaps(pos))
			{
				int item = cells[c].item;
				if(item < 0)
					collapse();
				else
					action = FloatItemId(item);
				return true;
			}
			rebuild();
			view.postDraw();
		}
		return true;
	}
	if(pressedCell == -4)
	{
		if(m.isOff())
			pressedCell = -2;
		return true;
	}
	return expanded && panelRect.overlaps(pos);
}

}
