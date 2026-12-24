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

#include <emuframework/EmuInputView.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/GameMenuView.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Mat4.hh>
#include "../InputDeviceData.hh"
#include "FloatBar.hh"
#include "TranslationOverlay.hh"
#include "ChatOverlay.hh"
import imagine;

namespace EmuEx
{

[[maybe_unused]] constexpr SystemLogger log{"EmuInputView"};

EmuInputView::EmuInputView() {}

EmuInputView::EmuInputView(ViewAttachParams attach, VController &vCtrl, EmuVideoLayer &videoLayer):
	View(attach),
	vController{&vCtrl},
	videoLayer{&videoLayer},
	floatBar_{std::make_unique<FloatBar>(attach, *this)},
	translation_{std::make_unique<TranslationOverlay>(attach, *this)},
	chat_{std::make_unique<ChatOverlay>(attach, *this)} {}

EmuInputView::~EmuInputView() = default;

void EmuInputView::draw(Gfx::RendererCommands&__restrict__ cmds, ViewDrawParams) const
{
	if(translation_)
		translation_->draw(cmds);
	if(chat_)
		chat_->draw(cmds);
	vController->draw(cmds);
	if(floatBar_)
		floatBar_->draw(cmds);
}

void EmuInputView::place()
{
	vController->place();
	if(floatBar_)
		floatBar_->place(viewRect());
	if(translation_)
		translation_->place(videoLayer->contentRect());
	if(chat_)
		chat_->place(videoLayer->contentRect());
}

void EmuInputView::resetInput()
{
	vController->resetInput();
	vController->updateAltSpeedModeInput({}, false);
	speedToggleActive = false;
	if(fastForwardLatch)
		setAltSpeedMode(AltSpeedMode::fast, true);
	if(floatBar_)
	{
		// the side, items or visibility may have changed in the menu
		floatBar_->collapse();
		floatBar_->place(viewRect());
	}
}

void EmuInputView::setSpeedLevel(int idx)
{
	auto levels = app().gameMenu.enabledSpeedLevels();
	if(idx >= int(levels.size()))
		idx = -1;
	speedLevelIdx = idx;
	if(idx < 0)
	{
		levelSpeed = 0;
		fastForwardLatch = false;
		setAltSpeedMode(AltSpeedMode::fast, false);
		return;
	}
	levelSpeed = levels[idx];
	fastForwardLatch = true;
	if(speedToggleActive)
		updateRunSpeed(AltSpeedMode::fast);
	else
		setAltSpeedMode(AltSpeedMode::fast, true);
}

bool EmuInputView::toggleAltSpeedMode(AltSpeedMode mode)
{
	// a key toggling speed takes over from the menus' speed level
	speedLevelIdx = -1;
	levelSpeed = 0;
	auto on = setAltSpeedMode(mode, speedToggleActive ^ true);
	if(mode == AltSpeedMode::fast)
		fastForwardLatch = on;
	return on;
}

bool EmuInputView::toggleFastForwardLatch()
{
	speedLevelIdx = -1;
	levelSpeed = 0;
	fastForwardLatch = !fastForwardLatch;
	setAltSpeedMode(AltSpeedMode::fast, fastForwardLatch);
	return fastForwardLatch;
}

bool EmuInputView::setAltSpeedMode(AltSpeedMode mode, bool on)
{
	if(speedToggleActive == on)
		return speedToggleActive;
	speedToggleActive = on;
	vController->updateAltSpeedModeInput(mode, on);
	updateRunSpeed(mode);
	return speedToggleActive;
}

void EmuInputView::updateRunSpeed(AltSpeedMode mode)
{
	double speed = 1.;
	if(speedToggleActive)
		speed = mode == AltSpeedMode::fast && levelSpeed ? levelSpeed / 100. : app().altSpeedAsDouble(mode);
	app().setRunSpeed(speed);
}

bool EmuInputView::inputEvent(const Input::Event& e, ViewInputEventParams)
{
	return e.visit(overloaded
	{
		[&](const Input::MotionEvent &motionEv)
		{
			if(!motionEv.isPointer())
				return false;
			if(floatBar_ && floatBar_->pointerEvent(motionEv, e))
				return true;
			if(translation_ && translation_->pointerEvent(motionEv))
				return true;
			if(app().viewController().emuView.systemInfoPointerEvent(motionEv, e))
				return true;
			return vController->pointerInputEvent(motionEv, videoLayer->contentRect());
		},
		[&](const Input::KeyEvent &keyEv)
		{
			if(vController->keyInput(keyEv))
				return true;
			auto &emuApp = app();
			auto &devData = inputDevData(*keyEv.device());
			const auto &actionTable = devData.actionTable;
			if(!actionTable.size()) [[unlikely]]
				return false;
			assume(keyEv.device());
			const auto &actionGroup = actionTable[keyEv.key()];
			bool isPushed = keyEv.pushed();
			bool isRepeated = keyEv.repeated();
			bool didAction = false;
			static constexpr bool printKeyEvent = false;
			if(printKeyEvent && !isRepeated)
			{
				app().postMessage(std::format("{}按键：{}，来自设备：{}",
					isPushed ? "按下" : "松开", keyEv.device()->keyName(keyEv.key()),
					keyEv.device()->name()));
			}
			devData.updateInputKey(keyEv);
			for(auto keyInfo : actionGroup)
			{
				if(!keyInfo)
					break;
				didAction = true;
				if(isRepeated) // only consume the event
					break;
				if(keyInfo.isComboKey())
				{
					auto &comboKeyMapping = devData.keyCombos[keyInfo.codes[1]];
					if(isPushed)
					{
						if(devData.keysArePushed(comboKeyMapping.mapKey))
						{
							emuApp.handleKeyInput(comboKeyMapping.key, e);
							break; // combo keys are always first and short-circuit the loop when pushed (e.g. "Shift + A" doesn't trigger "A")
						}
					}
					else
					{
						emuApp.handleKeyInput(comboKeyMapping.key, e);
					}
				}
				else
				{
					if(emuApp.handleKeyInput(keyInfo, e))
						break;
				}
			}
			return didAction
				|| keyEv.isGamepad() // consume all gamepad events
				|| devData.devConf.shouldHandleUnboundKeys;
		}
	});
}

void EmuInputView::setSystemGestureExclusion(bool on)
{
	if(on)
	{
		std::vector<WRect> rects;
		for(auto &e : vController->deviceElements())
			rects.push_back(e.realBounds());
		window().setSystemGestureExclusionRects({rects.data(), rects.size()});
	}
	else
		window().setSystemGestureExclusionRects({});
}

int EmuInputView::uiElementHeight() const
{
	if(!vController)
		return 0;
	return View::navBarHeight(vController->face());
}

}
