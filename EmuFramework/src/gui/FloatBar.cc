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
		case FloatItemId::netplayChat: return Icon::messageCircle;
		case FloatItemId::netplayMic: return Icon::mic;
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
	// may come from the emulation thread (window resizes during the game
	// list's preview), so only note it, the main thread lays it out
	{
		std::scoped_lock lock{layoutMutex};
		area = r;
		dirty = true;
	}
	requestPrepare();
}

void FloatBar::requestPrepare()
{
	if(prepareRequested.exchange(true))
		return;
	view.appContext().runOnMainThread([](ApplicationContext ctx)
	{
		EmuApp::get(ctx).viewController().inputView.floatBar().prepare();
	});
}

void FloatBar::prepare()
{
	prepareRequested = false;
	std::scoped_lock lock{layoutMutex};
	// laid out when it's about to show (entering the game), not for the preview
	if(!dirty || !isVisible())
		return;
	dirty = false;
	layout();
	view.postDraw();
}

std::string FloatBar::label(FloatItemId id) const
{
	switch(id)
	{
		case FloatItemId::speed: return GameActions::speedLabel(app());
		case FloatItemId::sound: return app().audio.isEnabled() ? "声音:开" : "声音:关";
		case FloatItemId::netplayChat:
			return app().netplay.unreadChat ? std::format("聊天({})", app().netplay.unreadChat) : std::string{"聊天"};
		case FloatItemId::netplayMic:
			if(!app().netplay.micActive())
				return "麦克风:无";
			return app().netplay.micLive() ? (app().netplay.settings.pushToTalk ? "说话中" : "麦克风:开") :
				(app().netplay.settings.pushToTalk ? "点击说话" : "麦克风:关");
		default: return std::string{floatItemName(id)};
	}
}

// Makes glyph textures, GPU buffers and loads the icon atlas: main thread
// only. Doing it while drawing makes the renderer thread wait on itself.
void FloatBar::layout()
{
	atlas(app()); // loads it here rather than in draw()
	painter.clear();
	labels.reset();
	cells.clear();
	if(area.xSize() <= 0 || area.ySize() <= 0)
		return;
	auto fonts = faces(app(), view.attachParams());
	// sized from the screen like the reference (36 unit icons, 18 unit captions)
	auto m = screenMetrics(view.window());
	auto &font = *fonts.small;
	auto &settings = app().gameMenu;
	bool right = app().floatButtonOnRight;
	float alpha = settings.floatAlpha;
	int bw = m.px(34), bh = m.px(48);
	int cy = dragging ? dragPos.y : area.y + area.ySize() * settings.floatY / 1000;
	cy = std::clamp(cy, area.y + bh / 2, area.y2 - bh / 2);
	int x = right ? area.x2 - bw : area.x;
	if(dragging)
		x = std::clamp(dragPos.x - bw / 2, area.x, area.x2 - bw);
	else if(settings.floatX >= 0)
		x = std::clamp(area.x + area.xSize() * settings.floatX / 1000 - bw / 2, area.x, area.x2 - bw);
	buttonRect = {{x, cy - bh / 2}, {x + bw, cy + bh / 2}};
	if(!expanded)
	{
		bool pressed = pressedCell == -3;
		painter.round(buttonRect, rgb(0x030811, (pressed ? .8f : .35f) * alpha), m.px(8));
		int ic = m.px(24);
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
		if(app().netplay.isActive())
		{
			items.push_back(FloatItemId::netplayChat);
			if(app().netplay.settings.voice)
				items.push_back(FloatItemId::netplayMic);
		}
		int count = items.size();
		int cols = std::clamp(count, 1, 4);
		int rows = std::max(1, (count + cols - 1) / cols);
		int cellW = m.px(64);
		for(auto id : items)
		{
			auto &l = labels.add(label(id), Font::small, font, {{0, 0}, {10000, 1}}, Colors::text);
			cellW = std::max(cellW, l.text.width() + m.px(10));
		}
		labels.reset();
		int circle = m.px(36);
		int lineH = font.nominalHeight();
		int cellH = m.px(14) + circle + m.px(8) + lineH + m.px(8);
		int padX = m.px(6), padY = m.px(4);
		int panelW = (cols + 1) * cellW + padX * 2;
		int panelH = rows * cellH + padY * 2;
		int px = right ? std::min(area.x2 - m.px(8), buttonRect.x2) - panelW : std::max(area.x + m.px(8), buttonRect.x);
		px = std::clamp(px, area.x, std::max(area.x, area.x2 - panelW));
		int py = std::clamp(cy - cellH / 2 - padY, area.y + m.px(8), std::max(area.y, area.y2 - panelH - m.px(8)));
		panelRect = {{px, py}, {px + panelW, py + panelH}};
		painter.round(panelRect, Colors::floatPanel, m.px(8));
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
			WRect circleRect{{ccx - circle / 2, r.y + m.px(14)}, {ccx + circle / 2, r.y + m.px(14) + circle}};
			painter.circle(circleRect, pressed ? Colors::accent : rgb(0x8C9DB5));
			int ic = circle * 11 / 20;
			painter.icon({{ccx - ic / 2, circleRect.yCenter() - ic / 2}, {ccx + ic / 2, circleRect.yCenter() + ic / 2}}, icon, rgb(0x0E1C35));
			if(text.size())
			{
				labels.add(text, Font::small, font, {{r.x, circleRect.y2 + m.px(8)}, {r.x2, circleRect.y2 + m.px(8) + lineH}},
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
	// called from the main thread's input handling and actions
	std::scoped_lock lock{layoutMutex};
	dirty = true;
	prepare();
}

void FloatBar::draw(Gfx::RendererCommands &__restrict__ cmds) const
{
	if(!isVisible())
		return;
	auto &self = const_cast<FloatBar&>(*this);
	// never wait here: the main thread may hold it while waiting on this thread
	std::unique_lock lock{self.layoutMutex, std::try_to_lock};
	if(!lock.owns_lock() || dirty)
	{
		self.requestPrepare();
		return;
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
		case FloatItemId::netplayChat:
			collapse();
			emuApp.showNetplayChat(e);
			return;
		case FloatItemId::netplayMic:
			emuApp.netplay.toggleMic();
			rebuild();
			view.postDraw();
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
		auto m_ = screenMetrics(view.window());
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
				// let go near a side it docks there, anywhere else it stays put
				int dock = m_.px(40);
				app().gameMenu.floatX = pos.x - area.x < dock || area.x2 - pos.x < dock ? -1 :
					std::clamp((pos.x - area.x) * 1000 / std::max(1, area.xSize()), 0, 1000);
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
