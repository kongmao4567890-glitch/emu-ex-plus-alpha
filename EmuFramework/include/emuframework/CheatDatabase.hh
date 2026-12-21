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
#include <functional>
#include <memory>
#include <optional>
#include <set>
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
	    u16 nameLen, u16 codeCount, char name[nameLen]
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
			size_t codeCount = readU16(pos + 2);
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

// The system's edit box (it has a cursor and the Chinese keyboard's word
// suggestions), or the app's own one-line box where there is none
inline void askCheatKeyword(View &v, const char *title, std::string_view initial,
	std::function<void(std::string)> onText, const Input::Event &e)
{
	if(v.appContext().inputText(title, "", initial, false,
		[onText](ApplicationContext, std::optional<std::string> text)
		{
			if(text)
				onText(std::move(*text));
		}))
		return;
	pushAndShowNewCollectTextInputView(v.attachParams(), e, title, std::string{initial}.c_str(),
		// the delegate only holds two pointers
		[cb = std::make_shared<std::function<void(std::string)>>(std::move(onText))](CollectTextInputView &view, const char *str)
		{
			if(str && *cb)
				(*cb)(str);
			view.dismiss();
			return false;
		});
}

// Shown after picking a game: lists its cheats and imports them into the emulator.
// Consecutive cheats named "分组：选项" (item / character / stage pickers from
// the Chinese cheat packs, often hundreds of values per slot) collapse into one
// row that opens its own list, since only one option of a picker makes sense.
class LocalCheatGameView : public TableView, public EmuAppHelper
{
protected:
	static constexpr size_t perPage = 300;
	static constexpr size_t minGroupSize = 3;
	static constexpr std::string_view optionSep{"\xEF\xBC\x9A"}; // full-width colon

	struct Row
	{
		size_t start{}, count{};
		std::string label;
	};

	DelegateFunc<void()> onChanged;
	// every cheat of the game, and the ones shown (all, or those matching the search)
	std::vector<CheatDatabase::Entry> allEntries, entries;
	std::string filter;
	// names of the cheats already in the emulator's list
	std::set<std::string, std::less<>> added;
	std::vector<Row> rows;
	std::vector<MenuItem*> items;
	std::vector<DualTextMenuItem> cheatItems;
	size_t page{};
	size_t singles{};
	bool isPicker{};
	TextMenuItem searchItem, clearSearch, importAll, prevPage, nextPage;
	BaseDualTextMenuItem pageInfo;

public:
	LocalCheatGameView(ViewAttachParams attach, std::string_view title,
		std::vector<CheatDatabase::Entry> entries_, DelegateFunc<void()> onChanged_,
		bool isPicker_ = false):
		TableView{std::string{title}, attach, items},
		onChanged{onChanged_},
		allEntries{std::move(entries_)},
		isPicker{isPicker_},
		searchItem
		{
			"搜索金手指…", attach,
			[this](const Input::Event& e)
			{
				askCheatKeyword(*this, "搜索金手指（如：无敌、金钱、HP）", filter,
					[this](std::string str) { applyFilter(std::move(str)); }, e);
			}
		},
		clearSearch
		{
			"清除搜索，显示全部", attach,
			[this]() { applyFilter({}); }
		},
		importAll
		{
			"全部导入", attach,
			[this](const Input::Event& e)
			{
				pushAndShowModal(makeView<YesNoAlertView>(filter.size() ? "导入搜索找到的金手指？\n（导入后默认关闭，按需开启）" : singles == entries.size() ?
					"导入本游戏的全部金手指？\n（导入后默认关闭，按需开启）" : "导入本游戏的全部金手指？\n（导入后默认关闭，按需开启；选项组需进入后单独选择）",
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
			[this]() { if((page + 1) * perPage < rows.size()) { page++; reload(); } }
		},
		pageInfo{"页码", "", attach}
	{
		pageInfo.setSelectable(false);
		entries = allEntries;
		collectAdded();
		buildRows();
		loadItems();
	}

	void onShow() override
	{
		TableView::onShow();
		// a picker opened from here may have added some
		collectAdded();
		loadItems();
		place();
	}

	// Matches ignoring case, spaces and punctuation; a group's name matching
	// keeps all its options, otherwise only the options that match
	void applyFilter(std::string kw)
	{
		filter = std::move(kw);
		auto key = CheatDatabase::normalize(filter);
		if(key.empty())
		{
			filter.clear();
			entries = allEntries;
		}
		else
		{
			entries.clear();
			for(auto &e: allEntries)
			{
				if(CheatDatabase::normalize(e.name).find(key) != std::string::npos)
					entries.push_back(e);
			}
			if(entries.empty())
				app().postMessage(true, "没有找到包含「" + filter + "」的金手指");
		}
		page = 0;
		buildRows();
		reload();
	}

	void collectAdded()
	{
		added.clear();
		if(!system().hasContent())
			return;
		system().forEachCheat([this](Cheat&, std::string_view name)
		{
			added.emplace(name);
			return true;
		});
	}

	bool isAdded(const CheatDatabase::Entry& entry)
	{
		return added.contains(cheatName(entry.name));
	}

	static std::string_view groupOf(std::string_view name)
	{
		auto pos = name.find(optionSep);
		if(pos == std::string_view::npos || pos == 0)
			return {};
		return name.substr(0, pos);
	}

	void buildRows()
	{
		rows.clear();
		singles = 0;
		for(size_t i = 0; i < entries.size();)
		{
			auto group = isPicker ? std::string_view{} : groupOf(entries[i].name);
			size_t j = i + 1;
			if(group.size())
			{
				while(j < entries.size() && groupOf(entries[j].name) == group)
					j++;
			}
			if(group.size() && j - i >= minGroupSize)
			{
				rows.push_back(Row{i, j - i, std::string{group}});
			}
			else
			{
				for(size_t k = i; k < j; k++)
				{
					std::string_view label{entries[k].name};
					if(isPicker && groupOf(label).size())
						label.remove_prefix(groupOf(label).size() + optionSep.size());
					rows.push_back(Row{k, 1, std::string{label}});
					singles++;
				}
			}
			i = j;
		}
	}

	void loadItems()
	{
		size_t notAdded = 0;
		for(auto &row: rows)
		{
			if(row.count == 1 && !isAdded(entries[row.start]))
				notAdded++;
		}
		importAll.setName(std::string{filter.size() ? "导入找到的" : "全部导入"} + (singles == entries.size() ?
			"（" + std::to_string(notAdded) + " 条）" :
			"（" + std::to_string(notAdded) + " 条，不含选项组）"));
		size_t start = page * perPage;
		size_t end = std::min(rows.size(), start + perPage);
		cheatItems.clear();
		if(end > start)
			cheatItems.reserve(end - start);
		for(size_t i = start; i < end; i++)
		{
			auto& row = rows[i];
			auto info = row.count > 1 ? std::to_string(row.count) + " 项 ›" :
				isAdded(entries[row.start]) ? std::string{"已添加"} :
				std::to_string(entries[row.start].codes.size()) + " 码";
			cheatItems.emplace_back(row.label, std::move(info), attachParams(),
				[this](DualTextMenuItem& item, const Input::Event& e) { onSelectRow(size_t(item.id.val), e); },
				MenuItem::Config{.id = int32_t(i)});
		}
		items.clear();
		if(allEntries.size() > 5)
		{
			searchItem.setName(filter.empty() ? std::string{"搜索金手指…"} :
				"搜索：" + filter + "（找到 " + std::to_string(entries.size()) + " 条）");
			items.emplace_back(&searchItem);
			if(filter.size())
				items.emplace_back(&clearSearch);
		}
		if(!isPicker && singles && notAdded)
			items.emplace_back(&importAll);
		if(rows.size() > perPage)
		{
			pageInfo.set2ndName(std::to_string(page + 1) + " / " +
				std::to_string((rows.size() + perPage - 1) / perPage));
			items.emplace_back(&pageInfo);
			if(page)
				items.emplace_back(&prevPage);
			if(end < rows.size())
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

	void onSelectRow(size_t idx, const Input::Event& e)
	{
		if(idx >= rows.size())
			return;
		auto& row = rows[idx];
		if(row.count > 1)
		{
			std::vector<CheatDatabase::Entry> sub(entries.begin() + row.start,
				entries.begin() + row.start + row.count);
			pushAndShow(makeView<LocalCheatGameView>(row.label, std::move(sub), onChanged, true), e);
			return;
		}
		onSelectCheat(row.start, idx);
	}

	void onSelectCheat(size_t idx, size_t rowIdx)
	{
		if(idx >= entries.size())
			return;
		if(isAdded(entries[idx]))
		{
			app().postMessage(false, std::string{"已在金手指列表中："} + entries[idx].name + "（可在游戏菜单「金手指」里开关）");
			return;
		}
		if(importEntry(entries[idx]))
		{
			added.emplace(cheatName(entries[idx].name));
			// the row tapped is still running its callback: change its text, don't rebuild the rows
			if(rowIdx >= page * perPage && rowIdx - page * perPage < cheatItems.size())
			{
				cheatItems[rowIdx - page * perPage].set2ndName("已添加");
				place();
			}
			postDraw();
			app().postMessage(false, std::string{"已添加并开启："} + entries[idx].name);
			if(onChanged)
				onChanged();
		}
		else
		{
			app().postMessage(true, "该金手指无法导入");
		}
	}

	// Some cores keep the name in a fixed buffer (GBA char[32], GBC 64 bytes,
	// MD 127 bytes); clip on a UTF-8 boundary, putting a picker's option first
	// so clipped names stay distinguishable
	std::string cheatName(std::string_view name)
	{
		auto sys = system().shortSystemName();
		size_t limit = sys == "GBA" ? 30 : sys == "GB" ? 60 : 120;
		std::string out{name};
		if(out.size() <= limit)
			return out;
		if(auto group = groupOf(name); group.size())
		{
			auto option = name.substr(group.size() + optionSep.size());
			out = std::string{option} + "\xC2\xB7" + std::string{group};
		}
		out.resize(limit);
		size_t lead = out.size();
		while(lead && (static_cast<unsigned char>(out[lead - 1]) & 0xC0) == 0x80)
			lead--;
		if(lead)
		{
			auto c = static_cast<unsigned char>(out[lead - 1]);
			size_t len = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
			if(lead - 1 + len > out.size())
				out.resize(lead - 1);
		}
		return out;
	}

	bool importEntry(const CheatDatabase::Entry& entry, bool enable = true)
	{
		if(entry.codes.empty())
			return false;
		auto name = cheatName(entry.name);
		Cheat* cheat{};
		// "all items" cheats carry 1000+ codes: don't let the core save and
		// rebuild its cheat state after every one of them
		system().deferCheatWrites = true;
		for(const auto& code: entry.codes)
		{
			if(!cheat)
			{
				cheat = system().newCheat(app(), name.c_str(), {code.text.c_str(), code.flags});
				if(!cheat && code.flags)
				{
					// retry with the alternate format for cores treating flags as a hint
					cheat = system().newCheat(app(), name.c_str(), {code.text.c_str(), 0});
				}
			}
			else
			{
				if(!system().addCheatCode(app(), cheat, {code.text.c_str(), code.flags}) && code.flags)
					system().addCheatCode(app(), cheat, {code.text.c_str(), 0});
			}
		}
		system().deferCheatWrites = false;
		if(!cheat)
			return false;
		// some cores create cheats switched on, so always set the state; this
		// also saves the cheat file once for the whole entry
		system().setCheatEnabled(*cheat, enable);
		return true;
	}

	void doImportAll()
	{
		int count = 0;
		for(const auto& row: rows)
		{
			// added switched off: a game's list often holds alternative versions
			// of the same cheat that fight each other when all run at once
			if(row.count == 1 && !isAdded(entries[row.start]) && importEntry(entries[row.start], false))
				count++;
		}
		collectAdded();
		loadItems();
		place();
		postDraw();
		app().postMessage(false, "已添加 " + std::to_string(count) + " 个金手指（默认关闭，请在金手指菜单中开启需要的项）");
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
			// titles like "中文名 ｜ English (Japan) ｜ 日本語" run past the row's right
			// edge, so the count goes after the first part instead of over the end
			std::string title{db.gameTitle(gameIdx)};
			auto count = "（" + std::to_string(db.gameCheatCount(gameIdx)) + " 条）";
			if(auto sep = title.find(" ｜ "); sep != std::string::npos)
				title.insert(sep, count);
			else
				title += count;
			gameItems.emplace_back(std::move(title), "", attachParams(),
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
		// the header only fits the first part of "中文名 ｜ English ｜ 日本語"
		auto title = db.gameTitle(gameIdx);
		title = title.substr(0, title.find(" ｜ "));
		pushAndShow(makeView<LocalCheatGameView>(title,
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
