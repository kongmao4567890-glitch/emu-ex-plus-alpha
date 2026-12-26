#pragma once

/* RC666 (NES 2.0 mapper 666) expansion audio: VRC6, FDS, VRC7, N163, Sunsoft 5B and
 * the V3 unit, as in the reference (the port's own JSNES-based player). Each clocks
 * in CPU cycles and gives its level averaged over them, where the 2A03's full scale is
 * about +-1. No emulator dependencies: tests/rc666_audio_test.cc plays them alone.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version. */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace RC666Audio
{

using uint8 = std::uint8_t;
using int8 = std::int8_t;
using uint16 = std::uint16_t;
using int16 = std::int16_t;
using uint32 = std::uint32_t;
using int64 = std::int64_t;
using uint64 = std::uint64_t;

struct Vrc6
{
	struct Pulse { int volume, duty, mode, period; bool enabled; int timer, pos; };
	int vol, outEnable;
	Pulse p[2];
	int sawRate, sawPeriod, sawTimer, sawAccum, sawStep;
	bool sawEnabled, sawPhase;
	double accSum;
	int accCycles;

	void reset()
	{
		vol = 15;
		outEnable = 3;
		for(auto &q : p)
			q = {0, 1, 0, 0, false, 0, 0};
		sawRate = sawPeriod = sawTimer = sawAccum = sawStep = 0;
		sawEnabled = sawPhase = false;
		accSum = 0;
		accCycles = 0;
	}
	void write(uint32 t, uint8 e)
	{
		static const uint16 map[9] = {0x9000, 0x9001, 0x9002, 0xA000, 0xA001, 0xA002, 0xB000, 0xB001, 0xB002};
		if(t >= 0x41A0 && t <= 0x41A8)
			t = map[t - 0x41A0];
		uint32 i = t & 0xF003;
		auto ctrl = [&](Pulse &q){ q.volume = e & 15; q.duty = ((e >> 4) & 7) + 1; q.mode = e >> 7; };
		auto hi = [&](Pulse &q){ q.period = (q.period & 255) | ((e & 15) << 8); q.enabled = e & 0x80; if(!q.enabled) q.pos = 0; };
		if(i == 0x9000) ctrl(p[0]);
		else if(i == 0x9001) p[0].period = (p[0].period & 0xF00) | e;
		else if(i == 0x9002) hi(p[0]);
		else if(i == 0xA000) ctrl(p[1]);
		else if(i == 0xA001) p[1].period = (p[1].period & 0xF00) | e;
		else if(i == 0xA002) hi(p[1]);
		else if(i == 0xB000) sawRate = e & 63;
		else if(i == 0xB001) sawPeriod = (sawPeriod & 0xF00) | e;
		else if(i == 0xB002)
		{
			sawPeriod = (sawPeriod & 255) | ((e & 15) << 8);
			sawEnabled = e & 0x80;
			if(!sawEnabled)
				sawAccum = sawStep = 0;
		}
		else if(t == 0x41A9) outEnable = e;
		else if(t == 0x41AA) vol = e & 15;
	}
	int raw() const
	{
		if(!(outEnable & 3))
			return 0;
		int t = 0;
		for(auto &q : p)
			if(q.enabled && (q.mode || q.pos < q.duty))
				t += q.volume;
		if(sawEnabled)
			t += sawAccum >> 3;
		return t;
	}
	void clock(int t)
	{
		if(t <= 0)
			return;
		for(auto &q : p)
		{
			if(!q.enabled)
				continue;
			q.timer -= t;
			while(q.timer <= 0)
			{
				q.timer += q.period + 1;
				q.pos = (q.pos + 1) & 15;
			}
		}
		if(sawEnabled)
		{
			sawTimer -= t;
			while(sawTimer <= 0)
			{
				sawTimer += sawPeriod + 1;
				if(sawPhase)
				{
					sawAccum = (sawAccum + sawRate) & 255;
					if(++sawStep >= 7)
						sawAccum = sawStep = 0;
				}
				sawPhase = !sawPhase;
			}
		}
		accSum += raw() * (double)t;
		accCycles += t;
	}
	double level()
	{
		double t = accCycles > 0 ? accSum / accCycles : raw();
		accSum = 0;
		accCycles = 0;
		return t / 61 * ((vol + 1) / 16.0) * .45;
	}
};

struct Fds
{
	uint8 wave[64], modTable[32];
	bool enabled, waveWriteEn, volEnvDisable, volEnvDir, modEnvDisable, modEnvDir, waveHalt, envHalt, modHalt;
	int mixVol, masterVol, envSpeed, volEnvSpeed, volEnvTimer, volGain, modEnvSpeed, modEnvTimer, modGain;
	int waveFreq, waveAccum, wavePos, waveOut, modFreq, modAccum, modPos, modCounter;
	double accSum;
	int accCycles;

	void reset()
	{
		memset(wave, 0, sizeof(wave));
		memset(modTable, 0, sizeof(modTable));
		enabled = true;
		mixVol = 15;
		waveWriteEn = false;
		masterVol = 0;
		envSpeed = 232;
		volEnvDisable = true;
		volEnvDir = false;
		volEnvSpeed = volEnvTimer = volGain = 0;
		modEnvDisable = true;
		modEnvDir = false;
		modEnvSpeed = modEnvTimer = modGain = 0;
		waveFreq = 0;
		waveHalt = envHalt = true;
		waveAccum = wavePos = waveOut = 0;
		modFreq = 0;
		modHalt = true;
		modAccum = modPos = modCounter = 0;
		accSum = 0;
		accCycles = 0;
	}
	void write(uint32 t, uint8 e)
	{
		if(t == 0x41AB)
		{
			enabled = e & 0x80;
			mixVol = e & 15;
			return;
		}
		if(t >= 0x4040 && t <= 0x407F)
		{
			if(waveWriteEn)
				wave[t - 0x4040] = e & 63;
			return;
		}
		switch(t)
		{
			case 0x4080:
				volEnvDisable = e & 0x80;
				volEnvDir = e & 0x40;
				volEnvSpeed = e & 63;
				if(volEnvDisable)
					volGain = e & 63;
				volEnvTimer = 8 * (envSpeed + 1) * (volEnvSpeed + 1);
				break;
			case 0x4082: waveFreq = (waveFreq & 0xF00) | e; break;
			case 0x4083:
				waveFreq = (waveFreq & 255) | ((e & 15) << 8);
				waveHalt = e & 0x80;
				envHalt = e & 0x40;
				if(waveHalt)
					waveAccum = wavePos = 0;
				break;
			case 0x4084:
				modEnvDisable = e & 0x80;
				modEnvDir = e & 0x40;
				modEnvSpeed = e & 63;
				if(modEnvDisable)
					modGain = e & 63;
				modEnvTimer = 8 * (envSpeed + 1) * (modEnvSpeed + 1);
				break;
			case 0x4085:
			{
				int i = e & 127;
				modCounter = i >= 64 ? i - 128 : i;
				modPos = 0;
				break;
			}
			case 0x4086: modFreq = (modFreq & 0xF00) | e; break;
			case 0x4087:
				modFreq = (modFreq & 255) | ((e & 15) << 8);
				modHalt = e & 0x80;
				if(modHalt)
					modAccum = modPos = 0;
				break;
			case 0x4088:
				if(modHalt)
				{
					modTable[modPos >> 1] = e & 7;
					modPos = (modPos + 2) & 63;
				}
				break;
			case 0x4089:
				waveWriteEn = e & 0x80;
				masterVol = e & 3;
				break;
			case 0x408A: envSpeed = e; break;
		}
	}
	uint8 read(uint32 t) const
	{
		if(t == 0x41AB)
			return (enabled ? 0x80 : 0) | (mixVol & 15);
		if(t >= 0x4040 && t <= 0x407F)
			return 0x40 | (wave[t - 0x4040] & 63);
		if(t == 0x4090)
			return 0x40 | (volGain & 63);
		if(t == 0x4092)
			return 0x40 | (modGain & 63);
		return 0x40;
	}
	int pitchMod() const
	{
		int t = modCounter * modGain, e = t & 15;
		t >>= 4;
		if(e > 0 && !(t & 128))
			t += modCounter < 0 ? -1 : 2;
		if(t >= 192)
			t -= 256;
		else if(t < -64)
			t += 256;
		t = (waveFreq * t) >> 6;
		return waveFreq + t;
	}
	double raw() const
	{
		static const int B0[4] = {30, 20, 15, 12};
		if(!enabled)
			return 0;
		int t = volGain > 32 ? 32 : volGain;
		return waveOut * t * B0[masterVol] / 30.0;
	}
	void clock(int t)
	{
		static const int A0[8] = {0, 1, 2, 4, 0, -4, -2, -1};
		if(t <= 0)
			return;
		if(!waveHalt && !envHalt && envSpeed != 0)
		{
			if(!volEnvDisable)
			{
				volEnvTimer -= t;
				int e = 8 * (envSpeed + 1) * (volEnvSpeed + 1);
				while(volEnvTimer <= 0)
				{
					volEnvTimer += e;
					if(volEnvDir) { if(volGain < 32) volGain++; }
					else if(volGain > 0) volGain--;
				}
			}
			if(!modEnvDisable)
			{
				modEnvTimer -= t;
				int e = 8 * (envSpeed + 1) * (modEnvSpeed + 1);
				while(modEnvTimer <= 0)
				{
					modEnvTimer += e;
					if(modEnvDir) { if(modGain < 32) modGain++; }
					else if(modGain > 0) modGain--;
				}
			}
		}
		if(!modHalt && modFreq > 0)
		{
			modAccum += modFreq * t;
			while(modAccum >= 65536)
			{
				modAccum -= 65536;
				int e = modTable[modPos >> 1];
				modPos = (modPos + 1) & 63;
				if(e == 4)
					modCounter = 0;
				else
				{
					int i = modCounter + A0[e];
					if(i > 63) i -= 128;
					else if(i < -64) i += 128;
					modCounter = i;
				}
			}
		}
		if(!waveHalt && !waveWriteEn)
		{
			int e = modGain != 0 ? pitchMod() : waveFreq;
			if(e > 0)
			{
				waveAccum += e * t;
				if(waveAccum >= 65536)
				{
					int i = waveAccum >> 16;
					waveAccum &= 65535;
					wavePos = (wavePos + i) & 63;
				}
			}
			waveOut = wave[wavePos];
		}
		accSum += raw() * t;
		accCycles += t;
	}
	double level()
	{
		double t = accCycles > 0 ? accSum / accCycles : raw();
		accSum = 0;
		accCycles = 0;
		return t / 2016 * (mixVol / 15.0) * .42;
	}
};

const double twoPi = 6.283185307179586;

struct Vrc7
{
	struct Ch
	{
		int fnum, block, inst, vol;
		bool keyOn, sustain;
		double modPhase, carPhase, modPrev, modPrev2;
		int modStage, carStage;
		double modLevel, carLevel;
	};
	uint8 regs[64];
	Ch ch[6];
	int regAddr, mixVol;
	bool enabled;
	double amPhase, pmPhase, cycleRem, accSum, lastOut;
	int accSamples;

	static Ch makeCh() { return {0, 0, 0, 15, false, false, 0, 0, 0, 0, 3, 3, 127, 127}; }
	void reset()
	{
		memset(regs, 0, sizeof(regs));
		regAddr = 0;
		enabled = true;
		mixVol = 15;
		amPhase = pmPhase = cycleRem = accSum = lastOut = 0;
		accSamples = 0;
		for(auto &c : ch)
			c = makeCh();
	}
	void write(uint32 t, uint8 e)
	{
		if(t == 0x41AE)
		{
			enabled = e & 0x80;
			mixVol = e & 15;
			return;
		}
		if(t == 0x9010 || t == 0x41AC)
		{
			regAddr = e & 63;
			return;
		}
		if(t == 0x9030 || t == 0x41AD)
		{
			int i = regAddr;
			regs[i] = e;
			if(i >= 16 && i <= 21)
			{
				auto &s = ch[i - 16];
				s.fnum = (s.fnum & 256) | e;
			}
			else if(i >= 32 && i <= 37)
			{
				auto &s = ch[i - 32];
				bool r = s.keyOn;
				s.fnum = (s.fnum & 255) | ((e & 1) << 8);
				s.block = (e >> 1) & 7;
				s.keyOn = e & 16;
				s.sustain = e & 32;
				if(s.keyOn && !r)
				{
					s.modPhase = s.carPhase = s.modPrev = s.modPrev2 = 0;
					s.modStage = s.carStage = 0;
				}
				else if(!s.keyOn && r)
					s.modStage = s.carStage = 3;
			}
			else if(i >= 48 && i <= 53)
			{
				auto &s = ch[i - 48];
				s.inst = (e >> 4) & 15;
				s.vol = e & 15;
			}
		}
	}
	uint8 read(uint32 t) const { return t == 0x41AE ? ((enabled ? 0x80 : 0) | (mixVol & 15)) : 0xFF; }
	const uint8 *patch(int t) const
	{
		static const uint8 F0[16][8] = {
			{0, 0, 0, 0, 0, 0, 0, 0}, {3, 33, 5, 6, 232, 129, 66, 39}, {19, 65, 20, 13, 216, 246, 35, 18},
			{17, 17, 8, 8, 250, 178, 32, 18}, {49, 97, 12, 7, 168, 100, 97, 39}, {50, 33, 30, 6, 225, 118, 1, 40},
			{2, 1, 6, 0, 163, 226, 244, 244}, {33, 97, 29, 7, 130, 129, 17, 7}, {35, 33, 34, 23, 162, 114, 1, 23},
			{53, 17, 37, 0, 64, 115, 114, 1}, {181, 1, 15, 15, 168, 165, 81, 2}, {23, 193, 36, 7, 248, 248, 34, 18},
			{113, 35, 17, 6, 101, 116, 24, 22}, {1, 2, 211, 5, 201, 149, 3, 2}, {97, 99, 12, 0, 148, 192, 51, 246},
			{33, 114, 13, 0, 193, 213, 86, 6}};
		return t == 0 ? regs : F0[t];
	}
	static double rate(int a, bool attack)
	{
		return a <= 0 ? 0 : a >= 15 ? 1 : std::min(1.0, (attack ? 18e-5 : 45e-6) * std::pow(2.0, a - 1));
	}
	static double atten(double a) { return a >= 127 ? 0 : std::pow(10.0, -(a * .375) / 20); }
	static void stepEg(double &t, int &e, int ar, int dr, int sl, int rr, bool decayAfterSustain, bool sustain, bool keyOn)
	{
		double p = sl * 8;
		if(e == 0)
		{
			t -= rate(ar, true) * (12 + t * .85);
			if(t <= 0) { t = 0; e = 1; }
		}
		else if(e == 1)
		{
			t += rate(dr, false) * 127;
			if(t >= p) { t = p; e = 2; }
		}
		else if(e == 2)
		{
			if(decayAfterSustain)
			{
				t += rate(rr, false) * 127;
				if(t >= 127) { t = 127; e = 3; }
			}
		}
		else
		{
			t += rate(std::max(sustain && !keyOn ? 5 : rr, 1), false) * 127;
			if(t >= 127)
				t = 127;
		}
	}
	double stepSample()
	{
		static const double Ws[16] = {.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15};
		static const double M0[8] = {0, 1 / 16., 1 / 8., 1 / 4., 1 / 2., 1, 2, 4};
		amPhase = std::fmod(amPhase + 3.7 / 49716, 1);
		pmPhase = std::fmod(pmPhase + 6.4 / 49716, 1);
		double am = (1 - std::cos(amPhase * twoPi)) * 1.2, pm = 1 + std::sin(pmPhase * twoPi) * .004, out = 0;
		for(auto &r : ch)
		{
			if(!r.keyOn && r.carLevel >= 126.5)
				continue;
			const uint8 *h = patch(r.inst);
			int n = h[0], c = h[1], l = h[2], p = h[3], o = h[4], x = h[5], f = h[6], u = h[7];
			bool mAm = n & 128, mVib = n & 64, mEg = n & 32;
			double mMul = Ws[n & 15];
			bool cAm = c & 128, cVib = c & 64, cEg = c & 32;
			double cMul = Ws[c & 15];
			double tl = (l & 63) * 2;
			int fb = p & 7;
			bool mRect = p & 8, cRect = p & 16;
			stepEg(r.modLevel, r.modStage, o >> 4, o & 15, f >> 4, f & 15, !mEg, r.sustain, r.keyOn);
			stepEg(r.carLevel, r.carStage, x >> 4, x & 15, u >> 4, u & 15, !cEg, r.sustain, r.keyOn);
			double ut = r.fnum * (double)(1 << r.block) / 524288;
			r.modPhase = std::fmod(r.modPhase + ut * mMul * (mVib ? pm : 1), 1);
			r.carPhase = std::fmod(r.carPhase + ut * cMul * (cVib ? pm : 1), 1);
			double kt = fb ? (r.modPrev + r.modPrev2) * .5 * M0[fb] : 0;
			double it = std::sin(r.modPhase * twoPi + kt);
			if(mRect && it < 0)
				it = 0;
			double yt = it * atten(r.modLevel + tl + (mAm ? am : 0));
			r.modPrev2 = r.modPrev;
			r.modPrev = yt;
			double g = std::sin(r.carPhase * twoPi + yt * twoPi);
			if(cRect && g < 0)
				g = 0;
			out += g * atten(r.carLevel + r.vol * 8 + (cAm ? am : 0));
		}
		lastOut = out / 6;
		return lastOut;
	}
	void clock(int t)
	{
		const double zs = 35.9999396572532;
		if(t <= 0)
			return;
		cycleRem += t;
		while(cycleRem >= zs)
		{
			cycleRem -= zs;
			accSum += enabled ? stepSample() : 0;
			accSamples++;
		}
	}
	double level()
	{
		double t = accSamples > 0 ? accSum / accSamples : enabled ? lastOut : 0;
		accSum = 0;
		accSamples = 0;
		return enabled ? t * (mixVol / 15.0) * .55 : 0;
	}
};

struct N163
{
	uint8 ram[1024], chWpage[8];
	uint16 subPhase[8];
	int ramAddr, mixVol, wpageChSel, cpuExtPage, m2Div, classicCh;
	bool autoInc, enabled, classicMode, extWaveEn, cpuExtMode;
	double lastOut, accSum;
	int accCycles;

	void reset()
	{
		memset(ram, 0, sizeof(ram));
		memset(subPhase, 0, sizeof(subPhase));
		memset(chWpage, 0, sizeof(chWpage));
		ramAddr = 0;
		autoInc = false;
		enabled = true;
		classicMode = extWaveEn = cpuExtMode = false;
		mixVol = 15;
		wpageChSel = cpuExtPage = m2Div = 0;
		classicCh = 7;
		lastOut = accSum = 0;
		accCycles = 0;
	}
	void write(uint32 t, uint8 e)
	{
		if(t == 0x41B0 || t == 0xF800)
		{
			autoInc = e & 0x80;
			ramAddr = e & 127;
			return;
		}
		if(t == 0x41B1)
		{
			int i = ramAddr & 127, s = cpuExtMode ? (cpuExtPage << 7) | i : i;
			ram[s] = e;
			if((!cpuExtMode || cpuExtPage == 0) && (i & 64))
			{
				int r = i & 7;
				if(r == 1 || r == 3 || r == 5)
					subPhase[(i >> 3) & 7] = 0;
			}
			if(autoInc)
				ramAddr = (ramAddr + 1) & 127;
			return;
		}
		if(t == 0x41B2)
		{
			enabled = e & 0x80;
			classicMode = e & 0x40;
			extWaveEn = e & 0x20;
			mixVol = e & 15;
			return;
		}
		if(t == 0x41B6)
		{
			cpuExtMode = e & 0x80;
			wpageChSel = (e >> 4) & 7;
			cpuExtPage = e & 7;
			if(e & 8)
				chWpage[wpageChSel] = cpuExtPage;
		}
	}
	uint8 read(uint32 t)
	{
		if(t == 0x41B0)
			return (autoInc ? 0x80 : 0) | (ramAddr & 127);
		if(t == 0x41B1)
		{
			int e = ramAddr & 127, i = cpuExtMode ? (cpuExtPage << 7) | e : e;
			uint8 s = ram[i];
			if(autoInc)
				ramAddr = (ramAddr + 1) & 127;
			return s;
		}
		if(t == 0x41B2)
			return (enabled ? 0x80 : 0) | (classicMode ? 0x40 : 0) | (extWaveEn ? 0x20 : 0) | (mixVol & 15);
		if(t == 0x41B6)
			return (cpuExtMode ? 0x80 : 0) | ((wpageChSel & 7) << 4) | (cpuExtPage & 7);
		return 0xFF;
	}
	int stepChannel(int t, int e, bool classic)
	{
		int s = 64 + (t << 3);
		uint32 r = ram[s] | (ram[s + 2] << 8) | ((ram[s + 4] & 3) << 16);
		uint32 h = ram[s + 1] | (ram[s + 3] << 8) | (ram[s + 5] << 16);
		uint32 c = 256 - (((ram[s + 4] >> 2) & 63) << 2);
		int l = ram[s + 6], p = ram[s + 7] & 15;
		uint32 o;
		if(classic)
		{
			uint32 R = h + r, C = (R >> 16) & 511;
			if(C >= c) C -= c;
			if(C >= c) C = 0;
			o = ((C & 255) << 16) | (R & 65535);
			subPhase[t] = 0;
		}
		else
		{
			uint64 R = (uint64)r * e;
			uint32 C = subPhase[t] + (uint32)(R & 16383), y = C >> 14;
			subPhase[t] = C & 16383;
			uint64 E = h + (R >> 14) + y;
			uint64 k = E >> 16;
			if(k >= c) k -= c;
			if(k >= c) k = 0;
			o = (uint32)(((k & 255) << 16) | (E & 65535));
		}
		ram[s + 1] = o & 255;
		ram[s + 3] = (o >> 8) & 255;
		ram[s + 5] = (o >> 16) & 255;
		int x = (l + ((o >> 16) & 255)) & 255;
		int f = extWaveEn ? chWpage[t] & 7 : 0;
		int u = ram[(f << 7) | (x >> 1)];
		return (((x & 1) ? (u >> 4) & 15 : u & 15) * 2 - 15) * p;
	}
	void tick15()
	{
		static const int v0[8] = {16384, 8192, 5461, 4096, 3277, 2731, 2341, 2048};
		int t = (ram[127] >> 4) & 7, e = 7 - t, i = v0[t];
		if(classicMode)
		{
			if(classicCh < e)
				classicCh = e;
			lastOut = stepChannel(classicCh, i, true) * 16;
			classicCh = classicCh == 7 ? e : classicCh + 1;
		}
		else
		{
			int s = 0;
			for(int r = e; r <= 7; r++)
				s += stepChannel(r, i, false);
			lastOut = std::floor(s * (double)i / 1024);
		}
	}
	void clock(int t)
	{
		while(t > 0)
		{
			int i = 15 - m2Div, s = t < i ? t : i;
			accSum += (enabled ? lastOut : 0) * s;
			accCycles += s;
			m2Div += s;
			t -= s;
			if(m2Div >= 15)
			{
				m2Div = 0;
				tick15();
			}
		}
	}
	double level()
	{
		double t = accCycles > 0 ? accSum / accCycles : (enabled ? lastOut : 0);
		accSum = 0;
		accCycles = 0;
		return t / 3600 * (mixVol / 15.0) * .35;
	}
};

struct S5b
{
	uint8 regs[16];
	uint16 toneCnt[3];
	uint8 toneOut[3];
	int selReg, mixVol, m2Div, noiseCnt, noiseOut, envCnt, envStep, envShape;
	uint32 noiseLfsr;
	bool enabled, envHolding, envAttack;
	double lastOut, accSum;
	int accCycles;

	void reset()
	{
		memset(regs, 0, sizeof(regs));
		regs[7] = 63;
		selReg = 0;
		enabled = true;
		mixVol = 15;
		m2Div = 0;
		memset(toneCnt, 0, sizeof(toneCnt));
		memset(toneOut, 0, sizeof(toneOut));
		noiseCnt = 0;
		noiseLfsr = 131071;
		noiseOut = 1;
		envCnt = envStep = 0;
		envHolding = envAttack = false;
		envShape = 0;
		lastOut = accSum = 0;
		accCycles = 0;
	}
	void write(uint32 t, uint8 e)
	{
		if(t == 0x41B3 || t == 0xC000)
		{
			selReg = e & 15;
			return;
		}
		if(t == 0x41B4 || t == 0xE000)
		{
			int i = selReg & 15;
			if(i <= 13)
				regs[i] = e;
			if(i == 13)
			{
				envShape = e & 15;
				envCnt = envStep = 0;
				envHolding = false;
				envAttack = e & 4;
			}
			return;
		}
		if(t == 0x41B5)
		{
			enabled = e & 0x80;
			mixVol = e & 15;
		}
	}
	uint8 read(uint32 t) const
	{
		if(t == 0x41B3)
			return selReg & 15;
		if(t == 0x41B5)
			return (enabled ? 0x80 : 0) | (mixVol & 15);
		return 0xFF;
	}
	void evalOut()
	{
		static const uint8 I0[32] = {0, 1, 1, 2, 2, 3, 3, 4, 5, 6, 7, 8, 10, 12, 14, 17, 20, 24, 28, 34, 40, 48, 57, 68, 80, 96, 114, 135, 161, 191, 227, 255};
		int t = envAttack ? envStep & 31 : 31 - (envStep & 31), e = regs[7], i = 0;
		for(int s = 0; s < 3; s++)
		{
			int r = regs[8 + s];
			bool h = r & 16;
			int n = h ? t : ((r & 15) << 1) | ((r & 15) ? 1 : 0);
			bool c = (e >> s) & 1, l = (e >> (s + 3)) & 1;
			bool p = (toneOut[s] || c) && (noiseOut || l);
			int o = I0[n];
			if(c && l)
				i += h ? o - 128 : 0;
			else
				i += p ? o : -o;
		}
		lastOut = i;
	}
	void tick16()
	{
		for(int i = 0; i < 3; i++)
		{
			int s = regs[i * 2] | ((regs[i * 2 + 1] & 15) << 8);
			if(s == 0)
				s = 1;
			if(toneCnt[i] + 1 >= s)
			{
				toneCnt[i] = 0;
				toneOut[i] ^= 1;
			}
			else
				toneCnt[i]++;
		}
		int t = (regs[6] & 31) << 1;
		if(t == 0)
			t = 2;
		if(noiseCnt + 1 >= t)
		{
			noiseCnt = 0;
			uint32 i = (noiseLfsr ^ (noiseLfsr >> 3)) & 1;
			noiseLfsr = (noiseLfsr >> 1) | (i << 16);
			noiseOut = noiseLfsr & 1;
		}
		else
			noiseCnt++;
		int e = regs[11] | (regs[12] << 8);
		if(e == 0)
			e = 1;
		if(envCnt + 1 >= e)
		{
			envCnt = 0;
			if(!envHolding)
			{
				if(envStep == 31)
				{
					bool i = envShape & 8, s = envShape & 2, r = envShape & 1;
					if(i)
					{
						if(r)
						{
							if(s) envAttack = !envAttack;
							envStep = 31;
							envHolding = true;
						}
						else
						{
							if(s) envAttack = !envAttack;
							envStep = 0;
						}
					}
					else
					{
						envStep = 31;
						envAttack = false;
						envHolding = true;
					}
				}
				else
					envStep++;
			}
		}
		else
			envCnt++;
		evalOut();
	}
	void clock(int t)
	{
		while(t > 0)
		{
			int i = 16 - m2Div, s = t < i ? t : i;
			accSum += (enabled ? lastOut : 0) * s;
			accCycles += s;
			m2Div += s;
			t -= s;
			if(m2Div >= 16)
			{
				m2Div = 0;
				tick16();
			}
		}
	}
	double level()
	{
		double t = accCycles > 0 ? accSum / accCycles : (enabled ? lastOut : 0);
		accSum = 0;
		accCycles = 0;
		return t / 765 * (mixVol / 15.0) * .34;
	}
};

const int Jt[16] = {428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54};

// a wavetable voice of the V3 unit
struct WaveVoice
{
	int8 wave[256];
	int step, modStep, ctrl, ad, sr, depth, wp, phase, modPhase, env, stage;

	void init()
	{
		memset(wave, 0, sizeof(wave));
		step = modStep = ctrl = ad = sr = depth = wp = 0;
		off();
	}
	void off() { phase = modPhase = env = stage = 0; }
	void write(int t, uint8 e)
	{
		switch(t)
		{
			case 0: step = (step & 0xFF00) | e; break;
			case 1: step = (step & 255) | (e << 8); break;
			case 2:
				if(e & 0x80)
				{
					if((e & 0x40) || !(ctrl & 0x80) || !stage)
					{
						off();
						stage = 1;
					}
				}
				else
					stage = 0;
				ctrl = e;
				break;
			case 3: ad = e; break;
			case 4: sr = e; break;
			case 5: wp = e; break;
			case 6: wave[wp] = (int8)e; wp = (wp + 1) & 255; break;
			case 7: depth = e; break;
			case 8: modStep = (modStep & 0xFF00) | e; break;
			case 9: modStep = (modStep & 255) | (e << 8); break;
		}
	}
	int tick(bool envTick)
	{
		int e = (wave[phase >> 8] * (ctrl & 15) * env) >> 12;
		int i = modPhase >> 8;
		if(i > 127)
			i = 255 - i;
		phase = (phase + step + (((2 * i - 127) * depth) >> 3)) & 65535;
		modPhase = (modPhase + modStep) & 65535;
		if(envTick)
		{
			int s = (sr >> 4) * 17;
			switch(stage)
			{
				case 1:
					env = std::min(255, env + (ad >> 4) + 1);
					if(env == 255)
						stage = 2;
					break;
				case 2:
					env = std::max(s, env - (ad & 15) - 1);
					if(env == s)
						stage = 3;
					break;
				case 3: env = s; break;
				default: env = std::max(0, env - (sr & 15) - 1);
			}
		}
		return e;
	}
};

// the V3 unit (in the reference's "MMC5" slot): two pulses, 1-bit DMC sample
// channels (effects, music, drums), two wavetable voices with echo, IMA ADPCM speech
struct V3
{
	struct Pulse { bool en; int duty; bool halt, constVol; int volParam, period, timer, step, len; bool envStart; int envDiv, envDecay; };
	const uint8 *pack;
	uint32 packLen;
	uint8 fxRam[4096], musicRam[16384], drumRam[4096];
	int16 ring[8192];
	Pulse p[2];
	WaveVoice voices[2];
	int pcm, fxWrite, fxPage, fxBit, fxLeft, fxWait, fxDiv;
	int musicWrite, musicPage, musicBit, musicLeft, musicWait, musicDiv, musicLevel, musicGain, musicStart, musicLength;
	int v3, repeat, fine, frac, delay, echo, pos, divider, envDiv, held;
	bool primed;
	int drumWrite, drumPage, drumBit, drumGain, drumDiv, drumLevel, drumLeft, drumWait;
	bool enabled, pcmEn;
	int mixVol, m2Parity, frameCnt;
	uint32 speechPos, speechEnd;
	double speechPhase;
	int speechLevel, speechIndex;
	double lastOut, accSum;
	int accCycles;

	void reset()
	{
		startSpeech(0);
		memset(p, 0, sizeof(p));
		pcm = 128;
		fxWrite = fxPage = fxBit = fxLeft = fxWait = 0;
		fxDiv = Jt[0];
		musicWrite = musicPage = musicBit = musicLeft = musicWait = 0;
		musicDiv = Jt[0];
		musicLevel = 32;
		musicGain = musicStart = musicLength = 0;
		voices[0].init();
		voices[1].init();
		memset(drumRam, 0, sizeof(drumRam));
		memset(ring, 0, sizeof(ring));
		v3 = repeat = fine = frac = delay = echo = 0;
		drumWrite = drumPage = drumBit = drumGain = 0;
		drumDiv = Jt[0];
		quietV3();
		enabled = true;
		pcmEn = false;
		mixVol = 15;
		m2Parity = frameCnt = 0;
		lastOut = accSum = 0;
		accCycles = 0;
	}
	void quietV3()
	{
		for(auto &v : voices)
			v.off();
		drumLevel = 32;
		drumLeft = drumWait = pos = divider = envDiv = held = 0;
		primed = false;
	}
	void writeV3(uint32 t, uint8 e)
	{
		if(t >= 0x41D0 && t <= 0x41DF)
			voices[(t >> 3) & 1].write(t & 7, e);
		else if(t >= 0x41E4 && t <= 0x41E7)
			voices[(t >> 1) & 1].write(8 + (t & 1), e);
		else
			switch(t)
			{
				case 0x41CD: repeat = e & 1; break;
				case 0x41CF:
					v3 = e & 1;
					if(!v3)
						quietV3();
					break;
				case 0x41E0:
					delay = std::min<int>(e, 128) * 64;
					pos = 0;
					primed = false;
					break;
				case 0x41E1: echo = e; break;
				case 0x41E2: fine = (fine & 0xFF00) | e; break;
				case 0x41E3: fine = (fine & 255) | (e << 8); break;
				case 0x41E8:
					drumWrite = (e & 63) << 6;
					drumWait = drumLeft = 0;
					drumLevel = 32;
					break;
				case 0x41E9: drumRam[drumWrite++ & 4095] = e; break;
				case 0x41EA:
					drumDiv = Jt[e & 15];
					drumGain = e >> 4;
					break;
				case 0x41EB: drumPage = e & 63; break;
				case 0x41EC:
					if(v3 && pcmEn)
					{
						drumBit = drumPage << 9;
						drumLeft = (e << 7) + 8;
						drumWait = drumDiv;
						drumLevel = 32;
					}
					break;
			}
		evalOut();
	}
	void tickV3()
	{
		if(drumWait && --drumWait == 0)
		{
			if(drumLeft)
			{
				int r = (drumRam[drumBit >> 3] >> (drumBit & 7)) & 1;
				drumLevel = r ? std::min(63, drumLevel + 1) : std::max(0, drumLevel - 1);
				drumBit = (drumBit + 1) & 32767;
				drumLeft--;
				drumWait = drumDiv;
			}
			else if(drumLevel != 32)
			{
				drumLevel += drumLevel < 32 ? 1 : -1;
				drumWait = 54;
			}
		}
		if(++divider != 56)
			return;
		divider = 0;
		bool t = (++envDiv & 31) == 0;
		int e = voices[0].tick(t), i = voices[1].tick(t);
		int s = primed && delay ? ring[pos] : 0;
		held = e + i + ((s * (echo & 15)) >> 4);
		if(delay)
		{
			int r = ((voices[0].ctrl & 32) ? e : 0) + ((voices[1].ctrl & 32) ? i : 0);
			ring[pos] = (int16)std::max(-2048, std::min(2047, r + ((s * (echo >> 4)) >> 4)));
			if(++pos == delay)
			{
				primed = true;
				pos = 0;
			}
		}
	}
	void startSpeech(int t)
	{
		speechPos = speechEnd = 0;
		speechPhase = 0;
		speechLevel = speechIndex = 0;
		if(!pack || !t)
			return;
		uint32 i = t * 8;
		if(i + 8 > packLen || pack[i + 6] != 102 || pack[i + 7] != 18)
			return;
		auto s = [&](uint32 n){ return (int64)(pack[n] | (pack[n + 1] << 8) | (pack[n + 2] << 16)); };
		int64 r = s(i) - 2097152, h = r + s(i + 3);
		if(r < 2048 || h > (int64)packLen || h <= r)
			return;
		speechPos = r * 2;
		speechEnd = h * 2;
	}
	void speechTick()
	{
		static const int P0[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
		if(speechPos >= speechEnd)
		{
			speechLevel = 0;
			return;
		}
		uint32 t = speechPos++;
		int e = pack[t >> 1], i = (t & 1) ? e & 15 : e >> 4;
		int s = P0[speechIndex];
		int r = (s >> 3) + ((i & 1) ? s >> 2 : 0) + ((i & 2) ? s >> 1 : 0) + ((i & 4) ? s : 0);
		speechLevel = std::min(32767, std::max(-32768, speechLevel + ((i & 8) ? -r : r)));
		speechIndex = std::min(88, std::max(0, speechIndex + ((i & 4) ? 2 + 2 * (i & 3) : -1)));
	}
	void write(uint32 t, uint8 e)
	{
		static const uint8 N0[32] = {10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14, 12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
		if(t == 0x41FE)
		{
			startSpeech(e);
			return;
		}
		if(t >= 0x41CD && t <= 0x41EC)
		{
			writeV3(t, e);
			return;
		}
		if(t >= 0x41B8 && t <= 0x41BF)
		{
			auto &i = p[t >= 0x41BC ? 1 : 0];
			int s = t & 3;
			if(s == 0)
			{
				i.duty = (e >> 6) & 3;
				i.halt = e & 0x20;
				i.constVol = e & 0x10;
				i.volParam = e & 15;
			}
			else if(s == 2)
				i.period = (i.period & 0x700) | e;
			else if(s == 3)
			{
				i.period = (i.period & 255) | ((e & 7) << 8);
				if(i.en)
					i.len = N0[(e >> 3) & 31];
				i.step = 0;
				i.envStart = true;
			}
			evalOut();
			return;
		}
		switch(t)
		{
			case 0x41C0:
				fxWait = 0;
				pcm = e;
				evalOut();
				break;
			case 0x41C1:
				p[0].en = e & 1;
				p[1].en = e & 2;
				if(!p[0].en) p[0].len = 0;
				if(!p[1].en) p[1].len = 0;
				evalOut();
				break;
			case 0x41C2:
				enabled = e & 0x80;
				pcmEn = e & 0x40;
				if(!pcmEn)
				{
					quietV3();
					musicLeft = musicWait = 0;
					musicLevel = 32;
				}
				if(!pcmEn && fxWait)
				{
					fxWait = 0;
					pcm = 128;
				}
				mixVol = e & 15;
				evalOut();
				break;
			case 0x41C3:
				fxWrite = (e & 63) << 6;
				fxWait = 0;
				pcm = 128;
				evalOut();
				break;
			case 0x41C4: fxRam[fxWrite] = e; fxWrite = (fxWrite + 1) & 4095; break;
			case 0x41C5: fxDiv = Jt[e & 15]; break;
			case 0x41C6: fxPage = e & 63; break;
			case 0x41C7:
				if(pcmEn)
				{
					fxBit = fxPage << 9;
					fxLeft = (e << 7) + 8;
					fxWait = fxDiv;
					pcm = 128;
					evalOut();
				}
				break;
			case 0x41C8:
				v3 = repeat = fine = 0;
				quietV3();
				musicWrite = e << 6;
				musicLeft = musicWait = 0;
				musicLevel = 32;
				evalOut();
				break;
			case 0x41C9: musicRam[musicWrite] = e; musicWrite = (musicWrite + 1) & 16383; break;
			case 0x41CA:
				musicDiv = Jt[e & 15];
				musicGain = e >> 4;
				evalOut();
				break;
			case 0x41CB: musicPage = e; break;
			case 0x41CC:
				if(pcmEn)
				{
					musicBit = musicPage << 9;
					musicLeft = (e << 7) + 8;
					musicStart = musicBit;
					musicLength = musicLeft;
					musicWait = v3 && fine >= 2048 ? fine >> 7 : musicDiv;
					frac = fine & 127;
					musicLevel = 32;
					evalOut();
				}
				break;
		}
	}
	uint8 read(uint32 t) const
	{
		switch(t)
		{
			case 0x41FE: return pack ? 0xD4 | (speechPos < speechEnd ? 1 : 0) : 0xFF;
			case 0x41C0: return pcm;
			case 0x41C3: return 0xD6;
			case 0x41C8: return 0x6D;
			case 0x41CE: return 0xA3;
			case 0x41C1: return (p[0].len > 0 ? 1 : 0) | (p[1].len > 0 ? 2 : 0);
			case 0x41C2: return (enabled ? 0x80 : 0) | (pcmEn ? 0x40 : 0) | (mixVol & 15);
		}
		return 0xFF;
	}
	void evalOut()
	{
		static const uint8 O0[4] = {64, 96, 120, 159};
		int t = 0;
		for(auto &h : p)
			if(h.en && h.len > 0 && ((O0[h.duty] >> (7 - (h.step & 7))) & 1))
				t += h.constVol ? h.volParam : h.envDecay;
		int e = pcmEn ? (pcm - 128) * (fxWait ? 5 : 2) : 0;
		int i = pcmEn ? ((musicLevel - 32) * musicGain) >> 2 : 0;
		int s = v3 && pcmEn ? held + (((drumLevel - 32) * drumGain) >> 2) : 0;
		lastOut = t * 8 + e + (i + s) * 2;
	}
	void clockFrame240()
	{
		for(auto &e : p)
		{
			if(!e.halt && e.len > 0)
				e.len--;
			if(e.envStart)
			{
				e.envStart = false;
				e.envDecay = 15;
				e.envDiv = e.volParam;
			}
			else if(e.envDiv == 0)
			{
				e.envDiv = e.volParam;
				if(e.envDecay > 0)
					e.envDecay--;
				else if(e.halt)
					e.envDecay = 15;
			}
			else
				e.envDiv--;
		}
	}
	void clock(int t)
	{
		if(t <= 0)
			return;
		if(speechPos < speechEnd || speechLevel)
		{
			for(speechPhase += t * 12e3; speechPhase >= 1789773; )
			{
				speechPhase -= 1789773;
				speechTick();
			}
		}
		for(int e = 0; e < t; e++)
		{
			accSum += enabled ? lastOut : 0;
			accCycles++;
			if(fxWait && --fxWait == 0)
			{
				if(fxLeft)
				{
					int i = (fxRam[fxBit >> 3] >> (fxBit & 7)) & 1;
					pcm = i ? std::min(252, pcm + 4) : std::max(0, pcm - 4);
					fxBit = (fxBit + 1) & 32767;
					fxLeft--;
					fxWait = fxDiv;
				}
				else if(pcm != 128)
				{
					pcm += pcm < 128 ? 4 : -4;
					fxWait = 54;
				}
			}
			if(musicWait && --musicWait == 0)
			{
				if(musicLeft)
				{
					int i = (musicRam[musicBit >> 3] >> (musicBit & 7)) & 1;
					musicLevel = i ? std::min(63, musicLevel + 1) : std::max(0, musicLevel - 1);
					musicBit = (musicBit + 1) & 131071;
					musicLeft--;
					if(!musicLeft && v3 && repeat)
					{
						musicBit = musicStart;
						musicLeft = musicLength;
					}
					if(v3 && fine >= 2048)
					{
						musicWait = (fine + frac) >> 7;
						frac = (frac + fine) & 127;
					}
					else
						musicWait = musicDiv;
				}
				else if(musicLevel != 32)
				{
					musicLevel += musicLevel < 32 ? 1 : -1;
					musicWait = 54;
				}
			}
			if(v3 && pcmEn)
				tickV3();
			m2Parity ^= 1;
			if(m2Parity == 0)
				for(auto &s : p)
				{
					if(s.timer == 0)
					{
						s.timer = s.period;
						s.step = (s.step + 1) & 7;
					}
					else
						s.timer--;
				}
			if(++frameCnt >= 7457)
			{
				frameCnt = 0;
				clockFrame240();
			}
			evalOut();
		}
	}
	double level()
	{
		double t = accCycles > 0 ? accSum / accCycles : (enabled ? lastOut : 0);
		accSum = 0;
		accCycles = 0;
		return t / 256 * (mixVol / 15.0) * .3 + speechLevel / 96e3;
	}
};

}
