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
#include <span>
#include <array>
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
	BLOOM = 30,
	CRT_LOTTES_FLAT_BLOOM = 31,
	CRT_HYLLIAN = 32,
	DDT = 33,
	XBR_LV2 = 34,
	PIXELLATE = 35,
	SCANLINES_DOLPHIN = 36,
	CALIBRATOR = 37,
	BRIGHTNESS = 38,
	GAMMA = 39,
	SHARPEN = 40,
	FLIP_HORIZONTAL = 41,
	CRT_LOTTES_2018 = 42,
	CRT_NEWPIXIE = 43,
	CRT_NEWPIXIE_FRAME = 44,
	DALTONIZE_PROTANOPIA = 45,
	DALTONIZE_DEUTERANOPIA = 46,
	DALTONIZE_TRITANOPIA = 47,
	DEBAND = 48,
	FILM_GRAIN = 49,
	LUT_TRINITRON_RGB = 50,
	LUT_TRINITRON_COMPOSITE = 51,
	SCANLINES_ABS = 52,
	FXAA = 53,
	SUPER_XBR = 54,
	BICUBIC = 55,
	CATMULL_ROM = 56,
	B_SPLINE = 57,
	HERMITE = 58,
	NTSC_SVIDEO = 59,
	NTSC_COMPOSITE = 60,
	NTSC_RF = 61,
	CRT_TV = 62,
	CRT_TV_SOFT = 63,
	CRT_TV_SHARP = 64,
	CRT_TV_CURVED = 65,
	CRT_TV_CURVED_FLAT = 66
};

// The effects that read the user's CRT adjustments (crtTuning)
constexpr bool isCrtTvEffect(ImageEffectId id)
{
	return id >= ImageEffectId::CRT_TV && id <= ImageEffectId::CRT_TV_CURVED_FLAT;
}

constexpr bool isCurvedCrtTvEffect(ImageEffectId id)
{
	return id == ImageEffectId::CRT_TV_CURVED;
}

class VideoImageEffect
{
public:
	using Id = ImageEffectId;

	// User adjustments a shader can read as `uniform vec3 crtTuning`, each a
	// multiplier where 1 is the effect as designed: glow, scanline / dot
	// pattern strength, screen curvature. Shaders without it ignore it.
	struct Tuning
	{
		float glow{1.f};
		float pattern{1.f};
		float curvature{1.f};
	};
	static constexpr int maxPasses = 5;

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
		// The rest only matter to a pass of a multi-pass effect.
		// A later pass samples this one's output with linear filtering
		// instead of nearest.
		bool linearOutput{};
		// Keep the previous frame's output around, readable as FEEDBACK.
		bool feedback{};
		// An image under shaders/ the pass reads as IMAGE (a colour lookup
		// table, a bezel).
		const char *imageFilename{};
		// Last pass that follows the display only: render it at twice the
		// display size and let the linear-filtered draw average each 2x2 block.
		// A pattern built per source pixel (dots, LCD cells, scanlines) lands
		// 3.6 or 4.8 screen pixels apart on a phone; sampled once per screen
		// pixel, neighbouring dots then come out visibly different. Averaging
		// over the pixel's area evens them out. Not for patterns laid on the
		// screen's own pixels (an aperture-grille mask), which it would blur.
		bool supersample{};
		// The image is a pattern tile, one per source pixel: sampled with
		// REPEAT and trilinear mipmaps so the GPU averages it over each screen
		// pixel's footprint -- the way the overlay LCD grid stays even at any
		// scale. Needs a power-of-two image.
		bool imageTiled{};
	};

	// The passes of one effect, run in order. Each pass reads the previous
	// one's output as TEX; `scale` is relative to that input. Every pass can
	// also read the original frame (ORIG) and the output of any earlier pass
	// (PASS0, PASS1, ...).
	struct ChainDesc
	{
		std::span<const EffectDesc> passes;
	};

	constexpr VideoImageEffect() = default;
	VideoImageEffect(Gfx::Renderer &r, Id effect, PixelFormat, Gfx::ColorSpace, Gfx::TextureSamplerConfig, WSize size);
	void setImageSize(Gfx::Renderer &r, WSize size, WSize displaySize, Gfx::TextureSamplerConfig);
	void setFormat(Gfx::Renderer &r, PixelFormat, Gfx::ColorSpace, Gfx::TextureSamplerConfig);
	void setSampler(Gfx::TextureSamplerConfig);
	void setTuning(Tuning);
	// Output of the last pass
	Gfx::Texture &renderTarget();
	void draw(Gfx::RendererCommands &, Gfx::TextureSpan src);
	constexpr PixelFormat imageFormat() const { return format; }
	operator bool() const { return passCount && (bool)passes[passCount - 1].prog; }

private:
	struct Pass
	{
		Gfx::Program prog;
		// [1] is only made for a feedback pass: the two swap every frame
		Gfx::Texture target[2];
		Gfx::Texture image;
		int srcTexelDeltaU{-1};
		int srcTexelHalfDeltaU{-1};
		int srcPixelsU{-1};
		// Size of the target being rasterised into
		int targetPixelsU{-1};
		int origPixelsU{-1};
		int frameCountU{-1};
		int tuningU{-1};
		int passPixelsU[maxPasses]{-1, -1, -1, -1, -1};
		WSize scale{};
		WSize inputSize{1, 1};
		WSize targetSize{};
		bool scaleToDisplay{};
		bool linearOutput{};
		bool feedback{};
		bool supersample{};
		bool clearHistory{};
		bool usesOrig{};
		bool usesFeedback{};
		bool usesImage{};
		uint8_t passInputs{}; // bit n set: reads PASSn
		uint8_t current{};

		Gfx::Texture &output() { return target[current]; }
	};

	Gfx::ITexQuads quad;
	std::array<Pass, maxPasses> passes{};
	int passCount{};
	WSize inputImgSize{1, 1};
	// Size of the area the result is drawn in, in texture orientation; zero
	// until the layer has been placed, which is why the integer scale stays
	// the fallback.
	WSize displayImgSize{};
	uint32_t frameCount{};
	PixelFormat format;
	Gfx::ColorSpace colorSpace{Gfx::ColorSpace::LINEAR};
	Gfx::TextureSamplerConfig outputSamplerConf{};
	Tuning tuning{};
	bool supersampled{};

	bool followsDisplay() const;
	Gfx::TextureSamplerConfig outputSampler() const;
	void updateSizes();
	void initRenderTargets(Gfx::Renderer &r);
	void updateProgramUniforms(Pass &);
	void compile(Gfx::Renderer &r, ChainDesc desc);
	void compileEffect(Gfx::Renderer &r, Pass &, EffectDesc desc, bool useFallback, int passIdx);
};

}
