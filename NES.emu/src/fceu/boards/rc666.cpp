/* FCE Ultra - NES/Famicom Emulator
 *
 * RC666, NES 2.0 mapper 666: Elrinth's "Mapper 666 Audio V3" board for the
 * Castlevania: Symphony of the Night NES port (sotn.thefirstboss.com).
 * There's no published specification; this follows the reference implementation
 * in the port's own web player (a JSNES build, "RC666 v2 MAX"), register for
 * register:
 * - PRG in 32/16/8 KiB modes, a 4/8 KiB room window at $6000 (ROM, save RAM or
 *   FPGA RAM), FPGA RAM at $4800-$5FFF with an auto-increment port and fill
 * - CHR in 8/4/2/1 KiB modes plus MMC2-style latches
 * - background from FPGA RAM nametables, extended attributes and tiles, hardware
 *   H/V flips, CHR pixel-index remapping (background and sprites), a split window
 * - scanline IRQ, multiplier/MAC, divider, bit reverse, LFSR, camera delta
 * - a metasprite-to-OAM coprocessor and a RAM-snooping bank switcher
 * - a hardware music sequencer playing register writes from PRG-ROM
 * - expansion audio: VRC6, FDS, VRC7, N163, Sunsoft 5B and the "V3" unit (two
 *   pulses, three 1-bit DMC sample channels, two wavetable voices with echo, and
 *   IMA ADPCM speech from the misc ROM)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 */

#include "mapinc.h"
#include "rc666.h"
#include "../ines.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#ifdef RC666_TRACE
#include <cstdio>
#endif

extern uint64 timestampbase;
extern int iNESPrgRealSize, iNESChrRealSize;

RC666PPUState RC666PPU;

#define VRAMADR(V) &VPage[(V) >> 10][(V)]

// the speech pack in the misc ROM (not part of the saved state)
static const uint8 *rc666Pack;
static uint32 rc666PackLen;

namespace
{

// --- Memory ------------------------------------------------------------------

uint8 *WRAM; // save RAM, power of two >= 8 KiB
uint32 WRAMSIZE;
uint8 FPGA[0x2000];
uint32 prg8Count = 1, chr1Count = 1, chr4Count = 1;
bool battery;

uint8 prgMode, prgHi[8], prgLo[8], prg8eHiStage;
uint8 roomCs, roomBank, roomCs1, roomBank1, ram4k;
int32 slotRam[2];      // save RAM offset of $6000/$7000, -1: not RAM
int32 slotRom[2];      // PRG-ROM offset of $6000/$7000, -1: not ROM
uint8 fpgaBank;
uint16 fpgaAiAddr;
uint8 fpgaAiEn, fpgaAiStride, fpgaFillVal;
uint8 chrMode, chrLo[8], chrHi[8];
uint8 mmc2Ctrl, mmc2Lat0, mmc2Lat1, mmc2Hi[4], mmc2Lo[4];
uint8 ntCtrl[4], ntBank[4];
uint8 splitOn, splitBank, splitCtrl, splitX0, splitX1, splitY0, splitY1, splitScrollX, splitScrollY;
uint8 bgExtReg, bgFlipCtrl, chrPxCtrl, chrPxLo, chrPxHi;
uint8 slLatch, slOffset, slIrqEnabled, slIrqPending;
int32 slCountdown;
uint64 slIrqCycle, parityOrigin;
uint8 mulA, mulB, mulSigned;
uint16 macAcc, divNum, divQ;
uint8 divDen, divRem, bitRevIn;
uint16 lfsr, camPos, objPos;

uint64 cpuCycle() { return timestampbase + (uint64)timestamp; }

inline bool renderingOn() { return (PPU[1] & 0x18) != 0; }
inline void ppuSync() { FCEUPPU_LineUpdate(); }

uint8 ramRead(uint32 a) { return WRAM[a & (WRAMSIZE - 1)]; }
void ramWrite(uint32 a, uint8 v) { WRAM[a & (WRAMSIZE - 1)] = v; }

void putFpga(uint32 a, uint8 v)
{
	a &= 0x1FFF;
	if(FPGA[a] == v)
		return;
	// a nametable or tile the picture may be drawing from
	if(RC666PPU.active && renderingOn() && scanline >= 0 && scanline < 240)
		ppuSync();
	FPGA[a] = v;
}

// --- PRG / CHR -----------------------------------------------------------------

void setPrg8(uint32 A, uint32 bank) { setprg8(A, bank % prg8Count); }

void applyRoomWindow()
{
	if(!ram4k)
	{
		bool ramChip = (roomCs & 0xC0) == 0x80;
		slotRam[0] = ramChip ? roomBank * 0x2000 : -1;
		slotRam[1] = ramChip ? roomBank * 0x2000 + 0x1000 : -1;
		if(!ramChip && !(roomCs & 0x80))
		{
			uint32 bank = (((roomCs & 15) << 8) | roomBank) % prg8Count;
			slotRom[0] = bank * 0x2000;
			slotRom[1] = bank * 0x2000 + 0x1000;
		}
		// else whatever was there stays (the reference keeps the old contents)
		return;
	}
	for(int s = 0; s < 2; s++)
	{
		uint8 cs = s ? roomCs1 : roomCs;
		uint32 h = ((cs & 15) << 8) | (s ? roomBank1 : roomBank);
		if((cs & 0xC0) == 0x80)
			slotRam[s] = h * 0x1000;
		else
		{
			slotRam[s] = -1;
			if(!(cs & 0x80))
				slotRom[s] = (h % (prg8Count * 2)) * 0x1000;
		}
	}
}

void applyPrg()
{
	switch(prgMode & 3)
	{
		case 0:
		{
			uint32 s = ((prgHi[0] << 8) | prgLo[0]) << 2;
			for(int i = 0; i < 4; i++)
				setPrg8(0x8000 + i * 0x2000, s + i);
			break;
		}
		case 1:
		{
			uint32 s = ((prgHi[0] << 8) | prgLo[0]) << 1, r = ((prgHi[4] << 8) | prgLo[4]) << 1;
			setPrg8(0x8000, s);
			setPrg8(0xA000, s + 1);
			setPrg8(0xC000, r);
			setPrg8(0xE000, r + 1);
			break;
		}
		case 2:
		{
			uint32 s = ((prgHi[0] << 8) | prgLo[0]) << 1;
			setPrg8(0x8000, s);
			setPrg8(0xA000, s + 1);
			setPrg8(0xC000, (prgHi[4] << 8) | prgLo[4]);
			setPrg8(0xE000, (prgHi[6] << 8) | prgLo[6]);
			break;
		}
		default:
			setPrg8(0x8000, (prgHi[0] << 8) | prgLo[0]);
			setPrg8(0xA000, (prgHi[2] << 8) | prgLo[2]);
			setPrg8(0xC000, (prgHi[4] << 8) | prgLo[4]);
			setPrg8(0xE000, (prgHi[6] << 8) | prgLo[6]);
			break;
	}
	applyRoomWindow();
}

void setPrg16(uint8 v)
{
	if(prgLo[0] == v)
		return;
	prgLo[0] = v;
	applyPrg();
}

void map1k(uint32 bank, uint32 slot) { setchr1(slot * 0x400, bank % chr1Count); }

void applyMmc2Chr()
{
	if(mmc2Ctrl & 0x80)
	{
		int i = mmc2Lat0 & 1;
		uint32 s = ((mmc2Hi[i] << 8) | mmc2Lo[i]) << 2;
		for(int r = 0; r < 4; r++)
			map1k(s + r, r);
	}
	if(mmc2Ctrl & 0x40)
	{
		int i = 2 + (mmc2Lat1 & 1);
		uint32 s = ((mmc2Hi[i] << 8) | mmc2Lo[i]) << 2;
		for(int r = 0; r < 4; r++)
			map1k(s + r, 4 + r);
	}
}

void applyChr()
{
	switch(chrMode & 3)
	{
		case 0:
		{
			uint32 s = ((chrHi[0] << 8) | chrLo[0]) << 3;
			for(int r = 0; r < 8; r++)
				map1k(s + r, r);
			break;
		}
		case 1:
		{
			uint32 s = ((chrHi[0] << 8) | chrLo[0]) << 2, r = ((chrHi[1] << 8) | chrLo[1]) << 2;
			for(int h = 0; h < 4; h++)
				map1k(s + h, h);
			for(int h = 0; h < 4; h++)
				map1k(r + h, 4 + h);
			break;
		}
		case 2:
			for(int s = 0; s < 4; s++)
			{
				uint32 r = ((chrHi[s] << 8) | chrLo[s]) << 1;
				map1k(r, s * 2);
				map1k(r + 1, s * 2 + 1);
			}
			break;
		default:
			for(int s = 0; s < 8; s++)
				map1k((chrHi[s] << 8) | chrLo[s], s);
			break;
	}
	applyMmc2Chr();
}

void ppuHook(uint32 A);

void syncPpuState()
{
	bool flips = (bgExtReg & 0xC0) != 0;
	bool nt = false;
	for(int i = 0; i < 4; i++)
		if((ntCtrl[i] & 3) || (ntCtrl[i] & 0xC0) == 0x80)
			nt = true;
	RC666PPU.active = splitOn || flips || (chrPxCtrl & 0x80) || nt;
	RC666PPU.spriteRemap = (chrPxCtrl & 0x80) != 0;
	PPU_hook = (mmc2Ctrl & 0xC0) ? ppuHook : nullptr;
}

// MMC2-style latches: the PPU reading tile $FD or $FE of a pattern table half
void ppuHook(uint32 A)
{
	if(A >= 0x2000)
		return;
	uint32 s = (A >> 3) & 511;
	if(!(A & 0x1000) && (mmc2Ctrl & 0x80))
	{
		if((s == 507 || s == 506) && mmc2Lat0 != 0)
		{
			mmc2Lat0 = 0;
			applyMmc2Chr();
		}
		else if((s == 509 || s == 508) && mmc2Lat0 != 1)
		{
			mmc2Lat0 = 1;
			applyMmc2Chr();
		}
	}
	else if((A & 0x1000) && (mmc2Ctrl & 0x40))
	{
		if((s == 507 || s == 506) && mmc2Lat1 != 0)
		{
			mmc2Lat1 = 0;
			applyMmc2Chr();
		}
		else if((s == 509 || s == 508) && mmc2Lat1 != 1)
		{
			mmc2Lat1 = 1;
			applyMmc2Chr();
		}
	}
}

// --- Background tiles for the PPU ----------------------------------------------------

inline bool inSplitY(int y)
{
	return splitY0 <= splitY1 ? (y >= splitY0 && y < splitY1) : (y >= splitY0 || y < splitY1);
}

inline bool inSplit(int x, int y)
{
	if(!inSplitY(y))
		return false;
	return splitX0 <= splitX1 ? (x >= splitX0 && x <= splitX1) : (x >= splitX0 || x <= splitX1);
}

uint32 extBank4k(uint8 i)
{
	bool s = bgExtReg & 0x20;
	uint32 r = bgExtReg & 31, n = bgFlipCtrl & 63;
	bool h = bgFlipCtrl & 0x80;
	if(s)
		return h ? ((n << 5) | (i & 31)) : (((r & 1) << 10) | (n << 4) | (i & 15));
	return (r << 6) | (i & 63);
}

void resolveFlips(bool extMode, uint8 ext, bool split, bool &v, bool &h)
{
	bool flipHud = bgFlipCtrl & 0x40;
	if(split && !flipHud)
	{
		v = h = false;
		return;
	}
	bool c = bgExtReg & 0x80, l = bgExtReg & 0x40, p = bgExtReg & 0x20, o = bgFlipCtrl & 0x80;
	bool x = p && extMode && (ext & 0x20);
	bool f = p && !o && extMode && (ext & 0x10);
	v = c != x;
	h = l != f;
}

int chrPxMode(bool bg, bool split, bool extMode, uint32 region)
{
	if(!(chrPxCtrl & 0x80))
		return 0;
	uint32 n = region & 7;
	int c = n < 4 ? (chrPxLo >> (n << 1)) & 3 : (chrPxHi >> ((n - 4) << 1)) & 3;
	if(bg)
	{
		if(split && !(chrPxCtrl & 0x40))
			return 0;
		int p = chrPxCtrl & 3;
		return p ? p : extMode ? (chrPxCtrl >> 4) & 3 : c;
	}
	int l = (chrPxCtrl >> 2) & 3;
	return l ? l : c;
}

const uint8 pxMaps[4][4] = {{0, 1, 2, 3}, {0, 3, 2, 1}, {0, 3, 2, 3}, {0, 1, 2, 1}};

inline void remapPixels(uint8 &p0, uint8 &p1, int mode)
{
	const uint8 *m = pxMaps[mode & 3];
	uint8 o0 = 0, o1 = 0;
	for(int b = 0; b < 8; b++)
	{
		int v = ((p0 >> b) & 1) | (((p1 >> b) & 1) << 1);
		v = m[v];
		o0 |= (v & 1) << b;
		o1 |= ((v >> 1) & 1) << b;
	}
	p0 = o0;
	p1 = o1;
}

inline uint8 rev8(uint8 b)
{
	b = (b & 0xF0) >> 4 | (b & 0x0F) << 4;
	b = (b & 0xCC) >> 2 | (b & 0x33) << 2;
	b = (b & 0xAA) >> 1 | (b & 0x55) << 1;
	return b;
}

inline const uint8 *tilePattern(bool extMode, uint8 ext, uint8 tile, uint32 ptBase)
{
	if(extMode && VROM)
		return VROM + (extBank4k(ext) % chr4Count) * 0x1000 + tile * 16;
	return VRAMADR(ptBase + (tile << 4));
}

} // namespace

void RC666_BgTile(uint32 ra, int col, int line, uint32 ptBase, uint8 *planes, uint8 &attr)
{
	int row, tileAttr = -1;
	uint8 tile, ext = 0, ctrl;
	bool extMode, split = splitOn && inSplit(col, line);
	if(split)
	{
		uint32 sb = (splitBank & 3) << 10;
		uint32 n = (col + splitScrollX) & 31;
		int ly = line + splitScrollY;
		uint32 c = (ly >> 3) % 30;
		uint32 l = c * 32 + n;
		tile = FPGA[sb + l];
		ctrl = splitCtrl;
		extMode = ctrl & 2;
		if(ctrl & 3)
		{
			ext = FPGA[(((ctrl >> 2) & 3) << 10) + l];
			if(ctrl & 1)
				tileAttr = ext >> 6;
		}
		if(tileAttr < 0)
			tileAttr = (FPGA[sb + 960 + ((c >> 2) * 8 + (n >> 2))] >> (((c & 2) << 1) | (n & 2))) & 3;
		row = ly & 7;
	}
	else
	{
		uint32 nt = (ra >> 10) & 3, ofs = ra & 0x3FF;
		uint32 tcol = ra & 0x1F, trow = (ra >> 5) & 0x1F;
		ctrl = ntCtrl[nt];
		uint8 *ntp = vnapage[nt];
		if((ctrl & 0xC0) == 0x80)
		{
			uint32 b = (ntBank[nt] & 3) << 10;
			tile = FPGA[b + ofs];
			tileAttr = (FPGA[b + 960 + ((trow >> 2) * 8 + (tcol >> 2))] >> (((trow & 2) << 1) | (tcol & 2))) & 3;
		}
		else
		{
			tile = ntp[ofs];
		}
		extMode = ctrl & 2;
		if(ctrl & 3)
		{
			ext = FPGA[(((ctrl >> 2) & 3) << 10) + ofs];
			if(ctrl & 1)
				tileAttr = ext >> 6;
		}
		if(tileAttr < 0)
			tileAttr = (ntp[0x3C0 + (tcol >> 2) + ((ra & 0x380) >> 4)] >> ((tcol & 2) + ((ra & 0x40) >> 4))) & 3;
		row = (ra >> 12) & 7;
	}
	if(PPU_hook)
		PPU_hook(ptBase + (tile << 4) + 8 + row);
	bool fv, fh;
	resolveFlips(extMode, ext, split, fv, fh);
	int px = chrPxMode(true, split, extMode, ((ptBase + (tile << 4)) >> 10) & 7);
	const uint8 *pat = tilePattern(extMode, ext, tile, ptBase);
	if(fv)
		row = 7 - row;
	uint8 p0 = pat[row], p1 = pat[row + 8];
	if(fh)
	{
		p0 = rev8(p0);
		p1 = rev8(p1);
	}
	if(px)
		remapPixels(p0, p1, px);
	planes[0] = p0;
	planes[1] = p1;
	attr = tileAttr;
}

void RC666_SpriteRemap(uint32 vadr, uint8 &p0, uint8 &p1)
{
	int px = chrPxMode(false, false, false, (vadr >> 10) & 7);
	if(px)
		remapPixels(p0, p1, px);
}

bool RC666_LineIgnoresFineX(int line)
{
	return splitOn && inSplitY(line) && splitX0 == 0 && splitX1 == 31;
}

namespace
{

// --- Expansion audio ---------------------------------------------------------------
// Each unit clocks in CPU cycles and gives its level averaged over them, scaled
// like the reference (where the 2A03's full scale is about +-1)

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
			double g = std::sin(r.carPhase * twoPi + yt * M_PI * 2);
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

Vrc6 vrc6;
Fds fds;
Vrc7 vrc7;
N163 n163;
S5b s5b;
V3 v3;

#ifdef RC666_TRACE
double traceSum[6]; long traceN;
#endif
double clockAudio(int cycles)
{
	if(cycles > 0)
	{
		vrc6.clock(cycles);
		fds.clock(cycles);
		vrc7.clock(cycles);
		n163.clock(cycles);
		s5b.clock(cycles);
		v3.clock(cycles);
	}
#ifdef RC666_TRACE
	double l[6] = {vrc6.level(), fds.level(), vrc7.level(), n163.level(), s5b.level(), v3.level()};
	for(int i = 0; i < 6; i++) traceSum[i] += std::fabs(l[i]);
	traceN++;
	return l[0] + l[1] + l[2] + l[3] + l[4] + l[5];
#else
	return vrc6.level() + fds.level() + vrc7.level() + n163.level() + s5b.level() + v3.level();
#endif
}

// the reference mixes these with the 2A03 at about 1.0 = 32768 of FCEUX's units
inline int32 toUnits(double v) { return (int32)std::lround(std::clamp(v, -3.0, 3.0) * 32768.0); }

int32 lastHQ;  // CPU cycle (SOUNDTS) rendered to
int32 lastLQ;  // 1/16 sample rendered to
uint64 lastSilent; // CPU cycle the units ran to with sound off

void renderHQ()
{
	int32 end = SOUNDTS;
	while(lastHQ < end)
	{
		int n = std::min<int32>(16, end - lastHQ);
		int32 L = toUnits(clockAudio(n));
		for(int i = 0; i < n; i++)
			WaveHi[lastHQ + i] += L;
		lastHQ += n;
	}
}

inline int32 tsOfSub(int32 v) { return (int32)(((uint64)(uint32)v * soundtsinc) >> 16); }

void renderLQ()
{
	int32 end = (SOUNDTS << 16) / soundtsinc;
	while(lastLQ < end)
	{
		int32 sampleEnd = (lastLQ | 15) + 1, vEnd = std::min(end, sampleEnd);
		int32 cycles = tsOfSub(vEnd) - tsOfSub(lastLQ);
		double lv = clockAudio(cycles);
		Wave[lastLQ >> 4] += toUnits(lv * (vEnd - lastLQ) / 16.0);
		lastLQ = vEnd;
	}
}

uint64 cpuCycleNow() { return timestampbase + (uint64)timestamp; }

void audioUpdate()
{
	if(!FSettings.SndRate)
	{
		// no output, but the game reads the units' status (speech playing, lengths):
		// they run all the same
		uint64 now = cpuCycleNow();
		if(now < lastSilent || now - lastSilent > 2000000)
			lastSilent = now;
		while(lastSilent < now)
		{
			int n = (int)std::min<uint64>(1024, now - lastSilent);
			clockAudio(n);
			lastSilent += n;
		}
		return;
	}
	lastSilent = cpuCycleNow();
	if(FSettings.soundq >= 1)
		renderHQ();
	else
		renderLQ();
}

void soundFill(int count)
{
	renderLQ();
	lastLQ = count;
}

void soundFillHQ() { renderHQ(); }
void soundSyncHQ(int32 ts) { lastHQ = ts; }

void soundESI();

void soundESI()
{
	GameExpSound.RChange = soundESI;
	GameExpSound.Fill = soundFill;
	GameExpSound.HiFill = soundFillHQ;
	GameExpSound.HiSync = soundSyncHQ;
	lastHQ = lastLQ = 0;
}

void resetAudio()
{
	vrc6.reset();
	fds.reset();
	vrc7.reset();
	n163.reset();
	s5b.reset();
	v3.reset();
}

// --- Hardware music sequencer (plays register writes stored in PRG-ROM) -------------

struct Sequencer
{
	struct Lane { uint32 pos, link; int left, delay; };
	uint16 events[3 * 1024];
	Lane lanes[3];
	int16 shadow[10];
	bool fresh, fault, dirty;
	uint32 duration, count, cursor;
	uint64 start;
	int32 t;
	uint32 pc;

	void reset()
	{
		memset(lanes, 0, sizeof(lanes));
		for(auto &s : shadow)
			s = -1;
		fresh = true;
		fault = dirty = false;
		duration = count = cursor = 0;
	}
	uint8 advance(uint64 now);
	uint8 byte(uint32 a)
	{
		uint32 bank = 256 + (a >> 14);
		if(bank * 0x4000 >= (uint32)iNESPrgRealSize)
		{
			fault = true;
			return 0;
		}
		return ROM[bank * 0x4000 + (a & 16383)];
	}
	uint8 get()
	{
		t += 21;
		uint8 v = byte(pc);
		pc = (pc & 0x3FC000) | ((pc + 1) & 16383);
		return v;
	}
	void emit(uint32 a, uint8 v)
	{
		if(count == 3 * 1024 || !((a >= 0x4040 && a <= 0x408A) || (a >= 0x41A0 && a <= 0x41EC)))
		{
			fault = true;
			return;
		}
		int32 i = (t + 2) / 28 + 1;
		t = i * 28 - 1;
		events[count++] = i;
		events[count++] = a;
		events[count++] = v;
		if(a >= 0x41A0 && a <= 0x41A8)
			shadow[a - 0x41A0] = v;
		if(a == 0x4080)
			shadow[9] = v;
	}
	uint32 target(uint32 a, uint32 e) { return byte(a) | ((byte(a + e) & 63) << 8) | (byte(a + 2 * e) << 14); }
	void tick(uint8 bankLo, uint64 now);
	void command(int t, int lane);
};

Sequencer seq;

void writeReg(uint32 A, uint8 V, bool fromSeq);

uint8 Sequencer::advance(uint64 now)
{
	if(fault)
		return 64;
	uint64 e = now - start;
	while(cursor < count && events[cursor] <= e)
	{
		uint32 a = events[cursor + 1];
		uint8 v = events[cursor + 2];
		cursor += 3;
		if(a < 0x4100)
		{
			audioUpdate();
			fds.write(a, v);
		}
		else
			writeReg(a, v, true);
	}
	if(e >= duration)
		duration = 0;
	return duration ? 128 : 0;
}

void Sequencer::tick(uint8 bankLo, uint64 now)
{
	if(advance(now))
		return;
	start = now;
	count = cursor = 0;
	t = -1;
	if(dirty)
	{
		for(int i = 0; i < 10; ++i)
		{
			if(shadow[i] >= 0)
				emit(i == 9 ? 0x4080 : 0x41A0 + i, shadow[i]);
			else
				++t;
		}
		dirty = false;
	}
	for(int i = 0; i < 3; ++i)
	{
		Lane &s = lanes[i];
		if(fresh)
		{
			pc = target((bankLo << 14) + 21 - i, 8);
			t += 63;
		}
		else if(s.delay)
		{
			--s.delay;
			t += 2;
			continue;
		}
		else
			pc = s.pos;
		for(;;)
		{
			if(fault || t >= 65535)
			{
				fault = true;
				return;
			}
			++t;
			int r = get();
			if(r >= 64 && r <= 122)
			{
				s.delay = r - 64;
				++t;
				break;
			}
			if(r >= 192 || r == 123 || r == 124 || r == 125 || r == 127)
			{
				uint32 h;
				int n;
				if(r == 123)
				{
					int c = get();
					uint32 l = (pc & 0x3FC000) + 1408 + c;
					h = target(l, 48);
					n = byte(l + 144);
					t += 85;
				}
				else
				{
					int c = get(), l = get();
					uint32 p = (r >= 224 || r == 125 || r == 127) ? get() : pc >> 14;
					h = c | ((l & 63) << 8) | (p << 14);
					if(r == 127)
					{
						pc = h;
						++t;
						continue;
					}
					n = r >= 192 ? r & 31 : get();
					t += 2;
				}
				s.link = pc;
				s.left = (n + 1) & 255;
				pc = h;
				continue;
			}
			command(r & 127, i);
			if(r & 128)
			{
				++t;
				break;
			}
		}
		s.pos = s.left == 1 ? s.link : pc;
		if(s.left)
			--s.left;
		t += 2;
	}
	if(fault || t >= 65535)
	{
		fault = true;
		return;
	}
	fresh = false;
	duration = (t + 2 + 27) / 28;
}

void Sequencer::command(int c, int lane)
{
	static const uint8 S0[16] = {120, 122, 124, 127, 112, 114, 116, 119, 104, 106, 108, 111, 96, 98, 100, 103};
	static const uint8 Vi[17] = {95, 87, 79, 71, 88, 0, 2, 4, 8, 9, 10, 0, 2, 3, 4, 6, 7};
	uint32 i;
	if(c < 8)
		i = 0x41A6 - 3 * lane + c;
	else if(c == 8 || c == 26 || (c >= 10 && c <= 25) || (c >= 47 && c <= 51))
	{
		int r = (c == 8 || c == 26) ? get() : c < 26 ? S0[c - 10] : Vi[c - 47];
		emit(0x41B0, c == 26 ? r | 128 : r);
		i = 0x41B1;
	}
	else if(c == 9 || c == 27 || (c >= 28 && c <= 37))
		i = 0x4040 + ((c == 9 || c == 27) ? get() : c == 28 ? 64 : c + 37);
	else if(c >= 38 && c <= 41)
	{
		++t;
		for(int r = 0; r < 3; ++r)
		{
			emit(0x41B0, 121 - (c - 38) * 8 + r * 2);
			emit(0x41B1, 0);
		}
		return;
	}
	else if(c == 42 || (c >= 52 && c <= 57))
	{
		emit(0x41B3, c == 42 ? get() : Vi[c - 47]);
		i = 0x41B4;
	}
	else if(c == 43 || (c >= 58 && c <= 63))
		i = 0x41B8 + (c == 43 ? get() : Vi[c - 47]);
	else
	{
		fault = true;
		return;
	}
	if(c == 27)
		++t;
	int s = (c == 26 || c == 27) ? get() : 1;
	do
	{
		emit(i, get());
		if(c == 27 && i != 0x4088)
			--i;
		++t;
	} while(--s > 0);
	--t;
}

// --- Metasprite-to-OAM coprocessor and RAM-snooping bank switcher -----------------------

uint8 sideFreeRead(uint32 a);

struct Sprites
{
	uint8 ring[16];
	bool enabled, armed;
	uint8 bankVar, mask, block, xHigh, anchor, frame, page, cursor, shadow, sp;
	uint16 flip;
	uint64 busyUntil;

	void reset()
	{
		enabled = armed = false;
		bankVar = mask = block = xHigh = anchor = frame = page = cursor = shadow = sp = 0;
		flip = 0;
		busyUntil = 0;
		memset(ring, 0, sizeof(ring));
	}
	void snoop(uint32 t, uint8 e)
	{
		if(enabled)
		{
			if(armed)
				sp = (sp - 1) & 15;
			if((t & 0x1800) == 0x0800)
			{
				ring[sp] = shadow;
				sp = (sp + 1) & 15;
			}
			armed = false;
			setPrg16((e | mask) & 255);
		}
		shadow = e;
	}
	void write(uint32 t, uint8 e)
	{
		switch(t)
		{
			case 0x4190: enabled = e & 1; armed = false; break;
			case 0x4191: bankVar = e; break;
			case 0x4192: mask = e; break;
			case 0x4193: block = e; break;
			case 0x4194: xHigh = e; break;
			case 0x4195: anchor = e; break;
			case 0x4196: flip = (flip & 0xFF00) | e; break;
			case 0x4197: flip = (flip & 255) | (e << 8); break;
			case 0x4198: frame = e; break;
			case 0x4199: page = e & 31; break;
			case 0x419A: run(e, false); break;
			case 0x419B: run(e, true); break;
		}
	}
	uint8 readReg(uint32 t)
	{
		switch(t)
		{
			case 0x4190: return 0x53;
			case 0x4191: return shadow;
			case 0x4192: armed = true; return ring[(sp - 1) & 15];
			case 0x419A: return cpuCycle() < busyUntil ? 0x80 : 0;
			case 0x419B: return cursor;
		}
		return 0xFF;
	}
	void run(uint8 t, bool anchored)
	{
		int i = anchored ? drawAnchored(t) : drawBox(t);
		busyUntil = cpuCycle() + 2 + 2 * i;
	}
	static uint8 zp(uint32 a) { return RAM[a & 0xFF]; }
	static void put(uint32 a, uint8 v) { putFpga(a, v); }
	int drawBox(uint8 t)
	{
		auto h = [&](int c){ return zp(block + c); };
		uint32 n = h(0) | (zp(xHigh) << 8);
		int c = h(1), l = h(2), p = (h(3) - 8) & 255, o = h(4), x = h(5), f = h(6), u = h(7);
		uint32 m = h(8) | (h(9) << 8);
		uint32 b = page << 8;
		int R = sideFreeRead(m++ & 0xFFFF);
		cursor = t;
		for(int C = 0; C < R; C++, m += 4)
		{
			int y = (l & 1) ? p - sideFreeRead((m + 3) & 0xFFFF) : sideFreeRead((m + 3) & 0xFFFF);
			uint32 X = (n + y) & 65535;
			int E = ((sideFreeRead(m & 0xFFFF) ^ ((l & 64) ? 16 : 0)) + c - 1) & 255;
			if(X > 255 || E < 31)
				continue;
			int k = sideFreeRead((m + 2) & 0xFFFF) ^ ((l & 1) ? 64 : 0) ^ (l & 128);
			if(u)
				k = (k & 252) | u;
			put(b | t, E);
			put(b | ((t + 1) & 255), ((sideFreeRead((m + 1) & 0xFFFF) + x) & 254) | o);
			put(b | ((t + 2) & 255), k | f);
			put(b | ((t + 3) & 255), X);
			cursor = t = (t + 4) & 255;
			if(t == 0)
				return C + 1;
		}
		return R;
	}
	int drawAnchored(uint8 t)
	{
		auto n = [&](int c){ return zp(block + c); };
		auto c = [&](int k){ return zp(anchor + k); };
		auto l = [](int v){ return (int)(int8)v; };
		uint32 p = c(0) | (c(1) << 8), o = c(2) | (c(3) << 8);
		int x = c(7) & 128, f = n(4), u = n(5), m = n(6);
		int b = sideFreeRead(flip), R = sideFreeRead((flip + 1) & 65535);
		uint32 C = n(8) | (n(9) << 8);
		int y = sideFreeRead(C), cnt = y & 127;
		bool E = !(y & 128) && (zp(frame) & 1);
		uint32 k = page << 8;
		cursor = t;
		for(int T = 0; T < cnt; T++)
		{
			uint32 v = (C + 1 + 4 * (E ? cnt - 1 - T : T)) & 0xFFFF;
			uint32 U = (o + l(sideFreeRead(v))) & 65535;
			int W = sideFreeRead((v + 3) & 0xFFFF);
			uint32 q = (p + l((b & 64) ? 248 - W : W)) & 65535;
			if(U < 31 || U > 231 || q > 255)
				continue;
			int D = sideFreeRead((v + 2) & 0xFFFF) ^ b;
			if(x && (D & 2))
				D |= 1;
			if(R)
				D = (D & 252) | 2;
			put(k | t, U - 1);
			put(k | ((t + 1) & 255), ((sideFreeRead((v + 1) & 0xFFFF) + u) & 254) | f);
			put(k | ((t + 2) & 255), D | m);
			put(k | ((t + 3) & 255), q);
			t = (t + 4) & 255;
			if(t == 0)
			{
				cursor = 252;
				return T + 1;
			}
			cursor = t;
		}
		return cnt;
	}
};

Sprites sprites;
writefunc ramWriteLow, ramWriteHigh;
bool snooping;

DECLFW(snoopRamWrite)
{
	if(A < 0x800)
		ramWriteLow(A, V);
	else
		ramWriteHigh(A, V);
	if((A & 0x7FF) == sprites.bankVar)
		sprites.snoop(A, V);
}

void watchRam()
{
	if(snooping)
		return;
	snooping = true;
	if(GetWriteHandler(0) == snoopRamWrite)
		return; // a reset: still in place
	ramWriteLow = GetWriteHandler(0);
	ramWriteHigh = GetWriteHandler(0x800);
	SetWriteHandler(0, 0x1FFF, snoopRamWrite);
}

// --- The shield button ----------------------------------------------------------------
// Port 1, like the reference: once the shield has been pressed, reads 9-16 after the
// strobe go like a SNES pad's extra bits (0, except the 12th: the shield)

bool shieldPressed, shieldSeen;
uint8 joyCount, joyStrobe;
readfunc joyReadOrig;
writefunc joyWriteOrig;

DECLFR(joyRead)
{
	uint8 v = joyReadOrig(A);
	if(joyStrobe)
		return v;
	uint8 s = joyCount;
	joyCount = joyCount + 1 >= 24 ? 0 : joyCount + 1;
	if(shieldSeen && s >= 8 && s < 16)
		v = (v & ~1) | ((s == 11 && shieldPressed) ? 1 : 0);
	return v;
}

DECLFW(joyWrite)
{
	joyWriteOrig(A, V);
	uint8 bit = V & 1;
	if(joyStrobe && !bit)
		joyCount = 0;
	joyStrobe = bit;
}

void hookJoypad()
{
	if(GetReadHandler(0x4016) != joyRead)
	{
		joyReadOrig = GetReadHandler(0x4016);
		SetReadHandler(0x4016, 0x4016, joyRead);
	}
	if(GetWriteHandler(0x4016) != joyWrite)
	{
		joyWriteOrig = GetWriteHandler(0x4016);
		SetWriteHandler(0x4016, 0x4016, joyWrite);
	}
}

// --- CPU side registers ----------------------------------------------------------------

uint8 room(uint32 A)
{
	if((roomCs & 0xC0) == 0xC0)
		return FPGA[A & 0x1FFF];
	int s = (A >> 12) & 1;
	if(slotRam[s] >= 0)
		return ramRead(slotRam[s] + (A & 0xFFF));
	if(slotRom[s] >= 0)
		return ROM[(slotRom[s] + (A & 0xFFF)) % iNESPrgRealSize];
	return X.DB;
}

uint8 sideFreeRead(uint32 a)
{
	if(a < 0x2000)
		return RAM[a & 0x7FF];
	if(a < 0x4800)
		return 0xFF;
	if(a < 0x5000)
		return FPGA[0x1800 + (a & 0x7FF)];
	if(a < 0x6000)
		return FPGA[fpgaBank * 0x1000 + (a & 0xFFF)];
	if(a < 0x8000)
		return room(a);
	return CartBR(a);
}

inline int visibleLine() { return (scanline >= 0 && scanline <= 240) ? scanline : 0; }

uint16 mulProd()
{
	int i = mulSigned ? (int8)mulA : mulA, s = mulSigned ? (int8)mulB : mulB;
	return (uint16)(i * s);
}

uint8 bitRev8(uint8 i)
{
	uint8 s = 0;
	for(int r = 0; r < 8; r++)
		if(i & (1 << r))
			s |= 1 << (7 - r);
	return s;
}

void updateIrq()
{
	if(slIrqPending)
		X6502_IRQBegin(FCEU_IQEXT);
	else
		X6502_IRQEnd(FCEU_IQEXT);
}

void ackScanline()
{
	slIrqPending = 0;
	updateIrq();
}

uint8 readReg(uint32 i)
{
	if(i >= 0x4190 && i <= 0x419B)
		return sprites.readReg(i);
	switch(i)
	{
		case 0x4100: return prgMode;
		case 0x4110: return fpgaAiAddr & 255;
		case 0x4111: return (fpgaAiEn ? 0x80 : 0) | (fpgaAiStride == 32 ? 0x40 : 0) | ((fpgaAiAddr >> 8) & 31);
		case 0x4112:
		{
			uint8 s = FPGA[fpgaAiAddr & 0x1FFF];
			if(fpgaAiEn)
				fpgaAiAddr = (fpgaAiAddr + fpgaAiStride) & 0x1FFF;
			return s;
		}
		case 0x4113: return fpgaFillVal;
		case 0x4114: return 0;
		case 0x4120: return chrMode;
		case 0x4121: return bgExtReg;
		case 0x4122: return bgFlipCtrl;
		case 0x4123: return (mmc2Ctrl & 0xF0) | ((mmc2Lat1 & 1) << 1) | (mmc2Lat0 & 1);
		case 0x412A: case 0x412B: case 0x412C: case 0x412D: return ntCtrl[i - 0x412A];
		case 0x412F: return splitCtrl;
		case 0x4150: return visibleLine() & 255;
		case 0x4151:
		{
			uint8 h = (scanline >= 0 && scanline < 240 && renderingOn()) ? 0x40 : 0;
			ackScanline();
			return h;
		}
		case 0x4154: return (cpuCycle() - slIrqCycle) & 255;
		case 0x4157: return ((cpuCycle() - parityOrigin) & 1) << 7;
		case 0x4160: return 0x66;
		case 0x4161: return slIrqPending ? 0x80 : 0;
		case 0x4162: return 1 | 2 | 4 | 24 | 32 | 64 | 128;
		case 0x4164: return macAcc & 255;
		case 0x4165: return macAcc >> 8;
		case 0x4166: return mulProd() & 255;
		case 0x4167: return mulProd() >> 8;
		case 0x4168: return divQ & 255;
		case 0x4169: return divQ >> 8;
		case 0x416A: return divRem;
		case 0x416B: return bitRev8(bitRevIn);
		case 0x416C:
		{
			uint8 s = lfsr & 255;
			uint16 r = lfsr;
			uint8 h = ((r >> 8) ^ (r >> 6) ^ (r >> 5) ^ (r >> 3)) & 255;
			lfsr = ((r & 255) << 8) | h;
			return s;
		}
		case 0x416D: return ((uint16)(objPos - camPos) >> 8) & 255;
		case 0x416E: return (objPos - camPos) & 255;
		case 0x416F:
		{
			uint16 s = objPos - camPos;
			int r = s >> 8, h = s & 255;
			bool n = r != 0, c = s & 0x8000, l = n || h >= 240;
			return (n ? 0x80 : 0) | (c ? 0x40 : 0) | (l ? 0x20 : 0) | (n ? 0 : 0x10) | ((s >> 8) & 15);
		}
		case 0x4176: return chrPxCtrl;
		case 0x4177: return chrPxLo;
		case 0x4178: return chrPxHi;
		case 0x4180: return iNESPrgRealSize >= 496 * 0x4000 ? 0x5E : 0;
		case 0x4181: return seq.advance(cpuCycle());
		case 0x41A9: return vrc6.outEnable & 7;
		case 0x41AA: return vrc6.vol;
		case 0x41AB: return fds.read(0x41AB);
		case 0x41AE: return vrc7.read(0x41AE);
		case 0x41B0: case 0x41B1: case 0x41B2: case 0x41B6: return n163.read(i);
		case 0x41B3: case 0x41B5: return s5b.read(i);
		case 0x41C0: case 0x41C1: case 0x41C2: case 0x41C3: case 0x41C8: case 0x41FE: case 0x41CE: return v3.read(i);
	}
	return X.DB;
}

void writeReg(uint32 i, uint8 s, bool fromSeq)
{
	if(i == 0x4181)
	{
		seq.reset();
		return;
	}
	if(i == 0x4180)
	{
		if(s == 0x5E && iNESPrgRealSize >= 496 * 0x4000)
			seq.tick(prgLo[0], cpuCycle());
		return;
	}
	if(i >= 0x4190 && i <= 0x419B)
	{
		if(i <= 0x4191)
			watchRam();
		sprites.write(i, s);
		return;
	}
	if(!fromSeq && i >= 0x41A0 && i <= 0x41A8 && !seq.fresh)
		seq.dirty = true;
	if(i == 0x41FE || (i >= 0x41CD && i <= 0x41EC))
	{
		audioUpdate();
		v3.write(i, s);
		return;
	}
	switch(i)
	{
		case 0x4100:
			prgMode = s;
			ram4k = (s & 0x80) != 0;
			applyPrg();
			break;
		case 0x4107: roomCs1 = s; if(ram4k) applyRoomWindow(); break;
		case 0x4117: roomBank1 = s; if(ram4k) applyRoomWindow(); break;
		case 0x4106: if(roomCs != s) { roomCs = s; applyRoomWindow(); } break;
		case 0x4116: if(roomBank != s) { roomBank = s; applyRoomWindow(); } break;
		case 0x4110: fpgaAiAddr = (fpgaAiAddr & 0x1F00) | s; break;
		case 0x4111:
			fpgaAiEn = (s & 0x80) != 0;
			fpgaAiStride = (s & 0x40) ? 32 : 1;
			fpgaAiAddr = (fpgaAiAddr & 255) | ((s & 31) << 8);
			break;
		case 0x4112:
			putFpga(fpgaAiAddr & 0x1FFF, s);
			if(fpgaAiEn)
				fpgaAiAddr = (fpgaAiAddr + fpgaAiStride) & 0x1FFF;
			break;
		case 0x4113: fpgaFillVal = s; break;
		case 0x4114:
		{
			int h = s == 0 ? 1024 : s * 4;
			for(int n = 0; n < h; n++)
			{
				putFpga(fpgaAiAddr & 0x1FFF, fpgaFillVal);
				fpgaAiAddr = (fpgaAiAddr + fpgaAiStride) & 0x1FFF;
			}
			break;
		}
		case 0x4115: fpgaBank = s & 1; break;
		case 0x4108: case 0x4109: case 0x410A: case 0x410B: case 0x410C: case 0x410D: case 0x410E: case 0x410F:
			prgHi[i - 0x4108] = s;
			applyPrg();
			break;
		case 0x4118: case 0x4119: case 0x411A: case 0x411B: case 0x411C: case 0x411D: case 0x411E: case 0x411F:
			prgLo[i - 0x4118] = s;
			applyPrg();
			break;
		case 0x4120:
			ppuSync();
			chrMode = s;
			splitOn = (s & 0x10) != 0;
			syncPpuState();
			applyChr();
			break;
		case 0x4121: ppuSync(); bgExtReg = s; syncPpuState(); break;
		case 0x4122: ppuSync(); bgFlipCtrl = s; syncPpuState(); break;
		case 0x4123:
			ppuSync();
			mmc2Ctrl = s;
			if(!(s & 0x80)) mmc2Lat0 = 0;
			if(!(s & 0x40)) mmc2Lat1 = 0;
			syncPpuState();
			applyChr();
			break;
		case 0x4126: case 0x4127: case 0x4128: case 0x4129: ppuSync(); ntBank[i - 0x4126] = s; break;
		case 0x412A: case 0x412B: case 0x412C: case 0x412D: ppuSync(); ntCtrl[i - 0x412A] = s; syncPpuState(); break;
		case 0x412E: ppuSync(); splitBank = s; break;
		case 0x412F: ppuSync(); splitCtrl = s; break;
		case 0x4130: case 0x4131: case 0x4132: case 0x4133: case 0x4134: case 0x4135: case 0x4136: case 0x4137:
		{
			int h = i - 0x4130;
			if(chrHi[h] != s)
			{
				ppuSync();
				chrHi[h] = s;
				applyChr();
			}
			break;
		}
		case 0x4138: case 0x4139: case 0x413A: case 0x413B: ppuSync(); mmc2Hi[i - 0x4138] = s; applyMmc2Chr(); break;
		case 0x4140: case 0x4141: case 0x4142: case 0x4143: case 0x4144: case 0x4145: case 0x4146: case 0x4147:
			if(chrLo[i - 0x4140] != s)
			{
				ppuSync();
				chrLo[i - 0x4140] = s;
				applyChr();
			}
			break;
		case 0x4148: case 0x4149: case 0x414A: case 0x414B: ppuSync(); mmc2Lo[i - 0x4148] = s; applyMmc2Chr(); break;
		case 0x4150: slLatch = s; break;
		case 0x4151: slIrqEnabled = 1; break;
		case 0x4152: slIrqEnabled = 0; slCountdown = 0; ackScanline(); break;
		case 0x4153: slOffset = std::clamp<int>(s, 1, 170); break;
		case 0x4157: parityOrigin = cpuCycle(); break;
		case 0x4158: prg8eHiStage = s; break;
		case 0x4159: prgHi[6] = prg8eHiStage; prgLo[6] = s; applyPrg(); break;
		case 0x4164: mulA = s; break;
		case 0x4165: mulB = s; break;
		case 0x4166:
			mulSigned = s & 1;
			if(s & 4)
				macAcc = 0;
			else if(s & 2)
				macAcc = macAcc + mulProd();
			break;
		case 0x4168: divNum = (divNum & 0xFF00) | s; break;
		case 0x4169: divNum = (divNum & 255) | (s << 8); break;
		case 0x416A:
			divDen = s;
			if(s == 0)
			{
				divQ = 0xFFFF;
				divRem = 0;
			}
			else
			{
				divQ = divNum / s;
				divRem = divNum % s;
			}
			break;
		case 0x416B: bitRevIn = s; break;
		case 0x416C: camPos = (camPos & 0xFF00) | s; break;
		case 0x416D: camPos = (camPos & 255) | (s << 8); break;
		case 0x416E: objPos = (objPos & 0xFF00) | s; break;
		case 0x416F: objPos = (objPos & 255) | (s << 8); break;
		case 0x4170: ppuSync(); splitX0 = s & 31; break;
		case 0x4171: ppuSync(); splitX1 = s & 31; break;
		case 0x4172: ppuSync(); splitY0 = s; break;
		case 0x4173: ppuSync(); splitY1 = s; break;
		case 0x4174: ppuSync(); splitScrollX = s & 31; break;
		case 0x4175: ppuSync(); splitScrollY = s; break;
		case 0x4176: ppuSync(); chrPxCtrl = s; syncPpuState(); break;
		case 0x4177: ppuSync(); chrPxLo = s; break;
		case 0x4178: ppuSync(); chrPxHi = s; break;
		case 0x41A0: case 0x41A1: case 0x41A2: case 0x41A3: case 0x41A4: case 0x41A5: case 0x41A6:
		case 0x41A7: case 0x41A8: case 0x41A9: case 0x41AA:
			audioUpdate();
			vrc6.write(i, s);
			break;
		case 0x41AB: audioUpdate(); fds.write(i, s); break;
		case 0x41AC: case 0x41AD: case 0x41AE: audioUpdate(); vrc7.write(i, s); break;
		case 0x41B0: case 0x41B1: case 0x41B2: case 0x41B6: audioUpdate(); n163.write(i, s); break;
		case 0x41B3: case 0x41B4: case 0x41B5: audioUpdate(); s5b.write(i, s); break;
		default:
			if(i >= 0x41B8 && i <= 0x41CC)
			{
				audioUpdate();
				v3.write(i, s);
			}
			break;
	}
}

DECLFR(readLow)
{
	if((A >= 0x4040 && A <= 0x407F) || (A >= 0x4090 && A <= 0x4097))
	{
		audioUpdate();
		return fds.read(A);
	}
	if(A == 0x41B1 || A == 0x41C1 || A == 0x41FE)
		audioUpdate();
	if(A >= 0x4100 && (A <= 0x41EC || A == 0x41FE))
		return readReg(A);
	if(A >= 0x4800 && A < 0x5000)
		return FPGA[0x1800 + (A & 0x7FF)];
	if(A >= 0x5000 && A < 0x6000)
		return FPGA[fpgaBank * 0x1000 + (A & 0xFFF)];
	if(A >= 0x6000 && A < 0x8000)
		return room(A);
	return X.DB;
}

DECLFW(writeLow)
{
	if(A >= 0x4040 && A <= 0x408A)
	{
		if(A == 0x4080 && !seq.fresh)
			seq.dirty = true;
		audioUpdate();
		fds.write(A, V);
		return;
	}
	if(A >= 0x4800 && A < 0x5000)
	{
		putFpga(0x1800 + (A & 0x7FF), V);
		return;
	}
	if(A >= 0x5000 && A < 0x6000)
	{
		putFpga(fpgaBank * 0x1000 + (A & 0xFFF), V);
		return;
	}
	if(A >= 0x6000 && A < 0x8000)
	{
		if((roomCs & 0xC0) == 0xC0)
			putFpga(A & 0x1FFF, V);
		else
		{
			int s = (A >> 12) & 1;
			if(slotRam[s] >= 0)
				ramWrite(slotRam[s] + (A & 0xFFF), V);
		}
		return;
	}
	if(A >= 0x4100 && (A <= 0x41EC || A == 0x41FE))
		writeReg(A, V, false);
}

DECLFW(writeHigh)
{
	if(A == 0xF800)
	{
		audioUpdate();
		n163.write(A, V);
	}
	else if(A == 0xC000 || A == 0xE000)
	{
		audioUpdate();
		s5b.write(A, V);
	}
	else if(A == 0x9010 || A == 0x9030)
	{
		audioUpdate();
		vrc7.write(A, V);
	}
	else if(A >= 0x9000 && A <= 0xB002 && !(A & 0x0FFC) && (A & 3) <= 2)
	{
		audioUpdate();
		vrc6.write(A, V);
	}
}

// --- Timing -------------------------------------------------------------------------------

void cpuHook(int a)
{
	if(slCountdown > 0)
	{
		slCountdown -= a;
		if(slCountdown <= 0)
		{
			slCountdown = 0;
			slIrqPending = 1;
			slIrqCycle = cpuCycle();
			updateIrq();
		}
	}
	if(seq.duration)
		seq.advance(cpuCycle());
}

// once per rendered line, around dot 260: the IRQ for this line or the next one, at
// dot slOffset * 2 - 1 of the line slLatch
void hblankHook()
{
#ifdef RC666_TRACE
	static int frames;
	if(scanline == 0 && ++frames % 60 == 0 && traceN)
	{
		fprintf(stderr, "RC666 audio snd:%d q:%d vrc6 %.4f fds %.4f vrc7 %.4f n163 %.4f 5b %.4f v3 %.4f seq dur:%u fault:%d\n", FSettings.SndRate, FSettings.soundq,
			traceSum[0] / traceN, traceSum[1] / traceN, traceSum[2] / traceN, traceSum[3] / traceN, traceSum[4] / traceN, traceSum[5] / traceN, seq.duration, seq.fault);
		memset(traceSum, 0, sizeof(traceSum));
		traceN = 0;
	}
#endif
	if(!FSettings.SndRate && scanline == 0)
		audioUpdate();
	if(mmc2Ctrl & 0x10)
	{
		if(mmc2Lat0 || mmc2Lat1)
		{
			mmc2Lat0 = mmc2Lat1 = 0;
			applyMmc2Chr();
		}
	}
	if(!slIrqEnabled || !slLatch || slCountdown || !renderingOn())
		return;
	int line = (scanline >= 0 && scanline < 240) ? scanline : -1;
	int dot = slOffset * 2 - 1;
	if(slLatch == line + 1 && dot < 266 && line + 1 < 240)
		slCountdown = (75 + dot) / 3 + 1;
	else if(slLatch == line && line >= 0 && dot >= 266)
		slCountdown = (dot - 266) / 3 + 1;
}

// --- State ----------------------------------------------------------------------------------

SFORMAT StateRegs[] = {
	{&prgMode, 1, "PMOD"}, {prgHi, 8, "PRGH"}, {prgLo, 8, "PRGL"}, {&prg8eHiStage, 1, "P8ES"},
	{&roomCs, 1, "RMCS"}, {&roomBank, 1, "RMBK"}, {&roomCs1, 1, "RMC1"}, {&roomBank1, 1, "RMB1"}, {&ram4k, 1, "RM4K"},
	{slotRam, 8 | FCEUSTATE_RLSB, "SLRA"}, {slotRom, 8 | FCEUSTATE_RLSB, "SLRO"},
	{&fpgaBank, 1, "FPBK"}, {&fpgaAiAddr, 2 | FCEUSTATE_RLSB, "FPAI"}, {&fpgaAiEn, 1, "FPAE"}, {&fpgaAiStride, 1, "FPAS"},
	{&fpgaFillVal, 1, "FPFV"}, {&chrMode, 1, "CMOD"}, {chrLo, 8, "CHRL"}, {chrHi, 8, "CHRH"},
	{&mmc2Ctrl, 1, "M2CT"}, {&mmc2Lat0, 1, "M2L0"}, {&mmc2Lat1, 1, "M2L1"}, {mmc2Hi, 4, "M2HI"}, {mmc2Lo, 4, "M2LO"},
	{ntCtrl, 4, "NTCT"}, {ntBank, 4, "NTBK"}, {&splitOn, 1, "SPON"}, {&splitBank, 1, "SPBK"}, {&splitCtrl, 1, "SPCT"},
	{&splitX0, 1, "SPX0"}, {&splitX1, 1, "SPX1"}, {&splitY0, 1, "SPY0"}, {&splitY1, 1, "SPY1"},
	{&splitScrollX, 1, "SPSX"}, {&splitScrollY, 1, "SPSY"}, {&bgExtReg, 1, "BGEX"}, {&bgFlipCtrl, 1, "BGFL"},
	{&chrPxCtrl, 1, "CPXC"}, {&chrPxLo, 1, "CPXL"}, {&chrPxHi, 1, "CPXH"},
	{&slLatch, 1, "SLLA"}, {&slOffset, 1, "SLOF"}, {&slIrqEnabled, 1, "SLEN"}, {&slIrqPending, 1, "SLPN"},
	{&slCountdown, 4 | FCEUSTATE_RLSB, "SLCD"}, {&slIrqCycle, 8 | FCEUSTATE_RLSB, "SLIC"}, {&parityOrigin, 8 | FCEUSTATE_RLSB, "PARO"},
	{&mulA, 1, "MULA"}, {&mulB, 1, "MULB"}, {&mulSigned, 1, "MULS"}, {&macAcc, 2 | FCEUSTATE_RLSB, "MACA"},
	{&divNum, 2 | FCEUSTATE_RLSB, "DIVN"}, {&divQ, 2 | FCEUSTATE_RLSB, "DIVQ"}, {&divDen, 1, "DIVD"}, {&divRem, 1, "DIVR"},
	{&bitRevIn, 1, "BREV"}, {&lfsr, 2 | FCEUSTATE_RLSB, "LFSR"}, {&camPos, 2 | FCEUSTATE_RLSB, "CAMP"}, {&objPos, 2 | FCEUSTATE_RLSB, "OBJP"},
	{&shieldSeen, 1, "SHSN"}, {&joyCount, 1, "JOYC"}, {&joyStrobe, 1, "JOYS"},
	{0}};

// The sound units, sequencer and coprocessor are plain structs: saved whole
SFORMAT StateUnits[] = {
	{&vrc6, sizeof(vrc6), "AVR6"}, {&fds, sizeof(fds), "AFDS"}, {&vrc7, sizeof(vrc7), "AVR7"}, {&n163, sizeof(n163), "AN16"},
	{&s5b, sizeof(s5b), "AS5B"}, {&seq, sizeof(seq), "SEQU"}, {&sprites, sizeof(sprites), "SPRC"},
	{0}};

SFORMAT StateV3[] = {{&v3, sizeof(v3), "AV3U"}, {0}};

void stateRestore(int)
{
	// pointers aren't state: the speech pack stays where it is
	v3.pack = rc666Pack;
	v3.packLen = rc666PackLen;
	applyPrg();
	applyChr();
	syncPpuState();
	updateIrq();
}

void power()
{
	prgMode = 0;
	memset(prgHi, 0, sizeof(prgHi));
	memset(prgLo, 0, sizeof(prgLo));
	prgLo[4] = 2;
	prgLo[6] = 3;
	prg8eHiStage = 0;
	roomCs = roomBank = roomCs1 = roomBank1 = ram4k = 0;
	slotRam[0] = slotRam[1] = slotRom[0] = slotRom[1] = -1;
	fpgaBank = 0;
	fpgaAiAddr = 0;
	fpgaAiEn = 0;
	fpgaAiStride = 1;
	fpgaFillVal = 0;
	chrMode = 0;
	for(int i = 0; i < 8; i++)
	{
		chrLo[i] = i;
		chrHi[i] = 0;
	}
	mmc2Ctrl = mmc2Lat0 = mmc2Lat1 = 0;
	memset(mmc2Hi, 0, sizeof(mmc2Hi));
	memset(mmc2Lo, 0, sizeof(mmc2Lo));
	memset(ntCtrl, 0, sizeof(ntCtrl));
	ntBank[0] = 0; ntBank[1] = 1; ntBank[2] = 0; ntBank[3] = 1;
	splitOn = splitBank = 0;
	splitCtrl = 0x80;
	splitX0 = 0;
	splitX1 = 31;
	splitY0 = splitY1 = splitScrollX = splitScrollY = 0;
	bgExtReg = bgFlipCtrl = chrPxCtrl = chrPxLo = chrPxHi = 0;
	slLatch = 0;
	slOffset = 135;
	slIrqEnabled = slIrqPending = 0;
	slCountdown = 0;
	slIrqCycle = parityOrigin = 0;
	mulA = mulB = mulSigned = 0;
	macAcc = divNum = divQ = 0;
	divDen = 1;
	divRem = bitRevIn = 0;
	lfsr = 44257;
	camPos = objPos = 0;
	memset(FPGA, 0, sizeof(FPGA));
	if(!battery)
		memset(WRAM, 0, WRAMSIZE);
	seq.reset();
	sprites.reset();
	resetAudio();
	v3.pack = rc666Pack;
	v3.packLen = rc666PackLen;
	snooping = false;
	SetReadHandler(0x4020, 0x7FFF, readLow);
	SetWriteHandler(0x4020, 0x7FFF, writeLow);
	SetReadHandler(0x8000, 0xFFFF, CartBR);
	SetWriteHandler(0x8000, 0xFFFF, writeHigh);
	shieldSeen = false;
	joyCount = joyStrobe = 0;
	hookJoypad();
	FCEU_CheatAddRAM(WRAMSIZE >> 10, 0x6000, WRAM);
	applyPrg();
	applyChr();
	syncPpuState();
	updateIrq();
}

void close()
{
	RC666PPU = {};
	PPU_hook = nullptr;
	if(WRAM)
		FCEU_gfree(WRAM);
	WRAM = nullptr;
	WRAMSIZE = 0;
}

} // namespace

void RC666_SetShield(bool pressed)
{
	shieldPressed = pressed;
	if(pressed)
		shieldSeen = true;
}

void RC666_Init(CartInfo *info)
{
	info->Power = power;
	info->Reset = power;
	info->Close = close;
	MapIRQHook = cpuHook;
	GameHBIRQHook = hblankHook;
	GameStateRestore = stateRestore;
	battery = info->battery;
	prg8Count = std::max(1, iNESPrgRealSize / 0x2000);
	chr1Count = std::max(1, iNESChrRealSize / 0x400);
	chr4Count = std::max(1, iNESChrRealSize / 0x1000);
	// save RAM: what the header asks for, at least 8 KiB, a power of two
	uint32 want = info->ines2 ? info->wram_size + info->battery_wram_size : 0x2000;
	WRAMSIZE = 0x2000;
	while(WRAMSIZE < want)
		WRAMSIZE <<= 1;
	WRAM = (uint8 *)FCEU_gmalloc(WRAMSIZE);
	memset(WRAM, 0, WRAMSIZE);
	AddExState(WRAM, WRAMSIZE, 0, "WRAM");
	if(info->battery)
		info->addSaveGameBuf(WRAM, WRAMSIZE);
	AddExState(FPGA, sizeof(FPGA), 0, "FPGA");
	// the speech pack: the file from 16 MiB on, when the header has a misc ROM
	rc666Pack = nullptr;
	rc666PackLen = 0;
	int64 packOfs = 16777216 - (16 + (int64)iNESPrgRealSize + iNESChrRealSize);
	if(MiscROM && packOfs >= 0 && packOfs + 8 <= (int64)MiscROM_size && !memcmp(MiscROM + packOfs, "RC12IMA1", 8))
	{
		rc666Pack = MiscROM + packOfs;
		rc666PackLen = MiscROM_size - packOfs;
	}
	RC666PPU = {};
	soundESI();
	AddExState(StateRegs, ~0, 0, 0);
	AddExState(StateUnits, ~0, 0, 0);
	AddExState(StateV3, ~0, 0, 0);
}
