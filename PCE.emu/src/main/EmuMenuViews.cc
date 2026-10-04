/*  This file is part of PCE.emu.

	PCE.emu is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	PCE.emu is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with PCE.emu.  If not, see <http://www.gnu.org/licenses/> */

import system;
import emuex;
import imagine;
import std;

namespace EmuEx
{

using namespace IG;
using MainAppHelper = EmuAppHelperBase<MainApp>;

constexpr std::string_view pceFastText{"pce_fast（默认，通用）"};
constexpr std::string_view pceText{"pce（更高精度，更高功耗）"};
constexpr std::string_view changeEmuCoreText{"确定更改模拟核心？注意不同核心的即时存档不兼容。"};

class ConsoleOptionView : public TableView, public MainAppHelper
{
	BoolMenuItem sixButtonPad
	{
		"6 键手柄", attachParams(),
		(bool)system().option6BtnPad,
		[this](BoolMenuItem &item, const Input::Event &e)
		{
			system().sessionOptionSet();
			system().option6BtnPad = item.flipBoolValue(*this);
			set6ButtonPadEnabled(app(), system().option6BtnPad);
		}
	};

	BoolMenuItem arcadeCard
	{
		"街机卡", attachParams(),
		(bool)system().optionArcadeCard,
		[this](BoolMenuItem &item, const Input::Event &e)
		{
			system().sessionOptionSet();
			system().optionArcadeCard = item.flipBoolValue(*this);
			app().promptSystemReloadDueToSetOption(attachParams(), e);
		}
	};

	// pce_fast runs the HuC6280 this many times faster: shooters lose their
	// slowdown; timing-sensitive games may misbehave. Read when a game loads.
	TextMenuItem cpuOverclockItem[8]
	{
		{"1 倍（默认）", attachParams(), {.id = 1}},
		{"2 倍", attachParams(), {.id = 2}},
		{"3 倍", attachParams(), {.id = 3}},
		{"4 倍", attachParams(), {.id = 4}},
		{"5 倍", attachParams(), {.id = 5}},
		{"6 倍", attachParams(), {.id = 6}},
		{"7 倍", attachParams(), {.id = 7}},
		{"8 倍", attachParams(), {.id = 8}},
	};

	MultiChoiceMenuItem cpuOverclock
	{
		"CPU 超频（pce_fast 核心）", attachParams(),
		MenuId{system().optionCpuOverclock.value()},
		cpuOverclockItem,
		{
			.defaultItemOnSelect = [this](TextMenuItem &item, const Input::Event &e)
			{
				system().sessionOptionSet();
				system().optionCpuOverclock = item.id.val;
				app().promptSystemReloadDueToSetOption(attachParams(), e);
			}
		}
	};

	TextHeadingMenuItem videoHeading{"视频", attachParams()};

	TextMenuItem visibleVideoLinesItem[5]
	{
		{"11+224", attachParams(), setVisibleVideoLinesDel(11, 234)},
		{"18+224", attachParams(), setVisibleVideoLinesDel(18, 241)},
		{"4+232",  attachParams(), setVisibleVideoLinesDel(4, 235)},
		{"3+239",  attachParams(), setVisibleVideoLinesDel(3, 241)},
		{"0+242",  attachParams(), setVisibleVideoLinesDel(0, 241)},
	};

	MultiChoiceMenuItem visibleVideoLines
	{
		"可见扫描线", attachParams(),
		[this]()
		{
			switch(system().visibleLines.first)
			{
				default: return 0;
				case 18: return 1;
				case 4: return 2;
				case 3: return 3;
				case 0: return 4;
			}
		}(),
		visibleVideoLinesItem
	};

	TextMenuItem::SelectDelegate setVisibleVideoLinesDel(uint8_t startLine, uint8_t endLine)
	{
		return [=, this]() { system().setVisibleLines({startLine, endLine}); };
	}

	TextMenuItem emuCoreItems[3]
	{
		{"自动",      attachParams(), setEmuCoreDel(), {.id = EmuCore::Auto}},
		{pceFastText, attachParams(), setEmuCoreDel(), {.id = EmuCore::Fast}},
		{pceText,     attachParams(), setEmuCoreDel(), {.id = EmuCore::Accurate}},
	};

	MultiChoiceMenuItem emuCore
	{
		"模拟核心", attachParams(),
		MenuId{system().core},
		emuCoreItems,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				t.resetString(asModuleString(system().resolvedCore()));
				return true;
			}
		},
	};

	TextMenuItem::SelectDelegate setEmuCoreDel()
	{
		return [this](TextMenuItem &item, const Input::Event &e)
		{
			auto c = EmuCore(item.id.val);
			if(c == system().core)
				return true;
			pushAndShowModal(makeView<YesNoAlertView>(changeEmuCoreText,
				YesNoAlertView::Delegates
				{
					.onYes = [this, c](const Input::Event &e)
					{
						system().sessionOptionSet();
						system().core = c;
						emuCore.setSelected(MenuId{c});
						dismissPrevious();
						app().promptSystemReloadDueToSetOption(attachParams(), e);
					}
				}), e, false);
			return false;
		};
	}

	std::array<MenuItem*, 6> menuItem
	{
		&sixButtonPad,
		&arcadeCard,
		&cpuOverclock,
		&emuCore,
		&videoHeading,
		&visibleVideoLines,
	};

public:
	ConsoleOptionView(ViewAttachParams attach):
		TableView
		{
			"主机选项",
			attach,
			menuItem
		}
	{}
};

class CustomSystemActionsView : public SystemActionsView
{
private:
	TextMenuItem options
	{
		"主机选项", attachParams(),
		[this](Input::Event e) { pushAndShow(makeView<ConsoleOptionView>(), e); }
	};

public:
	CustomSystemActionsView(ViewAttachParams attach): SystemActionsView{attach, true}
	{
		item.emplace_back(&options);
		loadStandardItems();
	}
};

class CustomFilePathOptionView : public FilePathOptionView, public MainAppHelper
{
	using MainAppHelper::app;
	using MainAppHelper::system;

	TextMenuItem sysCardPath
	{
		biosMenuEntryStr(system().sysCardPath), attachParams(),
		[this](Input::Event e)
		{
			pushAndShow(makeViewWithName<DataFileSelectView<>>("系统卡",
				app().validSearchPath(FS::dirnameUri(system().sysCardPath)),
				[this](CStringView path, FS::file_type type)
				{
					system().sysCardPath = path;
					PceSystem::log.info("set system card:{}", system().sysCardPath);
					sysCardPath.compile(biosMenuEntryStr(path));
					return true;
				}, hasHuCardExtension), e);
		}
	};

	std::string biosMenuEntryStr(std::string_view path) const
	{
		return std::format("系统卡：{}", appContext().fileUriDisplayName(path));
	}

public:
	CustomFilePathOptionView(ViewAttachParams attach): FilePathOptionView{attach, true}
	{
		loadStockItems();
		item.emplace_back(&sysCardPath);
	}
};

class CustomVideoOptionView : public VideoOptionView, public MainAppHelper
{
	using MainAppHelper::app;
	using MainAppHelper::system;

	BoolMenuItem spriteLimit
	{
		"精灵数量限制", attachParams(),
		!system().noSpriteLimit,
		[this](BoolMenuItem &item) { system().setNoSpriteLimit(!item.flipBoolValue(*this)); }
	};

	TextMenuItem visibleVideoLinesItem[5]
	{
		{"11+224", attachParams(), setVisibleVideoLinesDel(11, 234)},
		{"18+224", attachParams(), setVisibleVideoLinesDel(18, 241)},
		{"4+232",  attachParams(), setVisibleVideoLinesDel(4, 235)},
		{"3+239",  attachParams(), setVisibleVideoLinesDel(3, 241)},
		{"0+242",  attachParams(), setVisibleVideoLinesDel(0, 241)},
	};

	MultiChoiceMenuItem visibleVideoLines
	{
		"默认可见扫描线", attachParams(),
		[this]()
		{
			switch(system().defaultVisibleLines.first)
			{
				default: return 0;
				case 18: return 1;
				case 4: return 2;
				case 3: return 3;
				case 0: return 4;
			}
		}(),
		visibleVideoLinesItem
	};

	TextMenuItem::SelectDelegate setVisibleVideoLinesDel(uint8_t startLine, uint8_t endLine)
	{
		return [=, this]() { system().defaultVisibleLines = {startLine, endLine}; };
	}

	BoolMenuItem correctLineAspect
	{
		"修正扫描线宽高比", attachParams(),
		system().correctLineAspect,
		[this](BoolMenuItem &item)
		{
			system().correctLineAspect = item.flipBoolValue(*this);
			app().viewController().placeEmuViews();
		}
	};

public:
	CustomVideoOptionView(ViewAttachParams attach, EmuVideoLayer &layer): VideoOptionView{attach, layer, true}
	{
		loadStockItems();
		item.emplace_back(&systemSpecificHeading);
		item.emplace_back(&spriteLimit);
		item.emplace_back(&visibleVideoLines);
		item.emplace_back(&correctLineAspect);
	}
};

class CustomSystemOptionView : public SystemOptionView, public MainAppHelper
{
	using MainAppHelper::system;

	TextMenuItem cdSpeedItem[5]
	{
		{"1x", attachParams(), setCdSpeedDel(), {.id = 1}},
		{"2x", attachParams(), setCdSpeedDel(), {.id = 2}},
		{"4x", attachParams(), setCdSpeedDel(), {.id = 4}},
		{"8x", attachParams(), setCdSpeedDel(), {.id = 8}},
	};

	MultiChoiceMenuItem cdSpeed
	{
		"CD 访问速度", attachParams(),
		MenuId{system().cdSpeed},
		cdSpeedItem
	};

	TextMenuItem::SelectDelegate setCdSpeedDel()
	{
		return [this](TextMenuItem &item) { system().setCdSpeed(item.id); };
	}

	TextMenuItem emuCoreItems[3]
	{
		{"自动",      attachParams(), setEmuCoreDel(), {.id = EmuCore::Auto}},
		{pceFastText, attachParams(), setEmuCoreDel(), {.id = EmuCore::Fast}},
		{pceText,     attachParams(), setEmuCoreDel(), {.id = EmuCore::Accurate}},
	};

	MultiChoiceMenuItem emuCore
	{
		"模拟核心", attachParams(),
		MenuId{system().defaultCore},
		emuCoreItems,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				t.resetString(asModuleString(system().resolvedDefaultCore()));
				return true;
			}
		},
	};

	TextMenuItem::SelectDelegate setEmuCoreDel()
	{
		return [this](TextMenuItem &item, const Input::Event &e)
		{
			auto c = EmuCore(item.id.val);
			if(c == system().defaultCore)
				return true;
			pushAndShowModal(makeView<YesNoAlertView>(changeEmuCoreText,
				YesNoAlertView::Delegates
				{
					.onYes = [this, c]
					{
						system().defaultCore = c;
						emuCore.setSelected(MenuId{c});
						dismissPrevious();
					}
				}), e, false);
			return false;
		};
	}

	BoolMenuItem saveFilenameType = saveFilenameTypeMenuItem(*this, system());

public:
	CustomSystemOptionView(ViewAttachParams attach): SystemOptionView{attach, true}
	{
		loadStockItems();
		item.emplace_back(&emuCore);
		item.emplace_back(&cdSpeed);
		item.emplace_back(&saveFilenameType);
	}
};

class CustomAudioOptionView : public AudioOptionView, public MainAppHelper
{
	using MainAppHelper::system;
	using MainAppHelper::app;

	TextHeadingMenuItem mixer{"混音器", attachParams()};

	struct VolumeTypeDesc
	{
		std::string_view name{};
		size_t idx{};
	};

	static constexpr VolumeTypeDesc desc(VolumeType type)
	{
		switch(type)
		{
			case VolumeType::CDDA: return {"CD-DA 音量", 0};
			case VolumeType::ADPCM: return {"ADPCM 音量", 1};
		}
		unreachable();
	}

	using VolumeChoiceItemArr = std::array<TextMenuItem, 3>;

	VolumeChoiceItemArr volumeLevelChoiceItems(VolumeType type)
	{
		return
		{
			TextMenuItem
			{
				"默认", attachParams(),
				[=, this]() { system().setVolume(type, 100); },
				{.id = 100}
			},
			TextMenuItem
			{
				"关", attachParams(),
				[=, this]() { system().setVolume(type, 0); },
				{.id = 0}
			},
			TextMenuItem
			{
				"自定义", attachParams(),
				[=, this](Input::Event e)
				{
					pushAndShowNewCollectValueRangeInputView<int, 0, 200>(attachParams(), e, "输入 0 到 200", "",
						[=, this](CollectTextInputView&, auto val)
						{
							system().setVolume(type, val);
							volumeLevel[desc(type).idx].setSelected(MenuId{val}, *this);
							dismissPrevious();
							return true;
						});
					return false;
				}, {.id = defaultMenuId}
			}
		};
	}

	std::array<VolumeChoiceItemArr, 2> volumeLevelItem
	{
		volumeLevelChoiceItems(VolumeType::CDDA),
		volumeLevelChoiceItems(VolumeType::ADPCM),
	};

	MultiChoiceMenuItem volumeLevelMenuItem(VolumeType type)
	{
		return
		{
			desc(type).name, attachParams(),
			MenuId{system().volume(type)},
			volumeLevelItem[desc(type).idx],
			{
				.onSetDisplayString = [this, type](auto idx, Gfx::Text &t)
				{
					t.resetString(std::format("{}%", system().volume(type)));
					return true;
				}
			},
		};
	}

	std::array<MultiChoiceMenuItem, 2> volumeLevel
	{
		volumeLevelMenuItem(VolumeType::CDDA),
		volumeLevelMenuItem(VolumeType::ADPCM),
	};

	BoolMenuItem adpcmFilter
	{
		"ADPCM 低通滤波器", attachParams(),
		system().adpcmFilter,
		[this](BoolMenuItem &item) { system().setAdpcmFilter(item.flipBoolValue(*this)); }
	};

public:
	CustomAudioOptionView(ViewAttachParams attach, EmuAudio& audio): AudioOptionView{attach, audio, true}
	{
		loadStockItems();
		item.emplace_back(&adpcmFilter);
		item.emplace_back(&mixer);
		item.emplace_back(&volumeLevel[0]);
		item.emplace_back(&volumeLevel[1]);
	}
};

std::unique_ptr<View> EmuApp::makeCustomView(ViewAttachParams attach, ViewID id)
{
	switch(id)
	{
		case ViewID::SYSTEM_ACTIONS: return std::make_unique<CustomSystemActionsView>(attach);
		case ViewID::AUDIO_OPTIONS: return std::make_unique<CustomAudioOptionView>(attach, audio);
		case ViewID::VIDEO_OPTIONS: return std::make_unique<CustomVideoOptionView>(attach, videoLayer);
		case ViewID::SYSTEM_OPTIONS: return std::make_unique<CustomSystemOptionView>(attach);
		case ViewID::FILE_PATH_OPTIONS: return std::make_unique<CustomFilePathOptionView>(attach);
		default: return nullptr;
	}
}

}
