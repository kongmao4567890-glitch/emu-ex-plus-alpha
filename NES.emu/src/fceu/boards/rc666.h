#pragma once

#include "../types.h"

// State of the RC666 board (NES 2.0 mapper 666, Elrinth's "Mapper 666 Audio V3",
// made for the Castlevania: Symphony of the Night NES port) that the PPU renderer
// needs: background tiles from FPGA RAM nametables, extended attributes/tiles,
// hardware H/V flips, CHR pixel-index remapping and the split window
struct RC666PPUState
{
	bool active;      // background tiles go through RC666_BgTile()
	bool spriteRemap; // sprite pixels go through RC666_SpriteRemap()
};

extern RC666PPUState RC666PPU;

// One background tile row for the fetch at RefreshAddr (tile column col of the line,
// counting from the first one fetched): planes[0], planes[1] and the palette (0-3)
void RC666_BgTile(uint32 refreshAddr, int col, int line, uint32 ptBase, uint8 *planes, uint8 &attr);
// A sprite's pattern row (fetched at vadr) with its pixels remapped
void RC666_SpriteRemap(uint32 vadr, uint8 &p0, uint8 &p1);
// The split window covers this whole line: the fine horizontal scroll doesn't apply
bool RC666_LineIgnoresFineX(int line);
// The shield button (an extra button read after the pad's 8, where a SNES pad's R is)
void RC666_SetShield(bool pressed);
