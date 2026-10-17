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
#include "InputManagerView.hh"
#include "PlaceVControlsView.hh"
#include "PlaceVideoView.hh"
#include <imagine/gfx/Renderer.hh>
#include <imagine/gfx/Texture.hh>
#include <imagine/input/Event.hh>
#include <imagine/logger/SystemLogger.hh>
#include <algorithm>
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
	if(!app.viewController().isShowingEmulation())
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
			app.system().reset(app, EmuSystem::ResetMode::SOFT);
			app.showEmulation();
		}});
		buttons.push_back({"硬重启", [&app](const Input::Event &)
		{
			app.system().reset(app, EmuSystem::ResetMode::HARD);
			app.showEmulation();
		}});
	}
	else
	{
		buttons.push_back({"确定", [&app](const Input::Event &)
		{
			app.system().reset(app, EmuSystem::ResetMode::SOFT);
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
	MenuPage(ViewAttachParams attach, GameMenuView &menu): CanvasView{attach}, menu{menu} {}

protected:
	GameMenuView &menu;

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
		list.push_back({Icon::settings, "基本设置", [this](const Input::Event &e) { menu.openPage(GameMenuPage::basicSettings, e); }});
		list.push_back({Icon::crop, "截图", [this](const Input::Event &) { GameActions::screenshot(app()); }});
		list.push_back({Icon::zap, GameActions::speedLabel(app()), [this](const Input::Event &)
		{
			GameActions::cycleSpeed(app());
			rebuild();
		}});
		list.push_back({Icon::navigation, "快捷设置", [this](const Input::Event &e) { menu.openPage(GameMenuPage::quickSettings, e); }});
		list.push_back({Icon::pointer, "触屏设置", [this](const Input::Event &e) { menu.openPage(GameMenuPage::touchSettings, e); }});
		list.push_back({Icon::gamepad, "模拟器设置", [this](const Input::Event &e)
		{
			pushAndShow(makeOptionCategoryView(attachParams()), e);
		}});
		list.push_back({Icon::refresh, "重新加载", [this](const Input::Event &e) { GameActions::confirmReload(*this, e); }});
		list.push_back({Icon::power, "退出游戏", [this](const Input::Event &e) { GameActions::confirmExit(*this, e); }});
		list.push_back({Icon::floatButton, "悬浮标设置", [this](const Input::Event &e) { menu.openPage(GameMenuPage::floatSettings, e); }});
		list.push_back({Icon::info, "系统信息", [this](const Input::Event &e) { menu.openPage(GameMenuPage::systemInfo, e); }});
		list.push_back({Icon::translate, "翻译设置", [this](const Input::Event &e) { menu.openPage(GameMenuPage::translate, e); }});
		list.push_back({Icon::keyboard, "按键映射", [this](const Input::Event &e)
		{
			pushAndShow(makeView<InputManagerView>(app().inputManager), e);
		}});
		list.push_back({Icon::grid, "游戏列表", [this](const Input::Event &e) { app().viewController().showGameList(e); }});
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
		std::function<void()> toggle, std::string_view onText = "开启", std::string_view offText = "关闭")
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
			int inset = closeSize / 4;
			fixedBg.icon({{closeRect.x + inset, closeRect.y + inset}, {closeRect.x2 - inset, closeRect.y2 - inset}}, Icon::close, Colors::text);
			addTarget({.rect = closeRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &) { menu.closePage(); }});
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

	static std::string minutesName(int m) { return m ? std::format("{}分钟", m) : std::string{"关闭"}; }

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
			rowValue(y, x, x2, "自动存档间隔", "游戏运行时定时写入自动存档", minutesName(minutes), [this, minutes](const Input::Event &e)
			{
				std::vector<std::string> names;
				int cur = -1;
				for(auto &&[i, mins] : enumerate(autosaveMinutes))
				{
					names.push_back(minutesName(mins));
					if(mins == minutes)
						cur = i;
				}
				pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "自动存档间隔", names, cur,
					[this](int idx, const Input::Event &)
					{
						app().autosaveManager.saveTimer.frequency = Minutes{autosaveMinutes[idx]};
						rebuild();
					}), e);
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
			pushAndShowModal(makeView<PlaceVControlsView>(app().defaultVController()), e);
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
		rowValue(y, x, x2, "显示位置", "", positions[int(settings.sysInfoPos)], [this](const Input::Event &e)
		{
			std::vector<std::string> names;
			for(auto p : positions)
				names.emplace_back(p);
			pushAndShowModal(std::make_unique<ChoiceView>(attachParams(), "显示位置", names, int(app().gameMenu.sysInfoPos),
				[this](int idx, const Input::Event &)
				{
					app().gameMenu.sysInfoPos = SysInfoPosition(idx);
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
	TranslatePage(ViewAttachParams attach, GameMenuView &menu): SettingsPage{attach, menu, "翻译"} {}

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
	enum class Kind : uint8_t { slot, autosave, quick };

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
		if(info.thumbnail)
		{
			auto pix = info.thumbnail.pixmap();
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
			std::ranges::stable_sort(entries, [](auto &a, auto &b){ return a->time > b->time; });
		}
		rebuild();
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
		button(newRect, "新建存档", [this](const Input::Event &) { newSave(); }, false);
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
			y += btnH + m.px(26);
			divider(y, lx, lx2);
			y += m.px(2);
		}
		contentHeight = y - scrollRect.y + m.px(10);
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
				case Kind::quick: ok = emuApp.loadState(path); break;
			}
			if(ok)
				emuApp.showEmulation();
		}), e);
	}

	void askOverwrite(size_t i, const Input::Event &e)
	{
		auto kind = entries[i]->kind;
		auto slot = entries[i]->slot;
		pushAndShowModal(DialogView::confirm(attachParams(), "是否覆盖存档？", [this, kind, slot](const Input::Event &)
		{
			auto &emuApp = app();
			bool ok = kind == Kind::quick ? emuApp.quickSave() : emuApp.saveStateWithSlot(slot, false);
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
				case Kind::quick: emuApp.deleteState(path); break;
			}
			reload();
		}), e);
	}

	void rename(size_t i, const Input::Event &e)
	{
		// text input callbacks only hold a pointer or two, the rest waits here
		renameKind = entries[i]->kind;
		renameSlot = entries[i]->slot;
		renamePath = entries[i]->path;
		pushAndShowNewCollectTextInputView(attachParams(), e, "修改存档名称", entries[i]->name.c_str(),
			[this](CollectTextInputView &view, const char *str)
			{
				if(!str)
				{
					view.dismiss();
					return false;
				}
				std::string_view name{str};
				if(name.empty())
				{
					app().postMessage("存档名不能为空");
					return true;
				}
				auto &emuApp = app();
				if(renameKind == Kind::slot)
				{
					emuApp.renameStateSlot(renameSlot, name);
				}
				else
				{
					auto info = emuApp.stateInfo(renamePath, "");
					emuApp.writeStateInfo(renamePath, name, info.thumbnail);
				}
				view.dismiss();
				reload();
				return false;
			});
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
	// the add/edit views report changes to a CheatsView, kept here unseen
	std::unique_ptr<CheatsView> model;
	bool hasLocalDb{};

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
			pushAndShow(AppMeta::makeEditCheatsView(attachParams(), cheatsModel()), e);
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
		for(auto &&[i, c] : enumerate(cheats))
		{
			rowSwitch(y, x, x2, c.name, "", c.on, [this, i]
			{
				auto &c = cheats[i];
				c.on = !c.on;
				system().setCheatEnabled(*c.cheat, c.on);
				app().postMessage(std::format("{}{}", c.name, c.on ? "已开启" : "已关闭"));
				rebuild();
			});
			divider(y - 1, x, x2);
		}
		contentHeight = y - scrollRect.y + m.px(10);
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
		case GameMenuTab::VControls: return std::make_unique<TouchSettingsPage>(attach, menu, false);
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
