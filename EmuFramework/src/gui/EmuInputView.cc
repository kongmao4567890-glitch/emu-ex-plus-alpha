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
import imagine;

namespace EmuEx
{

[[maybe_unused]] constexpr SystemLogger log{"EmuInputView"};

EmuInputView::EmuInputView() {}

EmuInputView::EmuInputView(ViewAttachParams attach, VController &vCtrl, EmuVideoLayer &videoLayer):
	View(attach),
	vController{&vCtrl},
	videoLayer{&videoLayer},
	floatBtnText{attach.rendererTask, &attach.viewManager.defaultFace},
	floatBtnQuads{attach.rendererTask, {.size = 1}} {}

void EmuInputView::draw(Gfx::RendererCommands&__restrict__ cmds, ViewDrawParams) const
{
	vController->draw(cmds);
	if(!floatButtonVisible() || !floatBtnQuads)
		return;
	using namespace Gfx;
	cmds.basicEffect().disableTexture(cmds);
	cmds.basicEffect().setModelView(cmds, Mat4::ident());
	cmds.set(BlendMode::ALPHA);
	cmds.setColor(ColorName::WHITE);
	cmds.setVertexArray(floatBtnQuads);
	cmds.setVertexBuffer(floatBtnQuads);
	cmds.drawQuads(0, 1);
	floatBtnText.draw(cmds, floatBtnRect.pos(C2DO), C2DO, Color{.85f, .9f, 1.f});
}

void EmuInputView::place()
{
	vController->place();
	placeFloatButton();
}

bool EmuInputView::floatButtonVisible() const
{
	return app().showFloatButton && system().hasContent();
}

void EmuInputView::placeFloatButton()
{
	auto r = viewRect();
	if(r.xSize() <= 0)
		return;
	int h = std::max(16, View::navBarHeight(defaultFace()));
	int w = h * 3 / 4;
	int margin = h / 4;
	int y = r.y + r.ySize() * 2 / 5 - h / 2;
	bool right = app().floatButtonOnRight;
	int x = right ? r.x2 - margin - w : r.x + margin;
	floatBtnRect = {{x, y}, {x + w, y + h}};
	floatBtnQuads.write(0, {.bounds = floatBtnRect.as<int16_t>(),
		.color = Gfx::PackedColor::format.build(.15, .2, .3, .55)});
	floatBtnText.resetString(right ? "<" : ">");
	floatBtnText.compile();
	floatBtnText.makeGlyphs();
}

void EmuInputView::resetInput()
{
	vController->resetInput();
	vController->updateAltSpeedModeInput({}, false);
	speedToggleActive = false;
	if(fastForwardLatch)
		setAltSpeedMode(AltSpeedMode::fast, true);
	floatBtnPressed = false;
	// the side or visibility may have changed in the menu
	placeFloatButton();
}

bool EmuInputView::toggleAltSpeedMode(AltSpeedMode mode)
{
	auto on = setAltSpeedMode(mode, speedToggleActive ^ true);
	if(mode == AltSpeedMode::fast)
		fastForwardLatch = on;
	return on;
}

bool EmuInputView::toggleFastForwardLatch()
{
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
	app().setRunSpeed(speedToggleActive ? app().altSpeedAsDouble(mode) : 1.);
}

bool EmuInputView::inputEvent(const Input::Event& e, ViewInputEventParams)
{
	return e.visit(overloaded
	{
		[&](const Input::MotionEvent &motionEv)
		{
			if(!motionEv.isPointer())
				return false;
			if(floatButtonVisible())
			{
				if(motionEv.pushed() && floatBtnRect.overlaps(motionEv.pos()))
				{
					floatBtnPressed = true;
					return true;
				}
				if(floatBtnPressed)
				{
					if(motionEv.isOff())
					{
						floatBtnPressed = false;
						if(!motionEv.canceled() && floatBtnRect.overlaps(motionEv.pos()))
						{
							auto &emuApp = app();
							emuApp.viewController().pushAndShow(std::make_unique<QuickMenuView>(emuApp.attachParams()), e, false, true);
						}
					}
					return true;
				}
			}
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
		auto rectsSize = vController->deviceElements().size();
		WRect rects[rectsSize];
		for(auto &&[i, e] : enumerate(vController->deviceElements()))
		{
			rects[i] = e.realBounds();
		}
		window().setSystemGestureExclusionRects({rects, rectsSize});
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
