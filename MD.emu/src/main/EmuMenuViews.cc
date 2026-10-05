/*  This file is part of MD.emu.

	MD.emu is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	MD.emu is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with MD.emu.  If not, see <http://www.gnu.org/licenses/> */

#include "genplus-config.h"
#include "input.h"
#include "system.h"
#include "io_ctrl.h"
#include "vdp_ctrl.h"
import system;
import emuex;
import imagine;
import std;

namespace EmuEx
{

using namespace IG;
using MainAppHelper = EmuAppHelperBase<MainApp>;

class ConsoleOptionView : public TableView, public MainAppHelper
{
	BoolMenuItem sixButtonPad
	{
		"6 键手柄", attachParams(),
		(bool)system().option6BtnPad,
		[this](BoolMenuItem &item, View &, Input::Event e)
		{
			system().sessionOptionSet();
			system().option6BtnPad = item.flipBoolValue(*this);
			system().setupInput(app());
		}
	};

	BoolMenuItem multitap
	{
		"四人适配器", attachParams(),
		(bool)system().optionMultiTap,
		[this](BoolMenuItem &item, View &, Input::Event e)
		{
			system().optionMultiTap = item.flipBoolValue(*this);
			system().setupInput(app());
		}
	};

	constexpr const char *inputSystemName(int system)
	{
		switch(system)
		{
			case SYSTEM_MENACER: return "Menacer 光枪";
			case SYSTEM_JUSTIFIER: return "Justifier 光枪";
		}
		return "手柄";
	}

	TextMenuItem inputPortsItem[4]
	{
		{"自动",      attachParams(), setInputPortsDel(-1, -1), {.id = -1}},
		{"手柄",     attachParams(), setInputPortsDel(SYSTEM_MD_GAMEPAD, SYSTEM_MD_GAMEPAD), {.id = SYSTEM_MD_GAMEPAD}},
		{"Menacer 光枪", attachParams(), setInputPortsDel(SYSTEM_MD_GAMEPAD, SYSTEM_MENACER),    {.id = SYSTEM_MENACER}},
		{"Justifier 光枪", attachParams(), setInputPortsDel(SYSTEM_MD_GAMEPAD, SYSTEM_JUSTIFIER),  {.id = SYSTEM_JUSTIFIER}},
	};

	MultiChoiceMenuItem inputPorts
	{
		"输入端口", attachParams(),
		MenuId{system().mdInputPortDev[1]},
		inputPortsItem,
		{
			.onSetDisplayString = [this](auto idx, Gfx::Text &t)
			{
				t.resetString(inputSystemName(input.system[1]));
				return true;
			}
		},
	};

	TextMenuItem::SelectDelegate setInputPortsDel(int8_t port1, int8_t port2)
	{
		return [this, port1, port2]()
		{
			system().sessionOptionSet();
			system().optionInputPort1 = system().mdInputPortDev[0] = port1;
			system().optionInputPort2 = system().mdInputPortDev[1] = port2;
			system().setupInput(app());
		};
	}

	TextMenuItem videoSystemItem[3]
	{
		{"自动", attachParams(), [this](Input::Event e){ setVideoSystem(0, e); }},
		{"NTSC", attachParams(), [this](Input::Event e){ setVideoSystem(1, e); }},
		{"PAL", attachParams(),  [this](Input::Event e){ setVideoSystem(2, e); }},
	};

	MultiChoiceMenuItem videoSystem
	{
		"视频系统", attachParams(),
		system().optionVideoSystem.value(),
		videoSystemItem,
		{
			.onSetDisplayString = [](auto idx, Gfx::Text& t)
			{
				if(idx == 0)
				{
					t.resetString(vdp_pal ? "PAL" : "NTSC");
					return true;
				}
				return false;
			}
		},
	};

	void setVideoSystem(int val, Input::Event e)
	{
		system().sessionOptionSet();
		system().optionVideoSystem = val;
		app().promptSystemReloadDueToSetOption(attachParams(), e);
	}

	TextMenuItem regionItem[4]
	{
		{"自动",   attachParams(), [this](Input::Event e){ setRegion(0, e); }},
		{"美国",   attachParams(), [this](Input::Event e){ setRegion(1, e); }},
		{"欧洲", attachParams(), [this](Input::Event e){ setRegion(2, e); }},
		{"日本",  attachParams(), [this](Input::Event e){ setRegion(3, e); }},
	};

	MultiChoiceMenuItem region
	{
		"游戏区域", attachParams(),
		std::min((int)config.region_detect, 4),
		regionItem,
		{
			.onSetDisplayString = [](auto idx, Gfx::Text& t)
			{
				if(idx == 0)
				{
					auto regionStr = [](unsigned region)
					{
						switch(region)
						{
							case REGION_USA: return "美国";
							case REGION_EUROPE: return "欧洲";
							default: return "日本";
						}
					};
					t.resetString(regionStr(region_code));
					return true;
				}
				return false;
			}
		}
	};

	void setRegion(int val, Input::Event e)
	{
		system().sessionOptionSet();
		system().optionRegion = val;
		app().promptSystemReloadDueToSetOption(attachParams(), e);
	}

	// Charges the 68000 fewer master clocks per instruction, so more of them
	// fit in a scanline: takes out slowdown in busy scenes; timing-sensitive
	// games may misbehave. Applies at once.
	TextMenuItem cpuOverclockItem[12]
	{
		{"100%（默认）", attachParams(), {.id = 100}},
		{"125%", attachParams(), {.id = 125}},
		{"150%", attachParams(), {.id = 150}},
		{"175%", attachParams(), {.id = 175}},
		{"200%", attachParams(), {.id = 200}},
		{"250%", attachParams(), {.id = 250}},
		{"300%", attachParams(), {.id = 300}},
		{"400%", attachParams(), {.id = 400}},
		{"500%", attachParams(), {.id = 500}},
		{"600%", attachParams(), {.id = 600}},
		{"800%", attachParams(), {.id = 800}},
		{"1000%", attachParams(), {.id = 1000}},
	};

	MultiChoiceMenuItem cpuOverclock
	{
		"68000 CPU 超频", attachParams(),
		MenuId{system().optionCpuOverclock.value()},
		cpuOverclockItem,
		{
			.defaultItemOnSelect = [this](TextMenuItem &item) { system().setCpuOverclock(item.id.val); }
		}
	};

	StaticArrayList<MenuItem*, 6> item;

public:
	ConsoleOptionView(ViewAttachParams attach):
		TableView
		{
			"主机选项",
			attach,
			item
		}
	{
		if(system_hw != SYSTEM_PBC)
		{
			item.emplace_back(&inputPorts);
			item.emplace_back(&sixButtonPad);
			item.emplace_back(&multitap);
			item.emplace_back(&cpuOverclock);
		}
		item.emplace_back(&videoSystem);
		item.emplace_back(&region);
	}
};

class CustomSystemActionsView : public SystemActionsView
{
private:
	TextMenuItem options
	{
		"主机选项", attachParams(),
		[this](TextMenuItem &, View &, Input::Event e)
		{
			if(system().hasContent())
			{
				pushAndShow(makeView<ConsoleOptionView>(), e);
			}
		}
	};

public:
	CustomSystemActionsView(ViewAttachParams attach): SystemActionsView{attach, true}
	{
		item.emplace_back(&options);
		loadStandardItems();
	}
};

class CustomAudioOptionView : public AudioOptionView, public MainAppHelper
{
	using MainAppHelper::system;

	BoolMenuItem smsFM
	{
		"MarkIII FM 音频单元", attachParams(),
		(bool)system().optionSmsFM,
		[this](BoolMenuItem &item, View &, Input::Event e)
		{
			system().optionSmsFM = item.flipBoolValue(*this);
			config_ym2413_enabled = system().optionSmsFM;
		}
	};

public:
	CustomAudioOptionView(ViewAttachParams attach, EmuAudio& audio): AudioOptionView{attach, audio, true}
	{
		loadStockItems();
		item.emplace_back(&smsFM);
	}
};

class CustomSystemOptionView : public SystemOptionView, public MainAppHelper
{
	using MainAppHelper::app;
	using MainAppHelper::system;

	BoolMenuItem bigEndianSram
	{
		"使用大端 SRAM", attachParams(),
		(bool)system().optionBigEndianSram,
		[this](BoolMenuItem &item, Input::Event e)
		{
			app().pushAndShowModalView(makeView<YesNoAlertView>(
				"警告：此选项会更改 SRAM 存档文件格式。开启后可与其他模拟器（如 Gens）兼容。使用错误设置加载的 SRAM 将会损坏。",
				YesNoAlertView::Delegates{.onYes = [this]{ system().optionBigEndianSram = bigEndianSram.flipBoolValue(*this); }}), e);
		}
	};

public:
	CustomSystemOptionView(ViewAttachParams attach): SystemOptionView{attach, true}
	{
		loadStockItems();
		item.emplace_back(&bigEndianSram);
	}
};

class CustomFilePathOptionView : public FilePathOptionView, public MainAppHelper
{
	using MainAppHelper::app;
	using MainAppHelper::system;

	TextMenuItem cheatsPath
	{
		cheatsMenuName(appContext(), system().cheatsDir), attachParams(),
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<UserPathSelectView>("金手指", system().userPath(system().cheatsDir),
				[this](CStringView path)
				{
					logMsg("set cheats path:%s", path.data());
					system().cheatsDir = path;
					cheatsPath.compile(cheatsMenuName(appContext(), path));
				}), e);
		}
	};

	#ifndef NO_SCD
	static constexpr std::string_view biosHeadingStr[3]
	{
		"美国 CD BIOS",
		"日本 CD BIOS",
		"欧洲 CD BIOS"
	};

	static int8_t regionCodeToIdx(uint8_t region)
	{
		switch(region)
		{
			default: return 0;
			case REGION_JAPAN_NTSC: return 1;
			case REGION_EUROPE: return 2;
		}
	}

	FS::PathString &pathFromRegion(uint8_t region)
	{
		switch(region)
		{
			default: return system().cdBiosUSAPath;
			case REGION_JAPAN_NTSC: return system().cdBiosJpnPath;
			case REGION_EUROPE: return system().cdBiosEurPath;
		}
	}

	TextMenuItem cdBiosPath[3]
	{
		{biosMenuEntryStr(REGION_USA, pathFromRegion(REGION_USA)),               attachParams(), setCDBiosPathDel(REGION_USA)},
		{biosMenuEntryStr(REGION_JAPAN_NTSC, pathFromRegion(REGION_JAPAN_NTSC)), attachParams(), setCDBiosPathDel(REGION_JAPAN_NTSC)},
		{biosMenuEntryStr(REGION_EUROPE, pathFromRegion(REGION_EUROPE)),         attachParams(), setCDBiosPathDel(REGION_EUROPE)}
	};

	std::string biosMenuEntryStr(uint8_t region, CStringView path) const
	{
		auto regionStr = biosHeadingStr[regionCodeToIdx(region)];
		return std::format("{}: {}", regionStr, appContext().fileUriDisplayName(path));
	}

	TextMenuItem::SelectDelegate setCDBiosPathDel(uint8_t region)
	{
		return [this, region](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<DataFileSelectView<>>(biosHeadingStr[regionCodeToIdx(region)],
				app().validSearchPath(FS::dirnameUri(pathFromRegion(region))),
				[this, region](CStringView path, FS::file_type type)
				{
					auto idx = regionCodeToIdx(region);
					pathFromRegion(region) = path;
					logMsg("set bios:%d to path:%s", idx, pathFromRegion(region).data());
					cdBiosPath[idx].compile(biosMenuEntryStr(region, path));
					return true;
				}, hasMDExtension), e);
		};
	}
	#endif

	public:
	CustomFilePathOptionView(ViewAttachParams attach): FilePathOptionView{attach, true}
	{
		loadStockItems();
		item.emplace_back(&cheatsPath);
		#ifndef NO_SCD
		for(auto i: iotaCount(3))
		{
			item.emplace_back(&cdBiosPath[i]);
		}
		#endif
	}
};

static auto codePromptString()
{
	return emuSystemIs16Bit() ? "输入 xxxx-xxxx (GG) 或 xxxxxx:xxxx (AR) 代码"
		: "输入 xxx-xxx-xxx (GG) 或 xxxxxx:xx (AR) 代码";
}

static auto editCodePromptString()
{
	return emuSystemIs16Bit() ? "输入 xxxx-xxxx (GG) 或 xxxxxx:xxxx (AR) 代码，或留空删除"
		: "输入 xxx-xxx-xxx (GG) 或 xxxxxx:xx (AR) 代码，或留空删除";
}

class EditCheatView : public BaseEditCheatView
{
public:
	EditCheatView(ViewAttachParams attach, Cheat& cheat, BaseEditCheatsView& editCheatsView):
		BaseEditCheatView
		{
			"编辑金手指",
			attach,
			cheat,
			editCheatsView
		},
		addCode
		{
			"添加其他代码", attach,
			[this](const Input::Event& e) { addNewCheatCode(codePromptString(), e); }
		}
	{
		loadItems();
	}

	void loadItems()
	{
		codes.clear();
		for(auto& c: cheatPtr->codes)
		{
			codes.emplace_back("代码", c.text, attachParams(), [this, &c](const Input::Event& e)
			{
				pushAndShowNewCollectValueInputView<const char*, ScanValueMode::AllowBlank>(attachParams(), e, editCodePromptString(), c.text,
					[this, &c](CollectTextInputView&, auto str) { return modifyCheatCode(c, {str}); });
			});
		};
		items.clear();
		items.emplace_back(&name);
		for(auto& c: codes)
		{
			items.emplace_back(&c);
		}
		items.emplace_back(&addCode);
		items.emplace_back(&remove);
	}

private:
	TextMenuItem addCode;
};

class EditCheatsView : public BaseEditCheatsView
{
public:
	EditCheatsView(ViewAttachParams attach, CheatsView& cheatsView):
		BaseEditCheatsView
		{
			attach,
			cheatsView,
			[this](ItemMessage msg) -> ItemReply
			{
				return msg.visit(overloaded
				{
					[&](const ItemsMessage &m) -> ItemReply { return 2 + cheats.size(); },
					[&](const GetItemMessage &m) -> ItemReply
					{
						switch(m.idx)
						{
							case 0: return &addCode;
							case 1: return &batchAdd;
							default: return &cheats[m.idx - 2];
						}
					},
				});
			}
		},
		addCode
		{
			"添加 Game Genie / Action Replay 代码", attach,
			[this](const Input::Event& e) { addNewCheat(codePromptString(), e); }
		},
		batchAdd
		{
			"批量添加金手指", attachParams(),
			[this](const Input::Event& e)
			{
				pushAndShowNewCollectTextInputView(attachParams(), e,
					"格式：名称| 换行 代码（每行一个，支持 GG/AR）", "",
					[this](CollectTextInputView& view, const char* str)
					{
						auto& sys = static_cast<MdSystem&>(system());
						int count = sys.batchAddCheats(app(), str);
						if(count > 0)
						{
							auto msg = std::format("成功添加 {} 个金手指", count);
							app().postMessage(false, msg.c_str());
							onCheatsChanged();
							view.dismiss();
							return false;
						}
						else
						{
							app().postMessage(true, "未添加任何金手指，请检查格式");
							return true;
						}
					});
			}
		} {};

private:
	TextMenuItem addCode;
	TextMenuItem batchAdd;
};

std::unique_ptr<View> EmuApp::makeCustomView(ViewAttachParams attach, ViewID id)
{
	switch(id)
	{
		case ViewID::AUDIO_OPTIONS: return std::make_unique<CustomAudioOptionView>(attach, audio);
		case ViewID::SYSTEM_ACTIONS: return std::make_unique<CustomSystemActionsView>(attach);
		case ViewID::SYSTEM_OPTIONS: return std::make_unique<CustomSystemOptionView>(attach);
		case ViewID::FILE_PATH_OPTIONS: return std::make_unique<CustomFilePathOptionView>(attach);
		default: return nullptr;
	}
}

std::unique_ptr<View> AppMeta::makeEditCheatsView(ViewAttachParams attach, CheatsView& view) { return std::make_unique<EditCheatsView>(attach, view); }
std::unique_ptr<View> AppMeta::makeEditCheatView(ViewAttachParams attach, Cheat& c, BaseEditCheatsView& baseView) { return std::make_unique<EditCheatView>(attach, c, baseView); }

}
