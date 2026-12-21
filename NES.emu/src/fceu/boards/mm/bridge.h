#pragma once

struct CartInfo;

struct FCEUMMLoadInfo
{
	int prgRomSize;      // PRG ROM size in bytes as stored in the file
	int chrRomSize;      // CHR ROM size in bytes as stored in the file
	int chrRamSize;      // CHR RAM allocated by the loader, or -1 to use the header value
	int mirror;          // 0 = H, 1 = V, 2 = four-screen
	int region;          // 0 NTSC, 1 PAL, 2 multi, 3 Dendy
	int miscRomSize;
	int miscRomNumber;
	unsigned long long totalFileSize;
	unsigned prgCRC32;
	unsigned chrCRC32;
};

bool FCEUMM_HasMapper(int num);
const char *FCEUMM_MapperName(int num);
void FCEUMM_InitMapper(int num, CartInfo *info, const FCEUMMLoadInfo &li);
