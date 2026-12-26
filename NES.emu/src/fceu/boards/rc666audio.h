#pragma once

/* RC666 (NES 2.0 mapper 666) expansion audio, ported from the author's own Mesen2 build
 * (Mapper666Audio.h, M666AudioV3.h, M666Voice12.h and the Mesen2 VRC6 / FDS channels
 * they use), clocked once per CPU cycle like there:
 *   VRC6 (2 pulses + saw), FDS (wave + modulator), VRC7 (emu2413, VRC7 patches),
 *   N163 (8 channels, extended wave pages), Sunsoft 5B (YM2149F), and the "MMC5" unit:
 *   2 pulses, the 8-bit PCM / V3 sample channels and wavetable voices, IMA ADPCM speech.
 * Each gives its output in Mesen2's units for its channel; mixed() weighs them the way
 * Mesen2's NES mixer does (where the 2A03 tops out near 5000). The saved state (State) has
 * no pointers, so it reads the same on 32 and 64-bit builds; the VRC7 is saved apart.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version. (Mesen2 is GPL 3.) */

#include "rc666opll.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace RC666Audio
{

using uint8 = std::uint8_t;
using int8 = std::int8_t;
using uint16 = std::uint16_t;
using int16 = std::int16_t;
using uint32 = std::uint32_t;
using int32 = std::int32_t;
using uint64 = std::uint64_t;

constexpr uint32 cpuHz = 1789773;

struct Vrc6Pulse
{
	uint8 volume, dutyCycle, ignoreDuty;
	uint16 frequency;
	uint8 enabled;
	int32 timer;
	uint8 step, frequencyShift;

	void reset() { *this = {}; frequency = 1; timer = 1; }
	void writeReg(uint16 addr, uint8 value)
	{
		switch(addr & 3)
		{
			case 0:
				volume = value & 0x0F;
				dutyCycle = (value & 0x70) >> 4;
				ignoreDuty = (value & 0x80) == 0x80;
				break;
			case 1: frequency = (frequency & 0x0F00) | value; break;
			case 2:
				frequency = (frequency & 0xFF) | ((value & 0x0F) << 8);
				enabled = (value & 0x80) == 0x80;
				if(!enabled)
					step = 0;
				break;
		}
	}
	void clock()
	{
		if(enabled && --timer == 0)
		{
			step = (step + 1) & 0x0F;
			timer = (frequency >> frequencyShift) + 1;
		}
	}
	uint8 getVolume() const
	{
		if(!enabled)
			return 0;
		if(ignoreDuty)
			return volume;
		return step <= dutyCycle ? volume : 0;
	}
};

struct Vrc6Saw
{
	uint8 accumulatorRate, accumulator;
	uint16 frequency;
	uint8 enabled;
	int32 timer;
	uint8 step, frequencyShift;

	void reset() { *this = {}; frequency = 1; timer = 1; }
	void writeReg(uint16 addr, uint8 value)
	{
		switch(addr & 3)
		{
			case 0: accumulatorRate = value & 0x3F; break;
			case 1: frequency = (frequency & 0x0F00) | value; break;
			case 2:
				frequency = (frequency & 0xFF) | ((value & 0x0F) << 8);
				enabled = (value & 0x80) == 0x80;
				if(!enabled)
				{
					accumulator = 0;
					step = 0;
				}
				break;
		}
	}
	void clock()
	{
		if(enabled && --timer == 0)
		{
			step = (step + 1) % 14;
			timer = (frequency >> frequencyShift) + 1;
			if(step == 0)
				accumulator = 0;
			else if((step & 1) == 0)
				accumulator += accumulatorRate;
		}
	}
	uint8 getVolume() const { return enabled ? accumulator >> 3 : 0; }
};

// Mesen2's BaseFdsChannel
struct FdsChannel
{
	uint8 speed, gain, envelopeOff, volumeIncrease;
	uint16 frequency;
	uint32 timer;
	uint8 masterSpeed;

	void reset() { speed = gain = envelopeOff = volumeIncrease = 0; frequency = 0; timer = 0; masterSpeed = 0xE8; }
	void setMasterEnvelopeSpeed(uint8 s) { masterSpeed = s; }
	void resetTimer() { timer = 8 * (speed + 1) * masterSpeed; }
	void writeBase(uint16 addr, uint8 value)
	{
		switch(addr & 3)
		{
			case 0:
				speed = value & 0x3F;
				volumeIncrease = (value & 0x40) == 0x40;
				envelopeOff = (value & 0x80) == 0x80;
				resetTimer();
				if(envelopeOff)
					gain = speed;
				break;
			case 2: frequency = (frequency & 0x0F00) | value; break;
			case 3: frequency = (frequency & 0xFF) | ((value & 0x0F) << 8); break;
		}
	}
	bool tickEnvelope()
	{
		if(!envelopeOff && masterSpeed > 0)
		{
			timer--;
			if(timer == 0)
			{
				resetTimer();
				if(volumeIncrease && gain < 32)
					gain++;
				else if(!volumeIncrease && gain > 0)
					gain--;
				return true;
			}
		}
		return false;
	}
};

// Mesen2's ModChannel
struct ModChannel: FdsChannel
{
	int8 counter;
	uint8 modulationDisabled;
	uint8 modTable[64];
	uint8 modTablePosition;
	uint16 overflowCounter;
	int32 output;

	void reset()
	{
		FdsChannel::reset();
		counter = 0;
		modulationDisabled = 0;
		memset(modTable, 0, sizeof(modTable));
		modTablePosition = 0;
		overflowCounter = 0;
		output = 0;
	}
	void writeReg(uint16 addr, uint8 value)
	{
		switch(addr)
		{
			case 0x4084: case 0x4086: writeBase(addr, value); break;
			case 0x4085: updateCounter(value & 0x7F); break;
			case 0x4087:
				writeBase(addr, value);
				modulationDisabled = (value & 0x80) == 0x80;
				if(modulationDisabled)
					overflowCounter = 0;
				break;
		}
	}
	void writeModTable(uint8 value)
	{
		if(modulationDisabled)
		{
			modTable[modTablePosition & 0x3F] = value & 7;
			modTable[(modTablePosition + 1) & 0x3F] = value & 7;
			modTablePosition = (modTablePosition + 2) & 0x3F;
		}
	}
	void updateCounter(int v) // as Mesen2's: v taken as an int8, so it wraps
	{
		int c = (int8)v;
		if(c >= 64)
			c -= 128;
		else if(c < -64)
			c += 128;
		counter = (int8)c;
	}
	bool isEnabled() const { return !modulationDisabled && frequency > 0; }
	bool tickModulator()
	{
		static const int32 lut[8] = {0, 1, 2, 4, 0xFF, -4, -2, -1};
		if(isEnabled())
		{
			overflowCounter += frequency;
			if(overflowCounter < frequency)
			{
				int32 offset = lut[modTable[modTablePosition]];
				updateCounter(offset == 0xFF ? 0 : counter + offset);
				modTablePosition = (modTablePosition + 1) & 0x3F;
				return true;
			}
		}
		return false;
	}
	void updateOutput(uint16 volumePitch)
	{
		int32 temp = counter * gain;
		int32 remainder = temp & 0xF;
		temp >>= 4;
		if(remainder > 0 && (temp & 0x80) == 0)
			temp += counter < 0 ? -1 : 2;
		if(temp >= 192)
			temp -= 256;
		else if(temp < -64)
			temp += 256;
		temp = volumePitch * temp;
		remainder = temp & 0x3F;
		temp >>= 6;
		if(remainder >= 32)
			temp += 1;
		output = temp;
	}
};

// the V3 sample channels and wavetable voices (M666AudioV3.h, as it is)
struct V3
{
	struct Dpcm
	{
		uint32 bit, start, writePos;
		uint16 left, length, wait, period;
		uint8 level, gain, page, frac;
		void stop() { wait = left = 0; level = 32; }
		void trigger(uint8 n, uint16 fine)
		{
			start = bit = page * 512u;
			left = length = n * 128 + 8;
			level = 32;
			wait = fine ? fine >> 7 : period;
			frac = fine & 127;
		}
		void tick(const uint8 *mem, int mask, uint16 fine = 0, bool loop = false)
		{
			if(!wait || --wait)
				return;
			if(left)
			{
				if((mem[(bit >> 3) & mask] >> (bit & 7)) & 1)
				{
					if(level < 63)
						++level;
				}
				else if(level)
					--level;
				++bit;
				if(!--left && loop)
				{
					bit = start;
					left = length;
				}
				wait = fine ? (fine + frac) >> 7 : period;
				if(fine)
					frac = (frac + fine) & 127;
			}
			else if(level != 32)
			{
				level += level < 32 ? 1 : -1;
				wait = 54;
			}
		}
		int output() const { return ((int(level) - 32) * gain) >> 2; }
	};
	struct Voice
	{
		int8 wave[256];
		uint16 phase, step, modPhase, modStep;
		uint8 ctrl, ad, sr, depth, wp, env, stage;
		void off() { phase = modPhase = env = stage = 0; }
		void put(uint8 r, uint8 v)
		{
			switch(r)
			{
				case 0: step = (step & 0xff00) | v; break;
				case 1: step = (step & 255) | (v << 8); break;
				case 2:
					if(!(v & 128))
						stage = 0;
					else if((v & 64) || !(ctrl & 128) || !stage)
					{
						off();
						stage = 1;
					}
					ctrl = v;
					break;
				case 3: ad = v; break;
				case 4: sr = v; break;
				case 5: wp = v; break;
				case 6: wave[wp++] = int8(v); break;
				case 7: depth = v; break;
				case 8: modStep = (modStep & 0xff00) | v; break;
				case 9: modStep = (modStep & 255) | (v << 8); break;
			}
		}
		int tick(bool slow)
		{
			int sample = (wave[phase >> 8] * (ctrl & 15) * env) >> 12;
			int tri = modPhase >> 8;
			if(tri > 127)
				tri = 255 - tri;
			phase += step + (((2 * tri - 127) * depth) >> 3);
			modPhase += modStep;
			if(slow)
			{
				int a = (ad >> 4) + 1, d = (ad & 15) + 1, s = (sr >> 4) * 17, r = (sr & 15) + 1;
				switch(stage)
				{
					case 1: if(env + a >= 255) { env = 255; stage = 2; } else env += a; break;
					case 2: if(env <= s + d) { env = uint8(s); stage = 3; } else env -= d; break;
					case 3: env = uint8(s); break;
					default: env = env <= r ? 0 : env - r;
				}
			}
			return sample;
		}
	};
	uint8 fxData[4096], musicData[16384], drumData[4096];
	int16 ring[8192];
	Dpcm fx, music, drum;
	Voice wave[2];
	uint16 fine, delay, pos;
	int16 held;
	uint8 enabled, repeat, primed, mix, divider, envDiv, fxActive;

	void reset()
	{
		memset(this, 0, sizeof(*this));
		fx.stop();
		music.stop();
		drum.stop();
		fx.period = music.period = drum.period = 428;
		fx.gain = 16;
	}
	void quiet()
	{
		wave[0].off();
		wave[1].off();
		drum.stop();
		divider = envDiv = pos = primed = held = 0;
	}
	void mute(uint8 &pcm)
	{
		if(fxActive)
			pcm = 128;
		fxActive = 0;
		fx.stop();
		music.stop();
		quiet();
	}
	void tick(uint8 &pcm)
	{
		if(fxActive)
		{
			fx.tick(fxData, 4095);
			pcm = fx.level * 4;
			if(!fx.wait)
				fxActive = 0;
		}
		music.tick(musicData, 16383, enabled && fine >= 2048 ? fine : 0, enabled && repeat);
		if(!enabled)
			return;
		drum.tick(drumData, 4095);
		if(++divider != 56)
			return;
		divider = 0;
		bool slow = (++envDiv & 31) == 0;
		int a = wave[0].tick(slow), b = wave[1].tick(slow);
		int tap = primed && delay ? ring[pos] : 0;
		held = int16(a + b + ((tap * (mix & 15)) >> 4));
		if(delay)
		{
			int val = ((wave[0].ctrl & 32) ? a : 0) + ((wave[1].ctrl & 32) ? b : 0) + ((tap * (mix >> 4)) >> 4);
			ring[pos] = int16(val > 2047 ? 2047 : val < -2048 ? -2048 : val);
			if(++pos >= delay)
			{
				pos = 0;
				primed = 1;
			}
		}
	}
	int output() const { return music.output() + (enabled ? held + drum.output() : 0); }
	void write(uint16 addr, uint8 v, bool pcmEn, uint8 &pcm)
	{
		static const uint16 rate[16] = {428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54};
		if(addr >= 0x41d0 && addr <= 0x41df)
		{
			wave[(addr >> 3) & 1].put(addr & 7, v);
			return;
		}
		if(addr >= 0x41e4 && addr <= 0x41e7)
		{
			wave[(addr >> 1) & 1].put(8 + (addr & 1), v);
			return;
		}
		switch(addr)
		{
			case 0x41c0: fx.stop(); fxActive = 0; pcm = v; break;
			case 0x41c2: if(!(v & 64)) mute(pcm); break;
			case 0x41c3: fx.stop(); fxActive = 0; pcm = 128; fx.writePos = (v & 63) * 64; break;
			case 0x41c4: fxData[fx.writePos++ & 4095] = v; break;
			case 0x41c5: fx.period = rate[v & 15]; break;
			case 0x41c6: fx.page = v & 63; break;
			case 0x41c7: if(pcmEn) { fx.trigger(v, 0); pcm = 128; fxActive = 1; } break;
			case 0x41c8: music.stop(); music.writePos = v * 64; enabled = repeat = fine = 0; quiet(); break;
			case 0x41c9: musicData[music.writePos++ & 16383] = v; break;
			case 0x41ca: music.period = rate[v & 15]; music.gain = v >> 4; break;
			case 0x41cb: music.page = v; break;
			case 0x41cc: if(pcmEn) music.trigger(v, enabled && fine >= 2048 ? fine : 0); break;
			case 0x41cd: repeat = v & 1; break;
			case 0x41cf: enabled = v & 1; if(!enabled) quiet(); break;
			case 0x41e0: delay = v > 128 ? 8192 : v * 64; pos = primed = 0; break;
			case 0x41e1: mix = v; break;
			case 0x41e2: fine = (fine & 0xff00) | v; break;
			case 0x41e3: fine = (fine & 255) | (v << 8); break;
			case 0x41e8: drum.stop(); drum.writePos = (v & 63) * 64; break;
			case 0x41e9: drumData[drum.writePos++ & 4095] = v; break;
			case 0x41ea: drum.period = rate[v & 15]; drum.gain = v >> 4; break;
			case 0x41eb: drum.page = v & 63; break;
			case 0x41ec: if(enabled && pcmEn) drum.trigger(v, 0); break;
		}
	}
};

// IMA ADPCM speech at 12 kHz (M666Voice12.h): the pack at 16 MiB in the file, its
// directory's addresses relative to a 2 MiB base
struct Voice12
{
	enum { PackOffset = 0x1000000, Base = 0x200000, Limit = 0xe00000 };
	struct Playback { uint32 pos, end, phase; int32 level, index; };

	static uint32 le24(const uint8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16); }
	static uint8 status(const uint8 *data, const Playback &st) { return !data ? 0xff : (st.pos < st.end ? 0xd5 : 0xd4); }
	static void play(const uint8 *data, uint32 length, Playback &st, uint8 id)
	{
		st = {};
		if(!data || !id)
			return;
		const uint8 *entry = data + id * 8;
		uint32 offset = le24(entry) - Base, size = le24(entry + 3);
		if(entry[6] != 0x66 || entry[7] != 0x12 || offset < 2048 || offset >= length || !size || size > length - offset)
			return;
		st.pos = offset * 2;
		st.end = (offset + size) * 2;
	}
	static void tick(const uint8 *data, uint32 length, Playback &st)
	{
		static const int16 steps[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
		if(!st.end && !st.level)
			return;
		if(!data || st.end > length * 2 || (uint32)st.index > 88 || st.level < -32768 || st.level > 32767)
		{
			st = {};
			return;
		}
		st.phase += 12000;
		if(st.phase < cpuHz)
			return;
		st.phase -= cpuHz;
		if(st.pos >= st.end)
		{
			st = {};
			return;
		}
		uint32 n = st.pos++;
		int b = data[n >> 1];
		int c = (n & 1) ? (b & 15) : (b >> 4);
		int s = steps[st.index];
		int d = (s >> 3) + ((c & 1) ? s >> 2 : 0) + ((c & 2) ? s >> 1 : 0) + ((c & 4) ? s : 0);
		st.level += (c & 8) ? -d : d;
		st.level = std::clamp(st.level, -32768, 32767);
		st.index += (c & 4) ? 2 + 2 * (c & 3) : -1;
		st.index = std::clamp(st.index, 0, 88);
	}
};

// Mesen2 channels and their weights in its NES mixer
enum Channel { chVrc6, chFds, chVrc7, chN163, chS5b, chMmc5, channels };
constexpr int32 mixWeight[channels] = {5, 20, 1, 20, 15, 43};

struct Mmc5Pulse
{
	uint8 en, duty, halt, constVol, volParam;
	uint16 period, timer;
	uint8 step, len, envStart, envDiv, envDecay;
};

// everything saved: no pointers
struct State
{
	Vrc6Pulse pulse1, pulse2;
	Vrc6Saw saw;
	uint8 vrc6Ctrl, vrc6Vol;
	uint8 fdsWaveTable[64];
	uint8 fdsWaveWriteEnabled;
	FdsChannel fdsVolume;
	ModChannel fdsMod;
	uint8 fdsDisableEnvelopes, fdsHaltWaveform, fdsMasterVolume;
	uint16 fdsWaveOverflowCounter;
	uint8 fdsWavePosition, fdsEnabled, fdsMixVol;
	uint8 vrc7Reg;
	int16 vrc7LastRaw;
	double vrc7ClockTimer;
	uint8 vrc7Enabled, vrc7MixVol;
	uint8 n163Ram[1024];
	uint16 n163SubPhase[8];
	uint8 n163ChWpage[8];
	uint8 n163RamAddr, n163AutoInc, n163Enabled, n163ClassicMode, n163ExtWaveEn, n163MixVol;
	uint8 n163CpuExtMode, n163WpageChSel, n163CpuExtPage, n163M2Div, n163ClassicCh;
	int16 n163LastRaw;
	uint8 s5bRegs[16];
	uint8 s5bSel, s5bEnabled, s5bMixVol, s5bM2Div;
	uint16 s5bToneCnt[3];
	uint8 s5bToneOut[3];
	uint8 s5bNoiseCnt;
	uint32 s5bNoiseLfsr;
	uint8 s5bNoiseOut;
	uint16 s5bEnvCnt;
	uint8 s5bEnvStep, s5bEnvHolding, s5bEnvAttack, s5bEnvShape;
	int16 s5bLastRaw;
	Mmc5Pulse mmc5P[2];
	V3 v3;
	Voice12::Playback speech;
	uint8 mmc5Pcm, mmc5Enabled, mmc5PcmEn, mmc5MixVol, mmc5M2Parity;
	uint16 mmc5FrameCnt;
	int16 out[channels]; // each channel's current output
};

class Unit
{
public:
	State st;
	RC666Opll::OPLL *opll{};
	const uint8 *speechData{};
	uint32 speechLength{};

	Unit()
	{
		opll = RC666Opll::OPLL_new(49716 * 72, 49716);
		RC666Opll::OPLL_setChipType(opll, 1);
		RC666Opll::OPLL_resetPatch(opll, 1);
		reset();
	}
	~Unit() { RC666Opll::OPLL_delete(opll); }
	Unit(const Unit &) = delete;
	Unit &operator=(const Unit &) = delete;

	void loadSpeech(const uint8 *pack, uint32 length)
	{
		speechData = pack && length >= 2048 && !memcmp(pack, "RC12IMA1", 8) ? pack : nullptr;
		speechLength = speechData ? std::min<uint32>(length, Voice12::Limit) : 0;
		st.speech = {};
	}

	// Mesen2 mixer units (the 2A03's nonlinear mix reaches about 5000 there)
	int32 mixed() const
	{
		int32 m = 0;
		for(int i = 0; i < channels; i++)
			m += st.out[i] * mixWeight[i];
		return m;
	}

	void reset()
	{
		RC666Opll::OPLL *keepOpll = opll;
		memset(&st, 0, sizeof(st));
		opll = keepOpll;
		st.pulse1.reset();
		st.pulse2.reset();
		st.saw.reset();
		st.vrc6Ctrl = 0;
		st.vrc6Vol = 0x0F;
		st.fdsVolume.reset();
		st.fdsMod.reset();
		st.fdsEnabled = 1;
		st.fdsMixVol = 0x0F;
		st.vrc7Enabled = 1;
		st.vrc7MixVol = 0x0F;
		if(opll)
		{
			RC666Opll::OPLL_reset(opll);
			RC666Opll::OPLL_setChipType(opll, 1);
			RC666Opll::OPLL_resetPatch(opll, 1);
		}
		st.n163Enabled = 1;
		st.n163MixVol = 0x0F;
		st.n163ClassicCh = 7;
		st.s5bRegs[7] = 0x3F;
		st.s5bEnabled = 1;
		st.s5bMixVol = 0x0F;
		st.s5bNoiseLfsr = 0x1FFFF;
		st.s5bNoiseOut = 1;
		st.v3.reset();
		st.speech = {};
		st.mmc5Pcm = 0x80;
		st.mmc5Enabled = 1;
		st.mmc5MixVol = 0x0F;
	}

	// --- outputs -------------------------------------------------------------------

	void updateVrc6Output()
	{
		uint8 raw = st.pulse1.getVolume() + st.pulse2.getVolume() + st.saw.getVolume();
		st.out[chVrc6] = (st.vrc6Ctrl & 3) ? (int16)((int32)raw * st.vrc6Vol) : 0;
	}
	void updateFdsOutput()
	{
		static const uint32 waveVolume[4] = {36, 24, 17, 14};
		if(!st.fdsEnabled || st.fdsMixVol == 0)
		{
			st.out[chFds] = 0;
			return;
		}
		if(st.fdsWaveWriteEnabled)
			return;
		uint32 level = std::min((int)st.fdsVolume.gain, 32) * waveVolume[st.fdsMasterVolume];
		uint32 raw = (st.fdsWaveTable[st.fdsWavePosition] * level) / 1152;
		st.out[chFds] = (int16)((raw * st.fdsMixVol) / 15);
	}
	void updateVrc7Output(int16 raw)
	{
		st.vrc7LastRaw = raw;
		st.out[chVrc7] = st.vrc7Enabled ? (int16)(((int32)raw * st.vrc7MixVol) / 15) : 0;
	}
	int32 stepN163Channel(int ch, uint16 rcp14, bool classic)
	{
		uint8 base = (uint8)(0x40 + (ch << 3));
		auto &ram = st.n163Ram;
		uint32 freq = ram[base] | ((uint32)ram[base + 2] << 8) | ((uint32)(ram[base + 4] & 0x03) << 16);
		uint32 phase = ram[base + 1] | ((uint32)ram[base + 3] << 8) | ((uint32)ram[base + 5] << 16);
		uint32 lenSamp = 256u - (ram[base + 4] & 0xFCu);
		uint8 waddr = ram[base + 6];
		uint8 vol = ram[base + 7] & 0x0F;
		uint32 nextPhase;
		if(classic)
		{
			uint32 sum = phase + freq, phi = sum >> 16;
			if(phi >= lenSamp) phi -= lenSamp;
			if(phi >= lenSamp) phi = 0;
			nextPhase = ((phi & 0xFFu) << 16) | (sum & 0xFFFFu);
			st.n163SubPhase[ch] = 0;
		}
		else
		{
			uint64 ext = ((uint64)phase << 14) | (uint64)st.n163SubPhase[ch];
			ext += (uint64)freq * (uint64)rcp14;
			st.n163SubPhase[ch] = (uint16)(ext & 0x3FFFu);
			uint32 p24 = (uint32)(ext >> 14), phi = p24 >> 16;
			if(phi >= lenSamp) phi -= lenSamp;
			if(phi >= lenSamp) phi = 0;
			nextPhase = ((phi & 0xFFu) << 16) | (p24 & 0xFFFFu);
		}
		ram[base + 1] = (uint8)(nextPhase & 0xFFu);
		ram[base + 3] = (uint8)((nextPhase >> 8) & 0xFFu);
		ram[base + 5] = (uint8)((nextPhase >> 16) & 0xFFu);
		uint8 sampIdx = (uint8)((waddr + ((nextPhase >> 16) & 0xFFu)) & 0xFFu);
		uint16 wpage = st.n163ExtWaveEn ? (st.n163ChWpage[ch] & 7) : 0;
		uint8 byteVal = ram[(wpage << 7) | (sampIdx >> 1)];
		uint8 nib = (sampIdx & 1) ? ((byteVal >> 4) & 0x0F) : (byteVal & 0x0F);
		return ((int32)nib * 2 - 15) * (int32)vol;
	}
	void updateN163Output(int16 raw)
	{
		st.n163LastRaw = raw;
		st.out[chN163] = (st.n163Enabled && st.n163MixVol > 0) ? (int16)(((int32)raw * st.n163MixVol) / 15) : 0;
	}
	void tickN163()
	{
		static const uint16 rcp14Table[8] = {16384, 8192, 5461, 4096, 3277, 2731, 2341, 2048};
		uint8 numChM1 = (st.n163Ram[0x7F] >> 4) & 7;
		int firstCh = 7 - numChM1;
		uint16 rcp14 = rcp14Table[numChM1];
		int16 raw = 0;
		if(st.n163ClassicMode)
		{
			if(st.n163ClassicCh < firstCh)
				st.n163ClassicCh = (uint8)firstCh;
			raw = (int16)(stepN163Channel(st.n163ClassicCh, rcp14, true) >> 1);
			st.n163ClassicCh = st.n163ClassicCh == 7 ? (uint8)firstCh : (uint8)(st.n163ClassicCh + 1);
		}
		else
		{
			int32 sumAcc = 0;
			for(int c = firstCh; c <= 7; c++)
				sumAcc += stepN163Channel(c, rcp14, false);
			raw = (int16)((sumAcc * (int32)rcp14) >> 15);
		}
		updateN163Output(raw);
	}
	void updateS5bOutput()
	{
		static const uint8 dac[32] = {0, 1, 1, 2, 2, 3, 3, 4, 5, 6, 7, 8, 10, 12, 14, 17, 20, 24, 28, 34, 40, 48, 57, 68, 80, 96, 114, 135, 161, 191, 227, 255};
		uint8 envLevel = st.s5bEnvAttack ? (st.s5bEnvStep & 31) : (31 - (st.s5bEnvStep & 31));
		uint8 mix = st.s5bRegs[7];
		int32 sum = 0;
		for(int ch = 0; ch < 3; ch++)
		{
			uint8 volReg = st.s5bRegs[8 + ch];
			bool useEnv = volReg & 0x10;
			uint8 lvl5 = useEnv ? envLevel : (uint8)(((volReg & 0x0F) << 1) | ((volReg & 0x0F) ? 1 : 0));
			bool toneDis = (mix >> ch) & 1, noiseDis = (mix >> (ch + 3)) & 1;
			bool gate = (st.s5bToneOut[ch] != 0 || toneDis) && (st.s5bNoiseOut != 0 || noiseDis);
			int32 amp = dac[lvl5];
			if(toneDis && noiseDis)
				sum += useEnv ? (amp - 128) : 0;
			else
				sum += gate ? amp : -amp;
		}
		st.s5bLastRaw = (int16)(sum >> 1);
		st.out[chS5b] = (st.s5bEnabled && st.s5bMixVol > 0) ? (int16)(((int32)st.s5bLastRaw * st.s5bMixVol) / 15) : 0;
	}
	void tickS5b()
	{
		for(int ch = 0; ch < 3; ch++)
		{
			uint16 p = (uint16)(st.s5bRegs[ch * 2] | ((st.s5bRegs[ch * 2 + 1] & 0x0F) << 8));
			if(p == 0)
				p = 1;
			if(st.s5bToneCnt[ch] + 1 >= p)
			{
				st.s5bToneCnt[ch] = 0;
				st.s5bToneOut[ch] ^= 1;
			}
			else
				st.s5bToneCnt[ch]++;
		}
		uint8 np = (uint8)((st.s5bRegs[6] & 0x1F) << 1);
		if(np == 0)
			np = 2;
		if(st.s5bNoiseCnt + 1 >= np)
		{
			st.s5bNoiseCnt = 0;
			uint32 fb = (st.s5bNoiseLfsr ^ (st.s5bNoiseLfsr >> 3)) & 1u;
			st.s5bNoiseLfsr = (st.s5bNoiseLfsr >> 1) | (fb << 16);
			st.s5bNoiseOut = (uint8)(st.s5bNoiseLfsr & 1u);
		}
		else
			st.s5bNoiseCnt++;
		uint16 ep = (uint16)(st.s5bRegs[11] | (st.s5bRegs[12] << 8));
		if(ep == 0)
			ep = 1;
		if(st.s5bEnvCnt + 1 >= ep)
		{
			st.s5bEnvCnt = 0;
			if(!st.s5bEnvHolding)
			{
				if(st.s5bEnvStep == 31)
				{
					bool cont = st.s5bEnvShape & 0x08, alt = st.s5bEnvShape & 0x02, hold = st.s5bEnvShape & 0x01;
					if(!cont)
					{
						st.s5bEnvStep = 31;
						st.s5bEnvAttack = 0;
						st.s5bEnvHolding = 1;
					}
					else if(hold)
					{
						if(alt)
							st.s5bEnvAttack = !st.s5bEnvAttack;
						st.s5bEnvStep = 31;
						st.s5bEnvHolding = 1;
					}
					else
					{
						if(alt)
							st.s5bEnvAttack = !st.s5bEnvAttack;
						st.s5bEnvStep = 0;
					}
				}
				else
					st.s5bEnvStep++;
			}
		}
		else
			st.s5bEnvCnt++;
		updateS5bOutput();
	}
	void updateMmc5Output()
	{
		static const uint8 dutySeq[4] = {0x40, 0x60, 0x78, 0x9F};
		int32 pSum = 0;
		for(auto &ch : st.mmc5P)
			if(ch.en && ch.len > 0 && ((dutySeq[ch.duty & 3] >> (7 - (ch.step & 7))) & 1))
				pSum += ch.constVol ? ch.volParam : ch.envDecay;
		int32 pcm = st.mmc5PcmEn ? (((int32)st.mmc5Pcm - 128 + st.v3.output()) >> 2) : 0;
		int16 scaled = (st.mmc5Enabled && st.mmc5MixVol > 0) ? (int16)(((pSum + pcm) * (int32)st.mmc5MixVol) / 15) : 0;
		scaled += (int16)(st.speech.level / 768);
		st.out[chMmc5] = scaled;
	}
	void clockMmc5()
	{
		if(st.speech.end)
			Voice12::tick(speechData, speechLength, st.speech);
		if(st.mmc5PcmEn)
			st.v3.tick(st.mmc5Pcm);
		st.mmc5M2Parity ^= 1;
		if(st.mmc5M2Parity == 0)
		{
			for(auto &ch : st.mmc5P)
			{
				if(ch.timer == 0)
				{
					ch.timer = ch.period;
					ch.step = (ch.step + 1) & 7;
				}
				else
					ch.timer--;
			}
		}
		if(++st.mmc5FrameCnt >= 7457)
		{
			st.mmc5FrameCnt = 0;
			for(auto &ch : st.mmc5P)
			{
				if(!ch.halt && ch.len > 0)
					ch.len--;
				if(ch.envStart)
				{
					ch.envStart = 0;
					ch.envDecay = 15;
					ch.envDiv = ch.volParam;
				}
				else if(ch.envDiv == 0)
				{
					ch.envDiv = ch.volParam;
					if(ch.envDecay > 0)
						ch.envDecay--;
					else if(ch.halt)
						ch.envDecay = 15;
				}
				else
					ch.envDiv--;
			}
		}
		updateMmc5Output();
	}

	// one CPU cycle (ClockAudio)
	void clock()
	{
		st.pulse1.clock();
		st.pulse2.clock();
		st.saw.clock();
		updateVrc6Output();

		int frequency = st.fdsVolume.frequency;
		if(!st.fdsHaltWaveform && !st.fdsDisableEnvelopes)
		{
			st.fdsVolume.tickEnvelope();
			if(st.fdsMod.tickEnvelope())
				st.fdsMod.updateOutput(frequency);
		}
		if(st.fdsMod.tickModulator())
			st.fdsMod.updateOutput(frequency);
		updateFdsOutput();
		int modOut = st.fdsMod.output;
		if(!st.fdsHaltWaveform && frequency + modOut > 0)
		{
			st.fdsWaveOverflowCounter += (uint16)(frequency + modOut);
			if(st.fdsWaveOverflowCounter < (uint16)(frequency + modOut))
				st.fdsWavePosition = (st.fdsWavePosition + 1) & 0x3F;
		}

		if(st.vrc7ClockTimer <= 0)
			st.vrc7ClockTimer = (double)cpuHz / 49716;
		st.vrc7ClockTimer -= 1.0;
		if(st.vrc7ClockTimer <= 0)
		{
			updateVrc7Output(RC666Opll::OPLL_calc(opll));
			st.vrc7ClockTimer += (double)cpuHz / 49716;
		}

		if(++st.n163M2Div >= 15)
		{
			st.n163M2Div = 0;
			tickN163();
		}
		if(++st.s5bM2Div >= 16)
		{
			st.s5bM2Div = 0;
			tickS5b();
		}
		clockMmc5();
	}

	// --- registers -----------------------------------------------------------------------

	uint8 readRegister(uint16 addr, uint8 openBus)
	{
		switch(addr)
		{
			case 0x41FE: return Voice12::status(speechData, st.speech);
			case 0x41A9: return st.vrc6Ctrl;
			case 0x41AA: return st.vrc6Vol;
			case 0x41AB: return (st.fdsEnabled ? 0x80 : 0) | (st.fdsMixVol & 0x0F);
			case 0x41AE: return (st.vrc7Enabled ? 0x80 : 0) | (st.vrc7MixVol & 0x0F);
			case 0x41B0: return (st.n163AutoInc ? 0x80 : 0) | (st.n163RamAddr & 0x7F);
			case 0x41B1:
			{
				uint8 a = st.n163RamAddr & 0x7F;
				uint16 fullAddr = st.n163CpuExtMode ? (((uint16)st.n163CpuExtPage << 7) | a) : a;
				uint8 v = st.n163Ram[fullAddr];
				if(st.n163AutoInc)
					st.n163RamAddr = (st.n163RamAddr + 1) & 0x7F;
				return v;
			}
			case 0x41B2: return (st.n163Enabled ? 0x80 : 0) | (st.n163ClassicMode ? 0x40 : 0) | (st.n163ExtWaveEn ? 0x20 : 0) | (st.n163MixVol & 0x0F);
			case 0x41B3: return st.s5bSel & 0x0F;
			case 0x41B5: return (st.s5bEnabled ? 0x80 : 0) | (st.s5bMixVol & 0x0F);
			case 0x41B6: return (st.n163CpuExtMode ? 0x80 : 0) | ((st.n163WpageChSel & 7) << 4) | (st.n163CpuExtPage & 7);
			case 0x41C3: return 0xD6;
			case 0x41C8: return 0x6D;
			case 0x41CE: return 0xA3;
			case 0x41C0: return st.mmc5Pcm;
			case 0x41C1: return (st.mmc5P[0].len > 0 ? 1 : 0) | (st.mmc5P[1].len > 0 ? 2 : 0);
			case 0x41C2: return (st.mmc5Enabled ? 0x80 : 0) | (st.mmc5PcmEn ? 0x40 : 0) | (st.mmc5MixVol & 0x0F);
		}
		uint8 value = openBus;
		if(addr >= 0x4040 && addr <= 0x407F)
			return (value & 0xC0) | (st.fdsWaveWriteEnabled ? st.fdsWaveTable[addr & 0x3F] : st.fdsWaveTable[st.fdsWavePosition]);
		if(addr == 0x4090)
			return (value & 0xC0) | (st.fdsVolume.gain & 0x3F);
		if(addr == 0x4092)
			return (value & 0xC0) | (st.fdsMod.gain & 0x3F);
		return value;
	}

	void writeVrc6Mirror(uint16 addr, uint8 value)
	{
		uint8 reg = addr & 3;
		if(reg > 2)
			return;
		switch(addr & 0xF000)
		{
			case 0x9000: st.pulse1.writeReg(reg, value); break;
			case 0xA000: st.pulse2.writeReg(reg, value); break;
			case 0xB000: st.saw.writeReg(reg, value); break;
		}
	}
	void writeVrc7RegSelect(uint8 value) { st.vrc7Reg = value; }
	void writeVrc7RegData(uint8 value) { RC666Opll::OPLL_writeReg(opll, st.vrc7Reg, value); }

	void writeFdsRegister(uint16 addr, uint8 value)
	{
		if(addr == 0x4023)
			return;
		if(addr >= 0x4040 && addr <= 0x407F)
		{
			if(st.fdsWaveWriteEnabled)
				st.fdsWaveTable[addr & 0x3F] = value & 0x3F;
			return;
		}
		switch(addr)
		{
			case 0x4080:
			case 0x4082:
				st.fdsVolume.writeBase(addr, value);
				st.fdsMod.updateOutput(st.fdsVolume.frequency);
				break;
			case 0x4083:
				st.fdsDisableEnvelopes = (value & 0x40) != 0;
				st.fdsHaltWaveform = (value & 0x80) != 0;
				if(st.fdsHaltWaveform)
					st.fdsWavePosition = 0;
				if(st.fdsDisableEnvelopes)
				{
					st.fdsVolume.resetTimer();
					st.fdsMod.resetTimer();
				}
				st.fdsVolume.writeBase(addr, value);
				st.fdsMod.updateOutput(st.fdsVolume.frequency);
				break;
			case 0x4084:
			case 0x4085:
				st.fdsMod.writeReg(addr, value);
				st.fdsMod.updateOutput(st.fdsVolume.frequency);
				break;
			case 0x4086:
			case 0x4087:
				st.fdsMod.writeReg(addr, value);
				break;
			case 0x4088: st.fdsMod.writeModTable(value); break;
			case 0x4089:
				st.fdsMasterVolume = value & 3;
				st.fdsWaveWriteEnabled = (value & 0x80) != 0;
				break;
			case 0x408A:
				st.fdsVolume.setMasterEnvelopeSpeed(value);
				st.fdsMod.setMasterEnvelopeSpeed(value);
				break;
		}
	}

	void writeMapperAudioRegister(uint16 addr, uint8 value)
	{
		if(addr == 0x41FE)
		{
			Voice12::play(speechData, speechLength, st.speech, value);
			return;
		}
		if(addr >= 0x41C0 && addr <= 0x41EC)
			st.v3.write(addr, value, st.mmc5PcmEn, st.mmc5Pcm);
		switch(addr)
		{
			case 0x41A0: case 0x41A1: case 0x41A2: st.pulse1.writeReg(addr - 0x41A0, value); break;
			case 0x41A3: case 0x41A4: case 0x41A5: st.pulse2.writeReg(addr - 0x41A3, value); break;
			case 0x41A6: case 0x41A7: case 0x41A8: st.saw.writeReg(addr - 0x41A6, value); break;
			case 0x41A9: st.vrc6Ctrl = value & 7; updateVrc6Output(); break;
			case 0x41AA: st.vrc6Vol = value & 0x0F; updateVrc6Output(); break;
			case 0x41AB:
				st.fdsEnabled = (value & 0x80) != 0;
				st.fdsMixVol = value & 0x0F;
				updateFdsOutput();
				break;
			case 0x41AC: writeVrc7RegSelect(value); break;
			case 0x41AD: writeVrc7RegData(value); break;
			case 0x41AE:
				st.vrc7Enabled = (value & 0x80) != 0;
				st.vrc7MixVol = value & 0x0F;
				updateVrc7Output(st.vrc7LastRaw);
				break;
			case 0x41B0:
			case 0xF800:
				st.n163AutoInc = (value & 0x80) != 0;
				st.n163RamAddr = value & 0x7F;
				break;
			case 0x41B1:
			{
				uint8 a = st.n163RamAddr & 0x7F;
				uint16 fullAddr = st.n163CpuExtMode ? (((uint16)st.n163CpuExtPage << 7) | a) : a;
				st.n163Ram[fullAddr] = value;
				if((!st.n163CpuExtMode || st.n163CpuExtPage == 0) && (a & 0x40))
				{
					uint8 reg = a & 7;
					if(reg == 1 || reg == 3 || reg == 5)
						st.n163SubPhase[(a >> 3) & 7] = 0;
				}
				if(st.n163AutoInc)
					st.n163RamAddr = (st.n163RamAddr + 1) & 0x7F;
				break;
			}
			case 0x41B2:
				st.n163Enabled = (value & 0x80) != 0;
				st.n163ClassicMode = (value & 0x40) != 0;
				st.n163ExtWaveEn = (value & 0x20) != 0;
				st.n163MixVol = value & 0x0F;
				updateN163Output(st.n163LastRaw);
				break;
			case 0x41B3:
			case 0xC000:
				st.s5bSel = value & 0x0F;
				break;
			case 0x41B4:
			case 0xE000:
			{
				uint8 r = st.s5bSel & 0x0F;
				if(r <= 13)
					st.s5bRegs[r] = value;
				if(r == 13)
				{
					st.s5bEnvShape = value & 0x0F;
					st.s5bEnvCnt = 0;
					st.s5bEnvStep = 0;
					st.s5bEnvHolding = 0;
					st.s5bEnvAttack = (value & 0x04) != 0;
				}
				updateS5bOutput();
				break;
			}
			case 0x41B5:
				st.s5bEnabled = (value & 0x80) != 0;
				st.s5bMixVol = value & 0x0F;
				updateS5bOutput();
				break;
			case 0x41B6:
				st.n163CpuExtMode = (value & 0x80) != 0;
				st.n163WpageChSel = (value >> 4) & 7;
				st.n163CpuExtPage = value & 7;
				if(value & 0x08)
					st.n163ChWpage[st.n163WpageChSel] = st.n163CpuExtPage;
				break;
			case 0x41B8: case 0x41B9: case 0x41BA: case 0x41BB:
			case 0x41BC: case 0x41BD: case 0x41BE: case 0x41BF:
			{
				auto &ch = st.mmc5P[addr >= 0x41BC ? 1 : 0];
				static const uint8 lenTable[32] = {10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14, 12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
				uint8 reg = addr & 3;
				if(reg == 0)
				{
					ch.duty = (value >> 6) & 3;
					ch.halt = (value & 0x20) != 0;
					ch.constVol = (value & 0x10) != 0;
					ch.volParam = value & 0x0F;
				}
				else if(reg == 2)
					ch.period = (ch.period & 0x700) | value;
				else if(reg == 3)
				{
					ch.period = (ch.period & 0x0FF) | ((uint16)(value & 7) << 8);
					if(ch.en)
						ch.len = lenTable[(value >> 3) & 0x1F];
					ch.step = 0;
					ch.envStart = 1;
				}
				updateMmc5Output();
				break;
			}
			case 0x41C0:
				st.mmc5Pcm = value;
				updateMmc5Output();
				break;
			case 0x41C1:
				st.mmc5P[0].en = (value & 1) != 0;
				st.mmc5P[1].en = (value & 2) != 0;
				if(!st.mmc5P[0].en) st.mmc5P[0].len = 0;
				if(!st.mmc5P[1].en) st.mmc5P[1].len = 0;
				updateMmc5Output();
				break;
			case 0x41C2:
				st.mmc5Enabled = (value & 0x80) != 0;
				st.mmc5PcmEn = (value & 0x40) != 0;
				st.mmc5MixVol = value & 0x0F;
				updateMmc5Output();
				break;
		}
	}
};

// the VRC7's state, packed field by field (no pointers): for save states
struct OpllSave
{
	static constexpr size_t size = 4096;
	static void pack(const RC666Opll::OPLL *o, uint8 *buf)
	{
		size_t p = 0;
		auto put = [&](const void *v, size_t n){ if(p + n <= size) { memcpy(buf + p, v, n); } p += n; };
		put(&o->clk, 4); put(&o->rate, 4); put(&o->chip_type, 1); put(&o->adr, 4);
		put(&o->inp_step, 8); put(&o->out_step, 8); put(&o->out_time, 8);
		put(o->reg, 0x40); put(&o->test_flag, 1); put(&o->slot_key_status, 4); put(&o->rhythm_mode, 1);
		put(&o->eg_counter, 4); put(&o->pm_phase, 4); put(&o->am_phase, 4); put(&o->lfo_am, 1);
		put(&o->noise, 4); put(&o->short_noise, 1); put(o->patch_number, sizeof(o->patch_number));
		for(auto &s : o->slot)
		{
			put(&s.number, 1); put(&s.type, 1); put(s.output, 8); put(&s.pg_phase, 4); put(&s.pg_out, 4);
			put(&s.pg_keep, 1); put(&s.blk_fnum, 2); put(&s.fnum, 2); put(&s.blk, 1); put(&s.eg_state, 1);
			put(&s.volume, 4); put(&s.key_flag, 1); put(&s.sus_flag, 1); put(&s.tll, 2); put(&s.rks, 1);
			put(&s.eg_rate_h, 1); put(&s.eg_rate_l, 1); put(&s.eg_shift, 4); put(&s.eg_out, 4); put(&s.update_requests, 4);
		}
		put(&o->mask, 4); put(o->ch_out, sizeof(o->ch_out)); put(o->mix_out, sizeof(o->mix_out));
		put(o->patch, sizeof(RC666Opll::OPLL_PATCH) * 2); // the custom patch (all uint32)
	}
	// a state from before there was one (or not from this board) leaves the VRC7 as it is
	static bool valid(const uint8 *buf)
	{
		uint32 clk, rate;
		memcpy(&clk, buf, 4);
		memcpy(&rate, buf + 4, 4);
		return clk == 49716 * 72 && rate == 49716;
	}
	static void unpack(RC666Opll::OPLL *o, const uint8 *buf)
	{
		if(!valid(buf))
			return;
		size_t p = 0;
		auto get = [&](void *v, size_t n){ if(p + n <= size) { memcpy(v, buf + p, n); } p += n; };
		get(&o->clk, 4); get(&o->rate, 4); get(&o->chip_type, 1); get(&o->adr, 4);
		get(&o->inp_step, 8); get(&o->out_step, 8); get(&o->out_time, 8);
		get(o->reg, 0x40); get(&o->test_flag, 1); get(&o->slot_key_status, 4); get(&o->rhythm_mode, 1);
		get(&o->eg_counter, 4); get(&o->pm_phase, 4); get(&o->am_phase, 4); get(&o->lfo_am, 1);
		get(&o->noise, 4); get(&o->short_noise, 1); get(o->patch_number, sizeof(o->patch_number));
		for(auto &s : o->slot)
		{
			get(&s.number, 1); get(&s.type, 1); get(s.output, 8); get(&s.pg_phase, 4); get(&s.pg_out, 4);
			get(&s.pg_keep, 1); get(&s.blk_fnum, 2); get(&s.fnum, 2); get(&s.blk, 1); get(&s.eg_state, 1);
			get(&s.volume, 4); get(&s.key_flag, 1); get(&s.sus_flag, 1); get(&s.tll, 2); get(&s.rks, 1);
			get(&s.eg_rate_h, 1); get(&s.eg_rate_l, 1); get(&s.eg_shift, 4); get(&s.eg_out, 4); get(&s.update_requests, 4);
		}
		get(&o->mask, 4); get(o->ch_out, sizeof(o->ch_out)); get(o->mix_out, sizeof(o->mix_out));
		get(o->patch, sizeof(RC666Opll::OPLL_PATCH) * 2);
		RC666Opll::rc666OpllAfterLoad(o);
	}
};

}
