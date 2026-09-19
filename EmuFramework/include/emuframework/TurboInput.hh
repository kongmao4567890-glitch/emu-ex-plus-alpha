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

#include <emuframework/inputDefs.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/util/container/ArrayList.hh>
#endif

namespace EmuEx
{

class EmuApp;

struct TurboInput
{
	// One full press+release cycle, in emulated frames: the key is held for the
	// first half and released for the second. At 60Hz a period of 4 is 15
	// presses a second; the useful range runs from every other frame (30/s,
	// which some games read as a held button) down to a slow, deliberate tap.
	static constexpr uint8_t defaultFrames = 4;
	static constexpr uint8_t minFrames = 2;
	static constexpr uint8_t maxFrames = 20;

	StaticArrayList<KeyInfo, 5> keys;
	int clock{};
	uint8_t frames{defaultFrames};

	static constexpr bool isValidFrames(uint8_t f) { return f >= minFrames && f <= maxFrames; }

	constexpr TurboInput() = default;
	void addEvent(KeyInfo);
	void removeEvent(KeyInfo);
	void updateEvent(EmuApp &, KeyInfo, Input::Action);
	void update(EmuApp &);
};

}
