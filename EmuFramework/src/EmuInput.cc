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

#include <emuframework/EmuInput.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/AppKeyCode.hh>
#include <emuframework/FilePicker.hh>
#include <emuframework/Option.hh>
#include "InputDeviceData.hh"
#include "gui/ResetAlertView.hh"
import imagine;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"InputManager"};

bool InputManager::handleKeyInput(EmuApp& app, KeyInfo keyInfo, const Input::Event &srcEvent)
{
	if(!keyInfo.flags.appCode)
	{
		handleSystemKeyInput(app, keyInfo, srcEvent.state(), srcEvent.metaKeyBits());
	}
	else
	{
		for(auto c : keyInfo.codes)
		{
			if(handleAppActionKeyInput(app, {c, keyInfo.flags, srcEvent.state(), srcEvent.metaKeyBits()}, srcEvent))
				return true;
		}
	}
	return false;
}

bool InputManager::handleAppActionKeyInput(EmuApp& app, InputAction action, const Input::Event &srcEvent)
{
	bool isPushed = action.state == Input::Action::PUSHED;
	auto& viewController = app.viewController();
	assume(action.flags.appCode);
	using enum AppKeyCode;
	switch(AppKeyCode(action.code))
	{
		case fastForward:
		{
			viewController.inputView.setAltSpeedMode(AltSpeedMode::fast, isPushed);
		}
		break;
		case openContent:
		{
			if(!isPushed)
				break;
			log.info("show load game view from key event");
			viewController.popToRoot();
			viewController.pushAndShow(FilePicker::forLoading(app.attachParams(), srcEvent), srcEvent, false);
			return true;
		}
		case closeContent:
		{
			if(!isPushed)
				break;
			viewController.pushAndShowModal(app.makeCloseContentView(), srcEvent, false);
			return true;
		}
		case openSystemActions:
		{
			if(!isPushed)
				break;
			log.info("show system actions view from key event");
			app.showSystemActionsViewFromSystem(app.attachParams(), srcEvent);
			return true;
		}
		case saveState:
		{
			if(!isPushed)
				break;
			static auto doSaveState = [](EmuApp &app, bool notify){	app.saveStateWithSlot(app.stateSlot(), notify); };
			if(app.shouldOverwriteExistingState())
			{
				doSaveState(app, app.confirmOverwriteState);
			}
			else
			{
				viewController.pushAndShowModal(std::make_unique<YesNoAlertView>(app.attachParams(), "确定要覆盖该即时存档吗？",
					YesNoAlertView::Delegates
					{
						.onYes = [&app]
						{
							doSaveState(app, false);
							app.showEmulation();
						},
						.onNo = [&app]{ app.showEmulation(); }
					}), srcEvent, false);
			}
			return true;
		}
		case loadState:
		{
			if(!isPushed)
				break;
			app.loadStateWithSlot(app.stateSlot());
			return true;
		}
		case decStateSlot:
		{
			if(!isPushed)
				break;
			auto suspendCtx = app.suspendEmulationThread();
			app.decStateSlot();
			app.postMessage(1, false, std::format("存档槽：{}", app.stateSlotName()));
			return true;
		}
		case incStateSlot:
		{
			if(!isPushed)
				break;
			auto suspendCtx = app.suspendEmulationThread();
			app.incStateSlot();
			app.postMessage(1, false, std::format("存档槽：{}", app.stateSlotName()));
			return true;
		}
		case takeScreenshot:
		{
			if(!isPushed)
				break;
			app.video.takeGameScreenshot();
			return true;
		}
		case toggleFastForward:
		{
			if(!isPushed)
				break;
			viewController.inputView.toggleAltSpeedMode(AltSpeedMode::fast);
		}
		break;
		case openMenu:
		{
			if(!isPushed)
				break;
			log.info("show last view from key event");
			app.showLastViewFromSystem(app.attachParams(), srcEvent);
			return true;
		}
		case turboModifier:
		{
			turboModifierActive = isPushed;
			if(!isPushed)
				turboActions = {};
		}
		break;
		case exitApp:
		{
			if(!isPushed)
				break;
			viewController.pushAndShowModal(std::make_unique<YesNoAlertView>(app.attachParams(), "确定要退出吗？",
				YesNoAlertView::Delegates{.onYes = [&app]{ app.appContext().exit(); }}), srcEvent, false);
		}
		break;
		case slowMotion:
		{
			viewController.inputView.setAltSpeedMode(AltSpeedMode::slow, isPushed);
		}
		break;
		case toggleSlowMotion:
		{
			if(!isPushed)
				break;
			viewController.inputView.toggleAltSpeedMode(AltSpeedMode::slow);
		}
		break;
		case rewind:
		{
			if(!isPushed)
				break;
			app.rewindManager.rewindState(app);
		}
		break;
		case softReset:
		{
			if(!isPushed)
				break;
			app.resetSystem(EmuSystem::ResetMode::SOFT);
		}
		break;
		case hardReset:
		{
			if(!isPushed)
				break;
			app.resetSystem(EmuSystem::ResetMode::HARD);
		}
		break;
		case resetMenu:
		{
			if(!isPushed)
				break;
			viewController.pushAndShowModal(resetAlertView(app.attachParams(), app), srcEvent, false);
		}
		break;
		case macro1:
		case macro2:
		case macro3:
		case macro4:
			if(isPushed)
				runMacro(app, int(action.code) - int(macro1));
			return true;
		case netplayTalk:
			app.netplay.setTalkKey(isPushed);
			return true;
		case netplayChat:
			if(isPushed)
				app.showNetplayChat(srcEvent);
			return true;
	}
	return false;
}

void InputManager::handleSystemKeyInput(EmuApp& app, KeyInfo keyInfo, Input::Action act, uint32_t metaState, SystemKeyInputFlags flags)
{
	if(keyInfo.flags.appCode) // an on-screen 连招键
	{
		auto code = AppKeyCode(keyInfo.codes[0]);
		if(code >= AppKeyCode::macro1 && code <= AppKeyCode::macro4 && act == Input::Action::PUSHED)
			runMacro(app, int(code) - int(AppKeyCode::macro1));
		return;
	}
	if(flags.allowTurboModifier && turboModifierActive && std::ranges::all_of(keyInfo.codes, AppMeta::allowsTurboModifier))
		keyInfo.flags.turbo = 1;
	if(keyInfo.flags.toggle)
	{
		toggleInput.updateEvent(app, keyInfo, act);
	}
	else if(keyInfo.flags.turbo)
	{
		turboActions.updateEvent(app, keyInfo, act);
	}
	else
	{
		app.defaultVController().updateSystemKeys(keyInfo, act == Input::Action::PUSHED);
		for(auto code : keyInfo.codes)
		{
			InputAction a{code, keyInfo.flags, act, metaState};
			// 「联机对战」 sends the key to everyone, it's applied on the frame they all run it
			if(app.netplay.captureInput(a))
				continue;
			app.system().handleInputAction(&app, a);
		}
	}
}

void InputManager::updateInputDevices(ApplicationContext ctx)
{
	for(auto &devPtr : ctx.inputDevices())
	{
		log.info("input device:{}, id:{}, map:{}", devPtr->name(), devPtr->enumId(), (int)devPtr->map());
		devPtr->makeAppData<InputDeviceData>(*this, *devPtr);
	}
	vController.setPhysicalControlsPresent(ctx.keyInputIsPresent());
	onUpdateDevices.callCopySafe();
}

KeyConfig* InputManager::customKeyConfig(std::string_view name, const Input::Device &dev) const
{
	return findPtr(customKeyConfigs, [&](auto &ptr){ return ptr->name == name && ptr->desc().map == dev.map(); });
}

KeyConfigDesc InputManager::keyConfig(std::string_view name, const Input::Device &dev) const
{
	auto conf = customKeyConfig(name, dev);
	if(conf)
		return conf->desc();
	for(auto &conf: AppMeta::defaultKeyConfigs())
	{
		if(conf.name == name && conf.map == dev.map())
			return conf;
	}
	return {};
}

static void removeKeyConfFromAllDevices(InputManager &inputManager, std::string_view conf, ApplicationContext ctx)
{
	log.info("removing saved key config {} from all devices", conf);
	for(auto &ePtr : inputManager.savedDevConfigs)
	{
		auto &e = *ePtr;
		if(e.keyConfName == conf)
		{
			log.info("used by saved device config {},{}", e.name, e.enumId);
			e.keyConfName.clear();
		}
		if(auto ptr = findPtr(ctx.inputDevices(), [&](auto &devPtr){ return e.matchesDevice(*devPtr); });
			ptr)
		{
			inputDevData(*ptr).buildKeyMap(inputManager, *ptr);
		}
	}
}

void InputManager::deleteKeyProfile(ApplicationContext ctx, KeyConfig *profile)
{
	removeKeyConfFromAllDevices(*this, profile->name, ctx);
	std::erase_if(customKeyConfigs, [&](auto &confPtr){ return confPtr.get() == profile; });
}

template<class SavedConfig>
static void deleteDeviceSavedConfigImpl(InputManager &mgr, ApplicationContext ctx, const SavedConfig& savedConf, auto& savedConfs)
{
	for(auto &devPtr : ctx.inputDevices())
	{
		auto &inputDevConf = inputDevData(*devPtr).devConf;
		if(inputDevConf.hasSavedConf(savedConf))
		{
			log.info("removing from active device");
			inputDevConf.setSavedConf(mgr, (SavedConfig*){});
			break;
		}
	}
	std::erase_if(savedConfs, [&](auto &ptr){ return ptr.get() == &savedConf; });
}

void InputManager::deleteDeviceSavedConfig(ApplicationContext ctx, const InputDeviceSavedConfig& savedConf)
{
	log.info("deleting device settings for:{},{}", savedConf.name, savedConf.enumId);
	deleteDeviceSavedConfigImpl(*this, ctx, savedConf, savedDevConfigs);
}

void InputManager::deleteDeviceSavedConfig(ApplicationContext ctx, const InputDeviceSavedSessionConfig& savedConf)
{
	log.info("deleting session device settings for:{},{}", savedConf.name, savedConf.enumId);
	deleteDeviceSavedConfigImpl(*this, ctx, savedConf, savedSessionDevConfigs);
}

void InputManager::writeCustomKeyConfigs(FileIO &io) const
{
	for(const auto &c : customKeyConfigs)
	{
		c->writeConfig(io);
	}
}

void InputManager::writeSavedInputDevices(ApplicationContext ctx, FileIO &io) const
{
	if(!savedDevConfigs.size())
		return;
	// compute total size
	ssize_t bytes = 2; // config key size
	bytes += 1; // number of configs
	for(auto &ePtr : savedDevConfigs)
	{
		auto &e = *ePtr;
		bytes += 1; // device id
		bytes += 1; // enabled
		bytes += 1; // player
		bytes += 1; // mapJoystickAxis1ToDpad
		if(hasICadeInput)
			bytes += 1; // iCade mode
		bytes += sizedDataBytes<uint8_t>(e.name);
		bytes += 1; // key config map
		bytes += sizedDataBytes<uint8_t>(e.keyConfName);
	}
	if(bytes > 0xFFFF)
	{
		log.error("excessive input device config size, should not happen");
		unreachable();
	}
	// write to config file
	log.info("saving {} input device configs, {} bytes", savedDevConfigs.size(), bytes);
	io.put(uint16_t(bytes));
	io.put(uint16_t(CFGKEY_INPUT_DEVICE_CONFIGS));
	io.put(uint8_t(savedDevConfigs.size()));
	for(auto &ePtr : savedDevConfigs)
	{
		auto &e = *ePtr;
		log.info("writing config {}, id {}", e.name, e.enumId);
		uint8_t enumIdWithFlags = e.enumId;
		if(e.handleUnboundEvents)
			enumIdWithFlags |= e.HANDLE_UNBOUND_EVENTS_FLAG;
		io.put(uint8_t(enumIdWithFlags));
		io.put(uint8_t(e.enabled));
		io.put(uint8_t(e.player));
		io.put(std::bit_cast<uint8_t>(e.joystickAxisAsDpadFlags));
		if(hasICadeInput)
			io.put(uint8_t(e.iCadeMode));
		writeSizedData<uint8_t>(io, e.name);
		auto devPtr = ctx.inputDevice(e.name, e.enumId);
		uint8_t keyConfMap = devPtr ? (uint8_t)devPtr->map() : 0;
		io.put(keyConfMap);
		if(e.keyConfName.size())
		{
			log.info("has key conf {}, map {}", e.keyConfName, keyConfMap);
		}
		writeSizedData<uint8_t>(io, e.keyConfName);
	}
}

bool InputManager::readCustomKeyConfig(MapIO &io)
{
	auto conf = KeyConfig::readConfig(io);
	if(conf)
	{
		customKeyConfigs.emplace_back(std::make_unique<KeyConfig>(conf));
	}
	return true;
}

bool InputManager::readSavedInputDevices(MapIO &io)
{
	auto confs = io.get<uint8_t>();
	for(auto _: iotaCount(confs))
	{
		InputDeviceSavedConfig devConf;
		auto enumIdWithFlags = io.get<uint8_t>();
		devConf.handleUnboundEvents = enumIdWithFlags & devConf.HANDLE_UNBOUND_EVENTS_FLAG;
		devConf.enumId = enumIdWithFlags & devConf.ENUM_ID_MASK;
		devConf.enabled = io.get<uint8_t>();
		devConf.player = io.get<uint8_t>();
		if(devConf.player != playerIndexMulti && devConf.player > AppMeta::maxPlayers)
		{
			log.warn("player {} out of range", devConf.player);
			devConf.player = 0;
		}
		devConf.joystickAxisAsDpadFlags = std::bit_cast<AxisAsDpadFlags>(io.get<uint8_t>());
		if(hasICadeInput)
		{
			devConf.iCadeMode = io.get<uint8_t>();
		}
		readSizedData<uint8_t>(io, devConf.name);
		if(devConf.name.empty())
		{
			log.error("unexpected 0 length device name");
			return false;
		}
		auto _ = Input::validateMap(io.get<uint8_t>());
		readSizedData<uint8_t>(io, devConf.keyConfName);
		if(!find(savedDevConfigs, [&](const auto &confPtr){ return *confPtr == devConf;}))
		{
			log.info("read input device config:{}, id:{} key conf:{}", devConf.name, devConf.enumId, devConf.keyConfName);
			if(!std::ranges::contains(customKeyConfigs, devConf.keyConfName, [](const auto& p) -> std::string_view { return p->name; }))
			{
				log.warn("key conf:{} doesn't exist, resetting to default", devConf.keyConfName);
				devConf.keyConfName.clear();
			}
			savedDevConfigs.emplace_back(std::make_unique<InputDeviceSavedConfig>(std::move(devConf)));
		}
		else
		{
			log.warn("ignoring duplicate input device config:{}, id:{}", devConf.name, devConf.enumId);
		}
	}
	return true;
}

void InputManager::resetSessionOptions(ApplicationContext ctx)
{
	for(auto& devPtr: ctx.inputDevices())
	{
		inputDevData(*devPtr).devConf.setSavedConf(*this, (InputDeviceSavedSessionConfig*){});
	}
	savedSessionDevConfigs.clear();
}

bool InputManager::readSessionConfig(ApplicationContext ctx, MapIO& io, uint16_t key)
{
	if(key == CFGKEY_INPUT_DEVICE_CONTENT_CONFIGS)
	{
		readInputDeviceSessionConfigs(ctx, io);
		return true;
	}
	return false;
}

void InputManager::writeSessionConfig(FileIO& io) const
{
	writeInputDeviceSessionConfigs(io);
}

void InputManager::writeInputDeviceSessionConfigs(FileIO &io) const
{
	if(!savedSessionDevConfigs.size())
		return;
	// compute total size
	ssize_t bytes = 2; // config key size
	bytes += 1; // number of configs
	for(auto &ePtr : savedSessionDevConfigs)
	{
		auto &e = *ePtr;
		bytes += 1; // device id
		bytes += 1; // player
		bytes += sizedDataBytes<uint8_t>(e.name);
		bytes += sizedDataBytes<uint8_t>(e.keyConfName);
	}
	if(bytes > 0xFFFF)
	{
		log.error("excessive input device config size, should not happen");
		unreachable();
	}
	// write to config file
	log.info("saving {} input device content configs, {} bytes", savedSessionDevConfigs.size(), bytes);
	io.put(uint16_t(bytes));
	io.put(uint16_t(CFGKEY_INPUT_DEVICE_CONTENT_CONFIGS));
	io.put(uint8_t(savedSessionDevConfigs.size()));
	for(auto &ePtr : savedSessionDevConfigs)
	{
		auto &e = *ePtr;
		log.info("writing config {}, id {}", e.name, e.enumId);
		io.put(uint8_t(e.enumId));
		io.put(int8_t(e.player));
		writeSizedData<uint8_t>(io, e.name);
		writeSizedData<uint8_t>(io, e.keyConfName);
	}
}

bool InputManager::readInputDeviceSessionConfigs(ApplicationContext ctx, MapIO &io)
{
	savedSessionDevConfigs.clear();
	auto confs = io.get<uint8_t>();
	for(auto _: iotaCount(confs))
	{
		InputDeviceSavedSessionConfig devConf;
		devConf.enumId = io.get<uint8_t>();
		devConf.player = io.get<int8_t>();
		if(devConf.player != playerIndexMulti && devConf.player != playerIndexUnset && devConf.player > AppMeta::maxPlayers)
		{
			log.warn("player {} out of range", devConf.player);
			devConf.player = playerIndexUnset;
		}
		readSizedData<uint8_t>(io, devConf.name);
		if(devConf.name.empty())
		{
			log.error("unexpected 0 length device name");
			return false;
		}
		readSizedData<uint8_t>(io, devConf.keyConfName);
		if(!find(savedSessionDevConfigs, [&](const auto &conf){ return *conf == devConf;}))
		{
			log.info("read input device content config:{}, id:{}", devConf.name, devConf.enumId);
			auto& confPtr = savedSessionDevConfigs.emplace_back(std::make_unique<InputDeviceSavedSessionConfig>(std::move(devConf)));
			for(auto& devPtr: ctx.inputDevices())
			{
				if(confPtr->matchesDevice(*devPtr))
				{
					log.info("{} has saved session config", devPtr->name());
					inputDevData(*devPtr).devConf.setSavedConf(*this, confPtr.get());
					break;
				}
			}
		}
		else
		{
			log.warn("ignoring duplicate input device content config:{}, id:{}", devConf.name, devConf.enumId);
		}
	}
	return true;
}

KeyConfigDesc InputManager::defaultConfig(const Input::Device &dev) const
{
	KeyConfigDesc firstConfig{}, firstSubtypeConfig{};
	for(const auto &conf: AppMeta::defaultKeyConfigs())
	{
		if(dev.map() == conf.map && !firstConfig)
			firstConfig = conf;
		if(dev.subtype() == conf.devSubtype && !firstSubtypeConfig)
			firstSubtypeConfig = conf;
	}
	return firstSubtypeConfig ?: firstConfig;
}

KeyInfo InputManager::transpose(KeyInfo c, int index) const
{
	if(index != playerIndexMulti)
		c.flags.deviceId = index;
	return c;
}

std::string InputManager::toString(KeyInfo k) const
{
	std::string s{toString(k.codes[0], k.flags)};
	for(const auto &c : k.codes | std::ranges::views::drop(1))
	{
		s += " + ";
		s += toString(c, k.flags);
	}
	if(k.flags.turbo && k.flags.toggle)
		s += "（连发切换）";
	else if(k.flags.turbo)
		s += "（连发）";
	else if(k.flags.toggle)
		s += "（切换）";
	return s;
}

std::string InputManager::toString(KeyCode c, KeyFlags flags) const
{
	if(flags.appCode)
		return std::string{EmuEx::toString(AppKeyCode(c))};
	return std::string{AppMeta::systemKeyCodeToString(c)};
}

// 连招键: in the simple mode each key is tapped (held for the interval's
// press time) with the interval's gap between them, the advanced mode has
// explicit presses, releases and waits
void InputManager::runMacro(EmuApp &app, int slot)
{
	if(slot < 0 || slot >= int(app.gameMenu.macros.size()))
		return;
	auto &macro = app.gameMenu.macros[slot];
	if(macro.ops.empty())
		return;
	stopMacro();
	macroApp = &app;
	static constexpr std::array<int, 3> holdMs{25, 50, 100}, gapMs{100, 300, 1000};
	int idx = std::clamp(int(macro.interval), 1, 3) - 1;
	Milliseconds hold{holdMs[idx]}, gap{gapMs[idx]};
	for(size_t i = 0; i < macro.ops.size(); i++)
	{
		auto &op = macro.ops[i];
		bool last = i + 1 == macro.ops.size();
		switch(op.action)
		{
			case MacroOp::tap:
				macroSteps.push_back({KeyCode(op.key), true, hold});
				macroSteps.push_back({KeyCode(op.key), false, last ? Milliseconds{} : gap});
				break;
			case MacroOp::press: macroSteps.push_back({KeyCode(op.key), true, {}}); break;
			case MacroOp::release: macroSteps.push_back({KeyCode(op.key), false, {}}); break;
			case MacroOp::wait:
				if(!last)
					macroSteps.push_back({0, false, gap});
				break;
		}
	}
	stepMacro();
}

void InputManager::stopMacro()
{
	macroTimer.cancel();
	if(macroApp)
	{
		for(auto key : macroHeld)
			handleSystemKeyInput(*macroApp, KeyInfo{key}, Input::Action::RELEASED);
	}
	macroHeld.clear();
	macroSteps.clear();
	macroNext = 0;
}

bool InputManager::stepMacro()
{
	if(!macroApp)
		return false;
	while(macroNext < macroSteps.size())
	{
		auto step = macroSteps[macroNext++];
		if(step.key)
		{
			handleSystemKeyInput(*macroApp, KeyInfo{step.key}, step.press ? Input::Action::PUSHED : Input::Action::RELEASED);
			if(step.press)
				macroHeld.push_back(step.key);
			else
				std::erase(macroHeld, step.key);
		}
		if(step.wait.count())
		{
			macroTimer.runIn(step.wait);
			return false;
		}
	}
	macroSteps.clear();
	macroNext = 0;
	return false;
}

void InputManager::updateKeyboardMapping()
{
	vController.updateKeyboardMapping();
}

void InputManager::toggleKeyboard()
{
	vController.resetHighlightedKeys();
	vController.toggleKeyboard();
}

void EmuApp::setDisabledInputKeys(std::span<const KeyCode> keys)
{
	auto &vController = inputManager.vController;
	vController.setDisabledInputKeys(keys);
	if(!vController.hasWindow())
		return;
	vController.place();
	system().clearInputBuffers();
	netplay.onInputCleared();
}

void EmuApp::unsetDisabledInputKeys()
{
	setDisabledInputKeys({});
}

bool InputDeviceSavedConfig::matchesDevice(const Input::Device& dev) const
{
	return dev.enumId() == enumId && dev.name() == name;
}

bool InputDeviceSavedSessionConfig::matchesDevice(const Input::Device& dev) const
{
	return dev.enumId() == enumId && dev.name() == name;
}

const KeyCategory *InputManager::categoryOfKeyCode(KeyInfo key) const
{
	if(key.isAppKey())
		return &appKeyCategory;
	for(const auto &cat : AppMeta::keyCategories())
	{
		if(find(cat.keys, [&](auto &k) { return k.codes == key.codes; }))
			return &cat;
	}
	// combos made in the controls editor: every key of it must be a system key
	if(key.codes[1])
	{
		const KeyCategory *firstCat{};
		for(auto c : key.codes)
		{
			if(!c)
				continue;
			const KeyCategory *found{};
			for(const auto &cat : AppMeta::keyCategories())
			{
				if(find(cat.keys, [&](auto &k) { return k.codes[0] == c && !k.codes[1]; }))
				{
					found = &cat;
					break;
				}
			}
			if(!found)
				return {};
			if(!firstCat)
				firstCat = found;
		}
		return firstCat;
	}
	return {};
}

KeyInfo InputManager::validateSystemKey(KeyInfo key, bool isUIKey) const
{
	if(!categoryOfKeyCode(key))
	{
		log.warn("resetting invalid system key:{}", key.codes[0]);
		if(isUIKey)
			return appKeyCategory.keys[0];
		else
			return AppMeta::keyCategories()[0].keys[0];
	}
	return key;
}

std::string_view toString(AppKeyCode code)
{
	switch(code)
	{
		case AppKeyCode::openContent: return "打开游戏";
		case AppKeyCode::closeContent: return "关闭游戏";
		case AppKeyCode::openSystemActions: return "打开游戏菜单";
		case AppKeyCode::saveState: return "即时存档";
		case AppKeyCode::loadState: return "读取即时存档";
		case AppKeyCode::decStateSlot: return "上一个存档槽";
		case AppKeyCode::incStateSlot: return "下一个存档槽";
		case AppKeyCode::fastForward: return "快进";
		case AppKeyCode::takeScreenshot: return "截图";
		case AppKeyCode::openMenu: return "打开菜单";
		case AppKeyCode::toggleFastForward: return "切换快进";
		case AppKeyCode::turboModifier: return "连发修饰键";
		case AppKeyCode::exitApp: return "退出应用";
		case AppKeyCode::slowMotion: return "慢动作";
		case AppKeyCode::toggleSlowMotion: return "切换慢动作";
		case AppKeyCode::rewind: return "回退（倒带）";
		case AppKeyCode::softReset: return "软重置";
		case AppKeyCode::hardReset: return "硬重置";
		case AppKeyCode::resetMenu: return "打开重置菜单";
		case AppKeyCode::macro1: return "C1";
		case AppKeyCode::macro2: return "C2";
		case AppKeyCode::macro3: return "C3";
		case AppKeyCode::macro4: return "C4";
		case AppKeyCode::netplayTalk: return "联机：按住说话";
		case AppKeyCode::netplayChat: return "联机：聊天";
	};
	return "";
}

}
