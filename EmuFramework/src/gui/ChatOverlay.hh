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
#include <imagine/base/Timer.hh>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace EmuEx
{

using namespace IG;
class EmuInputView;

// 「联机对战」's chat over the game: the last few messages in a see-through box
// at the top left of the picture, each for a few seconds
class ChatOverlay
{
public:
	ChatOverlay(ViewAttachParams, EmuInputView &);
	// main thread
	void add(std::string_view name, std::string_view text, bool self);
	void clear();
	// the connection's state in a line at the top right (empty: none)
	void setStatus(std::string);
	void place(WRect gameRect);
	void draw(Gfx::RendererCommands &__restrict__) const;

private:
	struct Line
	{
		std::string text;
		bool self{};
		SteadyClockTimePoint expires{};
	};
	EmuInputView &view;
	GM::Painter painter;
	GM::Labels labels;
	std::vector<Line> lines;
	std::string status;
	WRect gameRect{};
	std::optional<Gfx::GlyphTextureSet> face;
	int facePx{};
	Timer expireTimer;
	// laid out on the main thread, drawn on the one presenting frames
	std::mutex layoutMutex;
	std::atomic_bool hasLines{};
	std::atomic_bool prepareRequested{};
	bool dirty{};

	void layout();
	void prepareLocked();
	void requestPrepare();
	bool expire();
	Gfx::GlyphTextureSet &faceForSize(int px);
};

}
