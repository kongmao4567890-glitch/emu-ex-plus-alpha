/*  This file is part of Snes9x EX.

	Please see COPYING file in root directory for license information. */

#ifndef SNES9X_VERSION_1_4
#include <apu/apu.h>
#include <apu/bapu/snes/snes.hpp>
#include <ppu.h>
#endif
import system;
import emuex;
import imagine;
import std;

namespace EmuEx
{

using namespace IG;
using MainAppHelper = EmuAppHelperBase<MainApp>;

constexpr bool HAS_NSRT = !IS_SNES9X_VERSION_1_4;

#ifndef SNES9X_VERSION_1_4
class CustomAudioOptionView : public AudioOptionView, public MainAppHelper
{
	using MainAppHelper::system;

	void setDSPInterpolation(uint8_t val)
	{
		Snes9xSystem::log.info("set DSP interpolation:{}", val);
		system().optionAudioDSPInterpolation = val;
		SNES::dsp.spc_dsp.interpolation = val;
	}

	TextMenuItem dspInterpolationItem[5]
	{
		{"无",     attachParams(), [this](){ setDSPInterpolation(0); }},
		{"线性",     attachParams(), [this](){ setDSPInterpolation(1); }},
		{"高斯",     attachParams(), [this](){ setDSPInterpolation(2); }},
		{"三次",     attachParams(), [this](){ setDSPInterpolation(3); }},
		{"Sinc",     attachParams(), [this](){ setDSPInterpolation(4); }},
	};

	MultiChoiceMenuItem dspInterpolation
	{
		"DSP 插值", attachParams(),
		system().optionAudioDSPInterpolation.value(),
		dspInterpolationItem
	};

public:
	CustomAudioOptionView(ViewAttachParams attach, EmuAudio &audio): AudioOptionView{attach, audio, true}
	{
		loadStockItems();
		item.emplace_back(&dspInterpolation);
	}
};
#endif

// 超频 / 降频: CPU, SA-1 and (Snes9x 1.6) SuperFX clocks, saved per game
class ClockOptionView : public TableView, public MainAppHelper
{
	enum class Clock : uint8_t { CPU, SA1, SuperFX };
	// Snes9x charges whole master clocks per access (6/8/12 at 100%), and at
	// 600% they're down to 1/1/2: the CPU can't go meaningfully faster
	static constexpr unsigned cpuPresets[]{50, 75, 100, 125, 150, 200, 300, 400, 500, 600};
	// the coprocessors run off a linear cycle budget
	static constexpr unsigned coprocPresets[]{50, 75, 100, 125, 150, 200, 300, 400, 600, 1000};
	static_assert(std::size(cpuPresets) == std::size(coprocPresets));
	static constexpr int customIdx = std::size(cpuPresets);

	static int presetIndex(std::span<const unsigned> presets, unsigned val)
	{
		for(int i = 0; i < (int)presets.size(); i++)
		{
			if(presets[i] == val)
				return i;
		}
		return customIdx;
	}

	static void printClock(Gfx::Text &t, unsigned val)
	{
		// Plain to_string: in the Snes9x 1.43 build, a std::format here (the
		// file's first one there) leaves clang 21 crashing on a later
		// log.info call in this file
		if(val == 100)
			t.resetString("100%（默认）");
		else
			t.resetString(std::to_string(val) + "%");
	}

	bool setClock(Clock c, int val)
	{
		auto &sys = system();
		if(c == Clock::CPU)
		{
			if(!sys.optionCPUClockMultiplier.isValid(val))
				return false;
			sys.sessionOptionSet();
			sys.optionCPUClockMultiplier = val;
			setCPUSpeedMultiplier(val);
			return true;
		}
		if(c == Clock::SA1)
		{
			if(!sys.optionSA1ClockMultiplier.isValid(val))
				return false;
			sys.sessionOptionSet();
			sys.optionSA1ClockMultiplier = val;
			setSA1SpeedMultiplier(val);
			return true;
		}
		#ifndef SNES9X_VERSION_1_4
		if(!sys.optionSuperFXClockMultiplier.isValid(val))
			return false;
		sys.sessionOptionSet();
		sys.optionSuperFXClockMultiplier = val;
		setSuperFXSpeedMultiplier(val);
		return true;
		#else
		return false;
		#endif
	}

	void collectCustom(Clock c, const Input::Event &e)
	{
		pushAndShowNewCollectValueInputView<int>(attachParams(), e,
			c == Clock::CPU ? "输入 25 到 600" : (c == Clock::SuperFX ? "输入 5 到 1000" : "输入 25 到 1000"), "",
			[this, c](CollectTextInputView&, auto val)
			{
				if(val > 0 && setClock(c, val))
				{
					if(c == Clock::CPU)
						cpuClock.setSelected(customIdx, *this);
					else if(c == Clock::SA1)
						sa1Clock.setSelected(customIdx, *this);
					#ifndef SNES9X_VERSION_1_4
					else
						superFXClock.setSelected(customIdx, *this);
					#endif
					dismissPrevious();
					return true;
				}
				app().postErrorMessage("值超出范围");
				return false;
			});
	}

	// Fewer master clocks per memory access, so more CPU instructions fit in a
	// scanline: takes out slowdown in busy scenes, may upset timing-sensitive
	// games
	TextMenuItem cpuClockItem[customIdx + 1]
	{
		{"50%", attachParams(), {.id = 50}},
		{"75%", attachParams(), {.id = 75}},
		{"100%（默认）", attachParams(), {.id = 100}},
		{"125%", attachParams(), {.id = 125}},
		{"150%", attachParams(), {.id = 150}},
		{"200%", attachParams(), {.id = 200}},
		{"300%", attachParams(), {.id = 300}},
		{"400%", attachParams(), {.id = 400}},
		{"500%", attachParams(), {.id = 500}},
		{"600%", attachParams(), {.id = 600}},
		{"自定义", attachParams(), [this](const Input::Event &e) { collectCustom(Clock::CPU, e); return false; }},
	};

	MultiChoiceMenuItem cpuClock
	{
		"CPU", attachParams(),
		presetIndex(cpuPresets, system().optionCPUClockMultiplier),
		cpuClockItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text &t)
			{
				printClock(t, system().optionCPUClockMultiplier);
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item) { setClock(Clock::CPU, item.id.val); }
		}
	};

	TextMenuItem sa1ClockItem[customIdx + 1]
	{
		{"50%", attachParams(), {.id = 50}},
		{"75%", attachParams(), {.id = 75}},
		{"100%（默认）", attachParams(), {.id = 100}},
		{"125%", attachParams(), {.id = 125}},
		{"150%", attachParams(), {.id = 150}},
		{"200%", attachParams(), {.id = 200}},
		{"300%", attachParams(), {.id = 300}},
		{"400%", attachParams(), {.id = 400}},
		{"600%", attachParams(), {.id = 600}},
		{"1000%", attachParams(), {.id = 1000}},
		{"自定义", attachParams(), [this](const Input::Event &e) { collectCustom(Clock::SA1, e); return false; }},
	};

	MultiChoiceMenuItem sa1Clock
	{
		"SA-1 协处理器", attachParams(),
		presetIndex(coprocPresets, system().optionSA1ClockMultiplier),
		sa1ClockItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text &t)
			{
				printClock(t, system().optionSA1ClockMultiplier);
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item) { setClock(Clock::SA1, item.id.val); }
		}
	};

	#ifndef SNES9X_VERSION_1_4
	TextMenuItem superFXClockItem[customIdx + 1]
	{
		{"50%", attachParams(), {.id = 50}},
		{"75%", attachParams(), {.id = 75}},
		{"100%（默认）", attachParams(), {.id = 100}},
		{"125%", attachParams(), {.id = 125}},
		{"150%", attachParams(), {.id = 150}},
		{"200%", attachParams(), {.id = 200}},
		{"300%", attachParams(), {.id = 300}},
		{"400%", attachParams(), {.id = 400}},
		{"600%", attachParams(), {.id = 600}},
		{"1000%", attachParams(), {.id = 1000}},
		{"自定义", attachParams(), [this](const Input::Event &e) { collectCustom(Clock::SuperFX, e); return false; }},
	};

	MultiChoiceMenuItem superFXClock
	{
		"SuperFX 协处理器", attachParams(),
		presetIndex(coprocPresets, system().optionSuperFXClockMultiplier),
		superFXClockItem,
		{
			.onSetDisplayString = [this](auto, Gfx::Text &t)
			{
				printClock(t, system().optionSuperFXClockMultiplier);
				return true;
			},
			.defaultItemOnSelect = [this](TextMenuItem &item) { setClock(Clock::SuperFX, item.id.val); }
		}
	};
	#endif

	std::array<MenuItem*, IS_SNES9X_VERSION_1_4 ? 2 : 3> menuItem
	{
		&cpuClock,
		&sa1Clock,
		#ifndef SNES9X_VERSION_1_4
		&superFXClock,
		#endif
	};

public:
	ClockOptionView(ViewAttachParams attach):
		TableView
		{
			"超频 / 降频",
			attach,
			menuItem
		}
	{}
};

class ConsoleOptionView : public TableView, public MainAppHelper
{
	BoolMenuItem multitap
	{
		"五人适配器", attachParams(),
		(bool)system().optionMultitap,
		[this](BoolMenuItem &item)
		{
			system().sessionOptionSet();
			system().optionMultitap = item.flipBoolValue(*this);
			system().setupSNESInput(app().defaultVController());
		}
	};

	TextMenuItem inputPortsItem[HAS_NSRT ? 5 : 4]
	{
		#ifndef SNES9X_VERSION_1_4
		{"自动 (NSRT)", attachParams(), setInputPortsDel(), {.id = SNES_AUTO_INPUT}},
		#endif
		{"手柄",        attachParams(), setInputPortsDel(), {.id = SNES_JOYPAD}},
		{"超级范围枪",  attachParams(), setInputPortsDel(), {.id = SNES_SUPERSCOPE}},
		{"Justifier 光枪", attachParams(), setInputPortsDel(), {.id = SNES_JUSTIFIER}},
		{"鼠标",       attachParams(), setInputPortsDel(), {.id = SNES_MOUSE_SWAPPED}},
	};

	MultiChoiceMenuItem inputPorts
	{
		"输入端口", attachParams(),
		MenuId{system().snesInputPort},
		inputPortsItem
	};

	TextMenuItem::SelectDelegate setInputPortsDel()
	{
		return [this](TextMenuItem &item)
		{
			system().sessionOptionSet();
			system().optionInputPort = item.id;
			system().snesInputPort = item.id;
			system().setupSNESInput(app().defaultVController());
		};
	}

	TextMenuItem videoSystemItem[4]
	{
		{"自动",             attachParams(), [this](Input::Event e){ setVideoSystem(0, e); }},
		{"NTSC",             attachParams(), [this](Input::Event e){ setVideoSystem(1, e); }},
		{"PAL",              attachParams(), [this](Input::Event e){ setVideoSystem(2, e); }},
		{"NTSC + 伪装 PAL",  attachParams(), [this](Input::Event e){ setVideoSystem(3, e); }},
	};

	MultiChoiceMenuItem videoSystem
	{
		"系统", attachParams(),
		system().optionVideoSystem.value(),
		videoSystemItem
	};

	void setVideoSystem(int val, Input::Event e)
	{
		system().sessionOptionSet();
		system().optionVideoSystem = val;
		app().promptSystemReloadDueToSetOption(attachParams(), e);
	}

	TextHeadingMenuItem videoHeading{"视频", attachParams()};

	BoolMenuItem allowExtendedLines
	{
		"允许过扫描模式", attachParams(),
		(bool)system().optionAllowExtendedVideoLines,
		[this](BoolMenuItem &item)
		{
			system().sessionOptionSet();
			system().optionAllowExtendedVideoLines = item.flipBoolValue(*this);
		}
	};

	TextMenuItem deinterlaceModeItems[2]
	{
		{"Bob（逐场）",   attachParams(), {.id = DeinterlaceMode::Bob}},
		{"Weave（编织）", attachParams(), {.id = DeinterlaceMode::Weave}},
	};

	MultiChoiceMenuItem deinterlaceMode
	{
		"去隔行模式", attachParams(),
		MenuId{system().deinterlaceMode},
		deinterlaceModeItems,
		{
			.defaultItemOnSelect = [this](TextMenuItem &item)
			{
				system().sessionOptionSet();
				system().deinterlaceMode = DeinterlaceMode(item.id.val);
			}
		}
	};

	#ifndef SNES9X_VERSION_1_4
	TextHeadingMenuItem emulationHacks{"模拟优化", attachParams()};

	BoolMenuItem blockInvalidVRAMAccess
	{
		"允许无效 VRAM 访问", attachParams(),
		(bool)!system().optionBlockInvalidVRAMAccess,
		[this](BoolMenuItem &item)
		{
			system().sessionOptionSet();
			system().optionBlockInvalidVRAMAccess = !item.flipBoolValue(*this);
			PPU.BlockInvalidVRAMAccess = system().optionBlockInvalidVRAMAccess;
		}
	};

	BoolMenuItem separateEchoBuffer
	{
		"将回声缓冲区从 RAM 分离", attachParams(),
		(bool)system().optionSeparateEchoBuffer,
		[this](BoolMenuItem &item)
		{
			system().sessionOptionSet();
			system().optionSeparateEchoBuffer = item.flipBoolValue(*this);
			SNES::dsp.spc_dsp.separateEchoBuffer = system().optionSeparateEchoBuffer;
		}
	};

	#endif

	TextMenuItem clockOptions
	{
		"超频 / 降频", attachParams(),
		[this](const Input::Event &e) { pushAndShow(makeView<ClockOptionView>(), e); }
	};

	std::array<MenuItem*, IS_SNES9X_VERSION_1_4 ? 7 : 10> menuItem
	{
		&inputPorts,
		&multitap,
		&videoHeading,
		&videoSystem,
		&allowExtendedLines,
		&deinterlaceMode,
		#ifndef SNES9X_VERSION_1_4
		&emulationHacks,
		&blockInvalidVRAMAccess,
		&separateEchoBuffer,
		#endif
		&clockOptions,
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

class CustomFilePathOptionView : public FilePathOptionView, public MainAppHelper
{
	using MainAppHelper::system;
	using MainAppHelper::app;

	TextMenuItem cheatsPath
	{
		cheatsMenuName(appContext(), system().cheatsDir), attachParams(),
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<UserPathSelectView>("金手指", system().userPath(system().cheatsDir),
				[this](CStringView path)
				{
					Snes9xSystem::log.info("set cheats path:{}", path);
					system().cheatsDir = path;
					cheatsPath.compile(cheatsMenuName(appContext(), path));
				}), e);
		}
	};

	TextMenuItem patchesPath
	{
		patchesMenuName(appContext(), system().patchesDir), attachParams(),
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<UserPathSelectView>("补丁", system().userPath(system().patchesDir),
				[this](CStringView path)
				{
					Snes9xSystem::log.info("set patches path:{}", path);
					system().patchesDir = path;
					patchesPath.compile(patchesMenuName(appContext(), path));
				}), e);
		}
	};

	static std::string satMenuName(ApplicationContext ctx, std::string_view userPath)
	{
		return std::format("Satellaview 文件: {}", userPathToDisplayName(ctx, userPath));
	}

	TextMenuItem satPath
	{
		satMenuName(appContext(), system().satDir), attachParams(),
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<UserPathSelectView>("Satellaview 文件", system().userPath(system().satDir),
				[this](CStringView path)
				{
					Snes9xSystem::log.info("set satellaview files path:{}", path);
					system().satDir = path;
					satPath.compile(satMenuName(appContext(), path));
				}), e);
		}
	};

	TextMenuItem bsxBios
	{
		bsxMenuName(system().bsxBiosPath), attachParams(),
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<DataFileSelectView<>>("BS-X BIOS 文件",
				app().validSearchPath(FS::dirnameUri(system().bsxBiosPath)),
				[this](CStringView path, FS::file_type)
				{
					system().bsxBiosPath = path;
					Snes9xSystem::log.info("set BS-X bios:{}", path);
					bsxBios.compile(bsxMenuName(path));
					return true;
				}, Snes9xSystem::hasBiosExtension), e);
		}
	};

	std::string bsxMenuName(CStringView path) const
	{
		return std::format("BS-X BIOS：{}", appContext().fileUriDisplayName(path));
	}

	TextMenuItem sufamiBios
	{
		sufamiMenuName(system().sufamiBiosPath), attachParams(),
		[this](const Input::Event &e)
		{
			pushAndShow(makeViewWithName<DataFileSelectView<>>("Sufami Turbo BIOS 文件",
				app().validSearchPath(FS::dirnameUri(system().sufamiBiosPath)),
				[this](CStringView path, FS::file_type)
				{
					system().sufamiBiosPath = path;
					Snes9xSystem::log.info("set Sufami Turbo bios:{}", path);
					sufamiBios.compile(sufamiMenuName(path));
					return true;
				}, Snes9xSystem::hasBiosExtension), e);
		}
	};

	std::string sufamiMenuName(CStringView path) const
	{
		return std::format("Sufami Turbo BIOS：{}", appContext().fileUriDisplayName(path));
	}

public:
	CustomFilePathOptionView(ViewAttachParams attach): FilePathOptionView{attach, true}
	{
		loadStockItems();
		item.emplace_back(&cheatsPath);
		item.emplace_back(&patchesPath);
		item.emplace_back(&satPath);
		item.emplace_back(&bsxBios);
		item.emplace_back(&sufamiBios);
	}
};

class EditCheatView;

class EditRamCheatView: public TableView, public EmuAppHelper
{
public:
	EditRamCheatView(ViewAttachParams, CheatCode&, EditCheatView&);

private:
	CheatCode& code;
	EditCheatView& editCheatView;
	DualTextMenuItem addr, value, conditional;
	TextMenuItem remove;
};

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
		}
		#ifndef SNES9X_VERSION_1_4
		,addCode
		{
			"添加其他代码", attach,
			[this](const Input::Event& e) { addNewCheatCode("输入 xxxx-xxxx (GG)、xxxxxxxx (AR)、GF 代码或留空", e); }
		}
		#endif
	{
		loadItems();
	}

	void loadItems()
	{
		codes.clear();
		system().forEachCheatCode(*cheatPtr, [this](CheatCode& c, std::string_view code)
		{
			codes.emplace_back("代码", code, attachParams(), [this, &c](const Input::Event& e)
			{
				pushAndShow(makeView<EditRamCheatView>(c, *this), e);
			});
			return true;
		});
		items.clear();
		items.emplace_back(&name);
		for(auto& c: codes)
		{
			items.emplace_back(&c);
		}
		#ifndef SNES9X_VERSION_1_4
		items.emplace_back(&addCode);
		#endif
		items.emplace_back(&remove);
	}

private:
	#ifndef SNES9X_VERSION_1_4
	TextMenuItem addCode;
	#endif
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
					[&](const ItemsMessage&) -> ItemReply { return 2 + cheats.size(); },
					[&](const GetItemMessage& m) -> ItemReply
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
			"添加 Game Genie/Action Replay/Gold Finger 代码", attach,
			[this](const Input::Event& e) { addNewCheat("输入 xxxx-xxxx (GG)、xxxxxxxx (AR) 或 GF 代码", e); }
		},
		batchAdd
		{
			"批量添加金手指", attachParams(),
			[this](const Input::Event& e)
			{
				pushAndShowNewCollectTextInputView(attachParams(), e,
					"格式：名称| 换行 代码（每行一个，支持 GG/AR/GF）", "",
					[this](CollectTextInputView& view, const char* str)
					{
						auto& sys = static_cast<Snes9xSystem&>(system());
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
		} {}

private:
	TextMenuItem addCode;
	TextMenuItem batchAdd;
};

EditRamCheatView::EditRamCheatView(ViewAttachParams attach, CheatCode& code_, EditCheatView& editCheatView_):
	TableView
	{
		"编辑内存补丁",
		attach,
		[this](ItemMessage msg) -> ItemReply
		{
			return msg.visit(overloaded
			{
				[&](const ItemsMessage&) -> ItemReply { return 4u; },
				[&](const GetItemMessage& m) -> ItemReply
				{
					switch(m.idx)
					{
						case 0: return &addr;
						case 1: return &value;
						case 2: return &conditional;
						case 3: return &remove;
						default: std::unreachable();
					}
				},
			});
		}
	},
	code{code_},
	editCheatView{editCheatView_},
	addr
	{
		"地址",
		std::format("{:x}", code_.address),
		attach,
		[this](const Input::Event& e)
		{
			pushAndShowNewCollectValueInputView<const char*>(attachParams(), e, "输入 6 位十六进制", std::format("{:x}", code.address),
				[this](CollectTextInputView&, auto str)
				{
					unsigned a = parseHex(str);
					if(a > 0xFFFFFF)
					{
						app().postMessage(true, "数值必须 <= FFFFFF");
						return false;
					}
					setCheatAddress(code, a);
					addr.set2ndName(str);
					addr.place();
					editCheatView.loadItems();
					return true;
				});
		}
	},
	value
	{
		"数值",
		std::format("{:x}", code_.byte),
		attach,
		[this](const Input::Event& e)
		{
			pushAndShowNewCollectValueInputView<const char*>(attachParams(), e, "输入 2 位十六进制", std::format("{:x}", code.byte),
				[this](CollectTextInputView&, auto str)
				{
					unsigned a = parseHex(str);
					if(a > 0xFF)
					{
						app().postMessage(true, "数值必须 <= FF");
						return false;
					}
					setCheatValue(code, a);
					value.set2ndName(str);
					value.place();
					editCheatView.loadItems();
					return true;
				});
		}
	},
	conditional
	{
		#ifndef SNES9X_VERSION_1_4
		"条件值",
		#else
		"保存值",
		#endif
		codeConditionalToString(code_),
		attach,
		[this](const Input::Event& e)
		{
			pushAndShowNewCollectValueInputView<const char*, ScanValueMode::AllowBlank>(attachParams(), e, "输入 2 位十六进制或留空", codeConditionalToString(code),
				[this](CollectTextInputView &, const char *str)
				{
					int a = -1;
					if(std::strlen(str))
					{
						a = parseHex(str);
						if(a > 0xFF)
						{
							app().postMessage(true, "数值必须 <= FF");
							return true;
						}
					}
					setCheatConditionalValue(code, a);
					conditional.set2ndName(str);
					conditional.place();
					editCheatView.loadItems();
					return true;
				});
		}
	},
	remove
	{
		"删除", attach,
		[this](const Input::Event& e)
		{
			pushAndShowModal(makeView<YesNoAlertView>("确定删除此补丁？",
				YesNoAlertView::Delegates{.onYes = [this]{ editCheatView.removeCheatCode(code); dismiss(); }}), e);
		}
	} {}

std::unique_ptr<View> EmuApp::makeCustomView(ViewAttachParams attach, ViewID id)
{
	switch(id)
	{
		#ifndef SNES9X_VERSION_1_4
		case ViewID::AUDIO_OPTIONS: return std::make_unique<CustomAudioOptionView>(attach, audio);
		#endif
		case ViewID::FILE_PATH_OPTIONS: return std::make_unique<CustomFilePathOptionView>(attach);
		case ViewID::SYSTEM_ACTIONS: return std::make_unique<CustomSystemActionsView>(attach);
		default: return nullptr;
	}
}

std::unique_ptr<View> AppMeta::makeEditCheatsView(ViewAttachParams attach, CheatsView& view) { return std::make_unique<EditCheatsView>(attach, view); }
std::unique_ptr<View> AppMeta::makeEditCheatView(ViewAttachParams attach, Cheat& c, BaseEditCheatsView& baseView) { return std::make_unique<EditCheatView>(attach, c, baseView); }

}
