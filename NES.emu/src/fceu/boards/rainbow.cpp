/* FCE Ultra - NES/Famicom Emulator
 *
 * Broke Studio "Rainbow" mapper (NES 2.0 mapper 682)
 * Based on the register description and Mesen2's implementation.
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
 *
 * Implemented: PRG/CHR/nametable banking (all sources), PRG-RAM and FPGA-RAM,
 * CPU-cycle and scanline IRQs, VRC6-style expansion audio, NMI/IRQ vector
 * overrides, FPGA-RAM auto-increment port, generated OAM helper routines,
 * extended attribute / background modes, fill mode and the split window.
 * The ESP32 Wi-Fi chip is reported as absent and self-flashing is ignored.
 */

#include "mapinc.h"
#include "rainbow.h"
#include "../ines.h"

#ifdef RAINBOW_TRACE
#include <stdio.h>
#endif

static uint8 *WRAM = NULL;
static uint32 WRAMSIZE = 0;
static uint8 *CHRRAM = NULL;
static uint32 CHRRAMSIZE = 0;
static uint8 *FPGARAM = NULL;
static const uint32 FPGARAMSIZE = 0x2000;
static uint32 chip0RamSize = 0;
static bool hasBattery = false; // CHR-RAM set up by the loader when there's no CHR-ROM

static uint16 highBanks[8], lowBanks[2], chrBanks[16];
static uint8 fpgaRamBank, highMode, lowMode, chrMode, chrSource;
static uint8 windowEnabled, spriteExtMode, bgExtModeOffset;
static uint8 ntBanks[4], ntCtrl[4];
static uint8 fillTile, fillAttr;
static uint8 windowCtrl, windowBank, windowX1, windowX2, windowY1, windowY2, windowScrollX, windowScrollY;
static uint8 slIrqEnabled, slIrqPending, slIrqScanline, slIrqOffset;
static int32 slIrqCountdown;
static uint16 cpuIrqCounter, cpuIrqReload;
static uint8 cpuIrqEnabled, cpuIrqPending, cpuIrqEnableAfterAck, cpuIrqAckOn4011;
static uint16 fpgaRamAddr;
static uint8 fpgaRamInc;
static uint8 nmiVecEnabled, irqVecEnabled;
static uint16 nmiVec, irqVec;
static uint8 spriteExtData[64], spriteExtBank;
static uint8 oamSlowPage, oamExtPage;
static uint8 oamCode[0x506];
static uint8 oamCodeLocked;
static uint8 espEnabled, wifiIrqEnabled;
static uint8 jitterCounter;
static uint8 audioOut, audioVolume;

// Expansion audio (two VRC6 pulse channels and one VRC6 saw)
static uint8 vpsg1[8];
static uint8 vpsg2[4];
static int32 cvbc[3];
static int32 vcount[3];
static int32 dcount[2];
static uint8 sawAccum, sawStep;
static int32 sawPhase;

static SFORMAT StateRegs[] =
{
	{ highBanks, sizeof(highBanks), "HIBK" },
	{ lowBanks, sizeof(lowBanks), "LOBK" },
	{ chrBanks, sizeof(chrBanks), "CHBK" },
	{ &fpgaRamBank, 1, "FPBK" },
	{ &highMode, 1, "HIMD" },
	{ &lowMode, 1, "LOMD" },
	{ &chrMode, 1, "CHMD" },
	{ &chrSource, 1, "CHSR" },
	{ &windowEnabled, 1, "WNEN" },
	{ &spriteExtMode, 1, "SPEX" },
	{ &bgExtModeOffset, 1, "BGEO" },
	{ ntBanks, 4, "NTBK" },
	{ ntCtrl, 4, "NTCT" },
	{ &fillTile, 1, "FLTI" },
	{ &fillAttr, 1, "FLAT" },
	{ &windowCtrl, 1, "WNCT" },
	{ &windowBank, 1, "WNBK" },
	{ &windowX1, 1, "WNX1" },
	{ &windowX2, 1, "WNX2" },
	{ &windowY1, 1, "WNY1" },
	{ &windowY2, 1, "WNY2" },
	{ &windowScrollX, 1, "WNSX" },
	{ &windowScrollY, 1, "WNSY" },
	{ &slIrqEnabled, 1, "SLEN" },
	{ &slIrqPending, 1, "SLPN" },
	{ &slIrqScanline, 1, "SLSC" },
	{ &slIrqOffset, 1, "SLOF" },
	{ &slIrqCountdown, 4 | FCEUSTATE_RLSB, "SLCD" },
	{ &cpuIrqCounter, 2 | FCEUSTATE_RLSB, "CICN" },
	{ &cpuIrqReload, 2 | FCEUSTATE_RLSB, "CIRL" },
	{ &cpuIrqEnabled, 1, "CIEN" },
	{ &cpuIrqPending, 1, "CIPN" },
	{ &cpuIrqEnableAfterAck, 1, "CIEA" },
	{ &cpuIrqAckOn4011, 1, "CIA4" },
	{ &fpgaRamAddr, 2 | FCEUSTATE_RLSB, "FRAD" },
	{ &fpgaRamInc, 1, "FRIN" },
	{ &nmiVecEnabled, 1, "NVEN" },
	{ &irqVecEnabled, 1, "IVEN" },
	{ &nmiVec, 2 | FCEUSTATE_RLSB, "NVEC" },
	{ &irqVec, 2 | FCEUSTATE_RLSB, "IVEC" },
	{ spriteExtData, 64, "SPED" },
	{ &spriteExtBank, 1, "SPBK" },
	{ &oamSlowPage, 1, "OSPG" },
	{ &oamExtPage, 1, "OEPG" },
	{ oamCode, sizeof(oamCode), "OAMC" },
	{ &oamCodeLocked, 1, "OAML" },
	{ &espEnabled, 1, "ESPE" },
	{ &wifiIrqEnabled, 1, "WIFE" },
	{ &jitterCounter, 1, "JITC" },
	{ &audioOut, 1, "AOUT" },
	{ &audioVolume, 1, "AVOL" },
	{ vpsg1, 8, "PSG1" },
	{ vpsg2, 4, "PSG2" },
	{ &sawAccum, 1, "SWAC" },
	{ &sawStep, 1, "SWST" },
	{ 0 }
};

// Shared with the PPU renderer (see rainbow.h)
RainbowPPUState RainbowPPU;

static void updateIrq(void) {
	if ((cpuIrqEnabled && cpuIrqPending) || (slIrqEnabled && slIrqPending))
		X6502_IRQBegin(FCEU_IQEXT);
	else
		X6502_IRQEnd(FCEU_IQEXT);
}

static void ackCpuIrq(void) {
	cpuIrqEnabled = cpuIrqEnableAfterAck;
	if (cpuIrqEnabled)
		cpuIrqCounter = cpuIrqReload;
	cpuIrqPending = 0;
	updateIrq();
}

static inline uint8 *wramOrFpga(int &chip) {
	if (WRAMSIZE) { chip = 0x10; return WRAM; }
	chip = 0x11; return FPGARAM;
}

static void setHigh(uint32 A, uint32 sizeKB, int reg) {
	uint16 b = highBanks[reg];
	int chip = 0;
	uint32 bank = b & 0x7FFF;
	if (b & 0x8000)
		wramOrFpga(chip);
	switch (sizeKB) {
	case 32: setprg32r(chip, A, bank); break;
	case 16: setprg16r(chip, A, bank); break;
	case 8: setprg8r(chip, A, bank); break;
	default: setprg4r(chip, A, bank); break;
	}
}

static void setLow(uint32 A, uint32 sizeKB, int reg) {
	uint16 b = lowBanks[reg];
	int chip = 0;
	uint32 bank;
	switch (b >> 14) {
	case 2: bank = b & 0x3FFF; wramOrFpga(chip); break;
	case 3: bank = b & 0x3FFF; chip = 0x11; break;
	default: bank = b & 0x7FFF; chip = 0; break;
	}
	if (sizeKB == 8)
		setprg8r(chip, A, bank);
	else
		setprg4r(chip, A, bank);
}

static void setChrBank(uint32 A, uint32 sizeKB, int reg) {
	uint32 bank = chrBanks[reg];
	int chip;
	if (chrSource == 1)
		chip = CHRRAMSIZE ? 0x10 : 0;
	else
		chip = 0;
	switch (sizeKB) {
	case 8: setchr8r(chip, bank); break;
	case 4: setchr4r(chip, A, bank); break;
	case 2: setchr2r(chip, A, bank); break;
	default: setchr1r(chip, A, bank); break;
	}
}

static void syncRainbow(void) {
	// Render up to the current pixel with the old state first
	FCEUPPU_LineUpdate();

	switch (highMode) {
	case 0:
		setHigh(0x8000, 32, 0);
		break;
	case 1:
		setHigh(0x8000, 16, 0);
		setHigh(0xC000, 16, 4);
		break;
	case 2:
		setHigh(0x8000, 16, 0);
		setHigh(0xC000, 8, 4);
		setHigh(0xE000, 8, 6);
		break;
	case 3:
		setHigh(0x8000, 8, 0);
		setHigh(0xA000, 8, 2);
		setHigh(0xC000, 8, 4);
		setHigh(0xE000, 8, 6);
		break;
	default:
		for (int i = 0; i < 8; i++)
			setHigh(0x8000 + i * 0x1000, 4, i);
		break;
	}

	if (lowMode) {
		setLow(0x6000, 4, 0);
		setLow(0x7000, 4, 1);
	} else
		setLow(0x6000, 8, 0);

	setprg4r(0x11, 0x5000, fpgaRamBank & 1);
	setprg2r(0x11, 0x4800, 3);

	if (chrSource >= 2) {
		setchr4r(0x11, 0x0000, 0);
		setchr4r(0x11, 0x1000, 0);
	} else {
		switch (chrMode) {
		case 0: setChrBank(0, 8, 0); break;
		case 1:
			for (int i = 0; i < 2; i++) setChrBank(i << 12, 4, i);
			break;
		case 2:
			for (int i = 0; i < 4; i++) setChrBank(i << 11, 2, i);
			break;
		case 3:
			for (int i = 0; i < 8; i++) setChrBank(i << 10, 1, i);
			break;
		default:
			// 512-byte banks are rendered through RainbowPPU (see rainbow.h);
			// map pairs of them for CPU-side $2007 access
			for (int i = 0; i < 8; i++) setChrBank(i << 10, 1, i * 2);
			break;
		}
	}

	for (int i = 0; i < 4; i++) {
		uint8 bank = ntBanks[i];
		switch (ntCtrl[i] >> 6) {
		case 0:
			setntamem(NTARAM + ((bank & 1) << 10), 1, i);
			break;
		case 1:
			if (CHRRAMSIZE)
				setntamem(CHRRAM + ((bank << 10) & (CHRRAMSIZE - 1)), 1, i);
			else if (!VROM_size && VROM && chip0RamSize >= 0x400)
				setntamem(VROM + ((bank << 10) & (chip0RamSize - 1)), 1, i);
			else
				setntamem(NTARAM + ((bank & 1) << 10), 1, i);
			break;
		case 2:
			setntamem(FPGARAM + ((bank & 3) << 10), 1, i);
			break;
		case 3:
			if (VROM_size)
				setntamem(VROM + ((bank << 10) & ((VROM_size << 13) - 1)), 0, i);
			else
				setntamem(NTARAM + ((bank & 1) << 10), 1, i);
			break;
		}
	}

	// Publish the state the renderer needs
	RainbowPPU.fpgaRam = FPGARAM;
	for (int i = 0; i < 4; i++)
		RainbowPPU.ntCtrl[i] = ntCtrl[i];
	RainbowPPU.windowCtrl = windowCtrl;
	RainbowPPU.windowEnabled = windowEnabled;
	RainbowPPU.windowBank = windowBank;
	RainbowPPU.windowX1 = windowX1;
	RainbowPPU.windowX2 = windowX2;
	RainbowPPU.windowY1 = windowY1;
	RainbowPPU.windowY2 = windowY2;
	RainbowPPU.windowScrollX = windowScrollX;
	RainbowPPU.windowScrollY = windowScrollY;
	RainbowPPU.fillTile = fillTile;
	RainbowPPU.fillAttr = fillAttr;
	RainbowPPU.bgExtModeOffset = bgExtModeOffset;
	RainbowPPU.chrMode = chrMode;
	for (int i = 0; i < 16; i++)
		RainbowPPU.chrBanks[i] = chrBanks[i];
	RainbowPPU.spriteExtMode = spriteExtMode;
	RainbowPPU.spriteExtBank = spriteExtBank;
	RainbowPPU.spriteExtData = spriteExtData;
	if (chrSource >= 2) {
		RainbowPPU.chrData = FPGARAM;
		RainbowPPU.chrMask = FPGARAMSIZE - 1;
	} else if (chrSource == 1 && CHRRAMSIZE) {
		RainbowPPU.chrData = CHRRAM;
		RainbowPPU.chrMask = CHRRAMSIZE - 1;
	} else if (VROM_size) {
		RainbowPPU.chrData = VROM;
		RainbowPPU.chrMask = (VROM_size << 13) - 1;
	} else {
		RainbowPPU.chrData = VROM;
		RainbowPPU.chrMask = chip0RamSize ? chip0RamSize - 1 : 0;
	}
	bool anyExt = false;
	for (int i = 0; i < 4; i++)
		if (ntCtrl[i] & 0x23) anyExt = true;
	RainbowPPU.chr512 = chrMode >= 4 && chrSource < 2;
	RainbowPPU.active = anyExt || windowEnabled || spriteExtMode || RainbowPPU.chr512;
}

// --- Expansion audio -----------------------------------------------------

static inline int32 scaleAmp(int32 amp) {
	if (!(audioOut & 3))
		return 0;
	return amp * audioVolume / 15;
}

static void DoSQV(int x) {
	int32 V;
	int32 amp = scaleAmp((((vpsg1[x << 2] & 15) << 8) * 6 / 8) >> 4);
	int32 start = cvbc[x];
	int32 end = (SOUNDTS << 16) / soundtsinc;
	if (end <= start) return;
	cvbc[x] = end;
	if (vpsg1[(x << 2) | 0x2] & 0x80) {
		if (vpsg1[x << 2] & 0x80) {
			for (V = start; V < end; V++)
				Wave[V >> 4] += amp;
		} else {
			int32 thresh = (vpsg1[x << 2] >> 4) & 7;
			int32 freq = ((vpsg1[(x << 2) | 0x1] | ((vpsg1[(x << 2) | 0x2] & 15) << 8)) + 1) << 17;
			for (V = start; V < end; V++) {
				if (dcount[x] > thresh)
					Wave[V >> 4] += amp;
				vcount[x] -= nesincsize;
				while (vcount[x] <= 0) {
					vcount[x] += freq;
					dcount[x] = (dcount[x] + 1) & 15;
				}
			}
		}
	}
}

static void DoSaw(void) {
	int32 V;
	int32 start = cvbc[2];
	int32 end = (SOUNDTS << 16) / soundtsinc;
	if (end <= start) return;
	cvbc[2] = end;
	if (vpsg2[2] & 0x80) {
		uint32 freq3 = (vpsg2[1] + ((vpsg2[2] & 15) << 8) + 1);
		int32 duff = scaleAmp((((sawAccum >> 3) & 0x1f) << 4) * 6 / 8);
		for (V = start; V < end; V++) {
			sawPhase -= nesincsize;
			while (sawPhase <= 0) {
				sawPhase += freq3 << 18;
				sawAccum += vpsg2[0] & 0x3f;
				if (++sawStep == 7) {
					sawStep = 0;
					sawAccum = 0;
				}
				duff = scaleAmp((((sawAccum >> 3) & 0x1f) << 4) * 6 / 8);
			}
			Wave[V >> 4] += duff;
		}
	}
}

static void DoSQVHQ(int x) {
	int32 V;
	int32 amp = scaleAmp(((vpsg1[x << 2] & 15) << 8) * 6 / 8);
	if (vpsg1[(x << 2) | 0x2] & 0x80) {
		if (vpsg1[x << 2] & 0x80) {
			for (V = cvbc[x]; V < (int)SOUNDTS; V++)
				WaveHi[V] += amp;
		} else {
			int32 thresh = (vpsg1[x << 2] >> 4) & 7;
			for (V = cvbc[x]; V < (int)SOUNDTS; V++) {
				if (dcount[x] > thresh)
					WaveHi[V] += amp;
				vcount[x]--;
				if (vcount[x] <= 0) {
					vcount[x] = (vpsg1[(x << 2) | 0x1] | ((vpsg1[(x << 2) | 0x2] & 15) << 8)) + 1;
					dcount[x] = (dcount[x] + 1) & 15;
				}
			}
		}
	}
	cvbc[x] = SOUNDTS;
}

static void DoSawHQ(void) {
	int32 V;
	if (vpsg2[2] & 0x80) {
		for (V = cvbc[2]; V < (int)SOUNDTS; V++) {
			WaveHi[V] += scaleAmp((((sawAccum >> 3) & 0x1f) << 8) * 6 / 8);
			vcount[2]--;
			if (vcount[2] <= 0) {
				vcount[2] = (vpsg2[1] + ((vpsg2[2] & 15) << 8) + 1) << 1;
				sawAccum += vpsg2[0] & 0x3f;
				if (++sawStep == 7) {
					sawStep = 0;
					sawAccum = 0;
				}
			}
		}
	}
	cvbc[2] = SOUNDTS;
}

static void RainbowSound(int Count) {
	DoSQV(0);
	DoSQV(1);
	DoSaw();
	for (int x = 0; x < 3; x++)
		cvbc[x] = Count;
}

static void RainbowSoundHQ(void) {
	DoSQVHQ(0);
	DoSQVHQ(1);
	DoSawHQ();
}

static void RainbowSyncHQ(int32 ts) {
	for (int x = 0; x < 3; x++)
		cvbc[x] = ts;
}

static void RainbowESI(void) {
	GameExpSound.RChange = RainbowESI;
	GameExpSound.Fill = RainbowSound;
	GameExpSound.HiFill = RainbowSoundHQ;
	GameExpSound.HiSync = RainbowSyncHQ;
	memset(cvbc, 0, sizeof(cvbc));
	memset(vcount, 0, sizeof(vcount));
	memset(dcount, 0, sizeof(dcount));
	sawPhase = 0;
}

static void audioWrite(uint32 A, uint8 V) {
	if (FSettings.SndRate) {
		if (FSettings.soundq >= 1)
			RainbowSoundHQ();
		else {
			DoSQV(0);
			DoSQV(1);
			DoSaw();
		}
	}
	switch (A & 0x0F) {
	case 0x0: case 0x1: case 0x2:
		vpsg1[A & 3] = V;
		break;
	case 0x3: case 0x4: case 0x5:
		vpsg1[4 | ((A & 0x0F) - 3)] = V;
		break;
	case 0x6: case 0x7: case 0x8:
		vpsg2[(A & 0x0F) - 6] = V;
		break;
	case 0x9:
		audioOut = V & 0x07;
		break;
	case 0xA:
		audioVolume = V & 0x0F;
		break;
	}
}

static uint8 currentAudioLevel(void) {
	uint8 level = 0;
	for (int x = 0; x < 2; x++) {
		if (vpsg1[(x << 2) | 0x2] & 0x80) {
			if ((vpsg1[x << 2] & 0x80) || dcount[x] > ((vpsg1[x << 2] >> 4) & 7))
				level += vpsg1[x << 2] & 15;
		}
	}
	if (vpsg2[2] & 0x80)
		level += (sawAccum >> 3) & 0x1F;
	return level;
}

// --- Built-in OAM helper code ---------------------------------------------

static void generateOamClear(void) {
	if (oamCodeLocked) return;
	oamCodeLocked = 1;
	int i = 6;
	for (int spr = 0; spr < 64; spr++) {
		oamCode[i++] = 0xA9; oamCode[i++] = spr * 4;
		if (spr == 0) { oamCode[i++] = 0xAA; oamCode[i++] = 0xCA; }
		oamCode[i++] = 0x8D; oamCode[i++] = 0x03; oamCode[i++] = 0x20;
		oamCode[i++] = 0x8E; oamCode[i++] = 0x04; oamCode[i++] = 0x20;
	}
	oamCode[i++] = 0x60;
}

static void generateExtUpdate(void) {
	if (oamCodeLocked) return;
	oamCodeLocked = 1;
	int i = 2;
	for (int spr = 0; spr < 64; spr++) {
		oamCode[i++] = 0xA9; oamCode[i++] = FPGARAM[0x1800 + (oamExtPage * 0x40) + spr];
		oamCode[i++] = 0x8D; oamCode[i++] = spr; oamCode[i++] = 0x42;
	}
	oamCode[i++] = 0x60;
}

static void generateOamSlowUpdate(void) {
	if (oamCodeLocked) return;
	oamCodeLocked = 1;
	int i = 0;
	oamCode[i++] = 0xA9; oamCode[i++] = 0x00;
	oamCode[i++] = 0x8D; oamCode[i++] = 0x03; oamCode[i++] = 0x20;
	for (int j = 0; j < 256; j++) {
		oamCode[i++] = 0xA9; oamCode[i++] = FPGARAM[(0x1800 + (oamSlowPage * 0x100) + j) & 0x1FFF];
		oamCode[i++] = 0x8D; oamCode[i++] = 0x04; oamCode[i++] = 0x20;
	}
	oamCode[i++] = 0x60;
}

// --- Registers ---------------------------------------------------------------

static inline bool inFrame(void) {
	return (PPU[1] & 0x18) && scanline >= 0 && scanline < 240;
}

static DECLFR(readReg) {
	switch (A) {
	case 0x4100: return highMode | (lowMode << 7);
	case 0x4120: return chrMode | (windowEnabled << 4) | (spriteExtMode << 5) | (chrSource << 6);
	case 0x412A: case 0x412B: case 0x412C: case 0x412D: return ntCtrl[A - 0x412A];
	case 0x412F: return windowCtrl;
	case 0x4151: {
		uint8 v = (inFrame() ? 0x40 : 0) | slIrqPending;
		slIrqPending = 0;
		updateIrq();
		return v;
	}
	case 0x4154: return jitterCounter;
	case 0x415F: {
		uint8 v = FPGARAM[fpgaRamAddr];
		fpgaRamAddr = (fpgaRamAddr + fpgaRamInc) & 0x1FFF;
		return v;
	}
	case 0x4160: return 0x20;
	case 0x4161: return (cpuIrqPending << 6) | (slIrqPending << 7);
	case 0x4190: return espEnabled | (wifiIrqEnabled << 1);
	case 0x4191: return 0;
	case 0x4192: return 0;
	case 0x4280: generateOamSlowUpdate(); break;
	case 0x4282: generateExtUpdate(); break;
	case 0x4286: generateOamClear(); break;
	}
	if (A >= 0x4280 && A < 0x4800) {
		if (A >= 0x4286)
			oamCodeLocked = 0;
		return oamCode[A - 0x4280];
	}
	return X.DB;
}

static DECLFW(writeReg) {
#ifdef RAINBOW_TRACE
	rainbowTrace(A, V);
#endif
	switch (A) {
	case 0x4100: highMode = V & 7; lowMode = V >> 7; syncRainbow(); return;
	case 0x4115: fpgaRamBank = V & 1; syncRainbow(); return;
	case 0x4120:
		chrMode = V & 7;
		windowEnabled = (V >> 4) & 1;
		spriteExtMode = (V >> 5) & 1;
		chrSource = V >> 6;
		syncRainbow();
		return;
	case 0x4121: bgExtModeOffset = V & 0x1F; syncRainbow(); return;
	case 0x4124: fillTile = V; syncRainbow(); return;
	case 0x4125: fillAttr = V & 3; syncRainbow(); return;
	case 0x412E: windowBank = V; syncRainbow(); return;
	case 0x412F: windowCtrl = V; syncRainbow(); return;
	case 0x4150: slIrqScanline = V; return;
	case 0x4151: slIrqEnabled = 1; updateIrq(); return;
	case 0x4152: slIrqEnabled = 0; slIrqPending = 0; updateIrq(); return;
	case 0x4153: slIrqOffset = V < 1 ? 1 : (V > 170 ? 170 : V); return;
	case 0x4158: cpuIrqReload = (cpuIrqReload & 0x00FF) | (V << 8); return;
	case 0x4159: cpuIrqReload = (cpuIrqReload & 0xFF00) | V; return;
	case 0x415A:
		cpuIrqEnabled = V & 1;
		cpuIrqEnableAfterAck = (V >> 1) & 1;
		cpuIrqAckOn4011 = (V >> 2) & 1;
		if (cpuIrqEnabled)
			cpuIrqCounter = cpuIrqReload;
		updateIrq();
		return;
	case 0x415B: ackCpuIrq(); return;
	case 0x415C: fpgaRamAddr = (fpgaRamAddr & 0x00FF) | ((V & 0x1F) << 8); return;
	case 0x415D: fpgaRamAddr = (fpgaRamAddr & 0xFF00) | V; return;
	case 0x415E: fpgaRamInc = V; return;
	case 0x415F:
		FPGARAM[fpgaRamAddr] = V;
		fpgaRamAddr = (fpgaRamAddr + fpgaRamInc) & 0x1FFF;
		return;
	case 0x416B: nmiVecEnabled = V & 1; irqVecEnabled = (V >> 1) & 1; return;
	case 0x416C: nmiVec = (nmiVec & 0x00FF) | (V << 8); return;
	case 0x416D: nmiVec = (nmiVec & 0xFF00) | V; return;
	case 0x416E: irqVec = (irqVec & 0x00FF) | (V << 8); return;
	case 0x416F: irqVec = (irqVec & 0xFF00) | V; return;
	case 0x4170: windowX1 = V & 0x1F; syncRainbow(); return;
	case 0x4171: windowX2 = V & 0x1F; syncRainbow(); return;
	case 0x4172: windowY1 = V; syncRainbow(); return;
	case 0x4173: windowY2 = V; syncRainbow(); return;
	case 0x4174: windowScrollX = V & 0x1F; syncRainbow(); return;
	case 0x4175: windowScrollY = V; syncRainbow(); return;
	case 0x4190: espEnabled = V & 1; wifiIrqEnabled = (V >> 1) & 1; return;
	case 0x4240: spriteExtBank = V & 7; syncRainbow(); return;
	case 0x4241: oamSlowPage = V & 7; return;
	case 0x4242: oamExtPage = V & 0x1F; return;
	}
	if (A == 0x4106 || A == 0x4107) {
		lowBanks[A - 0x4106] = (lowBanks[A - 0x4106] & 0x00FF) | (V << 8);
		syncRainbow();
	} else if (A == 0x4116 || A == 0x4117) {
		lowBanks[A - 0x4116] = (lowBanks[A - 0x4116] & 0xFF00) | V;
		syncRainbow();
	} else if (A >= 0x4108 && A <= 0x410F) {
		highBanks[A - 0x4108] = (highBanks[A - 0x4108] & 0x00FF) | (V << 8);
		syncRainbow();
	} else if (A >= 0x4118 && A <= 0x411F) {
		highBanks[A - 0x4118] = (highBanks[A - 0x4118] & 0xFF00) | V;
		syncRainbow();
	} else if (A >= 0x4130 && A <= 0x413F) {
		chrBanks[A - 0x4130] = (chrBanks[A - 0x4130] & 0x00FF) | (V << 8);
		syncRainbow();
	} else if (A >= 0x4140 && A <= 0x414F) {
		chrBanks[A - 0x4140] = (chrBanks[A - 0x4140] & 0xFF00) | V;
		syncRainbow();
	} else if (A >= 0x4126 && A <= 0x4129) {
		ntBanks[A - 0x4126] = V;
		syncRainbow();
	} else if (A >= 0x412A && A <= 0x412D) {
		ntCtrl[A - 0x412A] = V;
		syncRainbow();
	} else if (A >= 0x41A0 && A <= 0x41AA) {
		audioWrite(A, V);
	} else if (A >= 0x4200 && A <= 0x423F) {
		spriteExtData[A - 0x4200] = V;
	}
}

static DECLFR(read4011) {
	if (cpuIrqAckOn4011)
		ackCpuIrq();
	return currentAudioLevel() << 1;
}

static DECLFR(readVector) {
	if (A == 0xFFFA || A == 0xFFFB) {
		slIrqPending = 0;
		updateIrq();
		if (nmiVecEnabled)
			return (A & 1) ? (nmiVec >> 8) : (nmiVec & 0xFF);
	} else if (irqVecEnabled) {
		return (A & 1) ? (irqVec >> 8) : (irqVec & 0xFF);
	}
	return CartBR(A);
}

#ifdef RAINBOW_TRACE
static DECLFW(writeHigh) {
	if (A >= 0x8000)
		rainbowTrace(A, V);
	CartBW(A, V);
}
#endif

static void cpuHook(int a) {
	jitterCounter += a;
	while (a-- > 0) {
		if (cpuIrqCounter && --cpuIrqCounter == 0) {
			cpuIrqCounter = cpuIrqReload;
			cpuIrqPending = 1;
			updateIrq();
		}
		if (slIrqCountdown > 0 && --slIrqCountdown == 0) {
			slIrqPending = 1;
			updateIrq();
		}
	}
}

// Called by the PPU once per rendered scanline (around dot 260)
static void hblankHook(void) {
	int line = (scanline >= 0 && scanline < 240) ? scanline : -1;
	RainbowPPU.scanline = line;
	int dot = slIrqOffset * 2;
	if (slIrqScanline == line + 1 && dot < 266 && line + 1 < 240)
		slIrqCountdown = (75 + dot) / 3 + 1;
	else if (slIrqScanline == line && line >= 0 && dot >= 266)
		slIrqCountdown = (dot - 266) / 3 + 1;
}

static void writeDefaults(void) {
	static const uint16 regs[][2] = {
		{ 0x4100, 0x00 }, { 0x4108, 0x00 }, { 0x4118, 0x00 }, { 0x4120, 0x00 },
		{ 0x4130, 0x00 }, { 0x4140, 0x00 }, { 0x4126, 0x00 }, { 0x4127, 0x00 },
		{ 0x4128, 0x01 }, { 0x4129, 0x01 }, { 0x412E, 0x00 }, { 0x412A, 0x00 },
		{ 0x412B, 0x00 }, { 0x412C, 0x00 }, { 0x412D, 0x00 }, { 0x412F, 0x80 },
		{ 0x4241, 0x07 }, { 0x4242, 0x1B }, { 0x4152, 0x00 }, { 0x4153, 0x87 },
		{ 0x415A, 0x00 }, { 0x4190, 0x00 }, { 0x41A9, 0x03 }, { 0x41AA, 0x0F },
	};
	for (auto &r : regs)
		writeReg(r[0], (uint8)r[1]);
	slIrqCountdown = 0;
}

static void RainbowReset(void) {
	writeDefaults();
	syncRainbow();
}

static void RainbowPower(void) {
	memset(highBanks, 0, sizeof(highBanks));
	memset(lowBanks, 0, sizeof(lowBanks));
	memset(chrBanks, 0, sizeof(chrBanks));
	memset(spriteExtData, 0, sizeof(spriteExtData));
	memset(oamCode, 0, sizeof(oamCode));
	memset(vpsg1, 0, sizeof(vpsg1));
	memset(vpsg2, 0, sizeof(vpsg2));
	sawAccum = sawStep = 0;
	fpgaRamBank = 0;
	fpgaRamAddr = 0;
	fpgaRamInc = 0;
	nmiVecEnabled = irqVecEnabled = 0;
	nmiVec = irqVec = 0;
	cpuIrqCounter = cpuIrqReload = 0;
	cpuIrqPending = slIrqPending = 0;
	oamCodeLocked = 0;
	if (WRAMSIZE && !hasBattery)
		FCEU_MemoryRand(WRAM, WRAMSIZE);
	FCEU_MemoryRand(FPGARAM, FPGARAMSIZE);

	writeDefaults();

	SetReadHandler(0x4100, 0x47FF, readReg);
	SetWriteHandler(0x4100, 0x47FF, writeReg);
	SetReadHandler(0x4800, 0x5FFF, CartBR);
	SetWriteHandler(0x4800, 0x5FFF, CartBW);
	SetReadHandler(0x6000, 0xFFFF, CartBR);
#ifdef RAINBOW_TRACE
	SetWriteHandler(0x6000, 0xFFFF, writeHigh);
#else
	SetWriteHandler(0x6000, 0xFFFF, CartBW);
#endif
	SetReadHandler(0xFFFA, 0xFFFF, readVector);
	SetReadHandler(0x4011, 0x4011, read4011);
	if (WRAMSIZE)
		FCEU_CheatAddRAM(WRAMSIZE >> 10, 0x6000, WRAM);
	syncRainbow();
}

static void RainbowClose(void) {
	RainbowPPU.active = false;
	RainbowPPU.fpgaRam = NULL;
	if (WRAM) FCEU_gfree(WRAM);
	if (CHRRAM) FCEU_gfree(CHRRAM);
	if (FPGARAM) FCEU_gfree(FPGARAM);
	WRAM = CHRRAM = FPGARAM = NULL;
	WRAMSIZE = CHRRAMSIZE = 0;
}

static void StateRestore(int version) {
	syncRainbow();
}

void Rainbow_Init(CartInfo *info) {
	info->Power = RainbowPower;
	info->Reset = RainbowReset;
	info->Close = RainbowClose;
	MapIRQHook = cpuHook;
	GameHBIRQHook = hblankHook;
	GameStateRestore = StateRestore;

	hasBattery = info->battery;
	WRAMSIZE = info->ines2 ? (info->wram_size + info->battery_wram_size) : 0x8000;
	if (WRAMSIZE) {
		WRAM = (uint8*)FCEU_gmalloc(WRAMSIZE);
		SetupCartPRGMapping(0x10, WRAM, WRAMSIZE, 1);
		AddExState(WRAM, WRAMSIZE, 0, "WRAM");
		if (info->battery)
			info->addSaveGameBuf(WRAM, WRAMSIZE);
	}

	FPGARAM = (uint8*)FCEU_gmalloc(FPGARAMSIZE);
	SetupCartPRGMapping(0x11, FPGARAM, FPGARAMSIZE, 1);
	SetupCartCHRMapping(0x11, FPGARAM, FPGARAMSIZE, 1);
	AddExState(FPGARAM, FPGARAMSIZE, 0, "FPGA");

	// Separate CHR-RAM only when the cart also has CHR-ROM (otherwise the
	// loader already set up CHR-RAM as chip 0)
	if (VROM_size && info->ines2 && (info->vram_size + info->battery_vram_size)) {
		CHRRAMSIZE = info->vram_size + info->battery_vram_size;
		CHRRAM = (uint8*)FCEU_gmalloc(CHRRAMSIZE);
		SetupCartCHRMapping(0x10, CHRRAM, CHRRAMSIZE, 1);
		AddExState(CHRRAM, CHRRAMSIZE, 0, "CRAM");
	}
	chip0RamSize = 0;
	if (!VROM_size && VROM)
		chip0RamSize = info->ines2 ? (info->vram_size + info->battery_vram_size) : 0x2000;

	RainbowPPU = {};
	RainbowESI();
	AddExState(StateRegs, ~0, 0, 0);
}
