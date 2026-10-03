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
constexpr VideoImageEffect::EffectDesc crtScanlinesDesc{"filter-v.txt", "crt-scanlines-f.txt", {3, 3}, false, {}, true};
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
constexpr VideoImageEffect::EffectDesc dotDesc{"filter-v.txt", "dot-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc dotDiagonalDesc{"filter-v.txt", "dot-f.txt", {3, 3}, false, "#define DOT_DIAGONAL\n", true};
constexpr VideoImageEffect::EffectDesc dotCrossDesc{"filter-v.txt", "dot-f.txt", {3, 3}, false, "#define DOT_CROSS\n", true};
constexpr VideoImageEffect::EffectDesc hq4xSmoothDesc{"filter-v.txt", "hq4x-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc cartoonDesc{"filter-v.txt", "cartoon-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc aaDesc{"filter-v.txt", "aa-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc quilezDesc{"filter-v.txt", "quilez-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc zfastLcdDesc{"filter-v.txt", "zfast-lcd-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc lcd1xDesc{"filter-v.txt", "lcd1x-f.txt", {3, 3}, false, {}, true};
constexpr VideoImageEffect::EffectDesc bloomDesc{"filter-v.txt", "bloom-f.txt", {3, 3}, false, {}, true};

constexpr VideoImageEffect::EffectDesc compositeDesc{"filter-v.txt", "composite-f.txt", {3, 3}, false, {}, true};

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
	}
	return nullptr;
}

static constexpr VideoImageEffect::EffectDesc effectDesc(ImageEffectId id)
{
	switch(id)
	{
		case ImageEffectId::DIRECT: return directDesc;
		case ImageEffectId::HQ2X: return hq2xDesc;
		case ImageEffectId::SCALE2X: return scale2xDesc;
		case ImageEffectId::PRESCALE2X: return prescale2xDesc;
		case ImageEffectId::PRESCALE3X: return prescale3xDesc;
		case ImageEffectId::PRESCALE4X: return prescale4xDesc;
		case ImageEffectId::SHARP_BILINEAR: return sharpBilinearDesc;
		case ImageEffectId::CRT_SCANLINES: return crtScanlinesDesc;
		case ImageEffectId::CRT_LOTTES: return crtLottesDesc;
		case ImageEffectId::CRT_LOTTES_FAST: return crtLottesFastDesc;
		case ImageEffectId::DOT_CLEAR: return dotClearDesc;
		case ImageEffectId::APERTURE_GRILLE: return apertureGrilleDesc;
		case ImageEffectId::SLOT_MASK: return slotMaskDesc;
		case ImageEffectId::LCD_GRID: return lcdGridDesc;
		case ImageEffectId::PIXEL_GRID: return pixelGridDesc;
		case ImageEffectId::COMPOSITE: return compositeDesc;
		case ImageEffectId::XBR: return xbrDesc;
		case ImageEffectId::SABR: return sabrDesc;
		case ImageEffectId::NATURAL_VISION: return naturalVisionDesc;
		case ImageEffectId::CRT_GEOM: return crtGeomDesc;
		case ImageEffectId::CRT_GEOM_CURVED: return crtGeomCurvedDesc;
		case ImageEffectId::DOT: return dotDesc;
		case ImageEffectId::DOT_DIAGONAL: return dotDiagonalDesc;
		case ImageEffectId::DOT_CROSS: return dotCrossDesc;
		case ImageEffectId::HQ4X_SMOOTH: return hq4xSmoothDesc;
		case ImageEffectId::CARTOON: return cartoonDesc;
		case ImageEffectId::AA: return aaDesc;
		case ImageEffectId::QUILEZ: return quilezDesc;
		case ImageEffectId::ZFAST_LCD: return zfastLcdDesc;
		case ImageEffectId::LCD1X: return lcd1xDesc;
		case ImageEffectId::BLOOM: return bloomDesc;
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

VideoImageEffect::VideoImageEffect(Gfx::Renderer &r, Id effect, PixelFormat fmt, Gfx::ColorSpace colSpace,
	Gfx::TextureSamplerConfig samplerConf, WSize size):
		quad{r.mainTask, {.size = 1}},
		inputImgSize{size == WSize{} ? WSize{1, 1} : size}, format{effectFormat(fmt, colSpace)}, colorSpace{colSpace}
{
	quad.write(0, {.bounds = {{-1, -1}, {1, 1}}});
	log.info("compiling effect:{}", effectName(effect));
	compile(r, effectDesc(effect), samplerConf);
}

// Where the effect's output actually gets rasterised. For a pattern effect
// that's one texel per screen pixel, so nothing resamples the pattern on the
// way to the display; for an upscaler it stays the exact integer multiple the
// algorithm writes.
WSize VideoImageEffect::targetImgSize() const
{
	if(scaleToDisplay && displayImgSize.x > 0 && displayImgSize.y > 0)
	{
		// Never below the source: a window smaller than the emulated image
		// would throw away detail before the effect ever sees it.
		return {std::max(displayImgSize.x, inputImgSize.x),
			std::max(displayImgSize.y, inputImgSize.y)};
	}
	return {inputImgSize.x * renderTargetScale.x, inputImgSize.y * renderTargetScale.y};
}

void VideoImageEffect::initRenderTargetTexture(Gfx::Renderer &r, Gfx::TextureSamplerConfig samplerConf)
{
	if(!renderTargetScale.x)
		return;
	renderTargetImgSize = targetImgSize();
	PixmapDesc renderPix{renderTargetImgSize, format};
	if(!renderTarget_)
	{
		Gfx::TextureConfig conf{renderPix, samplerConf};
		conf.colorSpace = colorSpace;
		renderTarget_ = r.makeTexture(conf);
	}
	else
		renderTarget_.setFormat(renderPix, 1, colorSpace, samplerConf);
}

void VideoImageEffect::compile(Gfx::Renderer &r, EffectDesc desc, Gfx::TextureSamplerConfig samplerConf)
{
	if(program())
		return; // already compiled
	if(!desc.scale.x) [[unlikely]]
	{
		log.error("invalid effect descriptor");
		return;
	}
	renderTargetScale = desc.scale;
	scaleToDisplay = desc.scaleToDisplay;
	initRenderTargetTexture(r, samplerConf);
	try
	{
		compileEffect(r, desc, false);
	}
	catch(std::exception &err)
	{
		if(!desc.hasFallback)
		{
			EmuApp::get(r.appContext()).postErrorMessage(5, err.what());
			return;
		}
		try
		{
			compileEffect(r, desc, true);
			log.info("compiled fallback version of effect");
		}
		catch(std::exception &fallbackErr)
		{
			auto &app = EmuApp::get(r.appContext());
			app.postErrorMessage(5, std::format("{}, {}", err.what(), fallbackErr.what()));
			return;
		}
	}
}

void VideoImageEffect::compileEffect(Gfx::Renderer &r, EffectDesc desc, bool useFallback)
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
	Gfx::UniformLocationDesc uniformDescs[]
	{
		{"srcTexelDelta", &srcTexelDeltaU},
		{"srcTexelHalfDelta", &srcTexelHalfDeltaU},
		{"srcPixels", &srcPixelsU},
		{"targetPixels", &targetPixelsU},
	};
	prog = {r.task(), vShader, fShader, {.hasTexture = true}, uniformDescs};
	if(!prog)
	{
		throw std::runtime_error{"GPU 拒绝该着色器（链接失败）"};
	}
	updateProgramUniforms(r);
}

void VideoImageEffect::updateProgramUniforms(Gfx::Renderer&)
{
	if(srcTexelDeltaU != -1)
		prog.uniform(srcTexelDeltaU, 1.0f / (float)inputImgSize.x, 1.0f / (float)inputImgSize.y);
	if(srcTexelHalfDeltaU != -1)
		prog.uniform(srcTexelHalfDeltaU, 0.5f * (1.0f / (float)inputImgSize.x), 0.5f * (1.0f / (float)inputImgSize.y));
	if(srcPixelsU != -1)
		prog.uniform(srcPixelsU, (float)inputImgSize.x, (float)inputImgSize.y);
	if(targetPixelsU != -1)
		prog.uniform(targetPixelsU, (float)renderTargetImgSize.x, (float)renderTargetImgSize.y);
}

void VideoImageEffect::setImageSize(Gfx::Renderer &r, WSize size, WSize displaySize,
	Gfx::TextureSamplerConfig samplerConf)
{
	if(size == WSize{0, 0})
		return;
	bool sizeChanged = inputImgSize != size;
	// Only matters for an effect that follows the display, and only if it
	// would actually change the target: re-formatting the texture is a
	// round trip to the render thread, and place() runs on every layout pass.
	bool displayChanged = scaleToDisplay && displayImgSize != displaySize;
	if(!sizeChanged && !displayChanged)
		return;
	inputImgSize = size;
	displayImgSize = displaySize;
	initRenderTargetTexture(r, samplerConf);
	// After the target is resized, so targetPixels reports the new one
	if(program())
		updateProgramUniforms(r);
}

void VideoImageEffect::setFormat(Gfx::Renderer &r, PixelFormat fmt, Gfx::ColorSpace colSpace, Gfx::TextureSamplerConfig samplerConf)
{
	fmt = effectFormat(fmt, colSpace);
	if(format == fmt && colorSpace == colSpace)
		return;
	format = fmt;
	colorSpace = colSpace;
	initRenderTargetTexture(r, samplerConf);
}

Gfx::Program &VideoImageEffect::program()
{
	return prog;
}

Gfx::Texture &VideoImageEffect::renderTarget()
{
	return renderTarget_;
}

void VideoImageEffect::drawRenderTarget(Gfx::RendererCommands &cmds, Gfx::TextureSpan texSpan)
{
	cmds.setViewport(renderTargetImgSize);
	cmds.set(texSpan);
	cmds.drawQuad(quad, 0);
}

void VideoImageEffect::setSampler(Gfx::TextureSamplerConfig samplerConf)
{
	renderTarget_.setSampler(samplerConf);
}

}
