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

#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gfx/Texture.hh>
#include <imagine/gfx/Program.hh>
#include <imagine/gfx/Quads.hh>
#endif
#ifndef IG_USE_MODULE_STD
#include <string_view>
#endif

namespace EmuEx
{

using namespace IG;

enum class ImageEffectId: uint8_t
{
	DIRECT = 0,
	HQ2X = 1,
	SCALE2X = 2,
	PRESCALE2X = 3,
	PRESCALE3X = 4,
	PRESCALE4X = 5,
	SHARP_BILINEAR = 6,
	CRT_SCANLINES = 7,
	CRT_LOTTES = 8,
	CRT_LOTTES_FAST = 9,
	DOT_CLEAR = 10,
	APERTURE_GRILLE = 11,
	SLOT_MASK = 12,
	LCD_GRID = 13,
	PIXEL_GRID = 14,
	COMPOSITE = 15,
	XBR = 16,
	SABR = 17,
	NATURAL_VISION = 18,
	CRT_GEOM = 19,
	CRT_GEOM_CURVED = 20,
	DOT = 21,
	DOT_DIAGONAL = 22,
	DOT_CROSS = 23,
	HQ4X_SMOOTH = 24,
	CARTOON = 25,
	AA = 26,
	QUILEZ = 27,
	ZFAST_LCD = 28,
	LCD1X = 29,
	BLOOM = 30
};

class VideoImageEffect
{
public:
	using Id = ImageEffectId;

	struct EffectDesc
	{
		const char *vShaderFilename;
		const char *fShaderFilename;
		WSize scale;
		bool hasFallback{};
		std::string_view fragmentDefines{};
		// Size the offscreen target to the area the image is drawn in rather
		// than to a fixed multiple of the source. A pattern built per source
		// pixel -- scanlines, a phosphor mask, a grid -- then lands on whole
		// screen pixels. Drawn into a 3x target and scaled to a display that
		// is some non-integer multiple away (256x224 filling a 1080p phone is
		// about 4.2x), the same pattern comes back with uneven line weights
		// and moire. Effects that genuinely multiply pixel count (hq2x,
		// Scale2x, the prescalers) keep their integer scale.
		bool scaleToDisplay{};
	};

	constexpr	VideoImageEffect() = default;
	VideoImageEffect(Gfx::Renderer &r, Id effect, PixelFormat, Gfx::ColorSpace, Gfx::TextureSamplerConfig, WSize size);
	void setImageSize(Gfx::Renderer &r, WSize size, WSize displaySize, Gfx::TextureSamplerConfig);
	void setFormat(Gfx::Renderer &r, PixelFormat, Gfx::ColorSpace, Gfx::TextureSamplerConfig);
	void setSampler(Gfx::TextureSamplerConfig);
	Gfx::Program &program();
	Gfx::Texture &renderTarget();
	void drawRenderTarget(Gfx::RendererCommands &, Gfx::TextureSpan);
	constexpr PixelFormat imageFormat() const { return format; }
	operator bool() const { return (bool)prog; }

private:
	Gfx::ITexQuads quad;
	Gfx::Texture renderTarget_;
	Gfx::Program prog;
	int srcTexelDeltaU{};
	int srcTexelHalfDeltaU{};
	int srcPixelsU{};
	// Size of the target being rasterised into. Only meaningful for an effect
	// that follows the display, which is the only kind that asks for it.
	int targetPixelsU{};
	WSize renderTargetScale{};
	WSize renderTargetImgSize{};
	WSize inputImgSize{1, 1};
	// Size of the area the result is drawn in, in texture orientation; zero
	// until the layer has been placed, which is why the integer scale stays
	// the fallback.
	WSize displayImgSize{};
	bool scaleToDisplay{};
	PixelFormat format;
	Gfx::ColorSpace colorSpace{Gfx::ColorSpace::LINEAR};

	WSize targetImgSize() const;
	void initRenderTargetTexture(Gfx::Renderer &r, Gfx::TextureSamplerConfig);
	void updateProgramUniforms(Gfx::Renderer &r);
	void compile(Gfx::Renderer &r, EffectDesc desc, Gfx::TextureSamplerConfig);
	void compileEffect(Gfx::Renderer &r, EffectDesc desc, bool useFallback);
};

}
