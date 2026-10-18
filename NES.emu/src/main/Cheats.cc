/*  This file is part of NES.emu.

	NES.emu is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	NES.emu is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with NES.emu.  If not, see <http://www.gnu.org/licenses/> */

module;
#include <fceu/driver.h>
#include <fceu/cheat.h>

module system;

extern "C++"
{
void EncodeGG(char* str, int a, int v, int c);
void RebuildSubCheats();
}

namespace EmuEx
{

unsigned parseHex(const char* str) { return strtoul(str, nullptr, 16); }

std::string toGGString(const CheatCode& c)
{
	std::string code;
	code.resize(9);
	EncodeGG(code.data(), c.addr, c.val, c.compare);
	code.resize(8);
	return code;
}

void saveCheats()
{
	savecheats = 1;
	FCEU_FlushGameCheats(nullptr, 0, false);
}

void syncCheats()
{
	if(gSystem().deferCheatWrites)
		return;
	saveCheats();
	RebuildSubCheats();
}

constexpr bool isValidGGCodeLen(const char* str)
{
	return std::string_view{str}.size() == 6 || std::string_view{str}.size() == 8;
}

Cheat* NesSystem::newCheat(EmuApp& app, const char* name, CheatCodeDesc desc)
{
	auto cPtr = &static_cast<Cheat&>(cheats.emplace_back(name));
	if(!addCheatCode(app, cPtr, desc))
	{
		cheats.pop_back();
		return {};
	}
	log.info("added new cheat, {} total", cheats.size());
	return cPtr;
}

bool NesSystem::setCheatName(Cheat& c, const char* name)
{
	c.name = name;
	saveCheats();
	return true;
}

std::string_view NesSystem::cheatName(const Cheat& c) const { return c.name; }

void NesSystem::setCheatEnabled(Cheat& c, bool on)
{
	c.status = on;
	syncCheats();
}

bool NesSystem::isCheatEnabled(const Cheat& c) const { return c.status; }

bool NesSystem::addCheatCode(EmuApp& app, Cheat*& cheatPtr, CheatCodeDesc desc)
{
	if(desc.flags)
	{
		if(!isValidGGCodeLen(desc.str))
		{
			app.postMessage(true, "无效，必须为 6 位或 8 位");
			return false;
		}
		uint16 a; uint8 v; int c;
		if(!FCEUI_DecodeGG(desc.str, &a, &v, &c))
		{
			app.postMessage(true, "代码解析失败");
			return false;
		}
		cheatPtr->codes.emplace_back(a, v, c, 1);
	}
	else
	{
		// accepts "addr", "addr:value" and "addr:value:compare" in hex
		auto str = desc.str;
		auto a = parseHex(str);
		if(a > 0xFFFF)
		{
			app.postMessage(true, "地址无效");
			return false;
		}
		unsigned v{};
		int comp{-1};
		std::string_view sv{str};
		if(auto pos = sv.find(':'); pos != std::string_view::npos)
		{
			v = parseHex(str + pos + 1) & 0xFF;
			if(auto pos2 = sv.find(':', pos + 1); pos2 != std::string_view::npos)
				comp = int(parseHex(str + pos2 + 1) & 0xFF);
		}
		cheatPtr->codes.emplace_back(uint16(a), uint8(v), comp, 0);
	}
	syncCheats();
	return true;
}

bool NesSystem::modifyCheatCode(EmuApp& app, Cheat&, CheatCode& c, CheatCodeDesc desc)
{
	assume(desc.flags);
	if(!isValidGGCodeLen(desc.str))
	{
		app.postMessage(true, "无效，必须为 6 位或 8 位");
		return false;
	}
	if(!FCEUI_DecodeGG(desc.str, &c.addr, &c.val, &c.compare))
	{
		app.postMessage(true, "代码解析失败");
		return false;
	}
	syncCheats();
	return true;
}

Cheat* NesSystem::removeCheatCode(Cheat& c, CheatCode& code)
{
	c.codes.erase(toIterator(c.codes, static_cast<CHEATCODE&>(code)));
	bool removedAllCodes = c.codes.empty();
	if(removedAllCodes)
		cheats.erase(toIterator(cheats, static_cast<CHEATF&>(c)));
	syncCheats();
	return removedAllCodes ? nullptr : &c;
}

bool NesSystem::removeCheat(Cheat& c)
{
	cheats.erase(toIterator(cheats, static_cast<CHEATF&>(c)));
	syncCheats();
	return true;
}

void NesSystem::forEachCheat(DelegateFunc<bool(Cheat&, std::string_view)> del)
{
	for(auto& c: cheats)
	{
		if(!del(static_cast<Cheat&>(c), std::string_view{c.name}))
			break;
	}
}

void NesSystem::forEachCheatCode(Cheat& cheat, DelegateFunc<bool(CheatCode&, std::string_view)> del)
{
	for(auto& c_: cheat.codes)
	{
		auto& c = static_cast<CheatCode&>(c_);
		std::string code;
		if(c.type)
		{
			code = toGGString(c);
		}
		else
		{
			code = std::format("{:x}:{:x}", c.addr, c.val);
			if(c.compare != -1)
				code += std::format(":{:x}", c.compare);
		}
		del(c, std::string_view{code});
	}
}

// Cheat lists as the reference app takes them, plus the older "name|code":
//   #描述            starts a cheat, its code lines follow
//   D#组 / F#组 ... E  a group: each #子描述 inside becomes "组-子描述"
//   codes: XXXXXX / XXXXXXXX (Game Genie), XXXX-XX or XXXX-XX-XX (RAM
//   address-value-compare, ':' also accepted)
int NesSystem::batchAddCheats(EmuApp& app, const char* text)
{
	if(!text || !*text)
		return 0;
	auto trim = [](std::string_view s)
	{
		while(!s.empty() && ::isspace(static_cast<unsigned char>(s.front())))
			s.remove_prefix(1);
		while(!s.empty() && ::isspace(static_cast<unsigned char>(s.back())))
			s.remove_suffix(1);
		return s;
	};
	auto isGG = [](std::string_view c)
	{
		return (c.size() == 6 || c.size() == 8) &&
			std::ranges::all_of(c, [](char ch){ return std::string_view{"APZLGITYEOXUKSVNapzlgityeoxuksvn"}.contains(ch); });
	};
	size_t firstNew = cheats.size();
	int count = 0;
	std::string pendingName, groupName;
	int currentCheat = -1;
	auto nameFor = [&](std::string_view n)
	{
		std::string name{n};
		if(name.empty())
			name = "金手指 " + std::to_string(count + 1);
		if(groupName.size())
			name = groupName + "-" + name;
		return name;
	};
	deferCheatWrites = true;
	for(auto line : std::views::split(std::string_view{text}, '\n'))
	{
		auto lineStr = trim(std::string_view{line});
		if(lineStr.empty())
			continue;
		if(lineStr == "E" || lineStr == "e")
		{
			groupName.clear();
			currentCheat = -1;
			continue;
		}
		if(lineStr.size() >= 2 && (lineStr[0] == 'D' || lineStr[0] == 'F' || lineStr[0] == 'd' || lineStr[0] == 'f') && lineStr[1] == '#')
		{
			groupName = trim(lineStr.substr(2));
			currentCheat = -1;
			continue;
		}
		if(lineStr[0] == '#')
		{
			pendingName = nameFor(trim(lineStr.substr(1)));
			currentCheat = -1;
			continue;
		}
		if(lineStr.back() == '|')
		{
			pendingName = nameFor(trim(lineStr.substr(0, lineStr.size() - 1)));
			currentCheat = -1;
			continue;
		}
		std::string_view codeStr = lineStr;
		if(auto pipePos = lineStr.find('|'); pipePos != std::string_view::npos)
		{
			pendingName = nameFor(trim(lineStr.substr(0, pipePos)));
			codeStr = trim(lineStr.substr(pipePos + 1));
			currentCheat = -1;
		}
		// one or more codes on the line
		std::string normalized;
		for(char ch : codeStr)
			normalized += (ch == ',' || ch == '+' || ch == ';') ? ' ' : ch;
		for(auto part : std::views::split(std::string_view{normalized}, ' '))
		{
			std::string code{trim(std::string_view{part})};
			if(code.empty())
				continue;
			unsigned flags = isGG(code) ? 1 : 0;
			if(!flags)
				std::ranges::replace(code, '-', ':');
			if(currentCheat < 0)
			{
				auto name = pendingName.size() ? pendingName : nameFor("");
				pendingName.clear();
				if(!newCheat(app, name.c_str(), {code.c_str(), flags}))
					continue;
				currentCheat = int(cheats.size()) - 1;
				count++;
			}
			else
			{
				Cheat *cPtr = &static_cast<Cheat&>(cheats[currentCheat]);
				addCheatCode(app, cPtr, {code.c_str(), flags});
			}
		}
	}
	// the new ones start on, the player's others keep their state
	for(size_t i = firstNew; i < cheats.size(); i++)
		cheats[i].status = 1;
	deferCheatWrites = false;
	syncCheats();
	return count;
}

}
