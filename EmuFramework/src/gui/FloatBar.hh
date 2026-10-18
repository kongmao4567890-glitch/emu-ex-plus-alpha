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
#include <emuframework/GameMenuSettings.hh>
#include <mutex>
#include <atomic>
#include <optional>

namespace EmuEx
{

using namespace IG;
class EmuInputView;

// The in-game floating button: a small arrow on the screen's edge the player
// can drag up and down (and across to the other side), opening into a bar of
// round buttons for the game menu's most used actions
class FloatBar
{
public:
	FloatBar(ViewAttachParams, EmuInputView &);
	void place(WRect viewRect);
	void draw(Gfx::RendererCommands &__restrict__) const;
	// true when the event was the bar's
	bool pointerEvent(const Input::MotionEvent &, const Input::Event &);
	void collapse();
	bool isExpanded() const { return expanded; }
	bool isVisible() const;
	// lays out a pending change; main thread only
	void prepare();

private:
	struct Cell
	{
		WRect rect;
		int item; // FloatItemId, -1 = collapse
	};

	EmuInputView &view;
	GM::Painter painter;
	GM::Labels labels;
	std::vector<Cell> cells;
	WRect area{}, buttonRect{}, panelRect{};
	WPt downPos{};
	WPt dragPos{};
	int pressedCell{-2}; // -2 none, -3 the button
	bool expanded{};
	bool dragging{};

	// laid out on the main thread, drawn on the renderer thread
	std::recursive_mutex layoutMutex;
	bool dirty{true};
	std::atomic_bool prepareRequested{};

	EmuApp &app() const;
	void rebuild();
	void layout();
	void requestPrepare();
	bool handlePointer(const Input::MotionEvent &, std::optional<FloatItemId> &action);
	void run(FloatItemId, const Input::Event &);
	std::string label(FloatItemId) const;
};

}
