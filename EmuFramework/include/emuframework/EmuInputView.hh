#pragma once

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

#include <emuframework/EmuAppHelper.hh>
#include <memory>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gui/View.hh>
#include <imagine/gfx/GfxText.hh>
#include <imagine/gfx/Quads.hh>
#endif

namespace EmuEx
{

using namespace IG;
class VController;
class EmuApp;
class EmuVideoLayer;
class EmuViewController;
class FloatBar;
class TranslationOverlay;
class ChatOverlay;
enum class AltSpeedMode;

class EmuInputView : public View, public EmuAppHelper
{
public:
	EmuInputView();
	EmuInputView(ViewAttachParams attach, VController &vCtrl, EmuVideoLayer &videoLayer);
	~EmuInputView();
	void place() final;
	void draw(Gfx::RendererCommands &__restrict__, ViewDrawParams p = {}) const final;
	bool inputEvent(const Input::Event&, ViewInputEventParams p = {}) final;
	void resetInput();
	bool toggleAltSpeedMode(AltSpeedMode);
	bool setAltSpeedMode(AltSpeedMode, bool on);
	// fast forward switched on from a menu: it stays on across menu visits
	// (resetInput() clears the ordinary toggle) until switched off
	bool toggleFastForwardLatch();
	bool fastForwardLatched() const { return fastForwardLatch; }
	// the menus' 「加速」 steps through the enabled speed levels: -1 = off, else
	// an index into GameMenuSettings::enabledSpeedLevels()
	int speedLevel() const { return speedLevelIdx; }
	int speedLevelPercent() const { return levelSpeed; }
	void setSpeedLevel(int idx);
	FloatBar &floatBar() { return *floatBar_; }
	TranslationOverlay &translationOverlay() { return *translation_; }
	ChatOverlay &chatOverlay() { return *chat_; }
	VController *activeVController() const { return vController; }
	void setSystemGestureExclusion(bool on);
	int uiElementHeight() const;

private:
	VController *vController{};
	EmuVideoLayer *videoLayer{};
	bool speedToggleActive{};
	bool fastForwardLatch{};
	int speedLevelIdx{-1};
	int levelSpeed{};
	std::unique_ptr<FloatBar> floatBar_;
	std::unique_ptr<TranslationOverlay> translation_;
	std::unique_ptr<ChatOverlay> chat_;

	void updateRunSpeed(AltSpeedMode);
};

}
