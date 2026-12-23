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

#include <emuframework/RewindManager.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/Option.hh>
import imagine;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"RewindMgr"};
constexpr Seconds defaultSaveFreq{1};

RewindManager::RewindManager(EmuApp &app):
	saveTimer
	{
		defaultSaveFreq,
		{.debugLabel = "RewindManager::saveStateTimer"},
		[this, &app]
		{
			//log.debug("running rewind save state timer");
			saveState(app);
			saveTimer.update();
			return true;
		}
	} {}

void RewindManager::clear()
{
	saveTimer.cancel();
	stateEntries = {};
	stateMeta = {};
	stateIdx = 0;
	stateSize = 0;
}

bool RewindManager::reset()
{
	if(!stateSize)
		return true;
	try
	{
		if(maxStates)
			log.info("allocating {} states of size:{}", maxStates, stateSize);
		stateEntries.reset(maxStates, stateSize);
		stateMeta.clear();
		stateMeta.resize(maxStates);
		stateIdx = 0;
		return true;
	}
	catch(...)
	{
		return false;
	}
}

void RewindManager::saveState(EmuApp &app)
{
	assume(maxStates);
	assume(stateIdx < maxStates);
	//log.debug("saving rewind state index:{}", stateIdx);
	auto &entry = stateEntries[stateIdx];
	if(stateIdx < stateMeta.size())
		stateMeta[stateIdx] = {WallClock::now(), app.video.lastFrameThumbnail().scaledDown(160)};
	stateIdx = stateIdx + 1 == maxStates ? 0 : stateIdx + 1;
	entry.size = app.writeState({entry.data, stateSize}, {.uncompressed = true});
}

std::vector<RewindManager::Snapshot> RewindManager::snapshots() const
{
	std::vector<Snapshot> list;
	if(!maxStates || stateEntries.size() < maxStates)
		return list;
	auto idx = stateIdx;
	for(size_t step = 1; step <= maxStates; step++)
	{
		idx = idx ? idx - 1 : maxStates - 1;
		if(!stateEntries[idx].size)
			break;
		Snapshot snap{.stepsBack = step};
		if(idx < stateMeta.size())
		{
			snap.time = stateMeta[idx].time;
			if(stateMeta[idx].thumbnail)
				snap.thumbnail = &stateMeta[idx].thumbnail;
		}
		list.push_back(snap);
	}
	return list;
}

bool RewindManager::rewindTo(EmuApp &app, size_t stepsBack)
{
	if(!maxStates || !stepsBack || stepsBack > availableStates())
		return false;
	if(!app.netplay.allowLocalStateChange())
		return false;
	// drop the saves newer than the one asked for, rewindState() loads the next
	for(size_t i = 1; i < stepsBack; i++)
	{
		auto prevIdx = stateIdx ? stateIdx - 1 : maxStates - 1;
		if(!stateEntries[prevIdx].size)
			return false;
		stateEntries[prevIdx].size = 0;
		stateIdx = prevIdx;
	}
	rewindState(app);
	return true;
}

void RewindManager::rewindState(EmuApp &app)
{
	if(!maxStates)
		return;
	assume(stateIdx < maxStates);
	auto prevIdx = stateIdx ? stateIdx - 1 : maxStates - 1;
	auto &entry = stateEntries[prevIdx];
	if(!entry.size)
		return;
	if(!app.netplay.allowLocalStateChange())
		return;
	log.info("rewinding to state index:{}", prevIdx);
	app.readState({entry.data, std::exchange(entry.size, 0)});
	stateIdx = prevIdx;
	saveTimer.reset();
}

void RewindManager::startTimer()
{
	if(!stateEntries.size())
		return;
	saveTimer.start();
}

void RewindManager::pauseTimer()
{
	saveTimer.pause();
}

bool RewindManager::readConfig(MapIO &io, unsigned key)
{
	switch(key)
	{
		default: return false;
		case CFGKEY_REWIND_STATES: return readOptionValue<uint32_t>(io, [&](auto m){ maxStates = m; });
		case CFGKEY_REWIND_TIMER_SECS: return readOptionValue<int16_t>(io, [&](auto s)
		{
			if(s > 0)
				saveTimer.frequency = Seconds{s};
		});
	}
}

void RewindManager::writeConfig(FileIO &io) const
{
	writeOptionValueIfNotDefault(io, CFGKEY_REWIND_STATES, uint32_t(maxStates), 0u);
	writeOptionValueIfNotDefault(io, CFGKEY_REWIND_TIMER_SECS, int16_t(saveTimer.frequency.count()), defaultSaveFreq.count());
}

}
