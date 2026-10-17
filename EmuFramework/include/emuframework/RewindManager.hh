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

#include <emuframework/defs.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/base/PausableTimer.hh>
#include <imagine/util/memory/FlexArray.hh>
#include <imagine/time/Time.hh>
#include <emuframework/EmuVideo.hh>
#include <vector>

namespace IG
{
class MapIO;
class FileIO;
}
#endif

namespace EmuEx
{

using namespace IG;

class EmuApp;

class RewindManager
{
public:
	RewindManager(EmuApp &);
	void clear();
	bool reset();
	void rewindState(EmuApp &);
	// states that can be rewound to right now
	size_t availableStates() const
	{
		size_t count{};
		for(size_t i = 0; i < maxStates && i < stateEntries.size(); i++)
		{
			if(stateEntries[i].size)
				count++;
		}
		return count;
	}
	// saved states newest first, for the game menu's rewind list
	struct Snapshot
	{
		size_t stepsBack{}; // 1 = the newest
		WallClockTimePoint time{};
		const VideoThumbnail *thumbnail{};
	};
	std::vector<Snapshot> snapshots() const;
	// go back to the state stepsBack saves ago, dropping the newer ones
	bool rewindTo(EmuApp &, size_t stepsBack);
	void startTimer();
	void pauseTimer();
	void resetTimer();
	bool readConfig(MapIO &, unsigned key);
	void writeConfig(FileIO &) const;

	void updateMaxStates(size_t max)
	{
		maxStates = max;
		reset();
	}

	bool reset(size_t stateSize_)
	{
		stateSize = stateSize_;
		return reset();
	}

private:
	struct StateEntry
	{
		size_t size{};
		uint8_t data[];
	};

	struct StateMeta
	{
		WallClockTimePoint time{};
		VideoThumbnail thumbnail;
	};

	FlexArray<StateEntry> stateEntries;
	std::vector<StateMeta> stateMeta;
	size_t stateIdx{};
public:
	size_t stateSize{};
	size_t maxStates{};
	PausableTimer<Seconds> saveTimer;

private:
	void saveState(EmuApp &);
};

}
