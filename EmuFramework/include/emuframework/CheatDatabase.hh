#pragma once

/*  This file is part of EmuFramework.

	EmuFramework is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	EmuFramework is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with EmuFramework.  If not, see <http://www.gnu.org/licenses/> */

#include <emuframework/EmuApp.hh>
#include <emuframework/EmuAppHelper.hh>
#include <emuframework/viewUtils.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gui/TableView.hh>
#include <imagine/gui/AlertView.hh>
#include <imagine/gui/MenuItem.hh>
#include <imagine/io/FileIO.hh>
#include <imagine/base/ApplicationContext.hh>
#endif
#ifndef IG_USE_MODULE_STD
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#endif

namespace EmuEx
{

using namespace IG;

/*
	Offline cheat database ("本地金手指"), shipped with each app as the
	`cheats.db` asset and produced by tools/build-cheat-db.py.

	Binary layout, all integers little-endian:

	  Header, 32 bytes
	    char magic[8]  "EXCHTDB1"
	    u32  version
	    u32  gameCount
	    u32  indexOff
	    u32  dataOff
	    u32  totalCheats
	    u32  reserved

	  Game index, gameCount * 16 bytes, sorted by title
	    u32 titleOff, u16 titleLen, u16 cheatCount, u32 blobOff, u32 blobLen

	  Cheat blob, cheatCount records
	    u16 nameLen, u8 codeCount, u8 reserved, char name[nameLen]
	    codeCount * { u8 flags, u8 codeLen, char code[codeLen] }
*/
class CheatDatabase
{
public:
	struct Code
	{
		std::string text;
		uint8_t flags{};
	};

	struct Entry
	{
		std::string name;
		std::vector<Code> codes;
	};

	static constexpr size_t headerSize = 32;
	static constexpr size_t indexEntrySize = 16;
	static constexpr const char* assetName = "cheats.db";

	static bool exists(ApplicationContext ctx)
	{
		return bool(ctx.openAsset(assetName, {.test = true}));
	}

	bool load(ApplicationContext ctx)
	{
		if(loadTried)
			return isValid();
		loadTried = true;
		auto io = ctx.openAsset(assetName, {.test = true, .accessHint = IOAccessHint::All});
		if(!io)
			return false;
		data = io.buffer(IOBufferMode::Release);
		if(data.size() < headerSize || std::memcmp(data.data(), "EXCHTDB1", 8) != 0)
		{
			data = {};
			return false;
		}
		gameCount_ = readU32(12);
		indexOff = readU32(16);
		totalCheats_ = readU32(24);
		if(!gameCount_ || indexOff < headerSize ||
			indexOff + size_t(gameCount_) * indexEntrySize > data.size())
		{
			data = {};
			gameCount_ = 0;
			return false;
		}
		return true;
	}

	bool isValid() const { return gameCount_ != 0 && data.size() != 0; }
	size_t gameCount() const { return gameCount_; }
	size_t totalCheats() const { return totalCheats_; }

	std::string_view gameTitle(size_t idx) const
	{
		if(idx >= gameCount_)
			return {};
		auto base = indexOff + idx * indexEntrySize;
		size_t off = readU32(base);
		size_t len = readU16(base + 4);
		if(off + len > data.size())
			return {};
		return std::string_view{reinterpret_cast<const char*>(data.data()) + off, len};
	}

	size_t gameCheatCount(size_t idx) const
	{
		if(idx >= gameCount_)
			return 0;
		return readU16(indexOff + idx * indexEntrySize + 6);
	}

	// Reads every cheat of one game into owned storage
	std::vector<Entry> gameCheats(size_t idx) const
	{
		std::vector<Entry> out;
		if(idx >= gameCount_)
			return out;
		auto base = indexOff + idx * indexEntrySize;
		size_t count = readU16(base + 6);
		size_t pos = readU32(base + 8);
		size_t end = pos + size_t(readU32(base + 12));
		if(end > data.size())
			return out;
		out.reserve(count);
		auto chars = reinterpret_cast<const char*>(data.data());
		for(size_t i = 0; i < count; i++)
		{
			if(pos + 4 > end)
				break;
			size_t nameLen = readU16(pos);
			size_t codeCount = data[pos + 2];
			pos += 4;
			if(pos + nameLen > end)
				break;
			Entry e;
			e.name.assign(chars + pos, nameLen);
			pos += nameLen;
			e.codes.reserve(codeCount);
			bool ok = true;
			for(size_t c = 0; c < codeCount; c++)
			{
				if(pos + 2 > end) { ok = false; break; }
				uint8_t flags = data[pos];
				size_t codeLen = data[pos + 1];
				pos += 2;
				if(pos + codeLen > end) { ok = false; break; }
				e.codes.emplace_back(std::string{chars + pos, codeLen}, flags);
				pos += codeLen;
			}
			if(!ok)
				break;
			out.emplace_back(std::move(e));
		}
		return out;
	}

	// Case-insensitive (for ASCII) substring search over the game titles
	std::vector<uint32_t> search(std::string_view keyword) const
	{
		std::vector<uint32_t> out;
		auto key = normalize(keyword);
		if(key.empty())
			return out;
		for(size_t i = 0; i < gameCount_; i++)
		{
			if(normalize(gameTitle(i)).find(key) != std::string::npos)
				out.push_back(uint32_t(i));
		}
		return out;
	}

	// Best-effort matching of the loaded content's name against the database
	std::vector<uint32_t> autoMatch(std::string_view contentName, size_t maxResults = 50) const
	{
		std::vector<std::pair<int, uint32_t>> scored;
		auto rom = normalize(stripTags(contentName));
		if(rom.size() < 2)
			return {};
		for(size_t i = 0; i < gameCount_; i++)
		{
			auto title = normalize(stripTags(gameTitle(i)));
			auto score = matchScore(rom, title);
			if(score > 0)
				scored.emplace_back(score, uint32_t(i));
		}
		std::stable_sort(scored.begin(), scored.end(),
			[](const auto& a, const auto& b) { return a.first > b.first; });
		if(scored.size() > maxResults)
			scored.resize(maxResults);
		std::vector<uint32_t> out;
		out.reserve(scored.size());
		for(auto& s: scored)
			out.push_back(s.second);
		return out;
	}

	// Drops a file extension and anything inside brackets, including full-width ones
	static std::string stripTags(std::string_view s)
	{
		std::string in{s};
		auto dot = in.find_last_of('.');
		if(dot != std::string::npos && dot > 0 && in.size() - dot <= 5)
			in.resize(dot);
		static constexpr std::string_view wideOpen[]{"（", "【", "〔", "「", "『", "《"};
		static constexpr std::string_view wideClose[]{"）", "】", "〕", "」", "』", "》"};
		for(auto w: wideOpen)
			replaceAll(in, w, "(");
		for(auto w: wideClose)
			replaceAll(in, w, ")");
		std::string out;
		out.reserve(in.size());
		int depth = 0;
		for(char ch: in)
		{
			if(ch == '(' || ch == '[' || ch == '{')
			{
				depth++;
				continue;
			}
			if(ch == ')' || ch == ']' || ch == '}')
			{
				if(depth)
					depth--;
				continue;
			}
			if(!depth)
				out += ch;
		}
		return out.empty() ? in : out;
	}

	// Keeps alphanumerics (lower-cased) and every non-ASCII byte
	static std::string normalize(std::string_view s)
	{
		std::string out;
		out.reserve(s.size());
		for(char c: s)
		{
			auto ch = static_cast<unsigned char>(c);
			if(ch >= 0x80)
				out += char(ch);
			else if((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z'))
				out += char(ch);
			else if(ch >= 'A' && ch <= 'Z')
				out += char(ch - 'A' + 'a');
		}
		return out;
	}

private:
	IOBuffer data;
	size_t indexOff{};
	uint32_t gameCount_{};
	uint32_t totalCheats_{};
	bool loadTried{};

	uint32_t readU32(size_t off) const
	{
		uint32_t v{};
		if(off + 4 <= data.size())
			std::memcpy(&v, data.data() + off, 4);
		return v;
	}

	uint16_t readU16(size_t off) const
	{
		uint16_t v{};
		if(off + 2 <= data.size())
			std::memcpy(&v, data.data() + off, 2);
		return v;
	}

	static void replaceAll(std::string& s, std::string_view from, std::string_view to)
	{
		if(from.empty())
			return;
		size_t pos = 0;
		while((pos = s.find(from, pos)) != std::string::npos)
		{
			s.replace(pos, from.size(), to);
			pos += to.size();
		}
	}

	static size_t longestCommonRun(std::string_view a, std::string_view b)
	{
		if(a.empty() || b.empty())
			return 0;
		std::vector<size_t> prev(b.size() + 1, 0), cur(b.size() + 1, 0);
		size_t best = 0;
		for(size_t i = 1; i <= a.size(); i++)
		{
			for(size_t j = 1; j <= b.size(); j++)
			{
				if(a[i - 1] == b[j - 1])
				{
					cur[j] = prev[j - 1] + 1;
					if(cur[j] > best)
						best = cur[j];
				}
				else
				{
					cur[j] = 0;
				}
			}
			std::swap(prev, cur);
		}
		return best;
	}

	static int matchScore(std::string_view rom, std::string_view title)
	{
		if(rom.empty() || title.empty())
			return 0;
		if(rom == title)
			return 100000;
		if(title.size() >= 3 && rom.find(title) != std::string_view::npos)
			return 50000 + int(title.size());
		if(rom.size() >= 3 && title.find(rom) != std::string_view::npos)
			return 40000 + int(rom.size());
		auto run = longestCommonRun(rom, title);
		auto minLen = std::min(rom.size(), title.size());
		if(run >= 4 && run * 2 >= minLen)
			return int(run) * 100;
		return 0;
	}
};

// Shown after picking a game: lists its cheats and imports them into the emulator
class LocalCheatGameView : public TableView, public EmuAppHelper
{
protected:
	static constexpr size_t perPage = 300;

	DelegateFunc<void()> onChanged;
	std::vector<CheatDatabase::Entry> entries;
	std::vector<MenuItem*> items;
	std::vector<DualTextMenuItem> cheatItems;
	size_t page{};
	TextMenuItem importAll, prevPage, nextPage;
	BaseDualTextMenuItem pageInfo;

public:
	LocalCheatGameView(ViewAttachParams attach, std::string_view title,
		std::vector<CheatDatabase::Entry> entries_, DelegateFunc<void()> onChanged_):
		TableView{std::string{title}, attach, items},
		onChanged{onChanged_},
		entries{std::move(entries_)},
		importAll
		{
			"全部导入", attach,
			[this](const Input::Event& e)
			{
				pushAndShowModal(makeView<YesNoAlertView>("导入本游戏的全部金手指？",
					YesNoAlertView::Delegates{.onYes = [this]{ doImportAll(); }}), e);
			}
		},
		prevPage
		{
			"← 上一页", attach,
			[this]() { if(page) { page--; reload(); } }
		},
		nextPage
		{
			"下一页 →", attach,
			[this]() { if((page + 1) * perPage < entries.size()) { page++; reload(); } }
		},
		pageInfo{"页码", "", attach}
	{
		pageInfo.setSelectable(false);
		loadItems();
	}

	void loadItems()
	{
		importAll.setName("全部导入（" + std::to_string(entries.size()) + " 条）");
		size_t start = page * perPage;
		size_t end = std::min(entries.size(), start + perPage);
		cheatItems.clear();
		if(end > start)
			cheatItems.reserve(end - start);
		for(size_t i = start; i < end; i++)
		{
			auto& entry = entries[i];
			cheatItems.emplace_back(entry.name, std::to_string(entry.codes.size()) + " 码", attachParams(),
				[this](DualTextMenuItem& item, const Input::Event&) { onSelectCheat(size_t(item.id.val)); },
				MenuItem::Config{.id = int32_t(i)});
		}
		items.clear();
		items.emplace_back(&importAll);
		if(entries.size() > perPage)
		{
			pageInfo.set2ndName(std::to_string(page + 1) + " / " +
				std::to_string((entries.size() + perPage - 1) / perPage));
			items.emplace_back(&pageInfo);
			if(page)
				items.emplace_back(&prevPage);
			if(end < entries.size())
				items.emplace_back(&nextPage);
		}
		for(auto& c: cheatItems)
			items.emplace_back(&c);
	}

protected:
	void reload()
	{
		loadItems();
		resetScroll();
		place();
		postDraw();
	}

	void onSelectCheat(size_t idx)
	{
		if(idx >= entries.size())
			return;
		if(importEntry(entries[idx]))
		{
			app().postMessage(false, std::string{"已添加："} + entries[idx].name);
			if(onChanged)
				onChanged();
		}
		else
		{
			app().postMessage(true, "该金手指无法导入");
		}
	}

	bool importEntry(const CheatDatabase::Entry& entry)
	{
		if(entry.codes.empty())
			return false;
		Cheat* cheat{};
		for(const auto& code: entry.codes)
		{
			if(!cheat)
			{
				cheat = system().newCheat(app(), entry.name.c_str(), {code.text.c_str(), code.flags});
				if(!cheat && code.flags)
				{
					// retry with the alternate format for cores treating flags as a hint
					cheat = system().newCheat(app(), entry.name.c_str(), {code.text.c_str(), 0});
				}
			}
			else
			{
				if(!system().addCheatCode(app(), cheat, {code.text.c_str(), code.flags}) && code.flags)
					system().addCheatCode(app(), cheat, {code.text.c_str(), 0});
			}
		}
		if(!cheat)
			return false;
		system().setCheatEnabled(*cheat, true);
		return true;
	}

	void doImportAll()
	{
		int added = 0;
		for(const auto& entry: entries)
		{
			if(importEntry(entry))
				added++;
		}
		app().postMessage(false, "已添加 " + std::to_string(added) + " 个金手指");
		if(onChanged)
			onChanged();
	}
};

// Entry point of the bundled cheat database
class LocalCheatsView : public TableView, public EmuAppHelper
{
protected:
	static constexpr size_t perPage = 300;

	enum class Mode { automatic, search, all };

	CheatDatabase db;
	DelegateFunc<void()> onChanged;
	std::vector<uint32_t> results;
	std::string keyword;
	std::vector<MenuItem*> items;
	std::vector<DualTextMenuItem> gameItems;
	size_t page{};
	Mode mode{Mode::automatic};
	TextMenuItem searchItem, autoItem, allItem, prevPage, nextPage;
	BaseDualTextMenuItem status, pageInfo;

public:
	LocalCheatsView(ViewAttachParams attach, DelegateFunc<void()> onChanged_):
		TableView{"本地金手指", attach, items},
		onChanged{onChanged_},
		searchItem
		{
			"搜索游戏名…", attach,
			[this](const Input::Event& e)
			{
				pushAndShowNewCollectTextInputView(attachParams(), e, "输入游戏名（可用中文）", keyword.c_str(),
					[this](CollectTextInputView& view, const char* str)
					{
						if(!str)
						{
							view.dismiss();
							return false;
						}
						keyword = str;
						results = db.search(keyword);
						mode = Mode::search;
						page = 0;
						reload();
						if(results.empty())
							app().postMessage(true, "没有找到相关游戏");
						view.dismiss();
						return false;
					});
			}
		},
		autoItem
		{
			"自动匹配当前游戏", attach,
			[this]()
			{
				mode = Mode::automatic;
				page = 0;
				results = db.autoMatch(contentMatchName());
				reload();
				if(results.empty())
					app().postMessage(true, "未匹配到游戏，请使用搜索或浏览全部");
			}
		},
		allItem
		{
			"浏览全部游戏", attach,
			[this]()
			{
				mode = Mode::all;
				page = 0;
				selectAllGames();
				reload();
			}
		},
		prevPage
		{
			"← 上一页", attach,
			[this]() { if(page) { page--; reload(); } }
		},
		nextPage
		{
			"下一页 →", attach,
			[this]() { if((page + 1) * perPage < results.size()) { page++; reload(); } }
		},
		status{"金手指库", "", attach},
		pageInfo{"页码", "", attach}
	{
		status.setSelectable(false);
		pageInfo.setSelectable(false);
		db.load(appContext());
		results = db.autoMatch(contentMatchName());
		if(results.empty())
		{
			mode = Mode::all;
			selectAllGames();
		}
		loadItems();
	}

	void loadItems()
	{
		status.set2ndName(std::to_string(db.gameCount()) + " 游戏 / " +
			std::to_string(db.totalCheats()) + " 条");
		size_t start = page * perPage;
		size_t end = std::min(results.size(), start + perPage);
		gameItems.clear();
		if(end > start)
			gameItems.reserve(end - start);
		for(size_t i = start; i < end; i++)
		{
			auto gameIdx = results[i];
			gameItems.emplace_back(db.gameTitle(gameIdx),
				std::to_string(db.gameCheatCount(gameIdx)) + " 条", attachParams(),
				[this](DualTextMenuItem& item, const Input::Event& e) { onSelectGame(size_t(item.id.val), e); },
				MenuItem::Config{.id = int32_t(gameIdx)});
		}
		items.clear();
		items.emplace_back(&searchItem);
		if(system().hasContent())
			items.emplace_back(&autoItem);
		items.emplace_back(&allItem);
		items.emplace_back(&status);
		if(results.size() > perPage)
		{
			pageInfo.set2ndName(std::string{modeName()} + " " + std::to_string(page + 1) + " / " +
				std::to_string((results.size() + perPage - 1) / perPage));
			items.emplace_back(&pageInfo);
			if(page)
				items.emplace_back(&prevPage);
			if(end < results.size())
				items.emplace_back(&nextPage);
		}
		for(auto& g: gameItems)
			items.emplace_back(&g);
	}

protected:
	const char* modeName() const
	{
		switch(mode)
		{
			case Mode::automatic: return "匹配";
			case Mode::search: return "搜索";
			default: return "全部";
		}
	}

	void selectAllGames()
	{
		results.clear();
		results.reserve(db.gameCount());
		for(size_t i = 0; i < db.gameCount(); i++)
			results.push_back(uint32_t(i));
	}

	std::string contentMatchName()
	{
		if(!system().hasContent())
			return {};
		auto name = system().contentDisplayName();
		if(name.empty())
			name = std::string{std::string_view{system().contentName()}};
		return name;
	}

	void onSelectGame(size_t gameIdx, const Input::Event& e)
	{
		if(gameIdx >= db.gameCount())
			return;
		pushAndShow(makeView<LocalCheatGameView>(db.gameTitle(gameIdx),
			db.gameCheats(gameIdx), onChanged), e);
	}

	void reload()
	{
		loadItems();
		resetScroll();
		place();
		postDraw();
	}
};

}
