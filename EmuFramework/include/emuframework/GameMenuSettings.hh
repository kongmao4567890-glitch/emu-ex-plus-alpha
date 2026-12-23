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

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace EmuEx
{

// Buttons the expanded floating bar can show, in the player's order
enum class FloatItemId : uint8_t
{
	cheats, saves, rewind, speed, screenshot, translate, settings,
	quickSave, quickLoad, reload, sound, gameMenu, exitGame,
	// shown by themselves during 「联机对战」, not part of floatItems
	netplayChat, netplayMic,
};
inline constexpr int floatItemCount = 13;

// Fields of the in-game system info strip
enum class SysInfoId : uint8_t
{
	time, mem, battery, fps, cpu, temperature,
};
inline constexpr int sysInfoCount = 6;

enum class SysInfoPosition : uint8_t
{
	topCenter, topLeft, topRight, bottomCenter,
};

// fast-forward speeds "加速" cycles through, in percent
inline constexpr std::array<int, 7> speedLevelValues{150, 200, 300, 400, 500, 600, 800};

enum class TranslateLanguage : uint8_t { autoDetect, en, jp, kor, de };
enum class TranslateLayout : uint8_t { overSource, stacked };

// A saved on-screen controls layout ("配置"): where each element of the
// virtual controller sits for one screen orientation
struct VCtrlElemPos
{
	uint8_t origin{};
	int16_t x{}, y{};
	uint8_t state{1};
	// the editor's 大小, 触控范围, 透明度 and 振动
	uint8_t sizePct{100}, rangePct{100}, alphaPct{};
	bool haptic{true};
	constexpr bool operator==(const VCtrlElemPos &) const = default;
};

struct VCtrlConfig
{
	std::string name;
	uint8_t orientation{}; // the VController layoutPos index: 0 landscape, 1 portrait
	bool isDefault{};
	std::vector<VCtrlElemPos> elems; // empty until first saved
	bool operator==(const VCtrlConfig &) const = default;
};

// the on-screen controls' skins: name and picture file (same layout as gpOverlay.png)
inline constexpr std::array<std::pair<std::string_view, const char*>, 8> gamepadSkins
{{
	{"默认皮肤", ""},
	{"经典红白机", "gpOverlay-classic.png"},
	{"透明线框", "gpOverlay-outline.png"},
	{"霓虹", "gpOverlay-neon.png"},
	{"糖果", "gpOverlay-candy.png"},
	{"磨砂玻璃", "gpOverlay-glass.png"},
	{"金属", "gpOverlay-metal.png"},
	{"超任彩色", "gpOverlay-super.png"},
}};

// one step of a 连招键
struct MacroOp
{
	enum Action : uint8_t { tap, press, release, wait };
	Action action{tap};
	uint16_t key{}; // a system key code
	constexpr bool operator==(const MacroOp &) const = default;
};

struct Macro
{
	uint8_t interval{2}; // 1 short, 2 middle, 3 long
	bool advanced{};
	std::vector<MacroOp> ops;
	bool operator==(const Macro &) const = default;
};

struct OrderedItem
{
	uint8_t id{};
	bool shown{true};
	constexpr bool operator==(const OrderedItem &) const = default;
};

// Settings of the in-game menu, the floating bar, the info strip and the
// game translator, kept as one text option in the main config
struct GameMenuSettings
{
	std::vector<OrderedItem> floatItems{defaultFloatItems()};
	std::vector<OrderedItem> sysInfoItems{defaultSysInfoItems()};
	int floatY{400}; // floating button's height, per mille of the screen
	int floatX{-1}; // its center across the screen per mille, -1 = against the side edge
	float floatAlpha{.8f};
	SysInfoPosition sysInfoPos{SysInfoPosition::topCenter};
	// where the info strip was dragged to in game, its center in per mille of
	// the screen, -1 = placed by sysInfoPos
	int sysInfoX{-1}, sysInfoY{-1};
	bool sysInfoDragged() const { return sysInfoX >= 0 && sysInfoY >= 0; }
	uint16_t speedLevels{0b0001110}; // bits of speedLevelValues: 2x, 3x, 4x
	int rewindLengthSecs{60};
	bool translateEnabled{};
	std::string baiduAppId;
	std::string baiduSecret;
	TranslateLanguage translateFrom{TranslateLanguage::autoDetect};
	TranslateLayout translateLayout{TranslateLayout::overSource};
	uint8_t translateTextSize{}; // 0 = fit to the source text, 1-5 = smallest to largest
	uint8_t translateBgAlpha{85}; // percent
	std::vector<VCtrlConfig> vctrlConfigs;
	std::array<int, 2> activeVCtrlConfig{-1, -1}; // per orientation, -1 = its default
	std::array<Macro, 4> macros; // 连招键 C1 - C4
	uint8_t vctrlSkin{}; // index of gamepadSkins
	// keep the game running (sound, no picture) while the app is in the background
	bool runInBackground{};
	// the menu panel's opacity in percent: lower shows more of the game behind it
	uint8_t menuAlpha{95};

	static std::vector<OrderedItem> defaultFloatItems();
	static std::vector<OrderedItem> defaultSysInfoItems();
	std::string serialize() const;
	void parse(std::string_view);
	std::vector<int> enabledSpeedLevels() const;
	// makes sure both orientations' default configs exist, returns the active one's index
	int activeVCtrlConfigIdx(int orientation);
	bool isDefault() const { return serialize() == GameMenuSettings{}.serialize(); }
};

std::string_view floatItemName(FloatItemId);
std::string_view sysInfoName(SysInfoId);

}
