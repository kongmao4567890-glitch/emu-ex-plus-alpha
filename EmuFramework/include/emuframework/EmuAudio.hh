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

#include <emuframework/EmuOptions.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/audio/OutputStream.hh>
#include <imagine/audio/Manager.hh>
#include <imagine/time/Time.hh>
#include <imagine/util/container/RingBuffer.hh>
#include <imagine/util/used.hh>
#endif
#ifndef IG_USE_MODULE_STD
#include <memory>
#include <atomic>
#include <vector>
#include <span>
#endif

#ifndef IG_USE_MODULE_IMAGINE
namespace IG
{
class MapIO;
class FileIO;
}
#endif

namespace EmuEx
{

using namespace IG;

struct AudioFlags
{
	uint8_t
	enabled{},
	enabledDuringAltSpeed{};

	constexpr bool operator ==(AudioFlags const &) const = default;
};

inline constexpr AudioFlags defaultAudioFlags{.enabled = 1, .enabledDuringAltSpeed = 1};

class EmuAudio
{
public:
	enum class AudioWriteState : uint8_t
	{
		BUFFER,
		ACTIVE,
		UNDERRUN,
		MULTI_UNDERRUN
	};

	EmuAudio(ApplicationContext);
	void open();
	void start(FloatSeconds bufferDuration);
	void stop();
	void close();
	void flush();
	void writeFrames(const void *samples, size_t framesToWrite);
	void setRate(int rate);
	int rate() const { return rate_; }
	int maxRate() const { return defaultRate; }
	void setStereo(bool on);
	void setSpeedMultiplier(double speed);
	float volume() const { return currentVolume; }
	// 「联机对战」's voice chat: the game quieter while someone talks (1 = as set), any thread
	void setDuckLevel(float level) { duckTarget.store(level, std::memory_order_relaxed); }
	bool setMaxVolume(int8_t vol);
	int8_t maxVolume() const { return std::round(maxVolume_ * 100.f); }
	void setOutputAPI(Audio::Api);
	Audio::Api outputAPI() const { return audioAPI; }
	void setEnabled(bool on);
	bool isEnabled() const;
	void setEnabledDuringAltSpeed(bool on);
	bool isEnabledDuringAltSpeed() const;
	// sped up or slowed sound keeps its pitch (time-stretched) instead of
	// playing higher or lower
	void setKeepPitch(bool on);
	bool keepsPitch() const { return keepPitch; }
	// while sped up, play the music at its normal speed in pieces, skipping
	// ahead (in time with the beat) between them
	void setFastSegments(bool on);
	bool fastSegments() const { return ffSegments; }
	// length of each piece, in milliseconds (250 - 30000)
	static constexpr uint16_t minFastSegmentMs = 250, maxFastSegmentMs = 30000;
	void setFastSegmentLength(uint16_t ms);
	uint16_t fastSegmentLength() const { return ffSegmentMs; }
	Audio::Format format() const;
	explicit operator bool() const { return bool(rBuff.capacity()); }
	void writeConfig(FileIO &) const;
	bool readConfig(MapIO &, unsigned key);

	Audio::Manager manager;
protected:
	Audio::OutputStream audioStream;
	RingBuffer<uint8_t, RingBufferConf{.mirrored = true}> rBuff;
	SteadyClockTimePoint lastUnderrunTime{};
	double speedMultiplier{1.};
	size_t targetBufferFillBytes{};
	size_t bufferIncrementBytes{};
	int defaultRate;
	int rate_;
	float maxVolume_{1.};
	float currentVolume{1.};
	std::atomic<float> duckTarget{1.f};
	float duckLevel{1.f}; // audio thread, eased toward duckTarget
	std::atomic<AudioWriteState> audioWriteState{AudioWriteState::BUFFER};
	int8_t channels{2};
	AudioFlags flags{defaultAudioFlags};
	ConditionalMember<Audio::Config::MULTIPLE_SYSTEM_APIS, Audio::Api> audioAPI{};
	bool addSoundBuffersOnUnderrun{};
	bool keepPitch{};
	// time-stretch state (WSOLA): input waiting to be used, as float frames,
	// the second half of the last grain, where the next grain is read from
	std::vector<float> stretchIn, stretchTail, stretchOut;
	std::vector<uint8_t> stretchBytes;
	double stretchPos{};
	long stretchPrev{-1};

	bool ffSegments{};
	uint16_t ffSegmentMs{2000};
	// segment playback state: the last few seconds of input, the piece now
	// playing (and how much of it is still to come in), loudness of what was
	// played (10ms steps) to keep the beat across jumps, output owed
	std::vector<float> segRecent, segCur, segPlayedEnv;
	size_t segCurPos{};
	long segNeed{};
	double segOwed{};
	float segEnvAcc{};
	int segEnvCount{};

	void resetStretch();
	void writeStretched(const void *samples, size_t frames, Audio::Format);
	void writeSegments(const void *samples, size_t frames, Audio::Format);
	void startSegment(int ch, int rate);
	void writeFloatFrames(std::span<const float>, Audio::Format);
	void writeToBuffer(const void *data, size_t frames, Audio::Format);
public:
	bool addSoundBuffersOnUnderrunSetting{};
	Property<int8_t, CFGKEY_SOUND_BUFFERS,
	{
		.defaultValue = 2, .isValid = isValidWithMinMax<1, 7>
	}> soundBuffers;

	size_t framesFree() const;
	size_t framesWritten() const;
	size_t framesCapacity() const;
	bool shouldStartAudioWrites(size_t bytesToWrite = 0) const;
	void resizeAudioBuffer(size_t targetBufferFillBytes);
	void updateVolume();
	void updateAddBuffersOnUnderrun();
};

}
