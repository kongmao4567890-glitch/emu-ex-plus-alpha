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

// 「联机对战」's voice chat: the microphone in 20ms packets of 16kHz IMA ADPCM,
// and everyone else's voice mixed into an output stream of its own (so it
// keeps playing while the game is paused in the menu).

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace IG::Audio
{
class Manager;
}

namespace EmuEx::Netplay
{

namespace Adpcm
{

inline constexpr int sampleRate = 16000;
inline constexpr int frameSamples = 320; // 20ms
inline constexpr size_t headerBytes = 6;
inline constexpr size_t packetBytes = headerBytes + frameSamples / 2;

struct State
{
	int predictor{};
	int index{};
};

void encode(std::span<const int16_t> in, uint8_t *out, State &);
void decode(const uint8_t *in, std::span<int16_t> out, State &);

}

class VoiceEngine
{
public:
	using PacketDelegate = std::function<void(std::span<const uint8_t>)>;

	VoiceEngine();
	~VoiceEngine();
	// plays what's heard, and with a microphone sends what's said to onPacket
	// (called on the recording thread)
	bool start(IG::Audio::Manager &, PacketDelegate onPacket, bool withMic, std::string &err);
	void stop();
	bool isRunning() const;
	bool micRunning() const;
	// push-to-talk: only while the talk key is held, otherwise whenever there's a voice
	void setPushToTalk(bool on);
	void setTalkKey(bool down);
	bool talkKey() const;
	void setVolumes(float playback, float mic);
	void setMuted(bool);
	// someone's voice started or stopped (this side's or another's), for lowering
	// the game's sound; called from the audio threads
	void setActivityDelegate(std::function<void(bool active)>);
	// any thread
	void receive(int fromId, std::span<const uint8_t> packet);
	bool isTalking() const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};

}
