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

#include "GameMenuPages.hh"
#include <emuframework/EmuApp.hh>
#include <emuframework/EmuViewController.hh>
#include <emuframework/AppMeta.hh>
#include <emuframework/Cheats.hh>
#include <emuframework/CheatDatabase.hh>
#include <emuframework/TouchConfigView.hh>
#include <emuframework/MainMenuView.hh>
#include <emuframework/VideoImageEffect.hh>
#include <emuframework/VideoImageOverlay.hh>
#include <emuframework/viewUtils.hh>
#include <emuframework/FilePicker.hh>
#include "InputManagerView.hh"
#include "PlaceVControlsView.hh"
#include "PlaceVideoView.hh"
#include "../InputDeviceData.hh"
#include <optional>
#include <imagine/gfx/Renderer.hh>
#include <imagine/gfx/Texture.hh>
#include <imagine/input/Event.hh>
#include <imagine/logger/SystemLogger.hh>
#include <algorithm>
#include <cstdlib>
#include <format>
#include <memory>
import imagine;

namespace EmuEx
{

using namespace GM;

[[maybe_unused]] constexpr SystemLogger log{"GameMenuPages"};

// shared actions

namespace GameActions
{

void screenshot(EmuApp &app)
{
	if(!app.system().hasContent())
		return;
	app.video.takeGameScreenshot();
	// a running game saves its next frame, a paused one runs a frame for it
	// (in 「联机对战」 it waits for the game to go on, an extra frame would put it out of step)
	if(!app.viewController().isShowingEmulation() && !app.netplay.inSync())
		app.system().runFrame({}, &app.video, nullptr);
}

std::string speedLabel(EmuApp &app)
{
	auto &input = app.viewController().inputView;
	if(input.speedLevel() < 0)
		return "加速:关";
	return std::format("加速:{:g}x", input.speedLevelPercent() / 100.);
}

void cycleSpeed(EmuApp &app)
{
	auto &input = app.viewController().inputView;
	input.setSpeedLevel(input.speedLevel() + 1);
	if(input.speedLevel() < 0)
		app.postMessage("加速已关闭");
	else
		app.postMessage(std::format("加速已开启（{:g}倍）", input.speedLevelPercent() / 100.));
}

void toggleSound(EmuApp &app)
{
	bool on = !app.audio.isEnabled();
	app.audio.setEnabled(on);
	app.postMessage(on ? "声音已开启" : "声音已关闭");
}

void confirmReload(View &v, const Input::Event &e)
{
	auto &app = v.appContext().applicationAs<EmuApp>();
	std::vector<DialogView::Button> buttons;
	if(AppMeta::hasResetModes)
	{
		buttons.push_back({"软重启", [&app](const Input::Event &)
		{
			app.resetSystem(EmuSystem::ResetMode::SOFT);
			app.showEmulation();
		}});
		buttons.push_back({"硬重启", [&app](const Input::Event &)
		{
			app.resetSystem(EmuSystem::ResetMode::HARD);
			app.showEmulation();
		}});
	}
	else
	{
		buttons.push_back({"确定", [&app](const Input::Event &)
		{
			app.resetSystem(EmuSystem::ResetMode::SOFT);
			app.showEmulation();
		}});
	}
	buttons.push_back({"取消", {}, false});
	v.pushAndShowModal(std::make_unique<DialogView>(v.attachParams(), "温馨提示", "确定重新加载游戏吗？未保存的进度将会丢失。",
		std::move(buttons)), e);
}

void confirmExit(View &v, const Input::Event &e)
{
	auto &app = v.appContext().applicationAs<EmuApp>();
	v.pushAndShowModal(DialogView::confirm(v.attachParams(), "确定退出游戏吗？",
		[&app](const Input::Event &)
		{
			app.closeSystem();
			app.viewController().popModalViews();
		}), e);
}

}

// pages

class MenuPage : public CanvasView
{
public:
	MenuPage(ViewAttachParams attach, GameMenuView &menu): CanvasView{attach}, menuPtr{&menu} {}
	// pages outside the game menu (the controls editor's sheets)
	MenuPage(ViewAttachParams attach): CanvasView{attach} {}

protected:
	GameMenuView *menuPtr{};

	GameMenuView &menu() const { return *menuPtr; }

	void emptyState(WRect area, Icon icon, std::string_view msg)
	{
		int iconSize = m.px(64);
		int textH = lineHeight();
		int total = iconSize + m.px(16) + textH;
		int y = area.yCenter() - total / 2;
		WRect iconRect{{area.xCenter() - iconSize / 2, y}, {area.xCenter() + iconSize / 2, y + iconSize}};
		scrollBg.icon(iconRect, icon, Colors::tabStroke);
		text(msg, {{area.x, iconRect.y2 + m.px(16)}, {area.x2, iconRect.y2 + m.px(16) + textH}}, Colors::text, C2DO);
	}
};

// 「常规」: big round icons in a grid

class GeneralPage : public MenuPage
{
public:
	using MenuPage::MenuPage;

protected:
	struct Item
	{
		Icon icon;
		std::string label;
		Action action;
	};

	std::vector<Item> items()
	{
		std::vector<Item> list;
		list.push_back({Icon::settings, "基本设置", [this](const Input::Event &e) { menu().openPage(GameMenuPage::basicSettings, e); }});
		list.push_back({Icon::crop, "截图", [this](const Input::Event &) { GameActions::screenshot(app()); }});
		list.push_back({Icon::zap, GameActions::speedLabel(app()), [this](const Input::Event &)
		{
			GameActions::cycleSpeed(app());
			rebuild();
		}});
		list.push_back({Icon::navigation, "快捷设置", [this](const Input::Event &e) { menu().openPage(GameMenuPage::quickSettings, e); }});
		list.push_back({Icon::pointer, "触屏设置", [this](const Input::Event &e) { menu().openPage(GameMenuPage::touchSettings, e); }});
		list.push_back({Icon::users, app().netplay.isActive() ? "联机中" : "联机对战", [this](const Input::Event &e) { app().showNetplay(e); }});
		list.push_back({Icon::gamepad, "模拟器设置", [this](const Input::Event &e)
		{
			pushAndShow(makeOptionCategoryView(attachParams()), e);
		}});
		list.push_back({Icon::refresh, "重新加载", [this](const Input::Event &e) { GameActions::confirmReload(*this, e); }});
		list.push_back({Icon::power, "退出游戏", [this](const Input::Event &e) { GameActions::confirmExit(*this, e); }});
		list.push_back({Icon::floatButton, "悬浮标设置", [this](const Input::Event &e) { menu().openPage(GameMenuPage::floatSettings, e); }});
		list.push_back({Icon::info, "系统信息", [this](const Input::Event &e) { menu().openPage(GameMenuPage::systemInfo, e); }});
		list.push_back({Icon::translate, "翻译设置", [this](const Input::Event &e) { menu().openPage(GameMenuPage::translate, e); }});
		list.push_back({Icon::keyboard, "按键映射", [this](const Input::Event &e)
		{
			pushAndShow(makeView<InputManagerView>(app().inputManager), e);
		}});
		list.push_back({Icon::grid, "游戏列表", [this](const Input::Event &e) { app().viewController().showGameList(e); }});
		// the original menus, with every system's own options and actions
		list.push_back({Icon::listChecks, "系统操作", [this](const Input::Event &e)
		{
			pushAndShow(app().makeView(attachParams(), EmuApp::ViewID::SYSTEM_ACTIONS), e);
		}});
		list.push_back({Icon::inbox, "主菜单", [this](const Input::Event &)
		{
			// after this tap is handled: it takes this page's menu off the stack
			appContext().runOnMainThread([](ApplicationContext ctx)
			{
				EmuApp::get(ctx).viewController().showMainMenu();
			});
		}});
		return list;
	}

	void build() override
	{
		auto r = fullRect;
		int pad = m.px(10);
		scrollRect = {{r.x + pad, r.y + pad}, {r.x2 - pad, r.y2 - pad}};
		auto list = items();
		int cols = std::clamp(scrollRect.xSize() / m.px(190), 3, 6);
		int tileW = scrollRect.xSize() / cols;
		int ring = m.px(60);
		int labelH = lineHeight();
		int tileH = m.px(24) + ring + m.px(14) + labelH + m.px(24);
		for(auto &&[i, item] : enumerate(list))
		{
			int col = i % cols, row = i / cols;
			WRect tile{{scrollRect.x + col * tileW, scrollRect.y + row * tileH}, {}};
			tile.x2 = tile.x + tileW;
			tile.y2 = tile.y + tileH;
			bool sel = isFocused(targets.size());
			auto c = sel ? Colors::accent : Colors::text;
			int cx = tile.xCenter();
			WRect ringRect{{cx - ring / 2, tile.y + m.px(24)}, {cx + ring / 2, tile.y + m.px(24) + ring}};
			scrollBg.ring(ringRect, c);
			int ic = ring * 9 / 20;
			scrollBg.icon({{cx - ic / 2, ringRect.yCenter() - ic / 2}, {cx + ic / 2, ringRect.yCenter() + ic / 2}}, item.icon, c);
			text(item.label, {{tile.x, ringRect.y2 + m.px(14)}, {tile.x2, ringRect.y2 + m.px(14) + labelH}}, c, C2DO);
			addTarget({.rect = tile, .radius = m.px(8), .onClick = std::move(item.action), .focusOutline = false});
		}
		int rows = (int(list.size()) + cols - 1) / cols;
		contentHeight = rows * tileH + pad;
	}
};

// Rows of settings: switches, values, sliders, ticks

class RowsPage : public MenuPage
{
public:
	using MenuPage::MenuPage;

protected:
	struct Reorder
	{
		int item{-1};
		int current{};
		int startY{};
	};

	int rowPadV() const { return m.px(22); }

	// title (bold) with an optional summary under it, laid out left of `rightW`
	int titleBlock(int y, int x, int x2, std::string_view title, std::string_view summary, Gfx::Color color = Colors::text)
	{
		int titleH = lineHeight(Font::bold);
		text(title, {{x, y}, {x2, y + titleH}}, color, LC2DO, Font::bold);
		if(summary.empty())
			return titleH;
		auto &l = text(summary, {{x, y + titleH + m.px(10)}, {x2, y + titleH + m.px(10) + 1}}, Colors::text, LT2DO, Font::small, true, 4);
		int h = std::max(l.text.height(), lineHeight(Font::small));
		l.rect.y2 = l.rect.y + h;
		return titleH + m.px(10) + h;
	}

	int rowSwitch(int &y, int x, int x2, std::string_view title, std::string_view summary, bool on,
		std::function<void()> toggle, std::string_view onText = "开启", std::string_view offText = "关闭",
		Action onTitle = {})
	{
		int sw = switchWidth(), sh = switchHeight();
		int top = y + rowPadV();
		int h;
		if(summary.empty())
		{
			// centered with the switch, long names (cheats) wrap to a second line
			auto &l = text(title, {{x, top}, {x2 - sw - m.px(15), top + 1}}, Colors::text, LC2DO, Font::bold, true, 2);
			h = std::max({lineHeight(Font::bold), l.text.height(), sh});
			l.rect.y2 = top + h;
		}
		else
		{
			h = std::max(titleBlock(top, x, x2 - sw - m.px(15), title, summary), sh);
		}
		WRect row{{x - m.px(8), y}, {x2 + m.px(8), top + h + rowPadV()}};
		int cy = top + h / 2;
		switchWidget({{x2 - sw, cy - sh / 2}, {x2, cy + sh / 2}}, on, onText, offText);
		y = row.y2;
		if(onTitle)
		{
			// the name opens the item, the switch still toggles it
			int sx = x2 - sw - m.px(15);
			int idx = addTarget({.rect = {{row.x, row.y}, {sx, row.y2}}, .radius = m.px(8),
				.onClick = std::move(onTitle), .onAdjust = [toggle](int) { toggle(); }});
			addTarget({.rect = {{sx, row.y}, {row.x2, row.y2}}, .radius = m.px(8),
				.onClick = [toggle](const Input::Event &) { toggle(); }});
			return idx;
		}
		return addTarget({.rect = row, .radius = m.px(8),
			.onClick = [toggle](const Input::Event &) { toggle(); },
			.onAdjust = [toggle](int) { toggle(); }});
	}

	int rowValue(int &y, int x, int x2, std::string_view title, std::string_view summary, std::string_view value, Action onClick)
	{
		int arrow = m.px(16);
		int valueW = std::min(textWidth(value), (x2 - x) / 2);
		int top = y + rowPadV();
		int h = titleBlock(top, x, x2 - valueW - arrow - m.px(24), title, summary);
		int cy = top + lineHeight(Font::bold) / 2;
		scrollBg.icon({{x2 - arrow, cy - arrow / 2}, {x2, cy + arrow / 2}}, Icon::chevronRight, Colors::text);
		text(value, {{x2 - arrow - m.px(8) - valueW, top}, {x2 - arrow - m.px(8), top + lineHeight(Font::bold)}}, Colors::text, RC2DO);
		WRect row{{x - m.px(8), y}, {x2 + m.px(8), top + h + rowPadV()}};
		y = row.y2;
		return addTarget({.rect = row, .radius = m.px(8), .onClick = std::move(onClick)});
	}

	// onChange gets the new position (0-1, on one of `steps` steps), end = the finger lifted
	int rowSlider(int &y, int x, int x2, std::string_view title, std::string_view valueText, float pos, int steps,
		std::function<void(float, bool)> onChange)
	{
		int top = y + rowPadV();
		int titleH = lineHeight(Font::bold);
		text(title, {{x, top}, {x2 - m.px(110), top + titleH}}, Colors::text, LC2DO, Font::bold);
		text(valueText, {{x2 - m.px(110), top}, {x2, top + titleH}}, Colors::text, RC2DO);
		int sliderH = m.px(36);
		WRect sr{{x, top + titleH + m.px(14)}, {x2, top + titleH + m.px(14) + sliderH}};
		slider(sr, pos);
		y = sr.y2 + rowPadV();
		int thumb = m.px(18);
		auto snap = [steps](float f)
		{
			f = std::clamp(f, 0.f, 1.f);
			if(steps > 0)
				f = std::round(f * steps) / steps;
			return f;
		};
		return addTarget({.rect = {{x - m.px(8), sr.y - m.px(6)}, {x2 + m.px(8), sr.y2 + m.px(6)}}, .radius = m.px(8),
			.onDrag = [=](WPt p, bool end, const Input::Event &)
			{
				float f = float(p.x - sr.x - thumb / 2) / std::max(1, sr.xSize() - thumb);
				onChange(snap(f), end);
			},
			.onAdjust = [=](int dir)
			{
				onChange(snap(pos + float(dir) / std::max(1, steps)), true);
			}});
	}

	void rowTip(int &y, int x, int x2, std::string_view tip, Gfx::Color color = Colors::tip)
	{
		auto &l = text(tip, {{x, y + m.px(10)}, {x2, y + m.px(10) + 1}}, color, LT2DO, Font::small, true, 6);
		int h = std::max(l.text.height(), lineHeight(Font::small));
		l.rect.y2 = l.rect.y + h;
		y = l.rect.y2 + m.px(16);
	}

	void rowHeading(int &y, int x, int x2, std::string_view heading)
	{
		y += m.px(18);
		text(heading, {{x, y}, {x2, y + lineHeight(Font::small)}}, Colors::tip, LC2DO, Font::small);
		y += lineHeight(Font::small) + m.px(6);
	}

	// a tickable row of a list the player can reorder by dragging its handle
	void rowReorderCheck(int &y, int x, int x2, std::optional<Icon> icon, std::string_view title, bool checked,
		std::function<void()> toggle, std::shared_ptr<Reorder> reorder, int index, int count,
		std::function<void(int from, int to)> move)
	{
		int rowH = lineHeight() + m.px(44);
		WRect row{{x - m.px(8), y}, {x2 + m.px(8), y + rowH}};
		bool dragged = reorder->item >= 0 && reorder->current == index;
		if(dragged)
			scrollBg.round(row, Colors::button, m.px(8));
		int cy = row.yCenter();
		int grip = m.px(20);
		WRect gripRect{{x, cy - grip / 2}, {x + grip, cy + grip / 2}};
		scrollBg.icon(gripRect, Icon::grip, Colors::tabStroke);
		int tx = gripRect.x2 + m.px(22);
		if(icon)
		{
			int is = m.px(26);
			scrollBg.icon({{tx, cy - is / 2}, {tx + is, cy + is / 2}}, *icon, Colors::text);
			tx += is + m.px(10);
		}
		int box = m.px(22);
		text(title, {{tx, row.y}, {x2 - box - m.px(10), row.y2}}, dragged ? Colors::accent : Colors::text, LC2DO);
		checkbox({{x2 - box, cy - box / 2}, {x2, cy + box / 2}}, checked);
		divider(row.y2 - 1, x, x2);
		y = row.y2;
		addTarget({.rect = {{tx - m.px(8), row.y}, {row.x2, row.y2}}, .radius = m.px(8),
			.onClick = [toggle](const Input::Event &) { toggle(); },
			.onAdjust = [=, this](int dir)
			{
				// keys move the row up/down
				int to = std::clamp(index + dir, 0, count - 1);
				if(to != index)
				{
					move(index, to);
					focus = std::clamp(focus + dir, 0, int(targets.size()) - 1);
					rebuild();
				}
			}});
		addTarget({.rect = {{row.x, row.y}, {tx - m.px(8), row.y2}}, .radius = m.px(8),
			.onDrag = [=, this](WPt p, bool end, const Input::Event &)
			{
				auto pos = toContent(p);
				if(reorder->item < 0)
				{
					reorder->item = index;
					reorder->current = index;
					reorder->startY = pos.y - index * rowH;
				}
				int to = std::clamp((pos.y - reorder->startY + rowH / 2) / rowH, 0, count - 1);
				if(to != reorder->current)
				{
					move(reorder->current, to);
					reorder->current = to;
				}
				if(end)
					reorder->item = -1;
				rebuild();
			},
			.focusOutline = false});
	}
};

// Settings page: header with title (and a switch) and a close button when
// opened from 「常规」, rows below

class SettingsPage : public RowsPage
{
public:
	SettingsPage(ViewAttachParams attach, GameMenuView &menu, std::string title, bool subPage = true):
		RowsPage{attach, menu}, title{std::move(title)}, subPage{subPage} {}

protected:
	std::string title;
	bool subPage;
	// header switch, e.g. show/hide of the floating button
	std::function<bool()> headerSwitchValue;
	std::function<void()> headerSwitchToggle;

	virtual void buildRows(int &y, int x, int x2) = 0;

	void build() override
	{
		auto r = fullRect;
		int padX = m.px(30);
		int x = r.x + padX, x2 = r.x2 - padX;
		int y = r.y + m.px(24);
		if(subPage)
		{
			int closeSize = m.px(44);
			int headH = std::max(lineHeight(Font::bold), closeSize);
			WRect closeRect{{x2 - closeSize + m.px(8), y + headH / 2 - closeSize / 2}, {x2 + m.px(8), y + headH / 2 + closeSize / 2}};
			// the reference's circled ×
			int ring = closeSize * 3 / 4;
			WRect ringRect{{closeRect.xCenter() - ring / 2, closeRect.yCenter() - ring / 2}, {closeRect.xCenter() + ring / 2, closeRect.yCenter() + ring / 2}};
			fixedBg.ring(ringRect, Colors::text);
			fixedBg.ring({{ringRect.x + 1, ringRect.y + 1}, {ringRect.x2 - 1, ringRect.y2 - 1}}, Colors::text);
			int inset = ring / 4;
			fixedBg.icon({{ringRect.x + inset, ringRect.y + inset}, {ringRect.x2 - inset, ringRect.y2 - inset}}, Icon::close, Colors::text);
			addTarget({.rect = closeRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &) { menu().closePage(); }});
			int titleRight = closeRect.x - m.px(12);
			if(headerSwitchValue)
			{
				int sw = switchWidth(), sh = switchHeight();
				WRect swRect{{titleRight - sw, y + headH / 2 - sh / 2}, {titleRight, y + headH / 2 + sh / 2}};
				switchWidget(swRect, headerSwitchValue(), "显示", "隐藏", false);
				addTarget({.rect = swRect, .scroll = false, .radius = sh / 2,
					.onClick = [this](const Input::Event &) { headerSwitchToggle(); rebuild(); },
					.onAdjust = [this](int) { headerSwitchToggle(); rebuild(); }});
				titleRight = swRect.x - m.px(12);
			}
			text(title, {{x, y}, {titleRight, y + headH}}, Colors::text, LC2DO, Font::bold, false);
			y += headH + m.px(16);
			divider(y, x, x2, false);
			y += m.px(6);
		}
		scrollRect = {{r.x, y}, {r.x2, r.y2 - m.px(12)}};
		int cy = scrollRect.y;
		buildRows(cy, x, x2);
		contentHeight = cy - scrollRect.y + m.px(24);
	}
};

// 「基本设置」

static void askTextInput(View &, std::string_view title, std::string_view hint, std::string_view initial, bool multiline,
	std::function<void(std::string)> onText, const Input::Event &);

class BasicSettingsPage : public SettingsPage
{
public:
	BasicSettingsPage(ViewAttachParams attach, GameMenuView &menu): SettingsPage{attach, menu, "基本设置"} {}

protected:
	static constexpr std::array<std::pair<std::string_view, Orientations>, 5> orientations
	{{
		{"自动", Orientations{}},
		{"横屏", Orientations{.landscapeRight = 1}},
		{"横屏（反向）", Orientations{.landscapeLeft = 1}},
		{"竖屏", Orientations{.portrait = 1}},
		{"竖屏（反向）", Orientations{.portraitUpsideDown = 1}},
	}};

	static constexpr std::array<int, 7> autosaveMinutes{0, 1, 5, 10, 15, 30, 60};

	static std::string minutesName(int m) { return m ? std::format("每 {} 分钟", m) : std::string{"不定时保存"}; }

	std::string speedLevelsText()
	{
		std::string s;
		for(auto v : app().gameMenu.enabledSpeedLevels())
		{
			if(s.size())
				s += "/";
			s += std::format("{:g}x", v / 100.);
		}
		return s;
	}

	void buildRows(int &y, int x, int x2) override
	{
		auto &emuApp = app();
		// orientation
		{
			int cur = 0;
			for(auto &&[i, o] : enumerate(orientations))
			{
				if(o.second == emuApp.emuOrientation.value())
					cur = i;
			}
			rowValue(y, x, x2, "屏幕方向", "游戏画面的方向", orientations[cur].first, [this, cur](const Input::Event &e)
			{
				std::vector<std::string> names;
				for(auto &o : orientations)
					names.emplace_back(o.first);
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "屏幕方向", names, cur,
					[this](int idx, const Input::Event &)
					{
						app().setEmuOrientation(orientations[idx].second);
						rebuild();
					}), e);
			});
		}
		rowSwitch(y, x, x2, "声音", "", emuApp.audio.isEnabled(), [this]
		{
			app().audio.setEnabled(!app().audio.isEnabled());
			rebuild();
		});
		{
			int vol = emuApp.audio.maxVolume();
			rowSlider(y, x, x2, "音量", std::format("{}%", vol), vol / 125.f, 25, [this](float f, bool)
			{
				app().audio.setMaxVolume(int8_t(std::round(f * 125)));
				rebuild();
			});
		}
		rowSwitch(y, x, x2, "加速时播放声音", "", emuApp.audio.isEnabledDuringAltSpeed(), [this]
		{
			app().audio.setEnabledDuringAltSpeed(!app().audio.isEnabledDuringAltSpeed());
			rebuild();
		});
		{
			static constexpr const char *modeNames[]{"变快变尖（原样）", "不变调（节奏变快）", "原速分段播放"};
			auto &audio = emuApp.audio;
			int cur = audio.fastSegments() ? 2 : audio.keepsPitch() ? 1 : 0;
			rowValue(y, x, x2, "加速时的声音",
				"变快变尖：原来的效果；不变调：音调不变但节奏随游戏变快；原速分段播放：音乐按原速原调一段段播放，段与段之间按节拍接上（所有模拟器可用）",
				modeNames[cur], [this, cur](const Input::Event &e)
			{
				std::vector<std::string> names(std::begin(modeNames), std::end(modeNames));
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "加速时的声音", names, cur,
					[this](int idx, const Input::Event &)
					{
						auto &au = app().audio;
						au.setFastSegments(idx == 2);
						au.setKeepPitch(idx == 1);
						rebuild();
					}), e);
			});
			if(audio.fastSegments())
			{
				static constexpr uint16_t lenValues[]{500, 1000, 2000, 4000, 8000};
				auto lenMs = audio.fastSegmentLength();
				int lenCur = std::size(lenValues); // custom
				for(auto &&[i, v] : enumerate(lenValues))
				{
					if(v == lenMs)
						lenCur = i;
				}
				rowValue(y, x, x2, "分段长度", "每段按原速播放多久（可自定义 0.25~30 秒）；越长跳得越少，但声音比画面落后越多",
					std::format("{:g} 秒", lenMs / 1000.), [this, lenCur](const Input::Event &e)
				{
					std::vector<std::string> names;
					for(auto v : lenValues)
						names.push_back(std::format("{:g} 秒", v / 1000.));
					names.push_back(lenCur == int(std::size(lenValues)) ?
						std::format("自定义（{:g} 秒）", app().audio.fastSegmentLength() / 1000.) : std::string{"自定义…"});
					pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "分段长度", names, lenCur,
						[this](int idx, const Input::Event &ev)
						{
							if(idx < int(std::size(lenValues)))
							{
								app().audio.setFastSegmentLength(lenValues[idx]);
								rebuild();
								return;
							}
							askTextInput(*this, "分段长度（秒）", "输入 0.25~30 之间的秒数，如 1.5",
								std::format("{:g}", app().audio.fastSegmentLength() / 1000.), false, [this](std::string t)
							{
								std::erase_if(t, [](char c){ return c == ' '; });
								if(auto pos = t.find("秒"); pos != std::string::npos)
									t.erase(pos);
								char *end{};
								double secs = std::strtod(t.c_str(), &end);
								if(t.empty() || end == t.c_str() || *end || !(secs >= .25 && secs <= 30.))
								{
									app().postErrorMessage("请输入 0.25~30 之间的秒数");
									return;
								}
								app().audio.setFastSegmentLength(uint16_t(std::lround(secs * 1000.)));
								app().postMessage(std::format("分段长度已设为 {:g} 秒", app().audio.fastSegmentLength() / 1000.));
								rebuild();
							}, ev);
						}), e);
				});
			}
		}
		if(emuApp.system().supportsRealTimeSound())
		{
			rowSwitch(y, x, x2, "加速时音乐保持原速（实验）", "游戏加速时背景音乐照常速度播放（光盘音轨除外）；少数游戏切换音乐、加载时可能变慢或出错，遇到问题请关闭",
				emuApp.realTimeSound.value(), [this]
			{
				auto &emuApp = app();
				emuApp.realTimeSound = !emuApp.realTimeSound;
				emuApp.setRunSpeed(emuApp.system().frameRateMultiplier);
				rebuild();
			});
		}
		rowSwitch(y, x, x2, "后台运行", "切到后台或锁屏时游戏继续运行（只有声音），通知栏常驻提示，较耗电",
			emuApp.gameMenu.runInBackground, [this]
		{
			bool on = !app().gameMenu.runInBackground;
			app().setRunInBackground(on);
			app().postMessage(on ? "已开启后台运行，切到后台时游戏不会暂停" : "已关闭后台运行");
			rebuild();
		});
		{
			int pct = emuApp.gameMenu.menuAlpha;
			rowSlider(y, x, x2, "菜单透明度", std::format("{}%", pct), (pct - 20) / 80.f, 16, [this](float f, bool)
			{
				auto &emuApp = app();
				emuApp.gameMenu.menuAlpha = uint8_t(20 + std::round(f * 80.f));
				emuApp.videoLayer.setBrightnessScale(emuApp.menuVideoBrightness());
				menu().refreshPanel(); // the panel behind the pages
				emuApp.viewController().postDrawToEmuWindows();
				rebuild();
			});
		}
		rowValue(y, x, x2, "加速级别", "勾选需要切换的加速级别", speedLevelsText(), [this](const Input::Event &e)
		{
			std::vector<std::string> names;
			std::vector<bool> checked;
			for(size_t i = 0; i < speedLevelValues.size(); i++)
			{
				names.push_back(std::format("{:g}x", speedLevelValues[i] / 100.));
				checked.push_back(app().gameMenu.speedLevels & (1 << i));
			}
			pushAndShowModal(std::make_unique<MultiChoiceView>(attachParams(), "加速级别", names, checked,
				[this](const std::vector<bool> &result)
				{
					uint16_t mask{};
					for(size_t i = 0; i < result.size(); i++)
					{
						if(result[i])
							mask |= 1 << i;
					}
					app().gameMenu.speedLevels = mask;
					// the level in use may be gone
					app().viewController().inputView.setSpeedLevel(-1);
					app().postMessage("已重置加速级别为关~");
					rebuild();
				}), e);
		});
		{
			int minutes = std::chrono::duration_cast<Minutes>(emuApp.autosaveManager.saveTimer.frequency).count();
			rowValue(y, x, x2, "游戏中定时保存", "游戏运行时每隔一段时间自动保存一次进度", minutesName(minutes), [this, minutes](const Input::Event &e)
			{
				std::vector<std::string> names;
				int cur = -1;
				for(auto &&[i, mins] : enumerate(autosaveMinutes))
				{
					names.push_back(minutesName(mins));
					if(mins == minutes)
						cur = i;
				}
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "游戏中定时保存", names, cur,
					[this](int idx, const Input::Event &)
					{
						app().autosaveManager.saveTimer.frequency = Minutes{autosaveMinutes[idx]};
						rebuild();
					}), e);
			});
		}
		{
			static constexpr std::array<std::pair<AutosaveLaunchMode, std::string_view>, 4> launchModes
			{{
				{AutosaveLaunchMode::Load, "继续上次进度"},
				{AutosaveLaunchMode::LoadNoState, "重新开始（保留游戏内存档）"},
				{AutosaveLaunchMode::NoSave, "不使用自动存档"},
				{AutosaveLaunchMode::Ask, "每次询问用哪份自动存档"},
			}};
			auto mode = emuApp.autosaveManager.autosaveLaunchMode;
			auto it = std::ranges::find(launchModes, mode, &std::pair<AutosaveLaunchMode, std::string_view>::first);
			rowValue(y, x, x2, "打开游戏时", "退出游戏时会自动保存进度，下次打开从哪里开始",
				it != launchModes.end() ? it->second : launchModes[0].second, [this](const Input::Event &e)
			{
				std::vector<std::string> names;
				int cur = -1;
				for(auto &&[i, m] : enumerate(launchModes))
				{
					names.emplace_back(m.second);
					if(m.first == app().autosaveManager.autosaveLaunchMode)
						cur = i;
				}
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "打开游戏时", names, cur,
					[this](int idx, const Input::Event &)
					{
						app().autosaveManager.autosaveLaunchMode = launchModes[idx].first;
						rebuild();
					}), e);
			});
			rowSwitch(y, x, x2, "自动存档保存游戏画面进度", "关闭后只保存游戏内存档，下次打开会从头开机",
				!emuApp.autosaveManager.saveOnlyBackupMemory, [this]
			{
				auto &m = app().autosaveManager;
				m.saveOnlyBackupMemory = !m.saveOnlyBackupMemory;
				rebuild();
			});
		}
		rowSwitch(y, x, x2, "覆盖存档前确认", "", emuApp.confirmOverwriteState.value(), [this]
		{
			app().confirmOverwriteState = !app().confirmOverwriteState.value();
			rebuild();
		});
		if constexpr(Config::envIsAndroid)
		{
			rowSwitch(y, x, x2, "刘海屏全屏", "画面延伸到刘海/挖孔区域", emuApp.doesLayoutBehindSystemUI(), [this]
			{
				app().setLayoutBehindSystemUI(!app().doesLayoutBehindSystemUI());
				rebuild();
			});
		}
		rowValue(y, x, x2, "全部设置", "视频、音频、输入等完整选项", "", [this](const Input::Event &e)
		{
			pushAndShow(makeOptionCategoryView(attachParams()), e);
		});
	}
};

// 「快捷设置」: picture settings

#include "GameMenuEffects.inc"

class QuickSettingsPage : public SettingsPage
{
public:
	QuickSettingsPage(ViewAttachParams attach, GameMenuView &menu): SettingsPage{attach, menu, "设置"} {}

protected:
	struct Aspect
	{
		std::string name;
		float value;
	};

	std::vector<Aspect> aspects() const
	{
		std::vector<Aspect> list;
		list.push_back({std::string{AppMeta::aspectRatioInfo.name}, AppMeta::aspectRatioInfo.aspect.ratio<float>()});
		list.push_back({"1:1", 1.f});
		if(AppMeta::hasRectangularPixels)
			list.push_back({"方形像素", -1.f});
		list.push_back({"填充屏幕", 0.f});
		return list;
	}

	static constexpr std::array<std::pair<std::string_view, int>, 5> scales
	{{
		{"100%", 100}, {"90%", 90}, {"80%", 80},
		{"仅整数", optionContentScaleIntegerOnly}, {"仅整数（高度）", optionContentScaleIntegerOnlyY},
	}};

	void buildRows(int &y, int x, int x2) override
	{
		auto &emuApp = app();
		auto &layer = emuApp.videoLayer;
		auto postDraw = [this] { app().viewController().postDrawToEmuWindows(); };
		{
			auto list = aspects();
			int cur = -1;
			for(auto &&[i, a] : enumerate(list))
			{
				if(a.value == emuApp.videoAspectRatio())
					cur = i;
			}
			auto value = cur >= 0 ? list[cur].name : std::format("{:g}", emuApp.videoAspectRatio());
			rowValue(y, x, x2, "显示比例", "", value, [this, cur, postDraw](const Input::Event &e)
			{
				auto list = aspects();
				std::vector<std::string> names;
				for(auto &a : list)
					names.push_back(a.name);
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "显示比例", names, cur,
					[this, list, postDraw](int idx, const Input::Event &)
					{
						app().setVideoAspectRatio(list[idx].value);
						postDraw();
						rebuild();
					}), e);
			});
		}
		{
			int cur = -1;
			for(auto &&[i, s] : enumerate(scales))
			{
				if(s.second == layer.scale.value())
					cur = i;
			}
			auto value = cur >= 0 ? std::string{scales[cur].first} : std::format("{}%", layer.scale.value());
			rowValue(y, x, x2, "画面缩放", "", value, [this, cur](const Input::Event &e)
			{
				std::vector<std::string> names;
				for(auto &s : scales)
					names.emplace_back(s.first);
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "画面缩放", names, cur,
					[this](int idx, const Input::Event &)
					{
						app().setContentScale(scales[idx].second);
						rebuild();
					}), e);
			});
		}
		// cut the picture's edges (overscan garbage, borders): 0 - 32 pixels a side
		for(bool vertical : {false, true})
		{
			int px = vertical ? layer.cropY() : layer.cropX();
			rowSlider(y, x, x2, vertical ? "上下裁剪" : "左右裁剪",
				px ? std::format("每边 {} 像素", px) : std::string{"不裁剪"}, px / float(EmuVideoLayer::maxCrop),
				EmuVideoLayer::maxCrop, [this, vertical, postDraw](float f, bool)
			{
				auto &layer = app().videoLayer;
				int v = std::round(f * EmuVideoLayer::maxCrop);
				layer.setCrop(vertical ? layer.cropX() : v, vertical ? v : layer.cropY());
				app().viewController().placeEmuViews();
				postDraw();
				rebuild();
			});
		}
		{
			int cur = 0;
			for(auto &&[i, c] : enumerate(imageEffectChoices))
			{
				if(c.second == layer.effectId())
					cur = i;
			}
			rowValue(y, x, x2, "图像效果", "", imageEffectChoices[cur].first, [this, cur, postDraw](const Input::Event &e)
			{
				std::vector<std::string> names;
				for(auto &c : imageEffectChoices)
					names.emplace_back(c.first);
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "图像效果", names, cur,
					[this, postDraw](int idx, const Input::Event &)
					{
						app().videoLayer.setEffect(system(), imageEffectChoices[idx].second, app().videoEffectPixelFormat());
						postDraw();
						rebuild();
					}), e);
			});
		}
		if(isCrtTvEffect(layer.effectId()))
		{
			int glow = layer.crtGlow();
			rowSlider(y, x, x2, "CRT 辉光强度", std::format("{}%", glow), glow / 200.f, 40, [this, postDraw](float f, bool)
			{
				auto &l = app().videoLayer;
				l.setCrtTuning(std::lround(f * 200.f), l.crtPattern(), l.crtCurvature());
				postDraw();
				rebuild();
			});
			int pattern = layer.crtPattern();
			rowSlider(y, x, x2, "CRT 扫描线 / 点阵强度", std::format("{}%", pattern), pattern / 100.f, 20, [this, postDraw](float f, bool)
			{
				auto &l = app().videoLayer;
				l.setCrtTuning(l.crtGlow(), std::lround(f * 100.f), l.crtCurvature());
				postDraw();
				rebuild();
			});
			if(isCurvedCrtTvEffect(layer.effectId()))
			{
				int curve = layer.crtCurvature();
				rowSlider(y, x, x2, "CRT 屏幕曲面程度", std::format("{}%", curve), curve / 200.f, 40, [this, postDraw](float f, bool)
				{
					auto &l = app().videoLayer;
					l.setCrtTuning(l.crtGlow(), l.crtPattern(), std::lround(f * 200.f));
					postDraw();
					rebuild();
				});
			}
		}
		rowSwitch(y, x, x2, "图像插值", "开启后画面更平滑，关闭后像素更锐利", layer.usingLinearFilter(), [this, postDraw]
		{
			app().videoLayer.setLinearFilter(!app().videoLayer.usingLinearFilter());
			postDraw();
			rebuild();
		}, "线性", "关闭");
		{
			int cur = 0;
			for(auto &&[i, c] : enumerate(overlayChoices))
			{
				if(c.second == int(layer.overlayEffectId()))
					cur = i;
			}
			rowValue(y, x, x2, "叠加效果", "", overlayChoices[cur].first, [this, cur, postDraw](const Input::Event &e)
			{
				std::vector<std::string> names;
				for(auto &c : overlayChoices)
					names.emplace_back(c.first);
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "叠加效果", names, cur,
					[this, postDraw](int idx, const Input::Event &)
					{
						app().videoLayer.setOverlay(ImageOverlayId(overlayChoices[idx].second));
						postDraw();
						rebuild();
					}), e);
			});
		}
		{
			int level = std::round(layer.overlayIntensity() * 100.f);
			rowSlider(y, x, x2, "叠加效果强度", std::format("{}%", level), level / 100.f, 20, [this, postDraw](float f, bool)
			{
				app().videoLayer.setOverlayIntensity(f);
				postDraw();
				rebuild();
			});
		}
		rowValue(y, x, x2, "更多画面设置", "", "", [this](const Input::Event &e)
		{
			pushAndShow(app().makeView(attachParams(), EmuApp::ViewID::VIDEO_OPTIONS), e);
		});
	}
};

// 「触屏设置」 and the 「虚拟按键」 tab

class TouchSettingsPage : public SettingsPage
{
public:
	TouchSettingsPage(ViewAttachParams attach, GameMenuView &menu, bool subPage):
		SettingsPage{attach, menu, "触屏设置", subPage} {}

protected:
	static constexpr std::array<std::pair<std::string_view, VControllerVisibility>, 3> visibilities
	{{
		{"显示", VControllerVisibility::ON},
		{"隐藏", VControllerVisibility::OFF},
		{"自动（连接手柄时隐藏）", VControllerVisibility::AUTO},
	}};

	void buildRows(int &y, int x, int x2) override
	{
		auto &vc = app().defaultVController();
		{
			int cur = 0;
			for(auto &&[i, v] : enumerate(visibilities))
			{
				if(v.second == vc.gamepadControlsVisibility())
					cur = i;
			}
			rowValue(y, x, x2, "虚拟按键", "", visibilities[cur].first, [this, cur](const Input::Event &e)
			{
				std::vector<std::string> names;
				for(auto &v : visibilities)
					names.emplace_back(v.first);
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "虚拟按键", names, cur,
					[this](int idx, const Input::Event &)
					{
						app().defaultVController().setGamepadControlsVisibility(visibilities[idx].second);
						rebuild();
					}), e);
			});
		}
		{
			int alphaPct = std::round(vc.buttonAlpha() * 100.f / 255.f);
			rowSlider(y, x, x2, "透明度", std::format("{}%", alphaPct), alphaPct / 100.f, 20, [this](float f, bool)
			{
				app().defaultVController().setButtonAlpha(uint8_t(std::round(f * 255.f)));
				rebuild();
			});
		}
		{
			// 6.5mm to 15mm in 0.5mm steps
			float mm = vc.buttonSize() / 100.f;
			float pos = (mm - 6.5f) / 8.5f;
			rowSlider(y, x, x2, "按键大小", std::format("{:g}mm", mm), pos, 17, [this](float f, bool end)
			{
				if(!end)
					return;
				int size = int(std::round((6.5f + f * 8.5f) * 2.f)) * 50;
				app().defaultVController().setButtonSize(size);
				rebuild();
			});
		}
		if constexpr(Config::BASE_SUPPORTS_VIBRATOR)
		{
			rowSwitch(y, x, x2, "虚拟按键振动", "", vc.vibrateOnTouchInput(), [this]
			{
				auto &vc = app().defaultVController();
				vc.setVibrateOnTouchInput(app(), !vc.vibrateOnTouchInput());
				rebuild();
			});
		}
		rowSwitch(y, x, x2, "触摸屏幕时显示虚拟按键", "隐藏后再次触摸屏幕会重新显示", vc.showOnTouchInput(), [this]
		{
			auto &vc = app().defaultVController();
			vc.setShowOnTouchInput(!vc.showOnTouchInput());
			rebuild();
		});
		rowSwitch(y, x, x2, "高亮按下的按键", "", vc.highlightPushedButtons, [this]
		{
			auto &vc = app().defaultVController();
			vc.highlightPushedButtons = !vc.highlightPushedButtons;
			rebuild();
		});
		rowValue(y, x, x2, "自定义按键位置", "拖动虚拟按键调整位置", "", [this](const Input::Event &e)
		{
			pushAndShowModal(makeVControlsEditor(attachParams()), e);
		});
		rowValue(y, x, x2, "调整画面位置", "", "", [this](const Input::Event &e)
		{
			if(!system().hasContent())
				return;
			pushAndShowModal(makeView<PlaceVideoView>(app().videoLayer, app().defaultVController()), e);
		});
		rowValue(y, x, x2, "更多虚拟按键设置", "按键布局、连发、按键组等", "", [this](const Input::Event &e)
		{
			pushAndShow(makeView<TouchConfigView>(app().defaultVController()), e);
		});
	}
};

// 「悬浮标设置」

static Icon floatItemIcon(FloatItemId id)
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

class FloatSettingsPage : public SettingsPage
{
public:
	FloatSettingsPage(ViewAttachParams attach, GameMenuView &menu): SettingsPage{attach, menu, "悬浮标设置"}
	{
		headerSwitchValue = [this] { return app().showFloatButton; };
		headerSwitchToggle = [this]
		{
			app().showFloatButton = !app().showFloatButton;
			app().postMessage(app().showFloatButton ? "悬浮标已显示" : "悬浮标已隐藏");
		};
	}

protected:
	std::shared_ptr<Reorder> reorder{std::make_shared<Reorder>()};

	void buildRows(int &y, int x, int x2) override
	{
		auto &settings = app().gameMenu;
		rowValue(y, x, x2, "悬浮标位置", "游戏中按住悬浮标可拖动到屏幕左右两侧", app().floatButtonOnRight ? "右侧" : "左侧",
			[this](const Input::Event &)
			{
				app().floatButtonOnRight = !app().floatButtonOnRight;
				rebuild();
			});
		{
			int pct = std::round(settings.floatAlpha * 100.f);
			rowSlider(y, x, x2, "悬浮标透明度", std::format("{}%", pct), (pct - 10) / 90.f, 9, [this](float f, bool)
			{
				app().gameMenu.floatAlpha = (10 + std::round(f * 90.f)) / 100.f;
				rebuild();
			});
		}
		rowHeading(y, x, x2, "展开后显示的按钮（按住左侧拖动调整顺序）");
		int count = settings.floatItems.size();
		for(int i = 0; i < count; i++)
		{
			auto item = settings.floatItems[i];
			auto id = FloatItemId(item.id);
			rowReorderCheck(y, x, x2, floatItemIcon(id), floatItemName(id), item.shown,
				[this, i]
				{
					auto &items = app().gameMenu.floatItems;
					if(items[i].shown && std::ranges::count_if(items, [](auto &it){ return it.shown; }) <= 1)
					{
						app().postMessage("该选项至少需要选择一项！");
						return;
					}
					items[i].shown = !items[i].shown;
					rebuild();
				}, reorder, i, count,
				[this](int from, int to)
				{
					auto &items = app().gameMenu.floatItems;
					auto item = items[from];
					items.erase(items.begin() + from);
					items.insert(items.begin() + to, item);
				});
		}
		rowValue(y, x, x2, "恢复默认", "", "", [this](const Input::Event &)
		{
			app().gameMenu.floatItems = GameMenuSettings::defaultFloatItems();
			rebuild();
		});
	}
};

// 「系统信息」

class SystemInfoPage : public SettingsPage
{
public:
	SystemInfoPage(ViewAttachParams attach, GameMenuView &menu): SettingsPage{attach, menu, "系统信息"}
	{
		headerSwitchValue = [this] { return app().showSystemInfo; };
		headerSwitchToggle = [this]
		{
			app().showSystemInfo = !app().showSystemInfo;
			app().postMessage(app().showSystemInfo ? "系统信息悬浮窗已显示" : "系统信息悬浮窗已隐藏");
		};
	}

protected:
	std::shared_ptr<Reorder> reorder{std::make_shared<Reorder>()};

	static constexpr std::array<std::string_view, 4> positions{"顶部居中", "左上角", "右上角", "底部居中"};

	void buildRows(int &y, int x, int x2) override
	{
		auto &settings = app().gameMenu;
		rowValue(y, x, x2, "显示位置", "游戏中按住信息栏可随意拖动，点击进入此设置",
			settings.sysInfoDragged() ? std::string_view{"自定义（已拖动）"} : positions[int(settings.sysInfoPos)], [this](const Input::Event &e)
		{
			std::vector<std::string> names;
			for(auto p : positions)
				names.emplace_back(p);
			pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "显示位置", names, int(app().gameMenu.sysInfoPos),
				[this](int idx, const Input::Event &)
				{
					app().gameMenu.sysInfoPos = SysInfoPosition(idx);
					app().gameMenu.sysInfoX = app().gameMenu.sysInfoY = -1;
					app().viewController().emuView.applySystemInfo();
					rebuild();
				}), e);
		});
		rowHeading(y, x, x2, "显示的信息（按住左侧拖动调整顺序）");
		int count = settings.sysInfoItems.size();
		for(int i = 0; i < count; i++)
		{
			auto item = settings.sysInfoItems[i];
			rowReorderCheck(y, x, x2, {}, sysInfoName(SysInfoId(item.id)), item.shown,
				[this, i]
				{
					auto &items = app().gameMenu.sysInfoItems;
					if(items[i].shown && std::ranges::count_if(items, [](auto &it){ return it.shown; }) <= 1)
					{
						app().postMessage("该选项至少需要选择一项！");
						return;
					}
					items[i].shown = !items[i].shown;
					rebuild();
				}, reorder, i, count,
				[this](int from, int to)
				{
					auto &items = app().gameMenu.sysInfoItems;
					auto item = items[from];
					items.erase(items.begin() + from);
					items.insert(items.begin() + to, item);
				});
		}
	}
};

// 「翻译」

class TranslatePage : public SettingsPage
{
public:
	TranslatePage(ViewAttachParams attach, GameMenuView &menu, bool subPage = true): SettingsPage{attach, menu, "翻译", subPage} {}

protected:
	static constexpr std::array<std::string_view, 5> languages{"自动", "英语", "日语", "韩语", "德语"};
	static constexpr std::array<std::string_view, 2> layouts{"原文定位", "边框左上对齐"};
	static constexpr std::array<std::string_view, 6> textSizes{"自动", "最小", "小", "中等", "大", "最大"};

	static std::string masked(std::string_view s, bool hideAll)
	{
		if(s.empty())
			return "未填写";
		if(hideAll)
			return std::string(std::min<size_t>(s.size(), 8), '*');
		if(s.size() <= 4)
			return std::string{s};
		return std::format("{}****{}", s.substr(0, 2), s.substr(s.size() - 2));
	}

	void choose(const Input::Event &e, std::string title, std::span<const std::string_view> names, int cur,
		std::function<void(int)> apply)
	{
		std::vector<std::string> list;
		for(auto n : names)
			list.emplace_back(n);
		pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), std::move(title), list, cur,
			[this, apply](int idx, const Input::Event &)
			{
				apply(idx);
				rebuild();
			}), e);
	}

	void buildRows(int &y, int x, int x2) override
	{
		auto &settings = app().gameMenu;
		rowSwitch(y, x, x2, "启用翻译", "识别游戏画面上的文字并显示中文译文（百度图片翻译）", settings.translateEnabled, [this]
		{
			auto &settings = app().gameMenu;
			settings.translateEnabled = !settings.translateEnabled;
			if(settings.translateEnabled && (settings.baiduAppId.empty() || settings.baiduSecret.empty()))
				app().postMessage("请先输入百度图片翻译API的APP ID和密钥！");
			rebuild();
		});
		rowValue(y, x, x2, "APP ID", "", masked(settings.baiduAppId, false), [this](const Input::Event &e)
		{
			pushAndShowNewCollectTextInputView(attachParams(), e, "输入百度图片翻译API的APP ID", app().gameMenu.baiduAppId.c_str(),
				[this](CollectTextInputView &view, const char *str)
				{
					if(str)
					{
						app().gameMenu.baiduAppId = std::string{str};
						rebuild();
					}
					view.dismiss();
					return false;
				});
		});
		rowValue(y, x, x2, "密钥", "", masked(settings.baiduSecret, true), [this](const Input::Event &e)
		{
			pushAndShowNewCollectTextInputView(attachParams(), e, "输入百度图片翻译API的密钥", app().gameMenu.baiduSecret.c_str(),
				[this](CollectTextInputView &view, const char *str)
				{
					if(str)
					{
						app().gameMenu.baiduSecret = std::string{str};
						rebuild();
					}
					view.dismiss();
					return false;
				});
		});
		rowValue(y, x, x2, "申请API", "在百度翻译开放平台开通「图片翻译」后获得 APP ID 和密钥", "", [this](const Input::Event &)
		{
			appContext().openURL("https://fanyi-api.baidu.com/product/22");
		});
		rowValue(y, x, x2, "游戏语言", "", languages[int(settings.translateFrom)], [this](const Input::Event &e)
		{
			choose(e, "游戏语言", languages, int(app().gameMenu.translateFrom),
				[this](int idx) { app().gameMenu.translateFrom = TranslateLanguage(idx); });
		});
		rowValue(y, x, x2, "译文布局", "", layouts[int(settings.translateLayout)], [this](const Input::Event &e)
		{
			choose(e, "译文布局", layouts, int(app().gameMenu.translateLayout),
				[this](int idx) { app().gameMenu.translateLayout = TranslateLayout(idx); });
		});
		rowValue(y, x, x2, "字体设置", "", textSizes[settings.translateTextSize], [this](const Input::Event &e)
		{
			choose(e, "字体设置", textSizes, app().gameMenu.translateTextSize,
				[this](int idx) { app().gameMenu.translateTextSize = idx; });
		});
		rowSlider(y, x, x2, "译文背景色不透明度", std::format("{}%", int(settings.translateBgAlpha)), settings.translateBgAlpha / 100.f, 20,
			[this](float f, bool)
			{
				app().gameMenu.translateBgAlpha = std::round(f * 100.f);
				rebuild();
			});
		rowTip(y, x, x2, "使用方法：游戏中展开悬浮标，点「翻译」识别当前画面并显示译文，双击译文清除。");
	}
};

// 「存档」

// the system's edit box, or the app's own one line box where there's none
static void askTextInput(View &v, std::string_view title, std::string_view hint, std::string_view initial, bool multiline,
	std::function<void(std::string)> onText, const Input::Event &e)
{
	bool started = v.appContext().inputText(title, hint, initial, multiline,
		[onText](ApplicationContext, std::optional<std::string> text)
		{
			if(text && onText)
				onText(std::move(*text));
		});
	if(started)
		return;
	pushAndShowNewCollectTextInputView(v.attachParams(), e, std::string{title}.c_str(), std::string{initial}.c_str(),
		[cb = std::make_shared<std::function<void(std::string)>>(std::move(onText))](CollectTextInputView &view, const char *str)
		{
			if(str && *cb)
				(*cb)(str);
			view.dismiss();
			return false;
		});
}

// A save's picture over the whole screen, any tap or key closes it
class PicturePreviewView : public CanvasView
{
public:
	PicturePreviewView(ViewAttachParams attach, const VideoThumbnail &pic, std::string caption):
		CanvasView{attach}, caption{std::move(caption)}
	{
		auto pix = pic.pixmap();
		tex = renderer().makeTexture(Gfx::TextureConfig{pix.desc(), Gfx::SamplerConfigs::noMipClamp});
		tex.write(0, pix, {});
		size = {pix.w(), pix.h()};
	}

protected:
	Gfx::Texture tex;
	WSize size{};
	std::string caption;

	void build() override
	{
		auto r = fullRect;
		fixedBg.rect(r, rgb(0, .9f));
		addTarget({.rect = r, .scroll = false, .onClick = [this](const Input::Event &) { dismiss(); },
			.focusOutline = false, .focusable = false});
		int capH = lineHeight() + m.px(40);
		WRect area{{r.x + m.px(16), r.y + m.px(16)}, {r.x2 - m.px(16), r.y2 - capH}};
		if(size.x > 0 && size.y > 0)
		{
			float scale = std::min(float(area.xSize()) / size.x, float(area.ySize()) / size.y);
			int w = size.x * scale, h = size.y * scale;
			WRect pic{{area.xCenter() - w / 2, area.yCenter() - h / 2}, {area.xCenter() - w / 2 + w, area.yCenter() - h / 2 + h}};
			image(tex, pic, {{}, {1.f, 1.f}}, false);
		}
		text(std::format("{}  {}×{}", caption, size.x, size.y), {{r.x + m.px(16), r.y2 - capH}, {r.x2 - m.px(16), r.y2}},
			Colors::text, C2DO, Font::normal, false);
	}

	bool keyEvent(const Input::KeyEvent &key, const Input::Event &) override
	{
		if(key.pushed())
		{
			dismiss();
			return true;
		}
		return false;
	}
};

// What a share will send, named before it goes: each save's files go by the
// save's name (存档 1.frz, 存档 1.png), one name typed for all of them, or any
// file renamed on its own, and files can be left out
class ShareFormView : public CanvasView
{
public:
	struct File
	{
		FS::PathString src;
		std::string kind; // 即时存档, 预览图...
		std::string stem; // the save's name (the game's for the game's own save)
		std::string ext; // .frz, .png, .srm...
		std::string custom; // its own name, when renamed on its own
		bool on{true};
	};
	using OnShare = std::function<void(std::vector<std::pair<FS::PathString, std::string>>)>;

	// baseName: what the name box starts with when it's typed in
	ShareFormView(ViewAttachParams attach, std::string baseName, std::vector<File> files, OnShare onShare):
		CanvasView{attach}, baseName{std::move(baseName)}, files{std::move(files)}, onShare{std::move(onShare)} {}

protected:
	std::string baseName;
	bool baseTyped{}; // one name typed for all the files
	std::vector<File> files;
	OnShare onShare;
	WRect boxRect{};

	std::string fileName(const File &f) const
	{
		if(f.custom.size())
			return f.custom;
		return (baseTyped ? baseName : f.stem) + f.ext;
	}

	// the saves' own names when they all share one
	bool stemsAgree() const
	{
		return std::ranges::all_of(files, [&](auto &f){ return f.stem == files.front().stem; });
	}

	void build() override
	{
		auto r = fullRect;
		fixedBg.rect(r, rgb(0, .55f));
		addTarget({.rect = r, .scroll = false, .onClick = [this](const Input::Event &e)
			{
				if(auto m = e.motionEvent(); m && boxRect.overlaps(m->pos()))
					return;
				dismiss();
			}, .focusOutline = false, .focusable = false});
		int w = std::min(r.xSize() - m.px(30), m.px(560));
		int h = std::min(r.ySize() - m.px(60), m.px(1000));
		boxRect = {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {r.xCenter() + w / 2, r.yCenter() + h / 2}};
		fixedBg.round(boxRect, Colors::dialog, m.px(15));
		int pad = m.px(24), gap = m.px(16);
		int x = boxRect.x + pad, x2 = boxRect.x2 - pad;
		int y = boxRect.y + pad;
		int titleH = lineHeight(Font::bold);
		text("分享存档", {{x, y}, {x2, y + titleH}}, Colors::text, LC2DO, Font::bold, false);
		y += titleH + gap;
		divider(y, x, x2, false);
		y += m.px(2) + gap;
		// the name for all
		int smallH = lineHeight(Font::small);
		text("文件名（点击修改，所有文件一起改名）", {{x, y}, {x2, y + smallH}}, Colors::tip, LC2DO, Font::small, false);
		y += smallH + m.px(8);
		int fieldH = lineHeight() + m.px(28);
		WRect nameRect{{x, y}, {x2, y + fieldH}};
		fixedBg.round(nameRect, Colors::button, m.px(8));
		bool ownNames = !baseTyped && files.size() && !stemsAgree();
		text(ownNames ? std::string_view{"（各自使用存档名）"} : std::string_view{baseTyped || files.empty() ? baseName : files.front().stem},
			{{x + m.px(16), y}, {x2 - m.px(16), y + fieldH}}, ownNames ? Colors::tip : Colors::text, LC2DO, Font::normal, false);
		addTarget({.rect = nameRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &e)
		{
			askTextInput(*this, "分享文件名", "输入分享时的存档名称", baseName, false, [this](std::string t)
			{
				if(t.empty())
					return;
				baseName = std::move(t);
				baseTyped = true;
				for(auto &f : files)
					f.custom.clear();
				rebuild();
			}, e);
		}});
		y += fieldH + gap;
		text("分享的文件（点击文件名可单独修改）", {{x, y}, {x2, y + smallH}}, Colors::tip, LC2DO, Font::small, false);
		y += smallH + m.px(8);
		// buttons at the bottom
		int btnH = lineHeight() + m.px(26);
		int by = boxRect.y2 - pad - btnH;
		int half = (x2 - x - gap) / 2;
		WRect shareRect{{x, by}, {x + half, by + btnH}};
		WRect cancelRect{{x2 - half, by}, {x2, by + btnH}};
		bool any = std::ranges::any_of(files, [](auto &f){ return f.on; });
		button(shareRect, "分享", [this](const Input::Event &)
		{
			std::vector<std::pair<FS::PathString, std::string>> out;
			for(auto &f : files)
			{
				if(f.on)
					out.emplace_back(f.src, fileName(f));
			}
			auto done = onShare;
			dismiss();
			if(done && out.size())
				done(std::move(out));
		}, false, any);
		fixedBg.roundStroke(cancelRect, Colors::button, m.px(8));
		text("取消", cancelRect, Colors::text, C2DO, Font::normal, false);
		addTarget({.rect = cancelRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &) { dismiss(); }});
		// the files, scrolling between
		scrollRect = {{boxRect.x, y}, {boxRect.x2, by - gap}};
		int rowH = lineHeight() + smallH + m.px(30);
		int box = m.px(36);
		int ry = y;
		for(size_t i = 0; i < files.size(); i++)
		{
			auto &f = files[i];
			WRect boxR{{x, ry + (rowH - box) / 2}, {x + box, ry + (rowH - box) / 2 + box}};
			checkbox(boxR, f.on);
			addTarget({.rect = {{x - m.px(8), ry}, {boxR.x2 + m.px(12), ry + rowH}}, .radius = m.px(8), .onClick = [this, i](const Input::Event &)
			{
				files[i].on = !files[i].on;
				rebuild();
			}});
			int tx = boxR.x2 + m.px(20);
			int lineY = ry + m.px(14);
			text(fileName(f), {{tx, lineY}, {x2, lineY + lineHeight()}}, f.on ? Colors::text : Colors::tip, LC2DO);
			text(f.kind, {{tx, lineY + lineHeight() + m.px(2)}, {x2, lineY + lineHeight() + m.px(2) + smallH}}, Colors::tip, LC2DO, Font::small);
			addTarget({.rect = {{tx - m.px(8), ry}, {x2, ry + rowH}}, .radius = m.px(8), .onClick = [this, i](const Input::Event &e)
			{
				askTextInput(*this, "修改文件名", "输入这个文件分享时的名称", fileName(files[i]), false, [this, i](std::string t)
				{
					if(t.empty() || i >= files.size())
						return;
					files[i].custom = std::move(t);
					rebuild();
				}, e);
			}});
			ry += rowH;
		}
		contentHeight = ry - y;
	}

	bool keyEvent(const Input::KeyEvent &key, const Input::Event &) override
	{
		if(key.pushed(Input::DefaultKey::CANCEL))
		{
			dismiss();
			return true;
		}
		return false;
	}
};

class SavesPage : public MenuPage
{
public:
	using MenuPage::MenuPage;

	void onShow() override
	{
		MenuPage::onShow();
		reload();
	}

protected:
	enum class Kind : uint8_t { slot, autosave, quick, foreign };

	struct Entry
	{
		Kind kind{};
		int slot{};
		FS::PathString path;
		std::string name;
		WallClockTimePoint time{};
		Gfx::Texture tex;
		WSize thumbSize{};
	};

	std::vector<std::unique_ptr<Entry>> entries;

	void addEntry(Kind kind, int slot, FS::PathString path, std::string defaultName)
	{
		auto &emuApp = app();
		auto e = std::make_unique<Entry>();
		e->kind = kind;
		e->slot = slot;
		auto info = emuApp.stateInfo(path, std::move(defaultName));
		e->name = info.name;
		if(kind == Kind::autosave)
			e->name = "自动存档";
		e->time = appContext().fileUriLastWriteTime(path);
		if(info.thumbnail && info.thumbnail.w > 1) // imported saves have a 1x1 placeholder
		{
			// the saved picture is the frame scaled up 4x, the list only needs a small one
			auto small = info.thumbnail.scaledDown(480);
			auto pix = small.pixmap();
			e->tex = renderer().makeTexture(Gfx::TextureConfig{pix.desc(), Gfx::SamplerConfigs::noMipClamp});
			e->tex.write(0, pix, {});
			e->thumbSize = {pix.w(), pix.h()};
		}
		e->path = std::move(path);
		entries.emplace_back(std::move(e));
	}

	void reload()
	{
		entries.clear();
		auto &emuApp = app();
		auto &sys = emuApp.system();
		if(sys.hasContent())
		{
			for(int slot = 0; slot < 10; slot++)
			{
				if(sys.stateExists(slot))
					addEntry(Kind::slot, slot, sys.statePath(slot), emuApp.defaultStateSlotName(slot));
			}
			if(emuApp.autosaveManager.hasState())
				addEntry(Kind::autosave, -1, emuApp.autosaveManager.statePath(), "自动存档");
			if(auto quick = emuApp.quickStatePath(); appContext().fileUriExists(quick))
				addEntry(Kind::quick, -1, quick, "快速存档");
			addForeignStates();
			std::ranges::stable_sort(entries, [](auto &a, auto &b){ return a->time > b->time; });
		}
		rebuild();
	}

	// Other front ends built on the same cores (爱吾 among them) keep their
	// states next to the game as <name>.<number><ext>: 0 is the quick save, 10
	// the autosave. Ours are <name>.0<slot char><ext>, so a number that isn't two
	// characters starting with 0 is theirs. They load as is, with the game's own
	// save inside them.
	void addForeignStates()
	{
		auto &sys = app().system();
		auto ctx = appContext();
		auto ext = sys.stateFilenameExt();
		std::string prefix{sys.contentName()};
		prefix += '.';
		std::vector<FS::PathString> dirs;
		auto addDir = [&](std::string_view d)
		{
			if(d.size() && std::ranges::find(dirs, d) == dirs.end())
				dirs.emplace_back(d);
		};
		addDir(sys.contentSaveDirectory());
		addDir(sys.contentDirectory());
		addDir(sys.contentRealDirectory());
		std::vector<std::pair<FS::PathString, int>> found;
		for(auto &dir : dirs)
		{
			ctx.forEachInDirectoryUri(dir, [&](const FS::directory_entry &e)
			{
				auto name = e.name();
				if(e.type() != FS::file_type::regular || !name.starts_with(prefix) || !name.ends_with(ext))
					return true;
				auto num = name.substr(prefix.size(), name.size() - prefix.size() - ext.size());
				if(num.empty() || num.size() > 6 || !std::ranges::all_of(num, [](char c){ return c >= '0' && c <= '9'; })
					|| (num.size() == 2 && num[0] == '0'))
					return true;
				if(std::ranges::none_of(found, [&](auto &f){ return FS::basename(f.first) == name; }))
					found.emplace_back(FS::PathString{e.path()}, std::stoi(std::string{num}));
				return true;
			}, {.test = true});
		}
		for(auto &[path, n] : found)
		{
			auto name = n == 0 ? std::string{"爱吾快速存档"} : n == 10 ? std::string{"爱吾自动存档"} : std::format("爱吾存档 {}", n);
			addEntry(Kind::foreign, n, path, std::move(name));
		}
	}

	int freeSlot() const
	{
		auto &sys = app().system();
		for(int slot = 0; slot < 10; slot++)
		{
			if(!sys.stateExists(slot))
				return slot;
		}
		return -1;
	}

	void build() override
	{
		auto r = fullRect;
		int x = r.x + m.px(30), x2 = r.x2 - m.px(30);
		// fixed footer: 「新建存档」 and the warning under it
		auto &tip = text("即时存档有损坏风险,请务必配合游戏自带存档使用!", {{x, 0}, {x2, 1}}, Colors::tip, CT2DO, Font::small, false, 2);
		int tipH = std::max(tip.text.height(), lineHeight(Font::small));
		tip.rect = {{x, r.y2 - m.px(24) - tipH}, {x2, r.y2 - m.px(24)}};
		int btnH = lineHeight() + m.px(24);
		WRect newRect{{x, tip.rect.y - m.px(18) - btnH}, {x2, tip.rect.y - m.px(18)}};
		int third = (newRect.xSize() - m.px(15) * 2) / 3;
		auto footerBtn = [&](int i){ int bx = newRect.x + i * (third + m.px(15)); return WRect{{bx, newRect.y}, {bx + third, newRect.y2}}; };
		button(footerBtn(0), "新建存档", [this](const Input::Event &) { newSave(); }, false);
		button(footerBtn(1), "读取文件", [this](const Input::Event &e) { openStateFile(e); }, false, system().hasContent());
		button(footerBtn(2), "批量分享", [this](const Input::Event &e) { askBatchShare(e); }, false, entries.size());
		scrollRect = {{r.x + m.px(8), r.y + m.px(8)}, {r.x2 - m.px(8), newRect.y - m.px(16)}};
		int lx = scrollRect.x + m.px(22), lx2 = scrollRect.x2 - m.px(22);
		if(entries.empty())
		{
			emptyState(scrollRect, Icon::inbox, system().hasContent() ? "暂无存档" : "没有正在运行的游戏");
			contentHeight = scrollRect.ySize();
			return;
		}
		int y = scrollRect.y;
		for(auto &&[i, entry] : enumerate(entries))
		{
			y += m.px(26);
			auto &e = *entry;
			int infoH = m.px(90);
			int textX = lx;
			if(e.tex)
			{
				WRect thumb{{lx, y}, {lx + m.px(120), y + infoH}};
				roundedImage(e.tex, thumb, centerCropUV(e.thumbSize, thumb.size()), m.px(15), Colors::panel);
				addTarget({.rect = thumb, .radius = m.px(15), .onClick = [this, i](const Input::Event &ev) { showPicture(i, ev); }});
				textX = thumb.x2 + m.px(15);
			}
			// name, with the edit badge for the ones that can be renamed
			int nameH = lineHeight(Font::bold);
			bool canRename = e.kind != Kind::autosave;
			int badge = m.px(28);
			int nameMaxW = lx2 - textX - (canRename ? badge + m.px(15) : 0);
			int nameW = std::min(textWidth(e.name, Font::bold), nameMaxW);
			WRect nameRect{{textX, y + m.px(6)}, {textX + nameW, y + m.px(6) + nameH}};
			text(e.name, nameRect, Colors::text, LC2DO, Font::bold);
			if(canRename)
			{
				WRect badgeRect{{nameRect.x2 + m.px(15), nameRect.yCenter() - badge / 2}, {nameRect.x2 + m.px(15) + badge, nameRect.yCenter() + badge / 2}};
				scrollBg.round(badgeRect, Colors::text, m.px(5));
				int in = badge / 5;
				scrollBg.icon({{badgeRect.x + in, badgeRect.y + in}, {badgeRect.x2 - in, badgeRect.y2 - in}}, Icon::pencil, Colors::panel);
				addTarget({.rect = {{nameRect.x - m.px(8), nameRect.y - m.px(4)}, {badgeRect.x2 + m.px(8), nameRect.y2 + m.px(4)}},
					.radius = m.px(8), .onClick = [this, i](const Input::Event &ev) { rename(i, ev); }});
			}
			int timeH = lineHeight();
			text(formatLocalTime(e.time), {{textX + m.px(2), y + infoH - timeH}, {lx2, y + infoH}}, Colors::text, LC2DO);
			y += infoH + m.px(23);
			int gap = m.px(15);
			int btnW = (lx2 - lx - gap * 3) / 4;
			int btnH = lineHeight() + m.px(24);
			int bx = lx;
			auto addButton = [&](std::string_view label, Action a)
			{
				button({{bx, y}, {bx + btnW, y + btnH}}, label, std::move(a));
				bx += btnW + gap;
			};
			addButton("读档", [this, i](const Input::Event &ev) { askLoad(i, ev); });
			if(e.kind != Kind::autosave)
				addButton("覆盖", [this, i](const Input::Event &ev) { askOverwrite(i, ev); });
			addButton("删除", [this, i](const Input::Event &ev) { askDelete(i, ev); });
			addButton("分享", [this, i](const Input::Event &ev) { askShare(i, ev); });
			y += btnH + m.px(26);
			divider(y, lx, lx2);
			y += m.px(2);
		}
		contentHeight = y - scrollRect.y + m.px(10);
	}

	// 「读取文件」: any state file, from the system's file picker where there is
	// one (a save someone shared, another app's), loaded as is or kept as a new save
	void openStateFile(const Input::Event &e)
	{
		if(!system().hasContent())
			return;
		if(app().pickDocument([this](std::string_view uri, std::string_view name)
			{
				askStateFile(std::string{uri}, std::string{name});
			}))
		{
			return;
		}
		auto picker = makeView<FilePicker>(FSPicker::Mode::FILE, [](std::string_view){ return true; }, e);
		picker->setPath(system().contentSaveDirectory(), e);
		picker->setOnSelectPath([this](FSPicker &picker, CStringView path, std::string_view name, const Input::Event &)
		{
			// both point into the picker's list, gone once it's dismissed
			std::string pathStr{path}, nameStr{name};
			picker.dismiss();
			askStateFile(std::move(pathStr), std::move(nameStr));
		});
		pushAndShowModal(std::move(picker), e);
	}

	// a file's name without its extension, and without the slot number ours
	// carry (游戏名.00.frz)
	static std::string stateFileStem(std::string_view name)
	{
		if(auto dot = name.rfind('.'); dot != std::string_view::npos && dot)
			name = name.substr(0, dot);
		if(auto dot = name.rfind('.'); dot != std::string_view::npos && dot && name.size() - dot <= 3)
			name = name.substr(0, dot);
		return std::string{name};
	}

	void askStateFile(std::string uri, std::string displayName)
	{
		auto stem = stateFileStem(displayName);
		if(stem.empty())
			stem = "导入的存档";
		pushAndShowModal(std::make_unique<DialogView>(attachParams(), "读取存档文件",
			std::format("「{}」\n\n读取：马上载入这个存档\n导入：复制成一个新存档，留在列表里", displayName),
			std::vector<DialogView::Button>
			{
				{"读取", [this, uri](const Input::Event &)
				{
					auto &emuApp = app();
					if(emuApp.loadState(uri))
					{
						emuApp.postMessage("已读取存档文件");
						emuApp.showEmulation();
					}
				}},
				{"导入为新存档", [this, uri, stem](const Input::Event &) { importStateFile(uri, stem); }, false},
				{"取消", {}, false},
			}), appContext().defaultInputEvent());
	}

	void importStateFile(CStringView uri, std::string_view name)
	{
		auto &emuApp = app();
		auto ctx = appContext();
		int slot = freeSlot();
		if(slot < 0)
		{
			emuApp.postMessage("存档已满，导入失败");
			return;
		}
		auto buff = FileUtils::bufferFromUri(ctx, uri, {.test = true}, 64 * 1024 * 1024);
		if(!buff.size())
		{
			emuApp.postMessage(true, "无法读取这个文件");
			return;
		}
		auto path = emuApp.system().statePath(slot);
		try
		{
			auto io = ctx.openFileUri(path, OpenFlags::newFile());
			if(io.write(buff.span()).bytes != ssize_t(buff.size()))
				throw std::runtime_error("写入不完整");
		}
		catch(std::exception &err)
		{
			emuApp.postMessage(true, std::format("导入失败：{}", err.what()));
			return;
		}
		// one of ours keeps its name and picture when they came along with it
		// (<file>.png next to it), otherwise no picture until it's overwritten
		auto info = emuApp.stateInfo(uri, std::string{name});
		emuApp.writeStateInfo(path, info.name, info.thumbnail);
		emuApp.postMessage(std::format("已导入为「{}」", info.name));
		reload();
		setScrollOffset(0);
	}

	void newSave()
	{
		auto &emuApp = app();
		if(!emuApp.system().hasContent())
			return;
		int slot = freeSlot();
		if(slot < 0)
		{
			emuApp.postMessage("存档已满,新建存档失败");
			return;
		}
		if(emuApp.saveStateWithSlot(slot, false))
			emuApp.postMessage(std::format("已新建「{}」", emuApp.defaultStateSlotName(slot)));
		reload();
		setScrollOffset(0);
	}

	void askLoad(size_t i, const Input::Event &e)
	{
		auto kind = entries[i]->kind;
		auto slot = entries[i]->slot;
		auto path = entries[i]->path;
		pushAndShowModal(DialogView::confirm(attachParams(), "是否读取此存档？", [this, kind, slot, path](const Input::Event &)
		{
			auto &emuApp = app();
			bool ok{};
			switch(kind)
			{
				case Kind::slot: ok = emuApp.loadStateWithSlot(slot); break;
				case Kind::autosave: ok = emuApp.autosaveManager.load(AutosaveActionSource::Manual); break;
				case Kind::quick:
				case Kind::foreign: ok = emuApp.loadState(path); break;
			}
			if(ok)
				emuApp.showEmulation();
		}), e);
	}

	void askOverwrite(size_t i, const Input::Event &e)
	{
		auto kind = entries[i]->kind;
		auto slot = entries[i]->slot;
		auto path = entries[i]->path;
		pushAndShowModal(DialogView::confirm(attachParams(), "是否覆盖存档？", [this, kind, slot, path](const Input::Event &)
		{
			auto &emuApp = app();
			bool ok = kind == Kind::quick ? emuApp.quickSave()
				: kind == Kind::foreign ? emuApp.saveState(path, false)
				: emuApp.saveStateWithSlot(slot, false);
			if(ok && kind != Kind::quick)
				emuApp.postMessage("已覆盖存档");
			reload();
		}), e);
	}

	void askDelete(size_t i, const Input::Event &e)
	{
		auto kind = entries[i]->kind;
		auto slot = entries[i]->slot;
		auto path = entries[i]->path;
		pushAndShowModal(DialogView::confirm(attachParams(), "是否删除存档？", [this, kind, slot, path](const Input::Event &)
		{
			auto &emuApp = app();
			switch(kind)
			{
				case Kind::slot: emuApp.deleteStateSlot(slot); break;
				case Kind::autosave: emuApp.autosaveManager.clearState(); break;
				case Kind::quick:
				case Kind::foreign: emuApp.deleteState(path); break;
			}
			reload();
		}), e);
	}

	void rename(size_t i, const Input::Event &e)
	{
		auto kind = entries[i]->kind;
		auto slot = entries[i]->slot;
		auto path = entries[i]->path;
		askTextInput(*this, "修改存档名称", "输入存档名称", entries[i]->name, false, [this, kind, slot, path](std::string name)
		{
			if(name.empty())
			{
				app().postMessage("存档名不能为空");
				return;
			}
			auto &emuApp = app();
			if(kind == Kind::slot)
			{
				emuApp.renameStateSlot(slot, name);
			}
			else
			{
				auto info = emuApp.stateInfo(path, "");
				emuApp.writeStateInfo(path, name, info.thumbnail);
			}
			reload();
		}, e);
	}

	void showPicture(size_t i, const Input::Event &e)
	{
		auto info = app().stateInfo(entries[i]->path, "");
		if(!info.thumbnail || info.thumbnail.w <= 1)
			return;
		pushAndShowModal(std::make_unique<PicturePreviewView>(attachParams(), info.thumbnail, entries[i]->name), e);
	}

	// The game's own battery save files next to its states: <game>.srm, .sav, .rtc...
	std::vector<FS::PathString> gameSaveFiles() const
	{
		static constexpr std::string_view exts[]{".srm", ".sav", ".rtc", ".eep", ".fla", ".sram", ".mcr", ".nv"};
		auto &sys = app().system();
		std::vector<FS::PathString> out;
		std::string prefix{sys.contentName()};
		appContext().forEachInDirectoryUri(sys.contentSaveDirectory(), [&](const FS::directory_entry &de)
		{
			auto name = de.name();
			if(de.type() != FS::file_type::regular || !name.starts_with(prefix))
				return true;
			auto rest = name.substr(prefix.size());
			if(std::ranges::any_of(exts, [&](auto ext){ return rest == ext; }))
				out.emplace_back(de.path());
			return true;
		}, {.test = true});
		return out;
	}

	static std::string cleanFileName(std::string_view name)
	{
		std::string out;
		for(char c : name)
		{
			if(std::string_view{"/\\:*?\"<>|"}.find(c) != std::string_view::npos || (unsigned char)c < 0x20)
				out += '_';
			else
				out += c;
		}
		while(out.size() && (out.back() == ' ' || out.back() == '.'))
			out.pop_back();
		return out;
	}

	void askShare(size_t i, const Input::Event &e)
	{
		askShareParts({entries[i]->path}, e);
	}

	// pick any number of the saves, then what of them to share
	void askBatchShare(const Input::Event &e)
	{
		if(entries.empty())
			return;
		std::vector<std::string> items;
		std::vector<FS::PathString> paths;
		for(auto &entry : entries)
		{
			items.emplace_back(std::format("{}（{}）", entry->name, formatLocalTime(entry->time)));
			paths.emplace_back(entry->path);
		}
		pushAndShowModal(std::make_unique<MultiChoiceView>(attachParams(), "选择要分享的存档", items,
			std::vector<bool>(items.size(), true),
			[this, paths, e](const std::vector<bool> &result)
			{
				std::vector<FS::PathString> picked;
				for(size_t k = 0; k < paths.size() && k < result.size(); k++)
				{
					if(result[k])
						picked.emplace_back(paths[k]);
				}
				if(picked.size())
					askShareParts(std::move(picked), e);
			}), e);
	}

	void askShareParts(std::vector<FS::PathString> statePaths, const Input::Event &e)
	{
		auto ctx = appContext();
		std::vector<ShareFormView::File> files;
		// a file goes by the name the save shows in this list, keeping only its
		// extension: 存档 1.frz, its picture 存档 1.png
		auto lastExt = [&](CStringView path)
		{
			auto name = std::string{ctx.fileUriDisplayName(path)};
			auto dot = name.rfind('.');
			return dot == std::string::npos ? std::string{} : name.substr(dot);
		};
		auto add = [&](FS::PathString path, std::string kind, std::string stem, std::string ext)
		{
			files.push_back({.src = std::move(path), .kind = std::move(kind), .stem = std::move(stem), .ext = std::move(ext), .custom = {}, .on = true});
		};
		std::string firstName;
		for(auto &p : statePaths)
		{
			auto it = std::ranges::find_if(entries, [&](auto &en){ return en->path == p; });
			std::string name = it != entries.end() ? (*it)->name : std::string{"存档"};
			if(firstName.empty())
				firstName = name;
			add(p, std::format("即时存档 · {}", name), name, lastExt(p));
			if(auto pic = EmuApp::stateInfoPath(p); ctx.fileUriExists(pic))
				add(pic, std::format("预览图 · {}", name), name, ".png");
		}
		// with one save, the game's own save takes its name too
		std::string gameName{app().system().contentName()};
		for(auto &p : gameSaveFiles())
			add(p, "游戏内存档", statePaths.size() == 1 ? firstName : gameName, lastExt(p));
		pushAndShowModal(std::make_unique<ShareFormView>(attachParams(), statePaths.size() == 1 ? firstName : gameName, std::move(files),
			[this](std::vector<std::pair<FS::PathString, std::string>> picked) { share(picked); }), e);
	}

	void share(const std::vector<std::pair<FS::PathString, std::string>> &files)
	{
		auto &emuApp = app();
		auto ctx = appContext();
		auto dir = ctx.shareDirectory();
		try
		{
			FS::create_directory(dir);
			// what the last share left behind
			std::vector<FS::PathString> old;
			FS::forEachInDirectory(dir, [&](const FS::directory_entry &de) { old.emplace_back(de.path()); return true; });
			for(auto &p : old)
				FS::remove(p);
		}
		catch(std::exception &err)
		{
			emuApp.postMessage(true, std::format("无法准备分享文件：{}", err.what()));
			return;
		}
		std::vector<std::string> names;
		for(auto &[src, wanted] : files)
		{
			auto name = cleanFileName(wanted);
			if(name.empty())
				continue;
			auto buff = FileUtils::bufferFromUri(ctx, src, {.test = true}, 64 * 1024 * 1024);
			if(!buff.size())
				continue;
			// two files would get the same name: number the later ones before their extensions
			auto outName = name;
			auto dot = name.find('.');
			auto stem = name.substr(0, dot), ext = dot == std::string::npos ? std::string{} : name.substr(dot);
			for(int n = 2; std::ranges::find(names, outName) != names.end(); n++)
				outName = std::format("{}_{}{}", stem, n, ext);
			if(FileUtils::writeToPath(FS::pathString(dir, outName), buff.span()) != ssize_t(buff.size()))
				continue;
			names.emplace_back(std::move(outName));
		}
		if(names.empty())
		{
			emuApp.postMessage(true, "没有可分享的文件");
			return;
		}
		if(!ctx.shareFiles(names))
			emuApp.postMessage(std::format("此系统不支持分享，文件已导出到：{}", dir));
	}

	Kind renameKind{};
	int renameSlot{};
	FS::PathString renamePath;
};

// 「倒带」

class RewindPage : public RowsPage
{
public:
	using RowsPage::RowsPage;

	void onShow() override
	{
		RowsPage::onShow();
		reload();
	}

protected:
	struct Snap
	{
		size_t steps;
		WallClockTimePoint time;
		Gfx::Texture tex;
		WSize size{};
	};

	std::vector<std::unique_ptr<Snap>> snaps;
	int hOffset{};
	int stripFocus{};
	// strip drag state
	int downX{}, downOffset{};
	bool dragMoved{};
	bool dragActive{};
	// slider values while dragging, applied on release
	int pendingInterval{-1}, pendingLength{-1};

	static constexpr size_t maxSnaps = 60;

	void reload()
	{
		snaps.clear();
		for(auto &s : app().rewindManager.snapshots())
		{
			if(snaps.size() == maxSnaps)
				break;
			auto snap = std::make_unique<Snap>();
			snap->steps = s.stepsBack;
			snap->time = s.time;
			if(s.thumbnail && *s.thumbnail)
			{
				auto pix = s.thumbnail->pixmap();
				snap->tex = renderer().makeTexture(Gfx::TextureConfig{pix.desc(), Gfx::SamplerConfigs::noMipClamp});
				snap->tex.write(0, pix, {});
				snap->size = {pix.w(), pix.h()};
			}
			snaps.emplace_back(std::move(snap));
		}
		hOffset = 0;
		stripFocus = 0;
		rebuild();
	}

	int interval() const
	{
		return pendingInterval > 0 ? pendingInterval : int(app().rewindManager.saveTimer.frequency.count());
	}

	int length() const
	{
		if(pendingLength > 0)
			return pendingLength;
		auto &rw = app().rewindManager;
		if(rw.maxStates)
			return int(rw.maxStates * rw.saveTimer.frequency.count());
		return app().gameMenu.rewindLengthSecs;
	}

	void applyConfig(bool enabled)
	{
		auto &emuApp = app();
		auto &rw = emuApp.rewindManager;
		int iv = std::max(1, interval());
		int len = std::max(iv, length());
		pendingInterval = pendingLength = -1;
		rw.saveTimer.frequency = Seconds{iv};
		emuApp.gameMenu.rewindLengthSecs = len;
		rw.updateMaxStates(enabled ? size_t(len / iv) : 0);
		emuApp.defaultVController().updateEnabledUIButtons();
		reload();
	}

	std::string timeLabel(const Snap &s) const
	{
		auto ago = std::chrono::duration_cast<Seconds>(WallClock::now() - s.time).count();
		if(ago < 60)
			return std::format("{}秒前", std::max<long long>(1, ago));
		return formatLocalTime(s.time, true);
	}

	void askRewind(size_t idx, const Input::Event &e)
	{
		if(idx >= snaps.size())
			return;
		auto steps = snaps[idx]->steps;
		pushAndShowModal(DialogView::confirm(attachParams(), std::format("确定读取{}的倒带吗？", timeLabel(*snaps[idx])),
			[this, steps](const Input::Event &)
			{
				auto &emuApp = app();
				if(emuApp.rewindManager.rewindTo(emuApp, steps))
					emuApp.showEmulation();
				else
					emuApp.postMessage("倒带记录已变化，请重新选择");
			}), e);
	}

	void build() override
	{
		auto r = fullRect;
		scrollRect = {{r.x + m.px(8), r.y + m.px(8)}, {r.x2 - m.px(8), r.y2 - m.px(8)}};
		int x = scrollRect.x + m.px(22), x2 = scrollRect.x2 - m.px(22);
		int y = scrollRect.y + m.px(30);
		int thumbW = m.px(135), thumbH = m.px(76);
		int itemW = thumbW + m.px(4);
		int gap = m.px(14);
		int itemH = thumbH + m.px(4) + m.px(15) + lineHeight(Font::small);
		WRect strip{{x, y}, {x2, y + itemH}};
		if(snaps.empty())
		{
			auto &rw = app().rewindManager;
			text(rw.maxStates ? "暂无倒带" : "暂无倒带（倒带功能未开启）", strip, Colors::text, C2DO);
		}
		else
		{
			int total = int(snaps.size()) * (itemW + gap) - gap;
			hOffset = std::clamp(hOffset, 0, std::max(0, total - strip.xSize()));
			bool stripFocused = keyNav && focus == int(targets.size());
			for(auto &&[i, s] : enumerate(snaps))
			{
				int ix = strip.x + int(i) * (itemW + gap) - hOffset;
				if(ix > strip.x2 || ix + itemW < strip.x)
					continue;
				WRect item{{ix, strip.y}, {ix + itemW, strip.y2}};
				WRect thumb{{ix + m.px(2), strip.y + m.px(2)}, {ix + m.px(2) + thumbW, strip.y + m.px(2) + thumbH}};
				if(s->tex)
					roundedImage(s->tex, thumb, centerCropUV(s->size, thumb.size()), m.px(8), Colors::panel);
				else
					scrollBg.round(thumb, Colors::thumbBg, m.px(8));
				if(stripFocused && int(i) == stripFocus)
					scrollFg.roundStroke({{thumb.x - m.px(2), thumb.y - m.px(2)}, {thumb.x2 + m.px(2), thumb.y2 + m.px(2)}}, Colors::text, m.px(9));
				text(timeLabel(*s), {{item.x, thumb.y2 + m.px(15)}, {item.x2, item.y2}}, Colors::subtle, CT2DO, Font::small);
			}
			addTarget({.rect = strip, .radius = m.px(8),
				.onClick = [this](const Input::Event &e) { askRewind(stripFocus, e); },
				.onDrag = [this, strip, itemW, gap](WPt p, bool end, const Input::Event &e)
				{
					if(!dragActive)
					{
						dragActive = true;
						dragMoved = false;
						downX = p.x;
						downOffset = hOffset;
					}
					int dx = p.x - downX;
					if(std::abs(dx) > m.px(12))
						dragMoved = true;
					if(dragMoved)
					{
						hOffset = downOffset - dx;
						rebuild();
					}
					if(end)
					{
						dragActive = false;
						if(!dragMoved)
						{
							int idx = (p.x - strip.x + hOffset) / (itemW + gap);
							if(idx >= 0 && idx < int(snaps.size()))
							{
								askRewind(idx, e);
							}
						}
					}
				},
				.onAdjust = [this, strip, itemW, gap](int dir)
				{
					stripFocus = std::clamp(stripFocus + dir, 0, int(snaps.size()) - 1);
					int left = stripFocus * (itemW + gap);
					if(left < hOffset)
						hOffset = left;
					else if(left + itemW > hOffset + strip.xSize())
						hOffset = left + itemW - strip.xSize();
					rebuild();
				},
				.focusOutline = false});
		}
		y = strip.y2 + m.px(20);
		divider(y, x, x2);
		auto &rw = app().rewindManager;
		bool enabled = rw.maxStates;
		rowSwitch(y, x, x2, "启用倒带", "启用后，会定期自动存档，使用大量内存或出现卡顿，请酌情调整倒带间隔和长度。", enabled,
			[this] { applyConfig(!app().rewindManager.maxStates); });
		int iv = interval();
		rowSlider(y, x, x2, "倒带存档间隔", std::format("{}秒", iv), (iv - 1) / 9.f, 9, [this](float f, bool end)
		{
			pendingInterval = 1 + int(std::round(f * 9));
			if(end)
				applyConfig(app().rewindManager.maxStates);
			else
				rebuild();
		});
		int len = length();
		rowSlider(y, x, x2, "倒带长度", std::format("{}秒", len), (len - 10) / 590.f, 59, [this](float f, bool end)
		{
			pendingLength = 10 + int(std::round(f * 59)) * 10;
			if(end)
				applyConfig(app().rewindManager.maxStates);
			else
				rebuild();
		});
		int count = len / std::max(1, iv);
		if(count > 150)
			rowTip(y, x, x2, std::format("当前倒带数量为{}个。倒带数量过大，可能会造成闪退，请调整倒带间隔和长度减少倒带数量！", count), rgb(0xDE1A00));
		else
			rowTip(y, x, x2, std::format("当前倒带数量为{}个。倒带数量=倒带长度/倒带间隔。", count));
		contentHeight = y - scrollRect.y + m.px(20);
	}
};

// 「金手指」

// A cheat's description and codes in a dialog card, laid out like the
// reference app's 添加/编辑/查看金手指: title with a help mark, the name box, a
// tall code box, small actions under it and full-width buttons at the bottom
class CheatFormView : public CanvasView
{
public:
	struct Button
	{
		std::string label;
		// gets the form, returns true when the form should close
		std::function<bool(CheatFormView &, const Input::Event &)> action;
		bool primary{true};
	};

	std::string name, codes;

	CheatFormView(ViewAttachParams attach, std::string title, std::string name, std::string codes, std::string help,
		bool editable, std::vector<Button> small, std::vector<Button> main):
		CanvasView{attach}, name{std::move(name)}, codes{std::move(codes)}, title{std::move(title)}, help{std::move(help)},
		editable{editable}, small{std::move(small)}, main{std::move(main)} {}

	// the system's edit box, or the app's own one line box where there's none
	void askText(std::string_view title, std::string_view hint, std::string_view initial, bool multiline,
		std::function<void(std::string)> onText, const Input::Event &e)
	{
		askTextInput(*this, title, hint, initial, multiline, std::move(onText), e);
	}

protected:
	std::string title, help;
	bool editable;
	std::vector<Button> small, main;
	WRect boxRect{};

	void build() override
	{
		auto r = fullRect;
		fixedBg.rect(r, rgb(0, .55f));
		addTarget({.rect = r, .scroll = false, .onClick = [this](const Input::Event &e)
			{
				if(auto m = e.motionEvent(); m && boxRect.overlaps(m->pos()))
					return;
				dismiss();
			}, .focusOutline = false, .focusable = false});
		int w = std::min(r.xSize() - m.px(30), m.px(560));
		int h = std::min(r.ySize() - m.px(60), m.px(1100));
		boxRect = {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {r.xCenter() + w / 2, r.yCenter() + h / 2}};
		fixedBg.round(boxRect, Colors::dialog, m.px(15));
		int pad = m.px(24);
		int gap = m.px(18);
		int x = boxRect.x + pad, x2 = boxRect.x2 - pad;
		int y = boxRect.y + pad;
		// title and help mark
		int titleH = lineHeight(Font::bold);
		text(title, {{x, y}, {x2, y + titleH}}, Colors::text, LC2DO, Font::bold, false);
		if(help.size())
		{
			int q = titleH;
			WRect qRect{{x2 - q, y}, {x2, y + q}};
			fixedBg.round(qRect, Colors::tabFill, q / 2);
			text("?", qRect, Colors::accent, C2DO, Font::bold, false);
			addTarget({.rect = qRect, .scroll = false, .radius = q / 2, .onClick = [this](const Input::Event &e)
			{
				pushAndShowModal(std::make_unique<DialogView>(attachParams(), "格式说明", help,
					std::vector<DialogView::Button>{{"知道了", {}}}), e);
			}});
		}
		y += titleH + gap;
		divider(y, x, x2, false);
		y += m.px(2) + gap;
		// name
		int fieldH = lineHeight() + m.px(30);
		WRect nameRect{{x, y}, {x2, y + fieldH}};
		fixedBg.round(nameRect, Colors::button, m.px(8));
		bool hasName = name.size();
		text(hasName ? std::string_view{name} : std::string_view{"输入金手指描述，例如：无敌"},
			{{x + m.px(16), y}, {x2 - m.px(16), y + fieldH}}, hasName ? Colors::text : Colors::tip, LC2DO, Font::normal, false);
		if(editable)
		{
			addTarget({.rect = nameRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &e)
			{
				askText("金手指描述", "输入金手指描述，例如：无敌", name, false, [this](std::string t)
				{
					name = std::move(t);
					rebuild();
				}, e);
			}});
		}
		y += fieldH + gap;
		// buttons from the bottom up
		int btnH = lineHeight() + m.px(26);
		int bottom = boxRect.y2 - pad;
		int mainTop = bottom - int(main.size()) * (btnH + gap) + gap;
		int smallTop = small.size() ? mainTop - gap - btnH : mainTop;
		// codes
		WRect codeRect{{x, y}, {x2, std::max(y + fieldH * 2, smallTop - gap * 2)}};
		fixedBg.round(codeRect, Colors::button, m.px(8));
		bool hasCodes = codes.size();
		int lines = std::max(1, (codeRect.ySize() - m.px(24)) / std::max(1, lineHeight()));
		text(hasCodes ? std::string_view{codes} : std::string_view{"输入作弊码，多条换行"},
			{{x + m.px(16), y + m.px(14)}, {x2 - m.px(16), y + m.px(14) + 1}},
			hasCodes ? Colors::text : Colors::tip, LT2DO, Font::normal, false, lines);
		if(editable)
		{
			addTarget({.rect = codeRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &e)
			{
				askText("作弊码", help, codes, true, [this](std::string t)
				{
					codes = std::move(t);
					rebuild();
				}, e);
			}});
		}
		auto addButton = [&](WRect br, size_t i, bool isMain)
		{
			auto &b = isMain ? main[i] : small[i];
			if(b.primary)
				fixedBg.round(br, Colors::button, m.px(8));
			else
				fixedBg.roundStroke(br, Colors::button, m.px(8));
			text(b.label, br, Colors::text, C2DO, Font::normal, false);
			addTarget({.rect = br, .scroll = false, .radius = m.px(8), .onClick = [this, i, isMain](const Input::Event &e)
			{
				auto action = (isMain ? main : small)[i].action;
				if(!action || action(*this, e))
					dismiss();
			}});
		};
		int smallW = (x2 - x - gap * 2) / 3;
		for(size_t i = 0; i < small.size(); i++)
		{
			int bx = x + int(i) * (smallW + gap);
			addButton({{bx, smallTop}, {bx + smallW, smallTop + btnH}}, i, false);
		}
		int by = mainTop;
		for(size_t i = 0; i < main.size(); i++)
		{
			addButton({{x, by}, {x2, by + btnH}}, i, true);
			by += btnH + gap;
		}
		scrollRect = boxRect;
		if(keyNav && focus <= 0 && targets.size() > 1)
			focus = 1;
	}

	bool keyEvent(const Input::KeyEvent &key, const Input::Event &) override
	{
		if(key.pushed(Input::DefaultKey::CANCEL))
		{
			dismiss();
			return true;
		}
		return false;
	}
};

class CheatsPage : public RowsPage
{
public:
	using RowsPage::RowsPage;
	~CheatsPage() override = default;

	void onShow() override
	{
		RowsPage::onShow();
		reload();
	}

protected:
	struct Item
	{
		Cheat *cheat;
		std::string name;
		bool on;
	};

	std::vector<Item> cheats;
	// shows only the cheats whose name has this in it
	std::string filter;
	// the add/edit views report changes to a CheatsView, kept here unseen
	std::unique_ptr<CheatsView> model;
	bool hasLocalDb{};

	static constexpr std::string_view codeHint{"输入作弊码内容，格式：XXXXXXXX(GG) 或 XXXXXX(GG) 或 XXXX-XX-XX(RAM) 或 XXXX-XX(RAM)\n多条换行，例如：\n645D-7F\n645E-96"};
	static constexpr std::string_view batchHint{"输入作弊码内容，格式：\n普通金手指：\n#金手指描述\nXXXXXXXX(GG) 或 XXXXXX(GG) 或 XXXX-XX-XX(RAM) 或 XXXX-XX(RAM)\n分组金手指：D(单选) 或 F(多选) 开始，E 结束\nD#组描述\n#子描述\nXXXX-XX\n#子描述\nXXXX-XX\nE\n\n例如：\n#无敌\n645D-7F\nD#选关\n#第一关\n645D-01\n#第二关\n645D-02\nE"};

	bool addFromText(std::string_view text, bool batch)
	{
		int count = system().batchAddCheats(app(), std::string{text}.c_str());
		if(count <= 0)
		{
			app().postMessage(true, batch ? "批量添加金手指出错，未检测到合法的金手指！" : "添加金手指出错，请检查格式！");
			return false;
		}
		app().postMessage(std::format("已添加 {} 个金手指", count));
		reload();
		return true;
	}

	void showAddForm(const Input::Event &e)
	{
		pushAndShowModal(std::make_unique<CheatFormView>(attachParams(), "添加金手指", "", "", std::string{codeHint}, true,
			std::vector<CheatFormView::Button>
			{
				{"批量添加", [this](CheatFormView &f, const Input::Event &e)
				{
					f.askText("批量添加金手指", batchHint, "", true, [this, &f](std::string t)
					{
						if(addFromText(t, true))
							f.dismiss();
					}, e);
					return false;
				}},
			},
			std::vector<CheatFormView::Button>
			{
				{"添加", [this](CheatFormView &f, const Input::Event &)
				{
					auto desc = f.name;
					std::ranges::replace(desc, '\n', ' ');
					if(desc.empty() || codeLines(f.codes).empty())
					{
						app().postMessage(true, "金手指内容和描述不能为空！");
						return false;
					}
					return addFromText(std::format("#{}\n{}", desc, f.codes), false);
				}},
				{"取消", {}, false},
			}), e);
	}

	static std::vector<std::string> codeLines(std::string_view text)
	{
		std::vector<std::string> out;
		for(auto part : std::views::split(text, '\n'))
		{
			std::string_view l{part};
			while(l.size() && std::isspace(static_cast<unsigned char>(l.front()))) l.remove_prefix(1);
			while(l.size() && std::isspace(static_cast<unsigned char>(l.back()))) l.remove_suffix(1);
			if(l.size())
				out.emplace_back(l);
		}
		return out;
	}

	// the codes as the user would type them: upper case, "7e16c5=00" as "7E16C500"
	static std::string displayCode(std::string_view code)
	{
		std::string out{code};
		for(auto &c : out)
			c = std::toupper(static_cast<unsigned char>(c));
		if(out.size() == 9 && out[6] == '=' && std::ranges::all_of(out.substr(0, 6) + out.substr(7), [](char c){ return std::isxdigit(static_cast<unsigned char>(c)); }))
			out.erase(6, 1);
		return out;
	}

	void startEdit(size_t i, const Input::Event &e)
	{
		if(i >= cheats.size())
			return;
		std::string codes;
		system().forEachCheatCode(*cheats[i].cheat, [&codes](CheatCode &, std::string_view code)
		{
			if(codes.size())
				codes += '\n';
			codes += displayCode(code);
			return true;
		});
		int idx = int(i);
		pushAndShowModal(std::make_unique<CheatFormView>(attachParams(), "编辑金手指", cheats[i].name, codes, std::string{codeHint}, true,
			std::vector<CheatFormView::Button>
			{
				{"添加子项", [](CheatFormView &f, const Input::Event &e)
				{
					f.askText("添加子项", "输入一条作弊码", "", false, [&f](std::string t)
					{
						if(codeLines(t).empty())
							return;
						if(f.codes.size() && f.codes.back() != '\n')
							f.codes += '\n';
						f.codes += t;
						f.rebuild();
					}, e);
					return false;
				}},
				{"删除", [this, idx](CheatFormView &f, const Input::Event &e)
				{
					pushAndShowModal(DialogView::confirm(attachParams(), "是否删除此金手指？", [this, idx, &f](const Input::Event &)
					{
						if(auto *c = cheatAt(idx))
							system().removeCheat(*c);
						reload();
						f.dismiss();
					}), e);
					return false;
				}},
			},
			std::vector<CheatFormView::Button>
			{
				{"修改", [this, idx, orig = codes](CheatFormView &f, const Input::Event &)
				{
					return applyEdit(idx, f.name, f.codes, orig);
				}},
				{"取消", {}, false},
			}), e);
	}

	Cheat *cheatAt(int idx)
	{
		// the delegate holds two pointers, so the search state goes in one struct
		struct { Cheat *found{}; int i{}, idx{}; } s{.idx = idx};
		system().forEachCheat([&s](Cheat &c, std::string_view)
		{
			if(s.i++ == s.idx)
			{
				s.found = &c;
				return false;
			}
			return true;
		});
		return s.found;
	}

	bool applyEdit(int editing, std::string name, std::string_view codes, std::string_view origCodes)
	{
		auto &sys = system();
		std::ranges::replace(name, '\n', ' ');
		auto lines = codeLines(codes);
		if(name.empty() || lines.empty())
		{
			app().postMessage(true, "金手指内容和描述不能为空！");
			return false;
		}
		auto *old = cheatAt(editing);
		if(!old)
			return true;
		bool on = sys.isCheatEnabled(*old);
		if(lines == codeLines(origCodes))
		{
			sys.setCheatName(*old, name.c_str());
		}
		else
		{
			// the new codes go into a new cheat first, so a mistyped code leaves the old one as it was
			auto *c = sys.newCheat(app(), name.c_str(), {lines[0].c_str(), 0});
			if(!c)
				return false;
			for(auto &l : lines | std::views::drop(1))
			{
				if(!sys.addCheatCode(app(), c, {l.c_str(), 0}))
				{
					sys.removeCheat(*c);
					return false;
				}
			}
			sys.setCheatEnabled(*c, on);
			// adding can move the list, so the old one is found again by its place
			if(auto *prev = cheatAt(editing))
				sys.removeCheat(*prev);
		}
		app().postMessage("已修改金手指");
		reload();
		return true;
	}

	void reload()
	{
		cheats.clear();
		if(AppMeta::hasCheats && system().hasContent())
		{
			system().forEachCheat([this](Cheat &c, std::string_view name)
			{
				cheats.push_back({&c, std::string{name}, system().isCheatEnabled(c)});
				return true;
			});
			hasLocalDb = CheatDatabase::exists(appContext());
		}
		rebuild();
	}

	CheatsView &cheatsModel()
	{
		if(!model)
			model = std::make_unique<CheatsView>(attachParams());
		return *model;
	}

	void build() override
	{
		auto r = fullRect;
		int x = r.x + m.px(30), x2 = r.x2 - m.px(30);
		if(!AppMeta::hasCheats)
		{
			scrollRect = r;
			emptyState(r, Icon::wand, "该模拟器暂不支持金手指");
			return;
		}
		// footer buttons
		int btnH = lineHeight() + m.px(24);
		WRect footer{{x, r.y2 - m.px(24) - btnH}, {x2, r.y2 - m.px(24)}};
		std::vector<std::pair<std::string_view, Action>> actions;
		actions.push_back({"添加金手指", [this](const Input::Event &e)
		{
			if(!system().hasContent())
				return;
			// systems without a list parser keep their own editor
			if(!system().canBatchAddCheats())
			{
				pushAndShow(AppMeta::makeEditCheatsView(attachParams(), cheatsModel()), e);
				return;
			}
			showAddForm(e);
		}});
		if(hasLocalDb)
		{
			actions.push_back({"金手指库", [this](const Input::Event &e)
			{
				if(!system().hasContent())
					return;
				pushAndShow(makeView<LocalCheatsView>([this]{ reload(); }), e);
			}});
		}
		if(cheats.size())
		{
			actions.push_back({"批量删除", [this](const Input::Event &e)
			{
				pushAndShow(makeView<BulkDeleteCheatsView>([this]{ reload(); }), e);
			}});
		}
		int gap = m.px(15);
		int bw = (footer.xSize() - gap * (int(actions.size()) - 1)) / int(actions.size());
		for(auto &&[i, a] : enumerate(actions))
		{
			int bx = footer.x + int(i) * (bw + gap);
			button({{bx, footer.y}, {bx + bw, footer.y2}}, a.first, std::move(a.second), false);
		}
		scrollRect = {{r.x + m.px(8), r.y + m.px(8)}, {r.x2 - m.px(8), footer.y - m.px(16)}};
		if(cheats.empty())
		{
			emptyState(scrollRect, Icon::wand, system().hasContent() ? "暂无金手指" : "没有正在运行的游戏");
			contentHeight = scrollRect.ySize();
			return;
		}
		int y = scrollRect.y + m.px(6);
		if(cheats.size() >= 6 || filter.size())
		{
			rowValue(y, x, x2, "搜索金手指", "按名称查找，忽略大小写和符号", filter.empty() ? std::string_view{"点此输入"} : std::string_view{filter},
				[this](const Input::Event &e)
			{
				askTextInput(*this, "搜索金手指", "输入名称中的字，如：无敌；留空显示全部", filter, false, [this](std::string t)
				{
					filter = CheatDatabase::normalize(t).empty() ? std::string{} : std::move(t);
					rebuild();
				}, e);
			});
			divider(y - 1, x, x2);
		}
		if(auto onCount = std::ranges::count_if(cheats, [](auto &c){ return c.on; }); onCount)
		{
			rowValue(y, x, x2, std::format("已开启 {} 个", onCount), "游戏异常时可一键全部关闭", "全部关闭", [this](const Input::Event &)
			{
				for(auto &c : cheats)
				{
					if(c.on)
					{
						c.on = false;
						system().setCheatEnabled(*c.cheat, false);
					}
				}
				app().postMessage("已关闭全部金手指");
				rebuild();
			});
			divider(y - 1, x, x2);
		}
		auto key = CheatDatabase::normalize(filter);
		size_t shown = 0;
		for(auto &&[i, c] : enumerate(cheats))
		{
			if(key.size() && CheatDatabase::normalize(c.name).find(key) == std::string::npos)
				continue;
			shown++;
			rowSwitch(y, x, x2, c.name, "", c.on, [this, i]
			{
				auto &c = cheats[i];
				c.on = !c.on;
				system().setCheatEnabled(*c.cheat, c.on);
				app().postMessage(std::format("{}{}", c.name, c.on ? "已开启" : "已关闭"));
				rebuild();
			}, "开启", "关闭", [this, i](const Input::Event &e) { startEdit(i, e); });
			divider(y - 1, x, x2);
		}
		if(key.size() && !shown)
			rowTip(y, x, x2, std::format("没有名称包含「{}」的金手指", filter));
		contentHeight = y - scrollRect.y + m.px(10);
	}
};

// On-screen controls configs ("配置"): named snapshots of where each element
// of the virtual controller sits, per screen orientation

namespace VCtrlConfigs
{

static int orientation(const Window &win) { return win.isPortrait() ? 1 : 0; }

static std::vector<VControllerElement*> elements(VController &vc)
{
	std::vector<VControllerElement*> list;
	for(auto &e : vc.deviceElements())
		list.push_back(&e);
	for(auto &e : vc.guiElements())
		list.push_back(&e);
	return list;
}

static std::vector<VCtrlElemPos> capture(VController &vc, int o)
{
	std::vector<VCtrlElemPos> snap;
	for(auto *e : elements(vc))
	{
		auto &lp = e->layoutPos[o];
		auto &ex = e->extras;
		snap.push_back({lp.origin.pack(), lp.pos.x, lp.pos.y, uint8_t(e->state), ex.sizePct, ex.rangePct, ex.alphaPct, ex.haptic});
	}
	return snap;
}

static void apply(EmuApp &app, VController &vc, const std::vector<VCtrlElemPos> &snap, int o)
{
	if(snap.empty())
		return;
	// buttons may have been added since: the device elements match from the
	// start, the menu groups (never added) from the end
	auto setElem = [&](VControllerElement &e, const VCtrlElemPos &p)
	{
		auto &lp = e.layoutPos[o];
		lp.origin = _2DOrigin::unpack(p.origin);
		lp.pos = {p.x, p.y};
		e.state = VControllerState(std::min<int>(p.state, 2));
		e.extras.sizePct = p.sizePct;
		e.extras.rangePct = p.rangePct;
		e.extras.alphaPct = p.alphaPct;
		e.extras.haptic = p.haptic;
	};
	auto devs = vc.deviceElements().size();
	auto uis = vc.guiElements().size();
	auto snapDevs = snap.size() >= uis ? snap.size() - uis : snap.size();
	for(size_t i = 0; i < devs && i < snapDevs; i++)
		setElem(vc.deviceElements()[i], snap[i]);
	if(snap.size() >= uis)
	{
		for(size_t i = 0; i < uis; i++)
			setElem(vc.guiElements()[i], snap[snapDevs + i]);
	}
	for(auto &e : vc.deviceElements())
		vc.update(e);
	for(auto &e : vc.guiElements())
		vc.update(e);
	vc.applySavedButtonAlpha();
	vc.place();
	app.viewController().placeEmuViews();
}

// the live layout goes into the config in use
static void saveActive(EmuApp &app, int o)
{
	auto &s = app.gameMenu;
	int idx = s.activeVCtrlConfigIdx(o);
	s.vctrlConfigs[idx].elems = capture(app.defaultVController(), o);
}

static void use(EmuApp &app, int idx)
{
	auto &s = app.gameMenu;
	if(idx < 0 || idx >= int(s.vctrlConfigs.size()))
		return;
	int o = s.vctrlConfigs[idx].orientation;
	if(s.activeVCtrlConfigIdx(o) == idx)
		return;
	saveActive(app, o);
	s.activeVCtrlConfig[o] = idx;
	apply(app, app.defaultVController(), s.vctrlConfigs[idx].elems, o);
}

}

// A panel the controls editor draws over itself (its popovers and dialogs).
// It's owned by the editor rather than pushed on the view stack, like the
// game menu's pages, so closing one never takes a view off the stack.

class EditorPanel : public RowsPage
{
public:
	using Build = std::function<void(EditorPanel &)>;

	EditorPanel(ViewAttachParams attach, Build build, std::function<void()> onClose):
		RowsPage{attach}, buildFn{std::move(build)}, onClose{std::move(onClose)} {}

	void close()
	{
		if(onClose)
			onClose();
	}

	friend class VControlsEditorView;

protected:
	Build buildFn;
	std::function<void()> onClose;
	WRect box{};

	void build() override
	{
		// a tap outside the panel closes it
		addTarget({.rect = fullRect, .scroll = false, .onClick = [this](const Input::Event &e)
		{
			if(auto m = e.motionEvent(); m && box.overlaps(m->pos()))
				return;
			close();
		}, .focusOutline = false, .focusable = false});
		if(buildFn)
			buildFn(*this);
	}

	bool keyEvent(const Input::KeyEvent &key, const Input::Event &) override
	{
		if(key.pushed(Input::DefaultKey::CANCEL))
		{
			close();
			return true;
		}
		return false;
	}
};

// The on-screen controls editor, laid out like the reference's: drag the
// buttons, tap one to select it, and a toolbar (返回 复位 摇杆 自定义按键
// 连招键 连发键 可见性 振动 大小 触控范围 透明度 对齐辅助 按键皮肤 背景色)
// that folds away under its handle. Without a selection 大小, 触控范围 and
// 透明度 change every button.

class VControlsEditorView : public CanvasView
{
public:
	VControlsEditorView(ViewAttachParams attach, VController &vc):
		CanvasView{attach},
		vc{vc},
		gridPainter{attach.rendererTask}
	{
		app().applyOSNavStyle(appContext(), true);
		orientationIdx = VCtrlConfigs::orientation(window());
		original = VCtrlConfigs::capture(vc, orientationIdx);
		originalAlpha = vc.buttonAlpha();
		for(auto &e : vc.deviceElements())
		{
			for(auto &b : e.buttons())
				originalKeys.push_back(b.key);
		}
	}

	~VControlsEditorView() override
	{
		app().applyOSNavStyle(appContext(), false);
		showBounds(false);
		vc.applySavedButtonAlpha();
	}

	void place() override
	{
		CanvasView::place();
		if(panel)
		{
			panel->setViewRect(fullRect, displayRect());
			panel->place();
		}
	}

	void prepareDraw() override
	{
		CanvasView::prepareDraw();
		if(panel)
			panel->prepareDraw();
	}

	void onShow() override
	{
		CanvasView::onShow();
		vc.applySavedButtonAlpha();
	}

	void onHide() override
	{
		CanvasView::onHide();
		elemDrag.reset();
	}

	void draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams p = {}) const override
	{
		gridPainter.draw(cmds, atlas(app()));
		vc.draw(cmds, true);
		CanvasView::draw(cmds, p);
		if(panel)
			panel->draw(cmds);
	}

	bool inputEvent(const Input::Event &e, ViewInputEventParams p = {}) override
	{
		// a panel closed by the last event is deleted now, outside its own handler
		retiredPanel.reset();
		if(panel)
		{
			panel->inputEvent(e);
			return true;
		}
		if(auto key = e.keyEvent())
		{
			if(key->pushed(Input::DefaultKey::CANCEL))
			{
				askExit(e);
				return true;
			}
			return CanvasView::inputEvent(e, p);
		}
		auto &m = *e.motionEvent();
		if(!m.isPointer())
			return false;
		// the toolbar, its handle and the selection bar come first
		if(!elemDrag && (dragging >= 0 || pressed >= 0 || (m.pushed() && targetAt(m.pos()) >= 0)))
			return CanvasView::inputEvent(e, p);
		if(m.pushed())
		{
			if(auto [elem, btn] = elementAt(m.pos()); elem)
			{
				elemDrag = Drag{elem, btn, elem->bounds().pos(C2DO), m.pos()};
				return true;
			}
			// a tap on nothing clears the selection
			if(selected)
			{
				selected = nullptr;
				rebuild();
			}
			return true;
		}
		if(!elemDrag)
			return true;
		auto &d = *elemDrag;
		auto diff = m.pos() - d.downPos;
		if(!d.moved && (std::abs(diff.x) > m_.px(6) || std::abs(diff.y) > m_.px(6)))
			d.moved = true;
		if(d.moved)
			moveElement(*d.elem, d.startPos + diff);
		if(m.isOff())
		{
			if(!d.moved)
			{
				selected = d.elem;
				selectedBtn = d.btn;
				rebuild();
			}
			elemDrag.reset();
		}
		return true;
	}

protected:
	struct Drag
	{
		VControllerElement *elem;
		int btn;
		WPt startPos;
		WPt downPos;
		bool moved{};
	};

	enum Tool
	{
		back, revert, rocker, comb, oneKey, burst, show, haptic, size, range, alpha, grid, skin, bgColor, toolCount
	};

	static constexpr std::array<std::string_view, toolCount> tools
	{
		"返回", "复位", "摇杆", "自定义按键", "连招键", "连发键", "可见性", "振动", "大小", "触控范围", "透明度", "对齐辅助", "按键皮肤", "背景色",
	};

	VController &vc;
	Painter gridPainter;
	std::vector<VCtrlElemPos> original;
	std::vector<KeyInfo> originalKeys;
	uint8_t originalAlpha{};
	std::optional<Drag> elemDrag;
	VControllerElement *selected{};
	int selectedBtn{-1}; // button of a group, -1 = the whole element
	std::unique_ptr<EditorPanel> panel, retiredPanel;
	std::array<WRect, toolCount> toolRects{};
	int orientationIdx{};
	int toolScroll{};
	int toolFocus{};
	bool toolbarShown{true};
	bool boundsShown{};
	bool changed{};
	int toolDownX{}, toolDownScroll{};
	bool toolDragMoved{}, toolDragActive{};
	int addedCount{}; // buttons added this session, at the end of the device elements
	// the panels' working state
	int slotTab{};
	std::vector<bool> combPicks;
	Macro macroDraft;
	MacroOp::Action macroAction{MacroOp::press};
	Metrics m_{screenMetrics(window())};

	EmuApp::GameMenuEditorPrefs &prefs() { return app().gameMenuEditor; }

	std::pair<VControllerElement*, int> elementAt(WPt pos)
	{
		for(auto *e : VCtrlConfigs::elements(vc))
		{
			if(e->state == VControllerState::OFF || !e->realBounds().contains(pos))
				continue;
			int btn = -1;
			if(e->buttonGroup())
			{
				for(auto &&[i, b] : enumerate(e->buttons()))
				{
					if(b.realBounds().contains(pos))
					{
						btn = i;
						break;
					}
				}
			}
			return {e, btn};
		}
		return {};
	}

	VControllerButton *selectedButton()
	{
		if(!selected || !selected->buttonGroup())
			return {};
		auto btns = selected->buttons();
		if(btns.empty())
			return {};
		return &btns[std::clamp(selectedBtn, 0, int(btns.size()) - 1)];
	}

	void moveElement(VControllerElement &elem, WPt newPos)
	{
		auto bounds = window().bounds();
		if(prefs().snapToGrid)
		{
			int cell = std::max(4, bounds.xSize() / std::max(4, prefs().gridCount));
			newPos.x = (newPos.x + cell / 2) / cell * cell;
			newPos.y = (newPos.y + cell / 2) / cell * cell;
		}
		elem.setPos(newPos, bounds);
		auto layoutPos = VControllerLayoutPosition::fromPixelPos(elem.bounds().pos(C2DO), elem.bounds().size(), bounds);
		auto &lp = elem.layoutPos[orientationIdx];
		lp.origin = layoutPos.origin;
		lp.pos = layoutPos.pos;
		changed = true;
		app().viewController().placeEmuViews();
		rebuild();
	}

	void showBounds(bool on)
	{
		boundsShown = on;
		for(auto *e : VCtrlConfigs::elements(vc))
			e->setShowBounds(renderer(), on);
	}

	void relayout()
	{
		for(auto &e : vc.deviceElements())
			vc.update(e);
		vc.place();
		vc.applySavedButtonAlpha();
		app().viewController().placeEmuViews();
		changed = true;
		rebuild();
	}

	void buildGrid()
	{
		gridPainter.clear();
		auto r = fullRect;
		switch(prefs().background)
		{
			case 1: gridPainter.rect(r, rgb(0x000000)); break;
			case 2: gridPainter.rect(r, rgb(0x2A2E35)); break;
			case 3: gridPainter.rect(r, rgb(0xE8E8E8)); break;
			default: gridPainter.rect(r, rgb(0, .25f)); break;
		}
		auto lineColor = prefs().background == 3 ? rgb(0, .18f) : rgb(0xFFFFFF, .18f);
		int cell = std::max(4, r.xSize() / std::max(4, prefs().gridCount));
		if(prefs().snapToGrid)
		{
			for(int x = r.x + cell; x < r.x2; x += cell)
				gridPainter.rect({{x, r.y}, {x + 1, r.y2}}, lineColor);
			for(int y = r.y + cell; y < r.y2; y += cell)
				gridPainter.rect({{r.x, y}, {r.x2, y + 1}}, lineColor);
		}
		else
		{
			gridPainter.rect({{r.xCenter(), r.y}, {r.xCenter() + 1, r.y2}}, lineColor);
			gridPainter.rect({{r.x, r.yCenter()}, {r.x2, r.yCenter() + 1}}, lineColor);
		}
		gridPainter.upload(rendererTask());
	}

	bool toolIsOn(int i)
	{
		switch(i)
		{
			case burst: { auto b = selectedButton(); return b && b->key.flags.turbo; }
			case show: return selected && selected->state == VControllerState::SHOWN;
			case haptic: return selected && selected->extras.haptic;
			case range: return boundsShown;
			case grid: return prefs().snapToGrid;
			default: return false;
		}
	}

	void build() override
	{
		buildGrid();
		auto r = fullRect;
		m_ = screenMetrics(window());
		auto &mm = m_;
		int barH = mm.px(36);
		int top = r.y + mm.px(26);
		int handleW = mm.px(70), handleH = mm.px(14);
		if(toolbarShown)
		{
			int gap = mm.px(8);
			int total = 0;
			std::array<int, toolCount> widths;
			for(auto &&[i, t] : enumerate(tools))
			{
				widths[i] = textWidth(t, Font::small) + mm.px(28);
				total += widths[i] + gap;
			}
			int maxScroll = std::max(0, total + mm.px(24) - r.xSize());
			toolScroll = std::clamp(toolScroll, 0, maxScroll);
			int x = r.x + mm.px(12) - toolScroll;
			bool focused = keyNav && focus == int(targets.size());
			for(auto &&[i, t] : enumerate(tools))
			{
				auto &tr = toolRects[i];
				tr = {{x, top}, {x + widths[i], top + barH}};
				x += widths[i] + gap;
				bool on = toolIsOn(i);
				fixedBg.round(tr, on ? Colors::tabFill : Colors::button, mm.px(8));
				if(focused && int(i) == toolFocus)
					fixedBg.roundStroke(tr, Colors::text, mm.px(8));
				text(t, tr, on ? Colors::white : Colors::text, C2DO, Font::small, false);
			}
			WRect strip{{r.x, top}, {r.x2, top + barH}};
			addTarget({.rect = strip, .scroll = false, .radius = mm.px(8),
				.onClick = [this](const Input::Event &e) { runTool(toolFocus, e); },
				.onDrag = [this](WPt p, bool end, const Input::Event &e)
				{
					if(!toolDragActive)
					{
						toolDragActive = true;
						toolDragMoved = false;
						toolDownX = p.x;
						toolDownScroll = toolScroll;
					}
					int dx = p.x - toolDownX;
					if(std::abs(dx) > m_.px(8))
						toolDragMoved = true;
					if(toolDragMoved)
					{
						toolScroll = std::max(0, toolDownScroll - dx);
						rebuild();
					}
					if(end)
					{
						toolDragActive = false;
						if(toolDragMoved || (e.motionEvent() && e.motionEvent()->canceled()))
							return;
						for(auto &&[i, tr] : enumerate(toolRects))
						{
							if(tr.overlaps({p.x, tr.yCenter()}))
							{
								runTool(i, e);
								return;
							}
						}
					}
				},
				.onAdjust = [this](int dir)
				{
					toolFocus = std::clamp(toolFocus + dir, 0, int(toolCount) - 1);
					rebuild();
				},
				.focusOutline = false});
			top += barH;
		}
		// the fold handle under the bar
		WRect handle{{r.xCenter() - handleW / 2, top}, {r.xCenter() + handleW / 2, top + handleH + mm.px(6)}};
		fixedBg.shape({{handle.x, handle.y}, {handle.x2, handle.y2 + mm.px(10)}}, Shape::roundFill, rgb(0x030811, .8f), mm.px(8));
		int ic = mm.px(14);
		fixedBg.icon({{handle.xCenter() - ic / 2, handle.yCenter() - ic / 2}, {handle.xCenter() + ic / 2, handle.yCenter() + ic / 2}},
			toolbarShown ? Icon::chevronUp : Icon::chevronDown, Colors::text);
		addTarget({.rect = {{handle.x - mm.px(10), handle.y}, {handle.x2 + mm.px(10), handle.y2 + mm.px(8)}}, .scroll = false,
			.radius = mm.px(8), .onClick = [this](const Input::Event &)
			{
				toolbarShown = !toolbarShown;
				rebuild();
			}});
		if(selected)
			buildSelection(handle.y2 + mm.px(16));
		scrollRect = {{r.x, r.y2 - 1}, {r.x2, r.y2}};
		contentHeight = 1;
	}

	// the selected element's outline and a bar with its name and position
	void buildSelection(int by)
	{
		auto &mm = m_;
		auto r = fullRect;
		auto *btn = selectedButton();
		auto b = btn ? btn->realBounds() : selected->realBounds();
		fixedFg.roundStroke({{b.x - mm.px(4), b.y - mm.px(4)}, {b.x2 + mm.px(4), b.y2 + mm.px(4)}}, Colors::accent, mm.px(8));
		int bh = mm.px(34);
		std::string name = selected->extras.label.size() ? selected->extras.label :
			btn ? btn->name(app().inputManager) : selected->name(app().inputManager);
		auto c = selected->bounds().pos(C2DO);
		auto &ex = selected->extras;
		std::string info = std::format("{}  X:{} Y:{}  大小{}%{}{}", name, c.x, c.y, ex.sizePct,
			btn && btn->key.flags.turbo ? "  连发" : "", selected->state == VControllerState::HIDDEN ? "  已隐藏" : "");
		bool canDelete = ex.label.size();
		std::vector<std::pair<std::string_view, int>> actions;
		if(canDelete)
			actions.push_back({"删除", 0});
		actions.push_back({"取消选择", 1});
		int w = textWidth(info, Font::small) + mm.px(24);
		for(auto &a : actions)
			w += textWidth(a.first, Font::small) + mm.px(28) + mm.px(8);
		int x = std::max(r.x + mm.px(12), r.xCenter() - w / 2);
		WRect bar{{x - mm.px(8), by - mm.px(6)}, {x + w + mm.px(8), by + bh + mm.px(6)}};
		fixedBg.round(bar, rgb(0x030811, .85f), mm.px(10));
		int nw = textWidth(info, Font::small);
		text(info, {{x, by}, {x + nw, by + bh}}, Colors::accent, LC2DO, Font::small, false);
		x += nw + mm.px(24);
		for(auto &a : actions)
		{
			int bw = textWidth(a.first, Font::small) + mm.px(28);
			WRect br{{x, by}, {x + bw, by + bh}};
			fixedBg.round(br, Colors::button, mm.px(8));
			text(a.first, br, Colors::text, C2DO, Font::small, false);
			int act = a.second;
			addTarget({.rect = br, .scroll = false, .radius = mm.px(8), .onClick = [this, act](const Input::Event &e)
			{
				if(act == 0)
					confirmDelete(e);
				else
				{
					selected = nullptr;
					rebuild();
				}
			}});
			x += bw + mm.px(8);
		}
	}

	// panels

	void openPanel(EditorPanel::Build build, const Input::Event &e)
	{
		elemDrag.reset();
		if(panel)
			retiredPanel = std::move(panel);
		panel = std::make_unique<EditorPanel>(attachParams(), std::move(build), [this]{ closePanel(); });
		panel->setController(controller(), e);
		panel->setViewRect(fullRect, displayRect());
		panel->place();
		panel->onShow();
		postDraw();
	}

	void closePanel()
	{
		if(!panel)
			return;
		panel->onHide();
		retiredPanel = std::move(panel);
		rebuild();
	}

	void refreshPanel()
	{
		if(panel)
			panel->rebuild();
		rebuild();
	}

	// a box under a toolbar button (the reference's popovers)
	static WRect popoverBox(EditorPanel &p, WRect anchor, int w, int h)
	{
		auto r = p.fullRect;
		int x = std::clamp(anchor.xCenter() - w / 2, r.x + p.m.px(8), std::max(r.x + p.m.px(8), r.x2 - p.m.px(8) - w));
		int y = anchor.y2 + p.m.px(10);
		return {{x, y}, {x + w, y + h}};
	}

	// a box in the middle of the screen
	static WRect dialogBox(EditorPanel &p, int w, int h)
	{
		auto r = p.fullRect;
		w = std::min(w, r.xSize() - p.m.px(24));
		h = std::min(h, r.ySize() - p.m.px(24));
		return {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {r.xCenter() + w / 2, r.yCenter() + h / 2}};
	}

	static int panelHeader(EditorPanel &p, WRect box, std::string_view title)
	{
		auto &m = p.m;
		p.fixedBg.round(box, Colors::dialog, m.px(15));
		int x = box.x + m.px(20), x2 = box.x2 - m.px(20);
		int y = box.y + m.px(12);
		int headH = std::max(p.lineHeight(Font::bold), m.px(40));
		int closeSize = m.px(40);
		WRect closeRect{{x2 - closeSize + m.px(8), y}, {x2 + m.px(8), y + closeSize}};
		int ring = closeSize * 3 / 4;
		WRect ringRect{{closeRect.xCenter() - ring / 2, closeRect.yCenter() - ring / 2}, {closeRect.xCenter() + ring / 2, closeRect.yCenter() + ring / 2}};
		p.fixedBg.ring(ringRect, Colors::text);
		int inset = ring / 4;
		p.fixedBg.icon({{ringRect.x + inset, ringRect.y + inset}, {ringRect.x2 - inset, ringRect.y2 - inset}}, Icon::close, Colors::text);
		p.addTarget({.rect = closeRect, .scroll = false, .radius = m.px(8), .onClick = [&p](const Input::Event &) { p.close(); }});
		p.text(title, {{x, y}, {closeRect.x - m.px(8), y + headH}}, Colors::text, LC2DO, Font::bold, false);
		y += headH + m.px(6);
		p.divider(y, x, x2, false);
		return y + m.px(10);
	}

	// a row of equal buttons
	static void buttonRow(EditorPanel &p, WRect row, std::vector<std::pair<std::string, Action>> buttons, int selectedIdx = -1)
	{
		int gap = p.m.px(10);
		int n = buttons.size();
		int bw = (row.xSize() - gap * (n - 1)) / std::max(1, n);
		for(auto &&[i, b] : enumerate(buttons))
		{
			WRect br{{row.x + int(i) * (bw + gap), row.y}, {row.x + int(i) * (bw + gap) + bw, row.y2}};
			bool sel = int(i) == selectedIdx;
			p.fixedBg.round(br, sel ? Colors::tabFill : Colors::button, p.m.px(8));
			p.text(b.first, br, sel ? Colors::white : Colors::text, C2DO, Font::normal, false);
			p.addTarget({.rect = br, .scroll = false, .radius = p.m.px(8), .onClick = std::move(b.second)});
		}
	}

	void confirm(std::string title, std::string msg, std::vector<std::pair<std::string, std::function<void()>>> buttons, const Input::Event &e)
	{
		openPanel([this, title, msg, buttons](EditorPanel &p)
		{
			auto &m = p.m;
			int w = m.px(520);
			int btnH = p.lineHeight() + m.px(24);
			int h = m.px(150) + int(buttons.size()) * (btnH + m.px(12));
			p.box = dialogBox(p, w, h);
			int y = panelHeader(p, p.box, title);
			int x = p.box.x + m.px(20), x2 = p.box.x2 - m.px(20);
			p.text(msg, {{x, y}, {x2, y + p.lineHeight() + m.px(12)}}, Colors::text, LC2DO, Font::normal, false);
			y += p.lineHeight() + m.px(24);
			for(auto &&[i, b] : enumerate(buttons))
			{
				WRect br{{x, y}, {x2, y + btnH}};
				if(i == 0)
					p.fixedBg.round(br, Colors::button, m.px(8));
				else
					p.fixedBg.roundStroke(br, Colors::button, m.px(8));
				p.text(b.first, br, Colors::text, C2DO, Font::normal, false);
				auto action = b.second;
				p.addTarget({.rect = br, .scroll = false, .radius = m.px(8), .onClick = [this, action](const Input::Event &)
				{
					closePanel();
					if(action)
						action();
				}});
				y += btnH + m.px(12);
			}
		}, e);
	}

	// 大小 / 触控范围 / 透明度: ＋ and － under the tool's button
	void adjustPopover(Tool tool, const Input::Event &e)
	{
		openPanel([this, tool](EditorPanel &p)
		{
			auto &m = p.m;
			int w = m.px(260), h = m.px(130);
			p.box = popoverBox(p, toolRects[tool], w, h);
			p.fixedBg.round(p.box, Colors::dialog, m.px(12));
			int x = p.box.x + m.px(16), x2 = p.box.x2 - m.px(16);
			int y = p.box.y + m.px(12);
			std::string value = adjustValueText(tool);
			p.text(std::format("{}{}", tools[tool], selected ? "" : "（全部按键）"), {{x, y}, {x2, y + p.lineHeight(Font::small)}}, Colors::text, LC2DO, Font::small, false);
			p.text(value, {{x, y}, {x2, y + p.lineHeight(Font::small)}}, Colors::accent, RC2DO, Font::small, false);
			y += p.lineHeight(Font::small) + m.px(14);
			buttonRow(p, {{x, y}, {x2, y + m.px(45)}},
			{
				{"＋", [this, tool](const Input::Event &) { adjust(tool, 1); }},
				{"－", [this, tool](const Input::Event &) { adjust(tool, -1); }},
			});
		}, e);
	}

	std::string adjustValueText(Tool tool)
	{
		auto pct = [&](auto get)
		{
			if(selected)
				return std::format("{}%", get(*selected));
			return std::string{"—"};
		};
		switch(tool)
		{
			case size: return pct([](auto &e){ return int(e.extras.sizePct); });
			case range: return pct([](auto &e){ return int(e.extras.rangePct); });
			case alpha:
				if(selected && selected->extras.alphaPct)
					return std::format("{}%", int(selected->extras.alphaPct));
				return std::format("{}%", int(std::round(vc.buttonAlpha() * 100.f / 255.f)));
			default: return {};
		}
	}

	void adjust(Tool tool, int dir)
	{
		auto change = [&](VControllerElement &e)
		{
			auto &ex = e.extras;
			switch(tool)
			{
				case size: ex.sizePct = std::clamp(ex.sizePct + dir * 10, 10, 150); break;
				case range: ex.rangePct = std::clamp(ex.rangePct + dir * 10, 100, 200); ex.rangeSet = true; break;
				case alpha:
				{
					int cur = ex.alphaPct ? ex.alphaPct : int(std::round(vc.buttonAlpha() * 100.f / 255.f));
					ex.alphaPct = std::clamp(cur + dir * 20, 20, 100);
					break;
				}
				default: break;
			}
		};
		if(selected)
		{
			change(*selected);
		}
		else if(tool == alpha)
		{
			// every button: the controls' own alpha
			int cur = std::round(vc.buttonAlpha() * 100.f / 255.f);
			int pct = std::clamp(cur + dir * 20, 20, 100);
			vc.setButtonAlpha(uint8_t(std::round(pct * 2.55f)));
			for(auto *e : VCtrlConfigs::elements(vc))
				e->extras.alphaPct = 0;
		}
		else
		{
			for(auto &e : vc.deviceElements())
				change(e);
		}
		relayout();
		if(panel)
			panel->rebuild();
	}

	void rockerPopover(const Input::Event &e)
	{
		VControllerDPad *dpad{};
		for(auto &el : vc.deviceElements())
		{
			if((dpad = el.dPad()))
				break;
		}
		if(!dpad)
		{
			app().postMessage("当前布局没有方向键");
			return;
		}
		openPanel([this, dpad](EditorPanel &p)
		{
			auto &m = p.m;
			int w = m.px(480), h = m.px(470);
			p.box = popoverBox(p, toolRects[rocker], w, h);
			int y = panelHeader(p, p.box, "摇杆（方向键）");
			int x = p.box.x + m.px(20), x2 = p.box.x2 - m.px(20);
			p.scrollRect = {{p.box.x, y}, {p.box.x2, p.box.y2 - m.px(10)}};
			int cy = y;
			float dz = dpad->deadzone() / 100.f;
			p.rowSlider(cy, x, x2, "中心死区", std::format("{:g}mm", dz), (dz - 1.f) / 2.f, 20, [this, dpad, &p](float f, bool)
			{
				dpad->setDeadzone(renderer(), int(std::round((1.f + f * 2.f) * 100.f)), window());
				changed = true;
				p.rebuild();
			});
			float ds = dpad->diagonalSensitivity();
			p.rowSlider(cy, x, x2, "斜向灵敏度", std::format("{:.2f}", ds), (ds - .33f) / .67f, 20, [this, dpad, &p](float f, bool)
			{
				dpad->setDiagonalSensitivity(renderer(), .33f + f * .67f);
				changed = true;
				p.rebuild();
			});
			p.rowSwitch(cy, x, x2, "禁用方向键对角线", "开启后只有四方向，关闭为八方向", dpad->diagonalSensitivity() >= .99f, [this, dpad, &p]
			{
				bool fourWay = dpad->diagonalSensitivity() >= .99f;
				dpad->setDiagonalSensitivity(renderer(), fourWay ? defaultDPadDiagonalSensitivity : 1.f);
				changed = true;
				p.rebuild();
			});
			p.contentHeight = cy - y;
		}, e);
	}

	void gridPopover(const Input::Event &e)
	{
		openPanel([this](EditorPanel &p)
		{
			auto &m = p.m;
			int w = m.px(480), h = m.px(330);
			p.box = popoverBox(p, toolRects[grid], w, h);
			int y = panelHeader(p, p.box, "对齐辅助");
			int x = p.box.x + m.px(20), x2 = p.box.x2 - m.px(20);
			p.scrollRect = {{p.box.x, y}, {p.box.x2, p.box.y2 - m.px(10)}};
			int cy = y;
			p.rowSwitch(cy, x, x2, "网格对齐", "拖动按键时吸附到网格", prefs().snapToGrid, [this]
			{
				prefs().snapToGrid = !prefs().snapToGrid;
				refreshPanel();
			});
			p.rowSlider(cy, x, x2, "网格数量", std::format("{}", prefs().gridCount), (prefs().gridCount - 8) / 32.f, 32,
				[this](float f, bool)
				{
					prefs().gridCount = 8 + int(std::round(f * 32));
					refreshPanel();
				});
			p.contentHeight = cy - y;
		}, e);
	}

	void listPopover(Tool tool, std::vector<std::string> items, int current, std::function<void(int)> onPick, const Input::Event &e)
	{
		openPanel([this, tool, items, current, onPick](EditorPanel &p)
		{
			auto &m = p.m;
			int rowH = p.lineHeight() + m.px(24);
			int w = m.px(320), h = int(items.size()) * rowH + m.px(16);
			p.box = popoverBox(p, toolRects[tool], w, h);
			p.fixedBg.round(p.box, Colors::dialog, m.px(12));
			int y = p.box.y + m.px(8);
			int x = p.box.x + m.px(16), x2 = p.box.x2 - m.px(16);
			for(auto &&[i, item] : enumerate(items))
			{
				WRect row{{p.box.x + m.px(6), y}, {p.box.x2 - m.px(6), y + rowH}};
				bool sel = int(i) == current;
				p.text(item, {{x, y}, {x2 - m.px(30), y + rowH}}, sel ? Colors::accent : Colors::text, LC2DO, Font::normal, false);
				if(sel)
				{
					int ic = m.px(22);
					p.fixedBg.icon({{x2 - ic, row.yCenter() - ic / 2}, {x2, row.yCenter() + ic / 2}}, Icon::check, Colors::accent);
				}
				p.addTarget({.rect = row, .scroll = false, .radius = m.px(8), .onClick = [this, i, onPick](const Input::Event &)
				{
					closePanel();
					if(onPick)
						onPick(i);
				}});
				y += rowH;
			}
		}, e);
	}

	// keys a new button can press: the system's single buttons
	std::vector<KeyInfo> buttonKeys() const
	{
		std::vector<KeyInfo> keys;
		for(const auto &c : AppMeta::inputDeviceDesc(0).components)
		{
			if(c.type != InputComponent::button && c.type != InputComponent::trigger)
				continue;
			for(auto k : c.keyCodes)
			{
				if(k.flags.turbo || k.isAppKey() || k.codes[1])
					continue;
				if(std::ranges::find(keys, k) == keys.end())
					keys.push_back(k);
			}
		}
		return keys;
	}

	// the d-pad's keys, for 连招键
	std::vector<KeyInfo> directionKeys() const
	{
		std::vector<KeyInfo> keys;
		for(const auto &c : AppMeta::inputDeviceDesc(0).components)
		{
			if(c.type != InputComponent::dPad)
				continue;
			for(auto k : c.keyCodes)
				keys.push_back(k);
			break;
		}
		return keys;
	}

	VControllerElement *labeledElement(std::string_view label)
	{
		for(auto &e : vc.deviceElements())
		{
			if(e.extras.label == label)
				return &e;
		}
		return {};
	}

	VControllerElement &addButton(KeyInfo key, std::string label)
	{
		elemDrag.reset();
		addedCount++;
		std::array keys{key};
		auto &elem = vc.add(InputComponentDesc{"", keys, InputComponent::button, RB2DO});
		elem.extras.label = std::move(label);
		// in the middle of the screen, where it's easy to find and drag
		auto bounds = window().bounds();
		elem.setPos(bounds.center(), bounds);
		auto layoutPos = VControllerLayoutPosition::fromPixelPos(elem.bounds().pos(C2DO), elem.bounds().size(), bounds);
		elem.layoutPos[0] = elem.layoutPos[1] = layoutPos;
		vc.update(elem);
		vc.place();
		vc.applySavedButtonAlpha();
		app().viewController().placeEmuViews();
		selected = &elem;
		selectedBtn = 0;
		changed = true;
		return elem;
	}

	void removeElement(VControllerElement &elem)
	{
		elemDrag.reset();
		if(selected == &elem)
			selected = nullptr;
		// one added this session: it no longer needs taking out on 不保存
		auto devs = vc.deviceElements();
		int idx = &elem - devs.data();
		if(idx >= int(devs.size()) - addedCount)
			addedCount--;
		vc.remove(elem);
		selected = nullptr;
		vc.place();
		app().viewController().placeEmuViews();
		changed = true;
	}

	void confirmDelete(const Input::Event &e)
	{
		if(!selected)
			return;
		confirm("删除按键", std::format("删除「{}」？", selected->extras.label), {
			{"删除", [this]{ if(selected) removeElement(*selected); rebuild(); }},
			{"取消", {}},
		}, e);
	}

	// 自定义按键: F1 - F4, each pressing up to three keys at once
	void combDialog(const Input::Event &e)
	{
		slotTab = 0;
		loadCombPicks();
		openPanel([this](EditorPanel &p) { buildComb(p); }, e);
	}

	void loadCombPicks()
	{
		auto keys = buttonKeys();
		combPicks.assign(keys.size(), false);
		if(auto *elem = labeledElement(std::format("F{}", slotTab + 1)); elem && elem->buttons().size())
		{
			auto k = elem->buttons()[0].key;
			for(auto &&[i, key] : enumerate(keys))
				combPicks[i] = std::ranges::contains(k.codes, key.codes[0]);
		}
	}

	void buildComb(EditorPanel &p)
	{
		auto &m = p.m;
		auto keys = buttonKeys();
		int rowH = p.lineHeight() + m.px(24);
		int btnH = m.px(48);
		p.box = dialogBox(p, m.px(560), m.px(200) + int(keys.size()) * rowH + btnH * 2 + p.lineHeight(Font::small) * 2);
		int y = panelHeader(p, p.box, "自定义按键");
		int x = p.box.x + m.px(20), x2 = p.box.x2 - m.px(20);
		std::vector<std::pair<std::string, Action>> tabs;
		for(int i = 0; i < 4; i++)
		{
			tabs.push_back({std::format("F{}{}", i + 1, labeledElement(std::format("F{}", i + 1)) ? "•" : ""), [this, i, &p](const Input::Event &)
			{
				slotTab = i;
				loadCombPicks();
				p.rebuild();
			}});
		}
		buttonRow(p, {{x, y}, {x2, y + btnH}}, std::move(tabs), slotTab);
		y += btnH + m.px(10);
		p.text("选择同时按下的按键（最多 3 个）", {{x, y}, {x2, y + p.lineHeight(Font::small)}}, Colors::tip, LC2DO, Font::small, false);
		y += p.lineHeight(Font::small) + m.px(6);
		int box = m.px(22);
		for(auto &&[i, k] : enumerate(keys))
		{
			WRect row{{x - m.px(8), y}, {x2 + m.px(8), y + rowH}};
			p.text(app().inputManager.toString(k), {{x, y}, {x2 - box - m.px(8), y + rowH}}, Colors::text, LC2DO, Font::normal, false);
			p.checkbox({{x2 - box, row.yCenter() - box / 2}, {x2, row.yCenter() + box / 2}}, combPicks[i], false);
			p.addTarget({.rect = row, .scroll = false, .radius = m.px(8), .onClick = [this, i, &p](const Input::Event &)
			{
				if(!combPicks[i] && std::ranges::count(combPicks, true) >= 3)
				{
					app().postMessage("最多同时按下 3 个按键");
					return;
				}
				combPicks[i] = !combPicks[i];
				p.rebuild();
			}});
			y += rowH;
		}
		y = p.box.y2 - m.px(16) - btnH;
		auto label = std::format("F{}", slotTab + 1);
		bool exists = labeledElement(label);
		std::vector<std::pair<std::string, Action>> actions;
		if(exists)
		{
			actions.push_back({"删除", [this, label](const Input::Event &)
			{
				if(auto *elem = labeledElement(label))
					removeElement(*elem);
				loadCombPicks();
				refreshPanel();
			}});
		}
		actions.push_back({"保存", [this, label](const Input::Event &)
		{
			auto keys = buttonKeys();
			std::vector<KeyCode> codes;
			for(auto &&[i, k] : enumerate(keys))
			{
				if(combPicks[i])
					codes.push_back(k.codes[0]);
			}
			if(codes.empty())
			{
				app().postMessage("请至少选择一个按键");
				return;
			}
			KeyInfo combo{codes[0]};
			for(size_t i = 1; i < codes.size() && i < combo.codes.size(); i++)
				combo.codes[i] = codes[i];
			if(auto *elem = labeledElement(label); elem && elem->buttons().size())
			{
				elem->buttons()[0].key = combo;
				vc.update(*elem);
				changed = true;
			}
			else
			{
				addButton(combo, label);
			}
			app().postMessage(std::format("已保存{}，拖动到想要的位置", label));
			closePanel();
		}});
		buttonRow(p, {{x, y}, {x2, y + btnH}}, std::move(actions));
	}

	// 连招键: C1 - C4, a sequence of keys played on one tap
	void macroDialog(const Input::Event &e)
	{
		slotTab = 0;
		macroDraft = app().gameMenu.macros[slotTab];
		openPanel([this](EditorPanel &p) { buildMacro(p); }, e);
	}

	std::string keyName(KeyCode c)
	{
		return app().inputManager.toString(KeyInfo{c});
	}

	void buildMacro(EditorPanel &p)
	{
		auto &m = p.m;
		auto dirs = directionKeys();
		auto keys = buttonKeys();
		int btnH = m.px(46);
		int keyH = m.px(46);
		int perRow = 4;
		int keyRows = (int(dirs.size() + keys.size()) + perRow - 1) / perRow;
		p.box = dialogBox(p, m.px(600), m.px(300) + btnH * 4 + keyRows * (keyH + m.px(8)) + p.lineHeight() * 3);
		int y = panelHeader(p, p.box, "连招键");
		int x = p.box.x + m.px(20), x2 = p.box.x2 - m.px(20);
		std::vector<std::pair<std::string, Action>> tabs;
		for(int i = 0; i < 4; i++)
		{
			tabs.push_back({std::format("C{}{}", i + 1, labeledElement(std::format("C{}", i + 1)) ? "•" : ""), [this, i, &p](const Input::Event &)
			{
				slotTab = i;
				macroDraft = app().gameMenu.macros[i];
				p.rebuild();
			}});
		}
		buttonRow(p, {{x, y}, {x2, y + btnH}}, std::move(tabs), slotTab);
		y += btnH + m.px(10);
		// the sequence so far
		std::string seq;
		for(auto &op : macroDraft.ops)
		{
			if(seq.size())
				seq += macroDraft.advanced ? " " : " → ";
			switch(op.action)
			{
				case MacroOp::tap: seq += keyName(op.key); break;
				case MacroOp::press: seq += "按" + keyName(op.key); break;
				case MacroOp::release: seq += "抬" + keyName(op.key); break;
				case MacroOp::wait: seq += "延时"; break;
			}
		}
		if(seq.empty())
			seq = "点下面的按键依次加入连招";
		int seqH = p.lineHeight() * 3 + m.px(16);
		WRect seqRect{{x, y}, {x2, y + seqH}};
		p.fixedBg.round(seqRect, Colors::button, m.px(8));
		p.text(seq, {{x + m.px(10), y + m.px(8)}, {x2 - m.px(10), y + m.px(8) + 1}}, macroDraft.ops.empty() ? Colors::tip : Colors::text,
			LT2DO, Font::normal, false, 3);
		y += seqH + m.px(10);
		// advanced mode: what tapping a key adds
		if(macroDraft.advanced)
		{
			buttonRow(p, {{x, y}, {x2, y + btnH}},
			{
				{"按下", [this, &p](const Input::Event &) { macroAction = MacroOp::press; p.rebuild(); }},
				{"抬起", [this, &p](const Input::Event &) { macroAction = MacroOp::release; p.rebuild(); }},
				{"延时", [this, &p](const Input::Event &) { addMacroOp({MacroOp::wait, 0}); p.rebuild(); }},
			}, macroAction == MacroOp::press ? 0 : 1);
			y += btnH + m.px(10);
		}
		// the keys
		std::vector<KeyInfo> palette = dirs;
		palette.insert(palette.end(), keys.begin(), keys.end());
		int gap = m.px(8);
		int kw = (x2 - x - gap * (perRow - 1)) / perRow;
		for(auto &&[i, k] : enumerate(palette))
		{
			int col = i % perRow, row = i / perRow;
			WRect kr{{x + col * (kw + gap), y + row * (keyH + gap)}, {x + col * (kw + gap) + kw, y + row * (keyH + gap) + keyH}};
			p.fixedBg.roundStroke(kr, Colors::tabStroke, m.px(8));
			p.text(keyName(k.codes[0]), kr, Colors::text, C2DO, Font::normal, false);
			auto code = k.codes[0];
			p.addTarget({.rect = kr, .scroll = false, .radius = m.px(8), .onClick = [this, code, &p](const Input::Event &)
			{
				addMacroOp({macroDraft.advanced ? macroAction : MacroOp::tap, code});
				p.rebuild();
			}});
		}
		y += keyRows * (keyH + gap) + m.px(4);
		// interval and mode
		static constexpr std::array<std::string_view, 3> intervals{"短", "中", "长"};
		int half = (x2 - x - gap) / 2;
		WRect intervalRect{{x, y}, {x + half, y + btnH}};
		p.fixedBg.round(intervalRect, Colors::button, m.px(8));
		p.text(std::format("间隔时间:{}", intervals[std::clamp(int(macroDraft.interval), 1, 3) - 1]), intervalRect, Colors::text, C2DO, Font::normal, false);
		p.addTarget({.rect = intervalRect, .scroll = false, .radius = m.px(8), .onClick = [this, &p](const Input::Event &)
		{
			macroDraft.interval = macroDraft.interval % 3 + 1;
			p.rebuild();
		}});
		WRect advRect{{x2 - half, y}, {x2, y + btnH}};
		int cb = m.px(22);
		p.checkbox({{advRect.x + m.px(10), advRect.yCenter() - cb / 2}, {advRect.x + m.px(10) + cb, advRect.yCenter() + cb / 2}}, macroDraft.advanced, false);
		p.text("高级模式", {{advRect.x + m.px(20) + cb, y}, {advRect.x2, y + btnH}}, Colors::text, LC2DO, Font::normal, false);
		p.addTarget({.rect = advRect, .scroll = false, .radius = m.px(8), .onClick = [this, &p](const Input::Event &)
		{
			macroDraft.advanced = !macroDraft.advanced;
			macroDraft.ops.clear(); // the two modes' steps mean different things
			macroAction = MacroOp::press;
			p.rebuild();
		}});
		y = p.box.y2 - m.px(16) - btnH;
		auto label = std::format("C{}", slotTab + 1);
		std::vector<std::pair<std::string, Action>> actions;
		actions.push_back({"清除当前", [this, &p](const Input::Event &)
		{
			macroDraft.ops.clear();
			p.rebuild();
		}});
		actions.push_back({"删除", [this, label](const Input::Event &)
		{
			app().gameMenu.macros[slotTab] = {};
			macroDraft = {};
			if(auto *elem = labeledElement(label))
				removeElement(*elem);
			refreshPanel();
		}});
		actions.push_back({"保存", [this, label](const Input::Event &)
		{
			if(macroDraft.ops.empty())
			{
				app().postMessage("请先添加连招的按键");
				return;
			}
			app().gameMenu.macros[slotTab] = macroDraft;
			if(!labeledElement(label))
				addButton(KeyInfo::appKey(AppKeyCode(int(AppKeyCode::macro1) + slotTab)), label);
			app().postMessage(std::format("已保存{}，拖动到想要的位置", label));
			closePanel();
		}});
		buttonRow(p, {{x, y}, {x2, y + btnH}}, std::move(actions));
	}

	void addMacroOp(MacroOp op)
	{
		if(macroDraft.ops.size() >= 64)
		{
			app().postMessage("连招最多 64 步");
			return;
		}
		macroDraft.ops.push_back(op);
	}

	void runTool(size_t i, const Input::Event &e)
	{
		elemDrag.reset();
		auto &emuApp = app();
		switch(i)
		{
			case back: askExit(e); return;
			case revert:
				confirm("复位", "是否恢复到上次保存的配置？", {
					{"恢复到上次保存的配置", [this]
					{
						revertAll();
						changed = false;
					}},
					{"恢复默认布局", [this]
					{
						vc.resetEmulatedDevicePositions();
						vc.resetUIPositions();
						for(auto *e : VCtrlConfigs::elements(vc))
						{
							auto label = std::move(e->extras.label);
							e->extras = {};
							e->extras.label = std::move(label);
						}
						relayout();
					}},
					{"取消", {}},
				}, e);
				return;
			case rocker: rockerPopover(e); return;
			case comb: combDialog(e); return;
			case oneKey: macroDialog(e); return;
			case burst:
			{
				auto *btn = selectedButton();
				if(!btn || btn->key.flags.appCode)
				{
					emuApp.postMessage("请先选择一个可连发按键");
					return;
				}
				btn->key.flags.turbo = !btn->key.flags.turbo;
				emuApp.postMessage(btn->key.flags.turbo ? "已开启连发" : "已关闭连发");
				changed = true;
				rebuild();
				return;
			}
			case show:
				if(!selected)
				{
					emuApp.postMessage("请先选择一个基础按键");
					return;
				}
				selected->state = selected->state == VControllerState::HIDDEN ? VControllerState::SHOWN : VControllerState::HIDDEN;
				emuApp.postMessage(selected->state == VControllerState::HIDDEN ? "已设为游戏中隐藏" : "已设为游戏中显示");
				changed = true;
				rebuild();
				return;
			case haptic:
				if(!selected || (!selected->buttonGroup() && !selected->dPad()))
				{
					emuApp.postMessage("请先选择一个可开启振动的按键");
					return;
				}
				selected->extras.haptic = !selected->extras.haptic;
				emuApp.postMessage(selected->extras.haptic ? "已开启振动" : "已关闭振动");
				changed = true;
				rebuild();
				return;
			case size:
			case alpha:
				adjustPopover(Tool(i), e);
				return;
			case range:
				if(!boundsShown)
					showBounds(true);
				adjustPopover(range, e);
				return;
			case grid: gridPopover(e); return;
			case skin:
			{
				// the skins this system ships
				std::vector<std::string> names;
				std::vector<int> ids;
				for(auto &&[i, s] : enumerate(gamepadSkins))
				{
					if(i == 0 || app().assetManager.hasAsset(s.second))
					{
						names.emplace_back(s.first);
						ids.push_back(i);
					}
				}
				int current = std::ranges::find(ids, int(app().gameMenu.vctrlSkin)) - ids.begin();
				listPopover(skin, names, current < int(ids.size()) ? current : 0, [this, ids](int idx)
				{
					auto &emuApp = app();
					emuApp.gameMenu.vctrlSkin = ids[idx];
					emuApp.assetManager.setGamepadSkin(renderer(), gamepadSkins[ids[idx]].second);
					vc.reloadGamepadTexture();
					app().viewController().placeEmuViews();
					rebuild();
				}, e);
				return;
			}
			case bgColor:
				listPopover(bgColor, {"显示游戏画面", "纯色背景：黑", "纯色背景：深灰", "纯色背景：白"}, prefs().background,
					[this](int idx)
					{
						prefs().background = idx;
						rebuild();
					}, e);
				return;
		}
	}

	void revertAll()
	{
		elemDrag.reset();
		selected = nullptr;
		for(; addedCount > 0; addedCount--)
		{
			if(vc.deviceElements().empty())
				break;
			vc.remove(vc.deviceElements().back());
		}
		addedCount = 0;
		// the keys too (连发, 自定义按键 changes)
		size_t k = 0;
		for(auto &e : vc.deviceElements())
		{
			for(auto &b : e.buttons())
			{
				if(k < originalKeys.size())
					b.key = originalKeys[k];
				k++;
			}
		}
		VCtrlConfigs::apply(app(), vc, original, orientationIdx);
		vc.setButtonAlpha(originalAlpha);
		rebuild();
	}

	void askExit(const Input::Event &e)
	{
		elemDrag.reset();
		if(!changed)
		{
			finish(true);
			return;
		}
		confirm("温馨提示", "是否保存配置？", {
			{"保存", [this]{ finish(true); }},
			{"不保存", [this]{ finish(false); }},
			{"取消", {}},
		}, e);
	}

	void finish(bool save)
	{
		auto &emuApp = app();
		if(save)
		{
			VCtrlConfigs::saveActive(emuApp, orientationIdx);
			emuApp.postMessage("配置已保存");
		}
		else
		{
			revertAll();
		}
		dismiss();
	}
};

std::unique_ptr<View> makeVControlsEditor(ViewAttachParams attach)
{
	auto &app = attach.appContext().applicationAs<EmuApp>();
	return std::make_unique<VControlsEditorView>(attach, app.defaultVController());
}

// 「虚拟按键」: the layouts ("配置") for the screen's orientation

class VControlsConfigPage : public RowsPage
{
public:
	using RowsPage::RowsPage;

	void onShow() override
	{
		RowsPage::onShow();
		rebuild();
	}

protected:
	int renameIdx{-1};

	void build() override
	{
		auto &emuApp = app();
		auto &s = emuApp.gameMenu;
		int o = VCtrlConfigs::orientation(window());
		int active = s.activeVCtrlConfigIdx(o);
		auto r = fullRect;
		scrollRect = {{r.x + m.px(8), r.y + m.px(8)}, {r.x2 - m.px(8), r.y2 - m.px(8)}};
		int x = scrollRect.x + m.px(22), x2 = scrollRect.x2 - m.px(22);
		int y = scrollRect.y + m.px(10);
		int count = 0;
		for(int i = 0; i < int(s.vctrlConfigs.size()); i++)
		{
			auto &c = s.vctrlConfigs[i];
			if(c.orientation != o)
				continue;
			count++;
			y += m.px(20);
			int nameH = lineHeight(Font::bold);
			int nameW = std::min(textWidth(c.name, Font::bold), x2 - x - m.px(60));
			WRect nameRect{{x, y}, {x + nameW, y + nameH}};
			text(c.name, nameRect, Colors::text, LC2DO, Font::bold);
			if(!c.isDefault)
			{
				int badge = m.px(26);
				WRect badgeRect{{nameRect.x2 + m.px(14), nameRect.yCenter() - badge / 2}, {nameRect.x2 + m.px(14) + badge, nameRect.yCenter() + badge / 2}};
				scrollBg.round(badgeRect, Colors::text, m.px(5));
				int in = badge / 5;
				scrollBg.icon({{badgeRect.x + in, badgeRect.y + in}, {badgeRect.x2 - in, badgeRect.y2 - in}}, Icon::pencil, Colors::panel);
				addTarget({.rect = {{nameRect.x - m.px(6), nameRect.y - m.px(4)}, {badgeRect.x2 + m.px(6), nameRect.y2 + m.px(4)}},
					.radius = m.px(8), .onClick = [this, i](const Input::Event &e) { rename(i, e); }});
			}
			y += nameH + m.px(20);
			int gap = m.px(15);
			int btnW = (x2 - x - gap * 3) / 4;
			int btnH = lineHeight() + m.px(24);
			int bx = x;
			auto add = [&](std::string_view label, Action a, bool enabled = true)
			{
				button({{bx, y}, {bx + btnW, y + btnH}}, label, std::move(a), true, enabled);
				bx += btnW + gap;
			};
			bool isActive = i == active;
			add(isActive ? "使用中" : "使用", [this, i](const Input::Event &)
			{
				VCtrlConfigs::use(app(), i);
				app().postMessage("已切换按键配置");
				rebuild();
			}, !isActive);
			add("编辑", [this, i](const Input::Event &e)
			{
				VCtrlConfigs::use(app(), i);
				pushAndShowModal(makeVControlsEditor(attachParams()), e);
			});
			add("复制", [this, i, o](const Input::Event &)
			{
				auto &s = app().gameMenu;
				int active = s.activeVCtrlConfigIdx(o);
				VCtrlConfig copy = s.vctrlConfigs[i];
				if(i == active)
					copy.elems = VCtrlConfigs::capture(app().defaultVController(), o);
				copy.isDefault = false;
				int n = 1 + int(std::ranges::count_if(s.vctrlConfigs, [&](auto &c){ return c.orientation == o && !c.isDefault; }));
				copy.name = std::format("{}配置 {}", o ? "竖屏" : "横屏", n);
				s.vctrlConfigs.push_back(std::move(copy));
				app().postMessage("已复制配置");
				rebuild();
			});
			if(!c.isDefault)
			{
				add("删除", [this, i, o](const Input::Event &e)
				{
					pushAndShowModal(DialogView::confirm(attachParams(), "是否删除配置？", [this, i, o](const Input::Event &)
					{
						auto &s = app().gameMenu;
						if(s.activeVCtrlConfigIdx(o) == i)
						{
							// back to the default layout first
							for(int j = 0; j < int(s.vctrlConfigs.size()); j++)
							{
								if(s.vctrlConfigs[j].isDefault && s.vctrlConfigs[j].orientation == o)
								{
									VCtrlConfigs::use(app(), j);
									break;
								}
							}
						}
						int keep0 = s.activeVCtrlConfig[0], keep1 = s.activeVCtrlConfig[1];
						s.vctrlConfigs.erase(s.vctrlConfigs.begin() + i);
						auto fix = [&](int idx) { return idx > i ? idx - 1 : idx; };
						s.activeVCtrlConfig = {fix(keep0), fix(keep1)};
						rebuild();
					}), e);
				});
			}
			y += btnH + m.px(20);
			divider(y, x, x2);
			y += m.px(2);
		}
		y += m.px(10);
		rowTip(y, x, x2, std::format("这里是{}的按键配置，旋转屏幕可管理另一方向的配置。「编辑」可拖动按键、添加自定义按键、连招键和连发键。", o ? "竖屏" : "横屏"));
		rowValue(y, x, x2, "更多触屏设置", "按键大小、振动、显示方式等", "", [this](const Input::Event &e)
		{
			menu().openPage(GameMenuPage::touchSettings, e);
		});
		(void)count;
		contentHeight = y - scrollRect.y + m.px(10);
	}

	void rename(int i, const Input::Event &e)
	{
		renameIdx = i;
		pushAndShowNewCollectTextInputView(attachParams(), e, "修改配置名称", app().gameMenu.vctrlConfigs[i].name.c_str(),
			[this](CollectTextInputView &view, const char *str)
			{
				if(!str)
				{
					view.dismiss();
					return false;
				}
				if(!std::string_view{str}.size())
				{
					app().postMessage("配置名不能为空");
					return true;
				}
				auto &s = app().gameMenu;
				if(renameIdx >= 0 && renameIdx < int(s.vctrlConfigs.size()))
					s.vctrlConfigs[renameIdx].name = str;
				view.dismiss();
				rebuild();
				return false;
			});
	}
};

// 「手柄映射」

class GamepadPage : public RowsPage
{
public:
	using RowsPage::RowsPage;

	void onShow() override
	{
		RowsPage::onShow();
		rebuild();
	}

protected:
	std::unique_ptr<InputManagerView> model;

	InputManagerView &imModel()
	{
		if(!model)
			model = std::make_unique<InputManagerView>(attachParams(), app().inputManager);
		return *model;
	}

	void build() override
	{
		auto r = fullRect;
		scrollRect = {{r.x + m.px(8), r.y + m.px(8)}, {r.x2 - m.px(8), r.y2 - m.px(8)}};
		int x = scrollRect.x + m.px(22), x2 = scrollRect.x2 - m.px(22);
		int y = scrollRect.y;
		rowHeading(y, x, x2, "已连接的设备（点击设置按键映射）");
		for(auto &devPtr : appContext().inputDevices())
		{
			auto &dev = *devPtr;
			auto name = std::string{inputDevData(dev).displayName};
			const Input::Device *devP = &dev;
			rowValue(y, x, x2, name, dev.hasGamepad() ? "手柄" : "", "映射", [this, devP](const Input::Event &e)
			{
				pushAndShow(makeViewWithName<InputManagerDeviceView>(inputDevData(*devP).displayName, imModel(), *devP, app().inputManager), e);
			});
		}
		rowHeading(y, x, x2, "设置");
		rowValue(y, x, x2, "全部按键映射", "设备列表、按键配置方案、识别新设备", "", [this](const Input::Event &e)
		{
			pushAndShow(makeView<InputManagerView>(app().inputManager), e);
		});
		rowValue(y, x, x2, "输入选项", "多手柄、蓝牙等", "", [this](const Input::Event &e)
		{
			pushAndShow(makeView<InputManagerOptionsView>(), e);
		});
		contentHeight = y - scrollRect.y + m.px(20);
	}
};

// 「虚拟按键」 tab: the touch settings without the header

std::unique_ptr<CanvasView> makeGameMenuTabPage(ViewAttachParams attach, GameMenuView &menu, GameMenuTab tab)
{
	switch(tab)
	{
		case GameMenuTab::General: return std::make_unique<GeneralPage>(attach, menu);
		case GameMenuTab::Cheats: return std::make_unique<CheatsPage>(attach, menu);
		case GameMenuTab::Saves: return std::make_unique<SavesPage>(attach, menu);
		case GameMenuTab::Rewind: return std::make_unique<RewindPage>(attach, menu);
		case GameMenuTab::VControls: return std::make_unique<VControlsConfigPage>(attach, menu);
		case GameMenuTab::Gamepad: return std::make_unique<GamepadPage>(attach, menu);
		case GameMenuTab::Translate: return std::make_unique<TranslatePage>(attach, menu, false);
	}
	return std::make_unique<GeneralPage>(attach, menu);
}

std::unique_ptr<CanvasView> makeGameMenuSubPage(ViewAttachParams attach, GameMenuView &menu, GameMenuPage page)
{
	switch(page)
	{
		case GameMenuPage::none:
		case GameMenuPage::basicSettings: return std::make_unique<BasicSettingsPage>(attach, menu);
		case GameMenuPage::quickSettings: return std::make_unique<QuickSettingsPage>(attach, menu);
		case GameMenuPage::touchSettings: return std::make_unique<TouchSettingsPage>(attach, menu, true);
		case GameMenuPage::floatSettings: return std::make_unique<FloatSettingsPage>(attach, menu);
		case GameMenuPage::systemInfo: return std::make_unique<SystemInfoPage>(attach, menu);
		case GameMenuPage::translate: return std::make_unique<TranslatePage>(attach, menu);
	}
	return std::make_unique<BasicSettingsPage>(attach, menu);
}

}
