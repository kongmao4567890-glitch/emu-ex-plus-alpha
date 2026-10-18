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

#include "GameMenuUI.hh"
#include <imagine/base/ApplicationContext.hh>
#include <optional>
#include <mutex>
#include <atomic>

namespace EmuEx
{

using namespace IG;
class EmuInputView;

// The game translator's result drawn over the game: each translated line on
// a dark box where the original text was (or all of them in one box at the
// top left), until a double tap on it clears it
class TranslationOverlay
{
public:
	TranslationOverlay(ViewAttachParams, EmuInputView &);
	void setResult(int frameWidth, int frameHeight, std::vector<ApplicationContext::TranslatedText>);
	void clear();
	bool isActive() const { return hasTexts; }
	void place(WRect gameRect);
	void draw(Gfx::RendererCommands &__restrict__) const;
	bool pointerEvent(const Input::MotionEvent &);

private:
	EmuInputView &view;
	GM::Painter painter;
	GM::Labels labels;
	std::vector<ApplicationContext::TranslatedText> texts;
	std::vector<WRect> boxes;
	WSize frameSize{};
	WRect gameRect{};
	std::optional<Gfx::GlyphTextureSet> face;
	int facePx{};
	SteadyClockTimePoint lastTapTime{};
	// laid out on the drawing thread, set from the main thread
	std::mutex layoutMutex;
	std::atomic_bool hasTexts{};
	std::atomic_bool prepareRequested{};
	bool dirty{};

	void layout();
	void prepareLocked();
	void requestPrepare();
	Gfx::GlyphTextureSet &faceForSize(int px);
};

}
