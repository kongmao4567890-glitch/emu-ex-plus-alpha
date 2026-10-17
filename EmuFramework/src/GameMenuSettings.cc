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

#include <emuframework/GameMenuSettings.hh>
#include <algorithm>
#include <charconv>
#include <format>

namespace EmuEx
{

std::vector<OrderedItem> GameMenuSettings::defaultFloatItems()
{
	std::vector<OrderedItem> items;
	for(int i = 0; i < floatItemCount; i++)
	{
		// the reference layout: cheats to settings shown, the extras ticked off
		items.push_back({uint8_t(i), i <= int(FloatItemId::settings)});
	}
	return items;
}

std::vector<OrderedItem> GameMenuSettings::defaultSysInfoItems()
{
	std::vector<OrderedItem> items;
	for(int i = 0; i < sysInfoCount; i++)
		items.push_back({uint8_t(i), true});
	return items;
}

std::vector<int> GameMenuSettings::enabledSpeedLevels() const
{
	std::vector<int> levels;
	for(size_t i = 0; i < speedLevelValues.size(); i++)
	{
		if(speedLevels & (1 << i))
			levels.push_back(speedLevelValues[i]);
	}
	if(levels.empty())
		levels.push_back(200);
	return levels;
}

static std::string hexEncode(std::string_view s)
{
	std::string out;
	for(unsigned char c : s)
		out += std::format("{:02x}", c);
	return out;
}

static std::string hexDecode(std::string_view s)
{
	std::string out;
	for(size_t i = 0; i + 1 < s.size(); i += 2)
	{
		unsigned v{};
		std::from_chars(s.data() + i, s.data() + i + 2, v, 16);
		out.push_back(char(v));
	}
	return out;
}

static std::string encodeItems(const std::vector<OrderedItem> &items)
{
	std::string out;
	for(auto &i : items)
	{
		if(out.size())
			out += ',';
		out += std::format("{}:{}", i.id, i.shown ? 1 : 0);
	}
	return out;
}

static std::vector<OrderedItem> decodeItems(std::string_view s, int count, std::vector<OrderedItem> defaults)
{
	std::vector<OrderedItem> items;
	std::vector<bool> seen(count);
	while(s.size())
	{
		auto end = s.find(',');
		auto tok = s.substr(0, end);
		s = end == s.npos ? std::string_view{} : s.substr(end + 1);
		auto colon = tok.find(':');
		if(colon == tok.npos)
			continue;
		int id{}, shown{};
		std::from_chars(tok.data(), tok.data() + colon, id);
		std::from_chars(tok.data() + colon + 1, tok.data() + tok.size(), shown);
		if(id < 0 || id >= count || seen[id])
			continue;
		seen[id] = true;
		items.push_back({uint8_t(id), shown != 0});
	}
	// items added by a newer version go at the end, as they are by default
	for(auto &d : defaults)
	{
		if(!seen[d.id])
			items.push_back(d);
	}
	return items;
}

static int toInt(std::string_view s, int def)
{
	int v = def;
	std::from_chars(s.data(), s.data() + s.size(), v);
	return v;
}

std::string GameMenuSettings::serialize() const
{
	return std::format("fi={};si={};fy={};fa={};sp={};sl={};rl={};te={};ta={};ts={};tf={};tl={};tz={};tb={}",
		encodeItems(floatItems), encodeItems(sysInfoItems), floatY, int(floatAlpha * 100), int(sysInfoPos),
		speedLevels, rewindLengthSecs, translateEnabled ? 1 : 0, hexEncode(baiduAppId), hexEncode(baiduSecret),
		int(translateFrom), int(translateLayout), int(translateTextSize), int(translateBgAlpha));
}

void GameMenuSettings::parse(std::string_view s)
{
	while(s.size())
	{
		auto end = s.find(';');
		auto field = s.substr(0, end);
		s = end == s.npos ? std::string_view{} : s.substr(end + 1);
		auto eq = field.find('=');
		if(eq == field.npos)
			continue;
		auto key = field.substr(0, eq);
		auto val = field.substr(eq + 1);
		if(key == "fi") floatItems = decodeItems(val, floatItemCount, defaultFloatItems());
		else if(key == "si") sysInfoItems = decodeItems(val, sysInfoCount, defaultSysInfoItems());
		else if(key == "fy") floatY = std::clamp(toInt(val, floatY), 0, 1000);
		else if(key == "fa") floatAlpha = std::clamp(toInt(val, 80), 10, 100) / 100.f;
		else if(key == "sp") sysInfoPos = SysInfoPosition(std::clamp(toInt(val, 0), 0, 3));
		else if(key == "sl") speedLevels = toInt(val, speedLevels) & ((1 << speedLevelValues.size()) - 1);
		else if(key == "rl") rewindLengthSecs = std::clamp(toInt(val, rewindLengthSecs), 5, 3600);
		else if(key == "te") translateEnabled = toInt(val, 0);
		else if(key == "ta") baiduAppId = hexDecode(val);
		else if(key == "ts") baiduSecret = hexDecode(val);
		else if(key == "tf") translateFrom = TranslateLanguage(std::clamp(toInt(val, 0), 0, 4));
		else if(key == "tl") translateLayout = TranslateLayout(std::clamp(toInt(val, 0), 0, 1));
		else if(key == "tz") translateTextSize = std::clamp(toInt(val, 0), 0, 5);
		else if(key == "tb") translateBgAlpha = std::clamp(toInt(val, 85), 0, 100);
	}
	if(!speedLevels)
		speedLevels = 0b10;
}

std::string_view floatItemName(FloatItemId id)
{
	switch(id)
	{
		case FloatItemId::cheats: return "金手指";
		case FloatItemId::saves: return "存档";
		case FloatItemId::rewind: return "倒带";
		case FloatItemId::speed: return "加速";
		case FloatItemId::screenshot: return "截图";
		case FloatItemId::translate: return "翻译";
		case FloatItemId::settings: return "设置";
		case FloatItemId::quickSave: return "快速存档";
		case FloatItemId::quickLoad: return "快速读档";
		case FloatItemId::reload: return "重新加载";
		case FloatItemId::sound: return "声音";
		case FloatItemId::gameMenu: return "菜单";
		case FloatItemId::exitGame: return "退出游戏";
	}
	return "";
}

std::string_view sysInfoName(SysInfoId id)
{
	switch(id)
	{
		case SysInfoId::time: return "系统时间";
		case SysInfoId::mem: return "内存占用";
		case SysInfoId::battery: return "手机电量";
		case SysInfoId::fps: return "FPS帧率";
		case SysInfoId::cpu: return "当前游戏CPU占用率";
		case SysInfoId::temperature: return "手机温度";
	}
	return "";
}

}
