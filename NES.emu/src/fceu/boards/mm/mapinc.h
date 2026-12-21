/* Compatibility layer for mapper boards ported from FCEUmm (libretro-fceumm).
 * The ported boards live in namespace fceumm so they never collide with the
 * boards NES.emu already has; this header supplies the FCEUmm-style API they
 * expect on top of NES.emu's FCEUX core. */
#ifndef FCEUMM_COMPAT_MAPINC_H
#define FCEUMM_COMPAT_MAPINC_H

#include "../mapinc.h"
#include "../../ines.h"
#include "../../fds.h"
#include "../../utils/crc32.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef FASTAPASS
#define FASTAPASS(x)
#endif
#ifndef FP_FASTAPASS
#define FP_FASTAPASS(x)
#endif
#ifndef INLINE
#define INLINE inline
#endif
#ifndef MI_1
#define MI_1 3
#endif

extern uint8 *trainerpoo;
extern uint32 RefreshAddr;

#ifndef FCEU_VERSION_NUMERIC
#define FCEU_VERSION_NUMERIC 9813
#endif

namespace fceumm {

struct CartInfo {
	void (*Power)(void);
	void (*Reset)(void);
	void (*Close)(void);
	uint8_t *SaveGame[4];
	uint32_t SaveGameLen[4];
	int iNES2;
	int mapper;
	int submapper;
	int mirror;
	int battery;
	int PRGRomSize;
	int CHRRomSize;
	int PRGRamSize;
	int CHRRamSize;
	int PRGRamSaveSize;
	int CHRRamSaveSize;
	int miscROMSize;
	int miscROMNumber;
	uint64_t totalFileSize;
	int region;
	uint8_t MD5[16];
	uint32_t PRGCRC32;
	uint32_t CHRCRC32;
	uint32_t CRC32;
};

extern CartInfo iNESCart;

static inline uint32_t CartInfo_PRGRAM_bytes(const CartInfo *info, uint32_t default_bytes)
{
	if (info->iNES2)
		return (uint32_t)(info->PRGRamSize + info->PRGRamSaveSize);
	return default_bytes;
}

static inline uint32_t CartInfo_CHRRAM_bytes(const CartInfo *info, uint32_t default_bytes)
{
	if (info->iNES2)
		return (uint32_t)(info->CHRRamSize + info->CHRRamSaveSize);
	return default_bytes;
}

/* C code assigns void* allocations without casts; this proxy converts to any
 * pointer type so those call sites compile unchanged as C++. */
struct AnyPtr {
	void *p;
	template<class T> operator T*() const { return (T*)p; }
	explicit operator bool() const { return p != nullptr; }
	bool operator!() const { return p == nullptr; }
};
static inline AnyPtr FCEU_gmalloc(uint32_t size) { return AnyPtr{::FCEU_gmalloc(size)}; }
static inline AnyPtr FCEU_malloc(uint32_t size) { return AnyPtr{::FCEU_malloc(size)}; }
static inline AnyPtr FCEU_dmalloc(uint32_t size) { return AnyPtr{::FCEU_dmalloc(size)}; }
static inline AnyPtr malloc(size_t size) { return AnyPtr{::malloc(size)}; }
static inline AnyPtr calloc(size_t n, size_t size) { return AnyPtr{::calloc(n, size)}; }
static inline AnyPtr realloc(void *p, size_t size) { return AnyPtr{::realloc(p, size)}; }

} // namespace fceumm

#endif
