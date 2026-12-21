#pragma once

// State of the Rainbow mapper (NES 2.0 mapper 682) that the PPU renderer
// needs for the features FCEUX's 1 KiB CHR / nametable paging can't express
struct RainbowPPUState
{
	bool active;              // any feature below is in use
	uint8 *fpgaRam;
	uint8 ntCtrl[4];
	uint8 windowCtrl;
	uint8 windowEnabled;
	uint8 windowBank;
	uint8 windowX1, windowX2, windowY1, windowY2;
	uint8 windowScrollX, windowScrollY;
	uint8 fillTile, fillAttr;
	uint8 bgExtModeOffset;
	uint8 chrMode;
	uint8 chr512;             // 512-byte CHR banks (chrMode 4 with ROM/RAM source)
	uint16 chrBanks[16];
	uint8 spriteExtMode, spriteExtBank;
	uint8 *spriteExtData;
	uint8 *chrData;
	uint32 chrMask;
	int scanline;
};

extern RainbowPPUState RainbowPPU;

#ifdef RAINBOW_TRACE
void rainbowTrace(uint32 A, uint8 V);
#endif
