/*  This file is part of Imagine.

	Imagine is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Imagine is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Imagine.  If not, see <http://www.gnu.org/licenses/> */

#include <imagine/config/macros.h>
#include <imagine/input/Device.hh>
#include <imagine/logger/SystemLogger.hh>

namespace IG::Input
{

static SystemLogger log{"InputDev"};

constexpr auto keyButtonName(Key b)
{
	switch(b)
	{
		case 0: return "无";
		case Keycode::SPACE: return "空格";
		case Keycode::A: return "a";
		case Keycode::B: return "b";
		case Keycode::C: return "c";
		case Keycode::D: return "d";
		case Keycode::E: return "e";
		case Keycode::F: return "f";
		case Keycode::G: return "g";
		case Keycode::H: return "h";
		case Keycode::I: return "i";
		case Keycode::J: return "j";
		case Keycode::K: return "k";
		case Keycode::L: return "l";
		case Keycode::M: return "m";
		case Keycode::N: return "n";
		case Keycode::O: return "o";
		case Keycode::P: return "p";
		case Keycode::Q: return "q";
		case Keycode::R: return "r";
		case Keycode::S: return "s";
		case Keycode::T: return "t";
		case Keycode::U: return "u";
		case Keycode::V: return "v";
		case Keycode::W: return "w";
		case Keycode::X: return "x";
		case Keycode::Y: return "y";
		case Keycode::Z: return "z";
		case Keycode::APOSTROPHE: return "'";
		case Keycode::COMMA: return ",";
		case Keycode::MINUS: return "-";
		case Keycode::PERIOD: return ".";
		case Keycode::SLASH: return "/";
		case Keycode::_0: return "0";
		case Keycode::_1: return "1";
		case Keycode::_2: return "2";
		case Keycode::_3: return "3";
		case Keycode::_4: return "4";
		case Keycode::_5: return "5";
		case Keycode::_6: return "6";
		case Keycode::_7: return "7";
		case Keycode::_8: return "8";
		case Keycode::_9: return "9";
		case Keycode::SEMICOLON: return ";";
		case Keycode::EQUALS: return "=";
		case Keycode::LEFT_BRACKET: return "[";
		case Keycode::BACKSLASH: return "\\";
		case Keycode::RIGHT_BRACKET: return "]";
		case Keycode::GRAVE: return "`";
		case Keycode::BACK: return "返回";
		case Keycode::ESCAPE: return "Esc";
		case Keycode::ENTER: return "回车";
		case Keycode::LALT: return "左 Alt";
		case Keycode::RALT: return "右 Alt";
		case Keycode::LSHIFT: return "左 Shift";
		case Keycode::RSHIFT: return "右 Shift";
		case Keycode::LCTRL: return "左 Ctrl";
		case Keycode::RCTRL: return "右 Ctrl";
		case Keycode::UP: return "上";
		case Keycode::RIGHT: return "右";
		case Keycode::DOWN: return "下";
		case Keycode::LEFT: return "左";
		case Keycode::BACK_SPACE: return "退格";
		case Keycode::MENU: return "菜单";
		case Keycode::HOME: return "Home";
		case Keycode::END: return "End";
		case Keycode::INSERT: return "Insert";
		case Keycode::DELETE: return "Delete";
		case Keycode::TAB: return "Tab";
		case Keycode::SCROLL_LOCK: return "滚动锁定";
		case Keycode::CAPS: return "大写锁定";
		case Keycode::PAUSE: return "暂停";
		case Keycode::LSUPER: return "左 Start/Option";
		case Keycode::RSUPER: return "右 Start/Option";
		case Keycode::PGUP: return "上一页";
		case Keycode::PGDOWN: return "下一页";
		case Keycode::PRINT_SCREEN: return "截屏键";
		case Keycode::NUM_LOCK: return "数字锁定";
		case Keycode::NUMPAD_0: return "小键盘 0";
		case Keycode::NUMPAD_1: return "小键盘 1";
		case Keycode::NUMPAD_2: return "小键盘 2";
		case Keycode::NUMPAD_3: return "小键盘 3";
		case Keycode::NUMPAD_4: return "小键盘 4";
		case Keycode::NUMPAD_5: return "小键盘 5";
		case Keycode::NUMPAD_6: return "小键盘 6";
		case Keycode::NUMPAD_7: return "小键盘 7";
		case Keycode::NUMPAD_8: return "小键盘 8";
		case Keycode::NUMPAD_9: return "小键盘 9";
		case Keycode::NUMPAD_DIV: return "小键盘 /";
		case Keycode::NUMPAD_MULT: return "小键盘 *";
		case Keycode::NUMPAD_SUB: return "小键盘 -";
		case Keycode::NUMPAD_ADD: return "小键盘 +";
		case Keycode::NUMPAD_DOT: return "小键盘 .";
		case Keycode::NUMPAD_COMMA: return "小键盘 ,";
		case Keycode::NUMPAD_ENTER: return "小键盘回车";
		case Keycode::NUMPAD_EQUALS: return "小键盘 =";
		#if CONFIG_PACKAGE_X11 || defined __ANDROID__
		case Keycode::AT: return "@";
		case Keycode::STAR: return "*";
		case Keycode::PLUS: return "+";
		case Keycode::POUND: return "#";
		case Keycode::LEFT_PAREN: return "(";
		case Keycode::RIGHT_PAREN: return ")";
		case Keycode::SEARCH: return "搜索";
		case Keycode::CLEAR: return "清除";
		case Keycode::EXPLORER: return "浏览器";
		case Keycode::MAIL: return "邮件";
		case Keycode::VOL_UP: return "音量+";
		case Keycode::VOL_DOWN: return "音量-";
		#endif
		#if CONFIG_PACKAGE_X11
		case Keycode::NUMPAD_INSERT: return "小键盘 Insert";
		case Keycode::NUMPAD_DELETE: return "小键盘 Delete";
		case Keycode::NUMPAD_BEGIN: return "小键盘 Begin";
		case Keycode::NUMPAD_HOME: return "小键盘 Home";
		case Keycode::NUMPAD_END: return "小键盘 End";
		case Keycode::NUMPAD_PGUP: return "小键盘上一页";
		case Keycode::NUMPAD_PGDOWN: return "小键盘下一页";
		case Keycode::NUMPAD_UP: return "小键盘上";
		case Keycode::NUMPAD_RIGHT: return "小键盘右";
		case Keycode::NUMPAD_DOWN: return "小键盘下";
		case Keycode::NUMPAD_LEFT: return "小键盘左";
		case Keycode::LMETA: return "左 Meta";
		case Keycode::RMETA: return "右 Meta";
		#endif
		case Keycode::F1: return "F1";
		case Keycode::F2: return "F2";
		case Keycode::F3: return "F3";
		case Keycode::F4: return "F4";
		case Keycode::F5: return "F5";
		case Keycode::F6: return "F6";
		case Keycode::F7: return "F7";
		case Keycode::F8: return "F8";
		case Keycode::F9: return "F9";
		case Keycode::F10: return "F10";
		case Keycode::F11: return "F11";
		case Keycode::F12: return "F12";
		case Keycode::GAME_A: return "A";
		case Keycode::GAME_B: return "B";
		case Keycode::GAME_C: return "C";
		case Keycode::GAME_X: return "X";
		case Keycode::GAME_Y: return "Y";
		case Keycode::GAME_Z: return "Z";
		case Keycode::GAME_L1: return "L1";
		case Keycode::GAME_R1: return "R1";
		case Keycode::GAME_L2: return "L2";
		case Keycode::GAME_R2: return "R2";
		case Keycode::GAME_LEFT_THUMB: return "左摇杆键";
		case Keycode::GAME_RIGHT_THUMB: return "右摇杆键";
		case Keycode::GAME_START: return "Start";
		case Keycode::GAME_SELECT: return "Select";
		case Keycode::GAME_MODE: return "模式";
		case Keycode::GAME_1: return "G1";
		case Keycode::GAME_2: return "G2";
		case Keycode::GAME_3: return "G3";
		case Keycode::GAME_4: return "G4";
		case Keycode::GAME_5: return "G5";
		case Keycode::GAME_6: return "G6";
		case Keycode::GAME_7: return "G7";
		case Keycode::GAME_8: return "G8";
		case Keycode::GAME_9: return "G9";
		case Keycode::GAME_10: return "G10";
		case Keycode::GAME_11: return "G11";
		case Keycode::GAME_12: return "G12";
		case Keycode::GAME_13: return "G13";
		case Keycode::GAME_14: return "G14";
		case Keycode::GAME_15: return "G15";
		case Keycode::GAME_16: return "G16";
		case Keycode::JS1_XAXIS_POS: return "X 轴+";
		case Keycode::JS1_XAXIS_NEG: return "X 轴-";
		case Keycode::JS1_YAXIS_POS: return "Y 轴+";
		case Keycode::JS1_YAXIS_NEG: return "Y 轴-";
		case Keycode::JS2_XAXIS_POS: return "X 轴+ 2";
		case Keycode::JS2_XAXIS_NEG: return "X 轴- 2";
		case Keycode::JS2_YAXIS_POS: return "Y 轴+ 2";
		case Keycode::JS2_YAXIS_NEG: return "Y 轴- 2";
		case Keycode::JS3_XAXIS_POS: return "X 轴+ 3";
		case Keycode::JS3_XAXIS_NEG: return "X 轴- 3";
		case Keycode::JS3_YAXIS_POS: return "Y 轴+ 3";
		case Keycode::JS3_YAXIS_NEG: return "Y 轴- 3";
		case Keycode::JS_POV_XAXIS_POS: return "POV 右";
		case Keycode::JS_POV_XAXIS_NEG: return "POV 左";
		case Keycode::JS_POV_YAXIS_POS: return "POV 下";
		case Keycode::JS_POV_YAXIS_NEG: return "POV 上";
		case Keycode::JS_RUDDER_AXIS_POS: return "方向舵右";
		case Keycode::JS_RUDDER_AXIS_NEG: return "方向舵左";
		case Keycode::JS_WHEEL_AXIS_POS: return "方向盘右";
		case Keycode::JS_WHEEL_AXIS_NEG: return "方向盘左";
		case Keycode::JS_LTRIGGER_AXIS: return "左扳机";
		case Keycode::JS_RTRIGGER_AXIS: return "右扳机";
		case Keycode::JS_GAS_AXIS: return "油门";
		case Keycode::JS_BRAKE_AXIS: return "刹车";
		// Android-specific
		#ifdef __ANDROID__
		case Keycode::SYMBOL: return "符号";
		case Keycode::NUM: return "数字";
		case Keycode::FUNCTION: return "功能";
		case Keycode::CENTER: return "中键";
		case Keycode::CAMERA: return "相机";
		case Keycode::CALL: return "拨号";
		case Keycode::END_CALL: return "挂断";
		case Keycode::FOCUS: return "对焦";
		case Keycode::HEADSET_HOOK: return "耳机键";
		case Keycode::MEDIA_PLAY_PAUSE: return "播放/暂停";
		case Keycode::MEDIA_STOP: return "停止";
		case Keycode::MEDIA_NEXT: return "下一首";
		case Keycode::MEDIA_PREVIOUS: return "上一首";
		case Keycode::MEDIA_REWIND: return "快退";
		case Keycode::MEDIA_FAST_FORWARD: return "快进";
		#endif
	}
	return "";
}

constexpr const char* ps3SysButtonName([[maybe_unused]] Key b)
{
	#if defined __ANDROID__
	switch(b)
	{
		case PS3Key::CROSS: return "叉";
		case PS3Key::CIRCLE: return "圆";
		case PS3Key::SQUARE: return "方";
		case PS3Key::TRIANGLE: return "三角";
		case PS3Key::PS: return "PS";
		case Keycode::GAME_LEFT_THUMB: return "L3";
		case Keycode::GAME_RIGHT_THUMB: return "R3";
	}
	return nullptr;
	#else
	return nullptr;
	#endif
}

#ifdef __ANDROID__
constexpr const char* xperiaPlayButtonName(Key b)
{
	switch(b)
	{
		case XperiaPlayKey::CROSS: return "叉";
		case XperiaPlayKey::CIRCLE: return "圆";
		case XperiaPlayKey::SQUARE: return "方";
		case XperiaPlayKey::TRIANGLE: return "三角";
	}
	return nullptr;
}

constexpr const char* ouyaButtonName(Key b)
{
	switch(b)
	{
		case OuyaKey::O: return "O";
		case OuyaKey::U: return "U";
		case OuyaKey::Y: return "Y";
		case OuyaKey::A: return "A";
		case OuyaKey::L3: return "L3";
		case OuyaKey::R3: return "R3";
		case Keycode::MENU: return "系统";
	}
	return nullptr;
}
#endif

#ifdef CONFIG_MACHINE_PANDORA
constexpr const char* openPandoraButtonName(Key b)
{
	switch(b)
	{
		case PandoraKey::L: return "L";
		case PandoraKey::R: return "R";
		case PandoraKey::A: return "A";
		case PandoraKey::B: return "B";
		case PandoraKey::Y: return "Y";
		case PandoraKey::X: return "X";
		case PandoraKey::SELECT: return "Select";
		case PandoraKey::START: return "Start";
		case PandoraKey::LOGO: return "Logo";
	}
	return nullptr;
}
#endif

BaseDevice::BaseDevice(int id, Map map, DeviceTypeFlags typeFlags, std::string name):
	name_{std::move(name)}, id_{id}, typeFlags_{typeFlags}, map_{map} {}

void Device::setICadeMode(bool on)
{
	visit([&](auto &d)
	{
		if constexpr(requires {d.setICadeMode(on);})
			d.setICadeMode(on);
	});
}

bool Device::iCadeMode() const
{
	return visit([](auto &d)
	{
		if constexpr(requires {d.iCadeMode();})
			return d.iCadeMode();
		else
			return false;
	});
}

void Device::setJoystickAxesAsKeys(AxisSetId id, bool on)
{
	if(auto axis1 = motionAxis(toAxisIds(id).first))
		axis1->setEmulatesKeys(map(), on);
	if(auto axis2 = motionAxis(toAxisIds(id).second))
		axis2->setEmulatesKeys(map(), on);
}

bool Device::joystickAxesAsKeys(AxisSetId id)
{
	if(auto axis2 = motionAxis(toAxisIds(id).second))
		return axis2->emulatesKeys();
	return false;
}

Axis *Device::motionAxis(AxisId id)
{
	auto axes = motionAxes();
	auto it = std::ranges::find_if(axes, [&](auto &axis){ return axis.id() == id; });
	if(it == std::end(axes))
		return nullptr;
	return &(*it);
}

const char *Device::keyName(Key k) const
{
	auto customName = visit([&](auto &d) -> const char *
	{
		if constexpr(requires {d.keyName(k);})
			return d.keyName(k);
		else
			return nullptr;
	});
	if(customName)
		return customName;
	switch(map())
	{
		default: return "";
		case Map::SYSTEM:
		{
			auto subtypeButtonName = [](Subtype subtype, [[maybe_unused]] Key k) -> const char *
				{
					switch(subtype)
					{
						#ifdef __ANDROID__
						case Subtype::XPERIA_PLAY: return xperiaPlayButtonName(k);
						case Subtype::OUYA_CONTROLLER: return ouyaButtonName(k);
						case Subtype::PS3_CONTROLLER: return ps3SysButtonName(k);
						#endif
						#ifdef CONFIG_MACHINE_PANDORA
						case Subtype::PANDORA_HANDHELD: return openPandoraButtonName(k);
						#endif
						default: return {};
					}
				};
			const char *name = subtypeButtonName(subtype(), k);
			if(!name)
				return keyButtonName(k);
			return name;
		}
	}
}

std::string Device::keyString(Key k, KeyNameFlags flags) const
{
	if(auto name = keyName(k);
		std::string_view{name}.size())
	{
		if(flags.basicModifiers)
		{
			switch(k)
			{
				case Keycode::LALT:
				case Keycode::RALT: return "Alt";
				case Keycode::LSHIFT:
				case Keycode::RSHIFT: return "Shift";
				case Keycode::LCTRL:
				case Keycode::RCTRL: return "Ctrl";
			}
		}
		return std::string{name};
	}
	else
	{
		return std::format("Key Code {:#X}", k);
	}
}

std::string Device::displayName() const
{
	return makeDisplayName(name(), enumId());
}

std::string Device::makeDisplayName(std::string_view name, int id)
{
	if(id)
	{
		return std::format("{} #{}", name, id + 1);
	}
	else
	{
		return std::string{name};
	}
}

Map Device::map() const
{
	return visit([](auto &d){ return d.map_; });
}

static DeviceSubtype gamepadSubtype(std::string_view name)
{
	if(name == "Sony PLAYSTATION(R)3 Controller")
	{
		log.info("detected PS3 gamepad");
		return DeviceSubtype::PS3_CONTROLLER;
	}
	else if(name == "OUYA Game Controller")
	{
		log.info("detected OUYA gamepad");
		return DeviceSubtype::OUYA_CONTROLLER;
	}
	return {};
}

static std::string_view gamepadName(uint32_t vendorProductId)
{
	if(vendorProductId == 0x054c05c4) // DualShock 4
	{
		log.info("detected DualShock 4 gamepad");
		return "DualShock 4";
	}
	return {};
}

void BaseDevice::updateGamepadSubtype(std::string_view name, uint32_t vendorProductId)
{
	if(auto updatedSubtype = gamepadSubtype(name);
		updatedSubtype != DeviceSubtype::NONE)
	{
		subtype_ = updatedSubtype;
	}
	if(auto updatedName = gamepadName(vendorProductId);
		updatedName.size())
	{
		name_ = updatedName;
	}
}

}
