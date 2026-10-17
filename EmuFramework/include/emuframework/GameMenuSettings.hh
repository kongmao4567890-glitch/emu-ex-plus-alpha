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
	float floatAlpha{.8f};
	SysInfoPosition sysInfoPos{SysInfoPosition::topCenter};
	uint16_t speedLevels{0b0001110}; // bits of speedLevelValues: 2x, 3x, 4x
	int rewindLengthSecs{60};
	bool translateEnabled{};
	std::string baiduAppId;
	std::string baiduSecret;
	TranslateLanguage translateFrom{TranslateLanguage::autoDetect};
	TranslateLayout translateLayout{TranslateLayout::overSource};
	uint8_t translateTextSize{}; // 0 = fit to the source text, 1-5 = smallest to largest
	uint8_t translateBgAlpha{85}; // percent

	static std::vector<OrderedItem> defaultFloatItems();
	static std::vector<OrderedItem> defaultSysInfoItems();
	std::string serialize() const;
	void parse(std::string_view);
	std::vector<int> enabledSpeedLevels() const;
	bool isDefault() const { return serialize() == GameMenuSettings{}.serialize(); }
};

std::string_view floatItemName(FloatItemId);
std::string_view sysInfoName(SysInfoId);

}
