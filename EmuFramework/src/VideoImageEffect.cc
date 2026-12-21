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

#include <emuframework/VideoImageEffect.hh>
#include <emuframework/EmuApp.hh>
import imagine;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"VideoImageEffect"};

constexpr VideoImageEffect::EffectDesc directDesc{"direct-v.txt", "direct-f.txt", {1, 1}};

constexpr VideoImageEffect::EffectDesc hq2xDesc{"hq2x-v.txt", "hq2x-f.txt", {2, 2}, true};

constexpr VideoImageEffect::EffectDesc scale2xDesc{"scale2x-v.txt", "scale2x-f.txt", {2, 2}, true};

constexpr VideoImageEffect::EffectDesc prescale2xDesc{"direct-v.txt", "direct-f.txt", {2, 2}};
constexpr VideoImageEffect::EffectDesc prescale3xDesc{"direct-v.txt", "direct-f.txt", {3, 3}};
constexpr VideoImageEffect::EffectDesc prescale4xDesc{"direct-v.txt", "direct-f.txt", {4, 4}};

constexpr VideoImageEffect::EffectDesc sharpBilinearDesc{"filter-v.txt", "sharp-bilinear-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc crtScanlinesDesc{"filter-v.txt", "crt-scanlines-f.txt", {3, 3}, false, {}, true,
	false, false, nullptr, true};
constexpr VideoImageEffect::EffectDesc crtLottesDesc{"filter-v.txt", "crt-lottes-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc crtLottesFastDesc{"filter-v.txt", "crt-lottes-f.txt", {3, 3}, false, "#define CRT_LOTTES_FAST\n", true};

constexpr VideoImageEffect::EffectDesc dotClearDesc{"filter-v.txt", "dot-clear-f.txt", {3, 3}, false, {}, true};

constexpr VideoImageEffect::EffectDesc apertureGrilleDesc{"filter-v.txt", "aperture-grille-f.txt", {3, 3}, false, {}, true};

constexpr VideoImageEffect::EffectDesc slotMaskDesc{"filter-v.txt", "slot-mask-f.txt", {3, 3}, false, {}, true};

constexpr VideoImageEffect::EffectDesc lcdGridDesc{"filter-v.txt", "lcd-grid-f.txt", {4, 4}};

constexpr VideoImageEffect::EffectDesc pixelGridDesc{"filter-v.txt", "pixel-grid-f.txt", {3, 3}};

// Hyllian's xBR: an edge-directed upscaler that writes 2x2 output per source
// pixel, so it keeps the exact integer scale rather than following the display.
constexpr VideoImageEffect::EffectDesc xbrDesc{"xbr-v.txt", "xbr-f.txt", {2, 2}};

// SABR reconstructs a colour for whatever position it is asked about rather
// than writing fixed blocks, so it belongs at display resolution: the edges it
// draws then land on screen pixels instead of being resampled afterwards.
constexpr VideoImageEffect::EffectDesc sabrDesc{"sabr-v.txt", "sabr-f.txt", {3, 3}, false, {}, true};

// Colour correction only -- one sample, no neighbours -- so it runs at the
// source's own resolution and the normal display scaler does the rest.
constexpr VideoImageEffect::EffectDesc naturalVisionDesc{"natural-vision-v.txt", "natural-vision-f.txt", {1, 1}};

// CRT-Geom builds its scanlines and dot mask against the target it draws into,
// so it belongs at display resolution. The two entries share one pair of files;
// only the curvature switch differs, exactly as with CRT Lottes.
constexpr VideoImageEffect::EffectDesc crtGeomDesc{"crt-geom-v.txt", "crt-geom-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc crtGeomCurvedDesc{"crt-geom-v.txt", "crt-geom-f.txt", {3, 3}, false,
	"#define CURVATURE 1.0\n", true};

// From the DraStic / PPSSPP shader pack. All of them work per screen pixel --
// soft dots, LCD grids, edge-directed smoothing evaluated at sub-texel offsets
// -- so they follow the display rather than a fixed multiple of the source.
constexpr VideoImageEffect::EffectDesc dotDesc{.vShaderFilename = "filter-v.txt", .fShaderFilename = "dot-f.txt", .scale = {3, 3},
	.scaleToDisplay = true, .imageFilename = "dot-mask.png", .imageTiled = true};
constexpr VideoImageEffect::EffectDesc dotDiagonalDesc{.vShaderFilename = "filter-v.txt", .fShaderFilename = "dot-f.txt", .scale = {3, 3}, .fragmentDefines = "#define DOT_DIAGONAL\n",
	.scaleToDisplay = true, .imageFilename = "dot-diagonal-mask.png", .imageTiled = true};
constexpr VideoImageEffect::EffectDesc dotCrossDesc{.vShaderFilename = "filter-v.txt", .fShaderFilename = "dot-f.txt", .scale = {3, 3}, .fragmentDefines = "#define DOT_CROSS\n",
	.scaleToDisplay = true, .imageFilename = "dot-cross-mask.png", .imageTiled = true};
constexpr VideoImageEffect::EffectDesc hq4xSmoothDesc{"filter-v.txt", "hq4x-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc cartoonDesc{"filter-v.txt", "cartoon-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc aaDesc{"filter-v.txt", "aa-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc quilezDesc{"filter-v.txt", "quilez-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc zfastLcdDesc{.vShaderFilename = "filter-v.txt", .fShaderFilename = "zfast-lcd-f.txt", .scale = {3, 3},
	.scaleToDisplay = true, .imageFilename = "zfast-lcd-mask.png", .imageTiled = true};
constexpr VideoImageEffect::EffectDesc lcd1xDesc{.vShaderFilename = "filter-v.txt", .fShaderFilename = "lcd1x-f.txt", .scale = {3, 3},
	.scaleToDisplay = true, .imageFilename = "lcd1x-mask.png", .imageTiled = true};
constexpr VideoImageEffect::EffectDesc bloomDesc{"filter-v.txt", "bloom-f.txt", {3, 3}, false, {}, true};

constexpr VideoImageEffect::EffectDesc compositeDesc{"filter-v.txt", "composite-f.txt", {3, 3}, false, {}, true};

// Second shader pack (Dolphin post-processing, ReShade, "simple" filters).
// Colour-only filters run at the source's own resolution like Natural
// Vision; anything that works per screen pixel follows the display.
constexpr VideoImageEffect::EffectDesc crtLottesFlatBloomDesc{"filter-v.txt", "crt-lottes-f.txt", {3, 3}, false,
	"#define CRT_LOTTES_FLAT_BLOOM\n", true};
constexpr VideoImageEffect::EffectDesc crtHyllianDesc{"filter-v.txt", "crt-hyllian-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc ddtDesc{"filter-v.txt", "ddt-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc xbrLv2Desc{"filter-v.txt", "xbr-lv2-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc pixellateDesc{"filter-v.txt", "pixellate-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc scanlinesDolphinDesc{"filter-v.txt", "scanlines-dolphin-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc calibratorDesc{"filter-v.txt", "calibrator-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc brightnessDesc{"filter-v.txt", "brightness-f.txt", {1, 1}};
constexpr VideoImageEffect::EffectDesc gammaDesc{"filter-v.txt", "gamma-f.txt", {1, 1}};
constexpr VideoImageEffect::EffectDesc sharpenDesc{"filter-v.txt", "sharpen-f.txt", {1, 1}};
constexpr VideoImageEffect::EffectDesc flipDesc{"filter-v.txt", "flip-f.txt", {1, 1}};
constexpr VideoImageEffect::EffectDesc crtLottes2018Desc{"filter-v.txt", "crt-lottes-2018-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc daltonizeProtanopiaDesc{"filter-v.txt", "daltonize-f.txt", {1, 1}, false, "#define DALTONIZE_TYPE 0\n"};
constexpr VideoImageEffect::EffectDesc daltonizeDeuteranopiaDesc{"filter-v.txt", "daltonize-f.txt", {1, 1}, false, "#define DALTONIZE_TYPE 1\n"};
constexpr VideoImageEffect::EffectDesc daltonizeTritanopiaDesc{"filter-v.txt", "daltonize-f.txt", {1, 1}, false, "#define DALTONIZE_TYPE 2\n"};
constexpr VideoImageEffect::EffectDesc debandDesc{"filter-v.txt", "deband-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc filmGrainDesc{"filter-v.txt", "film-grain-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc lutTrinitronRgbDesc{"filter-v.txt", "lut-f.txt", {1, 1}, false, {}, false,
	false, false, "lut-trinitron-rgb.png"};
constexpr VideoImageEffect::EffectDesc lutTrinitronCompositeDesc{"filter-v.txt", "lut-f.txt", {1, 1}, false, {}, false,
	false, false, "lut-trinitron-composite.png"};
constexpr VideoImageEffect::EffectDesc scanlinesAbsDesc{.vShaderFilename = "filter-v.txt", .fShaderFilename = "scanlines-abs-f.txt", .scale = {3, 3},
	.scaleToDisplay = true, .imageFilename = "scanlines-abs-mask.png", .imageTiled = true};
// FXAA looks for jagged edges in the picture itself, so it works on the
// source pixels and leaves the upscale to the display filter.
constexpr VideoImageEffect::EffectDesc fxaaDesc{"filter-v.txt", "fxaa-f.txt", {1, 1}};
// Bicubic weights from one 4x4 neighbourhood; the ReShade original splits it
// into an x and a y pass, which gives the same result.
constexpr VideoImageEffect::EffectDesc bicubicDesc{"filter-v.txt", "bicubic-f.txt", {3, 3}, false,
	"#define BICUBIC_B (1.0/3.0)\n#define BICUBIC_C (1.0/3.0)\n", true};
constexpr VideoImageEffect::EffectDesc catmullRomDesc{"filter-v.txt", "bicubic-f.txt", {3, 3}, false,
	"#define BICUBIC_B 0.0\n#define BICUBIC_C 0.5\n", true};
constexpr VideoImageEffect::EffectDesc bSplineDesc{"filter-v.txt", "bicubic-f.txt", {3, 3}, false,
	"#define BICUBIC_B 1.0\n#define BICUBIC_C 0.0\n", true};
constexpr VideoImageEffect::EffectDesc hermiteDesc{"filter-v.txt", "bicubic-f.txt", {3, 3}, false,
	"#define BICUBIC_B 0.0\n#define BICUBIC_C 0.0\n", true};

// CRT TV: one round phosphor dot per source pixel, gaps in both directions,
// modelled on close-ups of a real set. Built per screen pixel, so it follows
// the display; the dot rim is kept at least a screen pixel wide, which keeps
// it even without supersampling.
constexpr VideoImageEffect::EffectDesc crtTvDesc{"filter-v.txt", "crt-tv-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc crtTvSoftDesc{"filter-v.txt", "crt-tv-f.txt", {3, 3}, false, "#define CRT_TV_SOFT\n", true};
constexpr VideoImageEffect::EffectDesc crtTvSharpDesc{"filter-v.txt", "crt-tv-f.txt", {3, 3}, false, "#define CRT_TV_SHARP\n", true};

// Multi-pass effects

// CRT TV curved glow: a wide bright-weighted blur at the source's own
// resolution (horizontal, then vertical) for the halo, then the scanlines,
// curvature and vignette at display resolution, reading the sharp frame as
// ORIG and the halo as TEX.
constexpr VideoImageEffect::EffectDesc crtGlowBlurPasses[]
{
	{"filter-v.txt", "crt-glow-blur-f.txt", {1, 1}, false, "#define BLUR_HORIZONTAL\n", false, true},
	{"filter-v.txt", "crt-glow-blur-f.txt", {1, 1}, false, "#define BLUR_VERTICAL\n", false, true},
};
constexpr VideoImageEffect::EffectDesc crtTvCurvedPasses[]
{
	crtGlowBlurPasses[0],
	crtGlowBlurPasses[1],
	{"filter-v.txt", "crt-curved-f.txt", {3, 3}, false, {}, true},
};
constexpr VideoImageEffect::EffectDesc crtTvCurvedFlatPasses[]
{
	crtGlowBlurPasses[0],
	crtGlowBlurPasses[1],
	{"filter-v.txt", "crt-curved-f.txt", {3, 3}, false, "#define CRT_CURVED_FLAT\n", true},
};

// CRT NewPixie: phosphor persistence (each frame keeps a fading copy of the
// last), a blurred copy for the ghosting, then the CRT itself.
constexpr VideoImageEffect::EffectDesc newPixiePasses[]
{
	{"filter-v.txt", "newpixie-accum-f.txt", {1, 1}, false, {}, false, false, true},
	{"filter-v.txt", "newpixie-blur-f.txt", {3, 3}, false, {}, true, true},
	{"filter-v.txt", "newpixie-f.txt", {3, 3}, false, {}, true},
};
constexpr VideoImageEffect::EffectDesc newPixieFramePasses[]
{
	newPixiePasses[0],
	newPixiePasses[1],
	{"filter-v.txt", "newpixie-f.txt", {3, 3}, false, "#define USE_FRAME\n", true,
		false, false, "crt-newpixie-frame.png"},
};

// Super-xBR: the diagonal sample of every source pixel, then the two
// orthogonal ones at 2x, a deblur at 2x and a Jinc2 resample to the display.
constexpr VideoImageEffect::EffectDesc superXbrPasses[]
{
	{"filter-v.txt", "super-xbr-p0-f.txt", {1, 1}},
	{"filter-v.txt", "super-xbr-p1-f.txt", {2, 2}},
	{"filter-v.txt", "super-xbr-p2-f.txt", {1, 1}},
	{"filter-v.txt", "super-xbr-jinc2-f.txt", {3, 3}, false, {}, true},
};

// NTSC-Adaptive: modulate/demodulate at 4x horizontal resolution, then the
// luma/chroma low-pass filters at display resolution.
#define NTSC_PASSES(quality) \
	{"filter-v.txt", "ntsc-adaptive-p0-f.txt", {4, 1}, false, "#define NTSC_QUALITY " quality "\n", false, true}, \
	{"filter-v.txt", "ntsc-adaptive-p1-f.txt", {3, 3}, false, "#define NTSC_QUALITY " quality "\n", true}
constexpr VideoImageEffect::EffectDesc ntscSvideoPasses[]{NTSC_PASSES("0.0")};
constexpr VideoImageEffect::EffectDesc ntscCompositePasses[]{NTSC_PASSES("1.0")};
constexpr VideoImageEffect::EffectDesc ntscRfPasses[]{NTSC_PASSES("2.0")};
#undef NTSC_PASSES

static constexpr const char *effectName(ImageEffectId id)
{
	switch(id)
	{
		case ImageEffectId::DIRECT: return "Direct";
		case ImageEffectId::HQ2X: return "HQ2X";
		case ImageEffectId::SCALE2X: return "Scale2X";
		case ImageEffectId::PRESCALE2X: return "Prescale 2X";
		case ImageEffectId::PRESCALE3X: return "Prescale 3X";
		case ImageEffectId::PRESCALE4X: return "Prescale 4X";
		case ImageEffectId::SHARP_BILINEAR: return "Sharp Bilinear";
		case ImageEffectId::CRT_SCANLINES: return "CRT Scanlines";
		case ImageEffectId::CRT_LOTTES: return "CRT Lottes";
		case ImageEffectId::CRT_LOTTES_FAST: return "CRT Lottes Fast";
		case ImageEffectId::DOT_CLEAR: return "Dot Clear";
		case ImageEffectId::APERTURE_GRILLE: return "Aperture Grille";
		case ImageEffectId::SLOT_MASK: return "Slot Mask";
		case ImageEffectId::LCD_GRID: return "LCD Grid";
		case ImageEffectId::PIXEL_GRID: return "Pixel Grid";
		case ImageEffectId::COMPOSITE: return "Composite";
		case ImageEffectId::XBR: return "xBR";
		case ImageEffectId::SABR: return "SABR";
		case ImageEffectId::NATURAL_VISION: return "Natural Vision";
		case ImageEffectId::CRT_GEOM: return "CRT-Geom";
		case ImageEffectId::CRT_GEOM_CURVED: return "CRT-Geom Curved";
		case ImageEffectId::DOT: return "Dot";
		case ImageEffectId::DOT_DIAGONAL: return "Dot Diagonal";
		case ImageEffectId::DOT_CROSS: return "Dot Cross";
		case ImageEffectId::HQ4X_SMOOTH: return "4xHQ";
		case ImageEffectId::CARTOON: return "Cartoon";
		case ImageEffectId::AA: return "AA 4.0";
		case ImageEffectId::QUILEZ: return "Quilez";
		case ImageEffectId::ZFAST_LCD: return "zfast LCD";
		case ImageEffectId::LCD1X: return "LCD1x";
		case ImageEffectId::BLOOM: return "Bloom";
		case ImageEffectId::CRT_LOTTES_FLAT_BLOOM: return "CRT Lottes Flat Bloom";
		case ImageEffectId::CRT_HYLLIAN: return "CRT Hyllian";
		case ImageEffectId::DDT: return "DDT";
		case ImageEffectId::XBR_LV2: return "xBR-lv2";
		case ImageEffectId::PIXELLATE: return "Pixellate";
		case ImageEffectId::SCANLINES_DOLPHIN: return "Scanlines (Dolphin)";
		case ImageEffectId::CALIBRATOR: return "Cccalibrator";
		case ImageEffectId::BRIGHTNESS: return "Brightness";
		case ImageEffectId::GAMMA: return "Gamma";
		case ImageEffectId::SHARPEN: return "Sharpen";
		case ImageEffectId::FLIP_HORIZONTAL: return "Flip Horizontal";
		case ImageEffectId::CRT_LOTTES_2018: return "CRT Lottes 2018";
		case ImageEffectId::CRT_NEWPIXIE: return "CRT NewPixie";
		case ImageEffectId::CRT_NEWPIXIE_FRAME: return "CRT NewPixie Frame";
		case ImageEffectId::DALTONIZE_PROTANOPIA: return "Daltonize Protanopia";
		case ImageEffectId::DALTONIZE_DEUTERANOPIA: return "Daltonize Deuteranopia";
		case ImageEffectId::DALTONIZE_TRITANOPIA: return "Daltonize Tritanopia";
		case ImageEffectId::DEBAND: return "Deband";
		case ImageEffectId::FILM_GRAIN: return "Film Grain";
		case ImageEffectId::LUT_TRINITRON_RGB: return "LUT Trinitron RGB";
		case ImageEffectId::LUT_TRINITRON_COMPOSITE: return "LUT Trinitron Composite";
		case ImageEffectId::SCANLINES_ABS: return "Scanlines Abs";
		case ImageEffectId::FXAA: return "FXAA";
		case ImageEffectId::SUPER_XBR: return "Super-xBR";
		case ImageEffectId::BICUBIC: return "Bicubic";
		case ImageEffectId::CATMULL_ROM: return "Catmull-Rom";
		case ImageEffectId::B_SPLINE: return "B-Spline";
		case ImageEffectId::HERMITE: return "Hermite";
		case ImageEffectId::NTSC_SVIDEO: return "NTSC S-Video";
		case ImageEffectId::NTSC_COMPOSITE: return "NTSC Composite";
		case ImageEffectId::NTSC_RF: return "NTSC RF";
		case ImageEffectId::CRT_TV: return "CRT TV";
		case ImageEffectId::CRT_TV_SOFT: return "CRT TV Soft";
		case ImageEffectId::CRT_TV_SHARP: return "CRT TV Sharp";
		case ImageEffectId::CRT_TV_CURVED: return "CRT TV Curved Glow";
		case ImageEffectId::CRT_TV_CURVED_FLAT: return "CRT TV Flat Glow";
	}
	return nullptr;
}

static constexpr VideoImageEffect::ChainDesc single(const VideoImageEffect::EffectDesc &desc)
{
	return {std::span{&desc, 1}};
}

static constexpr VideoImageEffect::ChainDesc effectDesc(ImageEffectId id)
{
	switch(id)
	{
		case ImageEffectId::DIRECT: return single(directDesc);
		case ImageEffectId::HQ2X: return single(hq2xDesc);
		case ImageEffectId::SCALE2X: return single(scale2xDesc);
		case ImageEffectId::PRESCALE2X: return single(prescale2xDesc);
		case ImageEffectId::PRESCALE3X: return single(prescale3xDesc);
		case ImageEffectId::PRESCALE4X: return single(prescale4xDesc);
		case ImageEffectId::SHARP_BILINEAR: return single(sharpBilinearDesc);
		case ImageEffectId::CRT_SCANLINES: return single(crtScanlinesDesc);
		case ImageEffectId::CRT_LOTTES: return single(crtLottesDesc);
		case ImageEffectId::CRT_LOTTES_FAST: return single(crtLottesFastDesc);
		case ImageEffectId::DOT_CLEAR: return single(dotClearDesc);
		case ImageEffectId::APERTURE_GRILLE: return single(apertureGrilleDesc);
		case ImageEffectId::SLOT_MASK: return single(slotMaskDesc);
		case ImageEffectId::LCD_GRID: return single(lcdGridDesc);
		case ImageEffectId::PIXEL_GRID: return single(pixelGridDesc);
		case ImageEffectId::COMPOSITE: return single(compositeDesc);
		case ImageEffectId::XBR: return single(xbrDesc);
		case ImageEffectId::SABR: return single(sabrDesc);
		case ImageEffectId::NATURAL_VISION: return single(naturalVisionDesc);
		case ImageEffectId::CRT_GEOM: return single(crtGeomDesc);
		case ImageEffectId::CRT_GEOM_CURVED: return single(crtGeomCurvedDesc);
		case ImageEffectId::DOT: return single(dotDesc);
		case ImageEffectId::DOT_DIAGONAL: return single(dotDiagonalDesc);
		case ImageEffectId::DOT_CROSS: return single(dotCrossDesc);
		case ImageEffectId::HQ4X_SMOOTH: return single(hq4xSmoothDesc);
		case ImageEffectId::CARTOON: return single(cartoonDesc);
		case ImageEffectId::AA: return single(aaDesc);
		case ImageEffectId::QUILEZ: return single(quilezDesc);
		case ImageEffectId::ZFAST_LCD: return single(zfastLcdDesc);
		case ImageEffectId::LCD1X: return single(lcd1xDesc);
		case ImageEffectId::BLOOM: return single(bloomDesc);
		case ImageEffectId::CRT_LOTTES_FLAT_BLOOM: return single(crtLottesFlatBloomDesc);
		case ImageEffectId::CRT_HYLLIAN: return single(crtHyllianDesc);
		case ImageEffectId::DDT: return single(ddtDesc);
		case ImageEffectId::XBR_LV2: return single(xbrLv2Desc);
		case ImageEffectId::PIXELLATE: return single(pixellateDesc);
		case ImageEffectId::SCANLINES_DOLPHIN: return single(scanlinesDolphinDesc);
		case ImageEffectId::CALIBRATOR: return single(calibratorDesc);
		case ImageEffectId::BRIGHTNESS: return single(brightnessDesc);
		case ImageEffectId::GAMMA: return single(gammaDesc);
		case ImageEffectId::SHARPEN: return single(sharpenDesc);
		case ImageEffectId::FLIP_HORIZONTAL: return single(flipDesc);
		case ImageEffectId::CRT_LOTTES_2018: return single(crtLottes2018Desc);
		case ImageEffectId::CRT_NEWPIXIE: return {newPixiePasses};
		case ImageEffectId::CRT_NEWPIXIE_FRAME: return {newPixieFramePasses};
		case ImageEffectId::DALTONIZE_PROTANOPIA: return single(daltonizeProtanopiaDesc);
		case ImageEffectId::DALTONIZE_DEUTERANOPIA: return single(daltonizeDeuteranopiaDesc);
		case ImageEffectId::DALTONIZE_TRITANOPIA: return single(daltonizeTritanopiaDesc);
		case ImageEffectId::DEBAND: return single(debandDesc);
		case ImageEffectId::FILM_GRAIN: return single(filmGrainDesc);
		case ImageEffectId::LUT_TRINITRON_RGB: return single(lutTrinitronRgbDesc);
		case ImageEffectId::LUT_TRINITRON_COMPOSITE: return single(lutTrinitronCompositeDesc);
		case ImageEffectId::SCANLINES_ABS: return single(scanlinesAbsDesc);
		case ImageEffectId::FXAA: return single(fxaaDesc);
		case ImageEffectId::SUPER_XBR: return {superXbrPasses};
		case ImageEffectId::BICUBIC: return single(bicubicDesc);
		case ImageEffectId::CATMULL_ROM: return single(catmullRomDesc);
		case ImageEffectId::B_SPLINE: return single(bSplineDesc);
		case ImageEffectId::HERMITE: return single(hermiteDesc);
		case ImageEffectId::NTSC_SVIDEO: return {ntscSvideoPasses};
		case ImageEffectId::NTSC_COMPOSITE: return {ntscCompositePasses};
		case ImageEffectId::NTSC_RF: return {ntscRfPasses};
		case ImageEffectId::CRT_TV: return single(crtTvDesc);
		case ImageEffectId::CRT_TV_SOFT: return single(crtTvSoftDesc);
		case ImageEffectId::CRT_TV_SHARP: return single(crtTvSharpDesc);
		case ImageEffectId::CRT_TV_CURVED: return {crtTvCurvedPasses};
		case ImageEffectId::CRT_TV_CURVED_FLAT: return {crtTvCurvedFlatPasses};
	}
	return {};
}

static Gfx::Shader makeEffectVertexShader(Gfx::Renderer &r, std::string_view src)
{
	std::string_view posDefs =
		"#define POS pos\n"
		"in vec4 pos;\n";
	std::string_view shaderSrc[]
	{
		posDefs,
		src
	};
	return r.makeCompatShader(shaderSrc, Gfx::ShaderType::VERTEX);
}

static Gfx::Shader makeEffectFragmentShader(Gfx::Renderer &r, std::string_view src, std::string_view defines)
{
	std::string_view shaderSrc[]
	{
		"#define TEXTURE texture\n",
		"uniform sampler2D TEX;\n",
		defines,
		src
	};
	return r.makeCompatShader(shaderSrc, Gfx::ShaderType::FRAGMENT);
}

static PixelFormat effectFormat(PixelFormat format, Gfx::ColorSpace colSpace)
{
	assume(format);
	if(colSpace == Gfx::ColorSpace::SRGB)
	{
		return PixelFmtRGBA8888;
	}
	return format;
}

// Texture units of the extra inputs a pass may read besides TEX (unit 0)
constexpr int origUnit = 1;
constexpr int feedbackUnit = 2;
constexpr int imageUnit = 3;
constexpr int passUnit0 = 4;
constexpr int maxPassInputs = 4; // PASS0-PASS3, keeping within the 8 units GLES2 guarantees
// Shaders animate from it; wrapping at a power of two keeps the even/odd frame
// alternation intact and the value exact in a float.
constexpr uint32_t frameCountWrap = 1u << 20;

VideoImageEffect::VideoImageEffect(Gfx::Renderer &r, Id effect, PixelFormat fmt, Gfx::ColorSpace colSpace,
	Gfx::TextureSamplerConfig samplerConf, WSize size):
		quad{r.mainTask, {.size = 1}},
		inputImgSize{size == WSize{} ? WSize{1, 1} : size}, format{effectFormat(fmt, colSpace)}, colorSpace{colSpace},
		outputSamplerConf{samplerConf}
{
	quad.write(0, {.bounds = {{-1, -1}, {1, 1}}});
	log.info("compiling effect:{}", effectName(effect));
	compile(r, effectDesc(effect));
}

// A supersampled result is drawn at exactly half its size, where linear
// filtering averages each 2x2 block; nearest would just pick one sample.
Gfx::TextureSamplerConfig VideoImageEffect::outputSampler() const
{
	return supersampled ? Gfx::SamplerConfigs::noMipClamp : outputSamplerConf;
}

bool VideoImageEffect::followsDisplay() const
{
	for(int i = 0; i < passCount; i++)
	{
		if(passes[i].scaleToDisplay)
			return true;
	}
	return false;
}

// Where each pass's output actually gets rasterised. For a pattern effect
// that's one texel per screen pixel, so nothing resamples the pattern on the
// way to the display; for an upscaler it stays the exact integer multiple the
// algorithm writes.
void VideoImageEffect::updateSizes()
{
	WSize input = inputImgSize;
	supersampled = false;
	for(int i = 0; i < passCount; i++)
	{
		auto &p = passes[i];
		p.inputSize = input;
		if(p.scaleToDisplay && displayImgSize.x > 0 && displayImgSize.y > 0)
		{
			// Never below the emulated image: a window smaller than it would
			// throw away detail before the effect ever sees it. An earlier
			// pass's oversized intermediate (NTSC's 4x width) doesn't count.
			p.targetSize = {std::max(displayImgSize.x, inputImgSize.x), std::max(displayImgSize.y, inputImgSize.y)};
			// Twice the display, unless that would outgrow what every GPU
			// in use takes as a texture
			constexpr int maxSupersampledSize = 4096;
			if(p.supersample && i == passCount - 1 && p.targetSize.x * 2 <= maxSupersampledSize
				&& p.targetSize.y * 2 <= maxSupersampledSize)
			{
				p.targetSize = {p.targetSize.x * 2, p.targetSize.y * 2};
				supersampled = true;
			}
		}
		else
		{
			p.targetSize = {input.x * p.scale.x, input.y * p.scale.y};
		}
		input = p.targetSize;
	}
}

void VideoImageEffect::initRenderTargets(Gfx::Renderer &r)
{
	updateSizes();
	for(int i = 0; i < passCount; i++)
	{
		auto &p = passes[i];
		bool isLast = i == passCount - 1;
		// Intermediate results keep full precision and an alpha channel
		// whatever the frame's own format; the last pass writes what the
		// layer displays.
		PixmapDesc pix{p.targetSize, isLast ? format : PixelFmtRGBA8888};
		auto passColorSpace = isLast ? colorSpace : Gfx::ColorSpace::LINEAR;
		auto samplerConf = isLast ? outputSampler() :
			p.linearOutput ? Gfx::SamplerConfigs::noMipClamp : Gfx::SamplerConfigs::noLinearNoMipClamp;
		for(int t = 0; t < (p.feedback ? 2 : 1); t++)
		{
			auto &tex = p.target[t];
			if(!tex)
			{
				Gfx::TextureConfig conf{pix, samplerConf};
				conf.colorSpace = passColorSpace;
				tex = r.makeTexture(conf);
			}
			else
			{
				tex.setFormat(pix, 1, passColorSpace, samplerConf);
			}
		}
		if(p.feedback)
			p.clearHistory = true;
	}
}

void VideoImageEffect::compile(Gfx::Renderer &r, ChainDesc desc)
{
	if(*this)
		return; // already compiled
	if(desc.passes.empty() || desc.passes.size() > maxPasses) [[unlikely]]
	{
		log.error("invalid effect descriptor");
		return;
	}
	passCount = desc.passes.size();
	for(int i = 0; i < passCount; i++)
	{
		auto &d = desc.passes[i];
		auto &p = passes[i];
		p.scale = d.scale;
		p.scaleToDisplay = d.scaleToDisplay;
		p.linearOutput = d.linearOutput;
		p.feedback = d.feedback && i != passCount - 1; // the layer holds on to the last target
		p.supersample = d.supersample;
	}
	initRenderTargets(r);
	for(int i = 0; i < passCount; i++)
	{
		auto &d = desc.passes[i];
		auto &p = passes[i];
		if(d.imageFilename)
		{
			try
			{
				Data::PixmapReader reader{r.appContext()};
				auto img = reader.loadAsset(IG::format<FS::PathString>("shaders/{}", d.imageFilename).c_str(),
					{.premultiplyAlpha = false});
				if(img)
				{
					if(d.imageTiled)
					{
						Gfx::TextureSamplerConfig conf{.debugLabel = "EffectPatternTile"};
						conf.setWrapMode(Gfx::WrapMode::REPEAT);
						p.image = r.makeTexture(img, conf, true);
					}
					else
					{
						p.image = r.makeTexture(img, Gfx::SamplerConfigs::noMipClamp, false);
					}
				}
				else
					log.error("error loading effect image:{}", d.imageFilename);
			}
			catch(std::exception &err)
			{
				log.error("error loading effect image:{} ({})", d.imageFilename, err.what());
			}
		}
		try
		{
			compileEffect(r, p, d, false, i);
		}
		catch(std::exception &err)
		{
			if(!d.hasFallback)
			{
				EmuApp::get(r.appContext()).postErrorMessage(5, err.what());
				passCount = 0;
				return;
			}
			try
			{
				compileEffect(r, p, d, true, i);
				log.info("compiled fallback version of effect");
			}
			catch(std::exception &fallbackErr)
			{
				auto &app = EmuApp::get(r.appContext());
				app.postErrorMessage(5, std::format("{}, {}", err.what(), fallbackErr.what()));
				passCount = 0;
				return;
			}
		}
	}
}

void VideoImageEffect::compileEffect(Gfx::Renderer &r, Pass &p, EffectDesc desc, bool useFallback, int passIdx)
{
	auto ctx = r.appContext();
	const char *fallbackStr = useFallback ? "fallback-" : "";
	auto releaseShaderCompiler = scopeGuard([&](){ r.autoReleaseShaderCompiler(); });

	auto vShader = makeEffectVertexShader(r,
		ctx.openAsset(IG::format<FS::PathString>("shaders/{}{}", fallbackStr, desc.vShaderFilename),
		{.accessHint = IOAccessHint::All}).buffer().stringView());
	if(!vShader)
	{
		throw std::runtime_error{"GPU 拒绝该着色器（顶点着色器编译失败）"};
	}

	auto fShader = makeEffectFragmentShader(r,
		ctx.openAsset(IG::format<FS::PathString>("shaders/{}{}", fallbackStr, desc.fShaderFilename),
		{.accessHint = IOAccessHint::All}).buffer().stringView(), desc.fragmentDefines);
	if(!fShader)
	{
		throw std::runtime_error{"GPU 拒绝该着色器（片元着色器编译失败）"};
	}
	int origU = -1, feedbackU = -1, imageU = -1;
	int passU[maxPassInputs]{-1, -1, -1, -1};
	Gfx::UniformLocationDesc uniformDescs[]
	{
		{"srcTexelDelta", &p.srcTexelDeltaU},
		{"srcTexelHalfDelta", &p.srcTexelHalfDeltaU},
		{"srcPixels", &p.srcPixelsU},
		{"targetPixels", &p.targetPixelsU},
		{"origPixels", &p.origPixelsU},
		{"frameCount", &p.frameCountU},
		{"crtTuning", &p.tuningU},
		{"ORIG", &origU},
		{"FEEDBACK", &feedbackU},
		{"IMAGE", &imageU},
		{"PASS0", &passU[0]},
		{"PASS1", &passU[1]},
		{"PASS2", &passU[2]},
		{"PASS3", &passU[3]},
		{"pass0Pixels", &p.passPixelsU[0]},
		{"pass1Pixels", &p.passPixelsU[1]},
		{"pass2Pixels", &p.passPixelsU[2]},
		{"pass3Pixels", &p.passPixelsU[3]},
	};
	p.prog = {r.task(), vShader, fShader, {.hasTexture = true}, uniformDescs};
	if(!p.prog)
	{
		throw std::runtime_error{"GPU 拒绝该着色器（链接失败）"};
	}
	p.usesOrig = origU != -1;
	p.usesFeedback = feedbackU != -1 && p.feedback;
	p.usesImage = imageU != -1 && p.image;
	if(origU != -1)
		p.prog.uniform(origU, origUnit);
	if(feedbackU != -1)
		p.prog.uniform(feedbackU, feedbackUnit);
	if(imageU != -1)
		p.prog.uniform(imageU, imageUnit);
	p.passInputs = 0;
	for(int n = 0; n < maxPassInputs; n++)
	{
		if(passU[n] == -1)
			continue;
		if(n >= passIdx)
		{
			log.error("pass {} reads PASS{}, which hasn't run yet", passIdx, n);
			continue;
		}
		p.prog.uniform(passU[n], passUnit0 + n);
		p.passInputs |= 1 << n;
	}
	updateProgramUniforms(p);
}

void VideoImageEffect::updateProgramUniforms(Pass &p)
{
	auto &prog = p.prog;
	auto in = p.inputSize;
	if(p.srcTexelDeltaU != -1)
		prog.uniform(p.srcTexelDeltaU, 1.0f / (float)in.x, 1.0f / (float)in.y);
	if(p.srcTexelHalfDeltaU != -1)
		prog.uniform(p.srcTexelHalfDeltaU, 0.5f * (1.0f / (float)in.x), 0.5f * (1.0f / (float)in.y));
	if(p.srcPixelsU != -1)
		prog.uniform(p.srcPixelsU, (float)in.x, (float)in.y);
	if(p.targetPixelsU != -1)
		prog.uniform(p.targetPixelsU, (float)p.targetSize.x, (float)p.targetSize.y);
	if(p.tuningU != -1)
		prog.uniform(p.tuningU, tuning.glow, tuning.pattern, tuning.curvature);
	if(p.origPixelsU != -1)
		prog.uniform(p.origPixelsU, (float)inputImgSize.x, (float)inputImgSize.y);
	for(int n = 0; n < maxPassInputs && n < passCount; n++)
	{
		if(p.passPixelsU[n] != -1)
			prog.uniform(p.passPixelsU[n], (float)passes[n].targetSize.x, (float)passes[n].targetSize.y);
	}
}

void VideoImageEffect::setImageSize(Gfx::Renderer &r, WSize size, WSize displaySize,
	Gfx::TextureSamplerConfig samplerConf)
{
	if(size == WSize{0, 0})
		return;
	outputSamplerConf = samplerConf;
	bool sizeChanged = inputImgSize != size;
	// Only matters for an effect that follows the display, and only if it
	// would actually change the target: re-formatting the texture is a
	// round trip to the render thread, and place() runs on every layout pass.
	bool displayChanged = followsDisplay() && displayImgSize != displaySize;
	if(!sizeChanged && !displayChanged)
		return;
	inputImgSize = size;
	displayImgSize = displaySize;
	initRenderTargets(r);
	// After the targets are resized, so targetPixels reports the new ones
	for(int i = 0; i < passCount; i++)
	{
		if(passes[i].prog)
			updateProgramUniforms(passes[i]);
	}
}

void VideoImageEffect::setFormat(Gfx::Renderer &r, PixelFormat fmt, Gfx::ColorSpace colSpace, Gfx::TextureSamplerConfig samplerConf)
{
	fmt = effectFormat(fmt, colSpace);
	outputSamplerConf = samplerConf;
	if(format == fmt && colorSpace == colSpace)
		return;
	format = fmt;
	colorSpace = colSpace;
	if(passCount)
		initRenderTargets(r);
}

Gfx::Texture &VideoImageEffect::renderTarget()
{
	return passes[passCount ? passCount - 1 : 0].output();
}

void VideoImageEffect::draw(Gfx::RendererCommands &cmds, Gfx::TextureSpan src)
{
	Gfx::TextureSpan input = src;
	for(int i = 0; i < passCount; i++)
	{
		auto &p = passes[i];
		if(p.feedback)
		{
			// Write over the older of the two; the newer is last frame's
			p.current ^= 1;
			if(p.clearHistory)
			{
				cmds.setRenderTarget(p.target[p.current ^ 1]);
				cmds.clear();
				p.clearHistory = false;
			}
		}
		cmds.setProgram(p.prog);
		if(p.frameCountU != -1)
			cmds.uniform(p.frameCountU, float(frameCount % frameCountWrap));
		if(p.usesOrig)
			cmds.set(src, origUnit);
		if(p.usesFeedback)
			cmds.set(p.target[p.current ^ 1].binding(), feedbackUnit);
		if(p.usesImage)
			cmds.set(p.image.binding(), imageUnit);
		for(int n = 0; n < maxPassInputs; n++)
		{
			if(p.passInputs & (1 << n))
				cmds.set(passes[n].output().binding(), passUnit0 + n);
		}
		cmds.setRenderTarget(p.output());
		cmds.clear();
		cmds.setViewport(p.targetSize);
		cmds.set(input);
		cmds.drawQuad(quad, 0);
		// Don't leave a texture that a later pass renders into bound to a unit
		if(p.usesFeedback)
			cmds.set(Gfx::TextureBinding{}, feedbackUnit);
		for(int n = 0; n < maxPassInputs; n++)
		{
			if(p.passInputs & (1 << n))
				cmds.set(Gfx::TextureBinding{}, passUnit0 + n);
		}
		input = p.output();
	}
	frameCount++;
}

void VideoImageEffect::setTuning(Tuning t)
{
	tuning = t;
	for(int i = 0; i < passCount; i++)
	{
		if(passes[i].prog && passes[i].tuningU != -1)
			updateProgramUniforms(passes[i]);
	}
}

void VideoImageEffect::setSampler(Gfx::TextureSamplerConfig samplerConf)
{
	outputSamplerConf = samplerConf;
	if(passCount)
		renderTarget().setSampler(outputSampler());
}

}
