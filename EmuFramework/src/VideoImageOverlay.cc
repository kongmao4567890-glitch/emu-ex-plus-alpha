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

#include <emuframework/VideoImageOverlay.hh>
#ifdef IG_USE_MODULE_IMAGINE
import imagine;
#else
#include <imagine/gfx/Renderer.hh>
#include <imagine/gfx/Vec3.hh>
#endif

namespace EmuEx
{

using namespace IG;

constexpr uint32_t slCol(uint8_t a) { return PixelDescRGBA8888Native.build(0, 0, 0, a); }

constexpr uint32_t scanlinePixmapBuff[]
{
	slCol(0x00),
	slCol(0xff)
};

constexpr uint32_t lcdCol(uint8_t a) { return PixelDescRGBA8888Native.build(0, 0, 0, a); }

constexpr uint32_t lcdPixmapBuff[]
{
	lcdCol(0xe6), lcdCol(0xe6), lcdCol(0xe6), lcdCol(0xe6), lcdCol(0xe6), lcdCol(0xe6), lcdCol(0xe6), lcdCol(0xe6),
	lcdCol(0xe6), lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x6f), lcdCol(0x6f), lcdCol(0x6f), lcdCol(0x6f), lcdCol(0x6f),
	lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x33), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00),
	lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00),
	lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00),
	lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00),
	lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00),
	lcdCol(0xe6), lcdCol(0x6f), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00), lcdCol(0x00),
};

// A thin dark line along the top and left edge of every source pixel, so the
// pixel art keeps hard edges instead of melting into the upscale. Tiled against
// the source grid rather than the display one, since that is where the edges
// actually are; the line is a quarter of a source pixel wide.
constexpr uint32_t gridCol(uint8_t a) { return PixelDescRGBA8888Native.build(0, 0, 0, a); }

constexpr WSize pixelGridTexSize{4, 4};
constexpr uint8_t gridLine = 0xb0;

constexpr uint32_t pixelGridPixmapBuff[pixelGridTexSize.x * pixelGridTexSize.y]
{
	gridCol(gridLine), gridCol(gridLine), gridCol(gridLine), gridCol(gridLine),
	gridCol(gridLine), gridCol(0),        gridCol(0),        gridCol(0),
	gridCol(gridLine), gridCol(0),        gridCol(0),        gridCol(0),
	gridCol(gridLine), gridCol(0),        gridCol(0),        gridCol(0),
};

constexpr uint32_t crtCol(uint8_t r, uint8_t g, uint8_t b)
{
	return PixelDescRGBA8888Native.build(r, g, b, 0xff);
}

constexpr auto pR = crtCol(0xff, 0, 0), pG = crtCol(0, 0xff, 0), pB = crtCol(0, 0, 0xff);
constexpr auto pK = crtCol(0, 0, 0);

// A phosphor triad is three stripes, so the cell has to be three texels wide.
// A four-wide cell can only hold R,G,G,B, which passes twice as much green as
// red or blue and tints the whole picture green under the multiply blend.
constexpr WSize crtGrilleTexSize{3, 4};

constexpr uint32_t crtGrillePixmapBuff[crtGrilleTexSize.x * crtGrilleTexSize.y]
{
	pR, pG, pB,
	pR, pG, pB,
	pK, pK, pK,
	pK, pK, pK,
};

// Slot mask: same triad, but every other row of slots is offset by half a
// triad, which is what makes the brick pattern of a consumer CRT. Half of three
// stripes isn't a whole texel, so each phosphor gets two texels and the second
// row is the same pattern rotated by three.
constexpr WSize crtMaskTexSize{6, 8};

constexpr uint32_t crtMaskPixmapBuff[crtMaskTexSize.x * crtMaskTexSize.y]
{
	pR, pR, pG, pG, pB, pB,
	pR, pR, pG, pG, pB, pB,
	pK, pK, pK, pK, pK, pK,
	pK, pK, pK, pK, pK, pK,
	pG, pB, pB, pR, pR, pG,
	pG, pB, pB, pR, pR, pG,
	pK, pK, pK, pK, pK, pK,
	pK, pK, pK, pK, pK, pK,
};

struct OverlayDesc
{
	PixmapView pixView;
	Gfx::WrapMode wrapMode;
};

constexpr OverlayDesc overlayDesc(ImageOverlayId id)
{
	switch(id)
	{
		case ImageOverlayId::SCANLINES ... ImageOverlayId::SCANLINES_2:
			return {{{{1, 2}, PixelFmtRGBA8888}, scanlinePixmapBuff}, Gfx::WrapMode::REPEAT};
		case ImageOverlayId::LCD:
			return {{{{8, 8}, PixelFmtRGBA8888}, lcdPixmapBuff}, Gfx::WrapMode::MIRROR_REPEAT};
		case ImageOverlayId::PIXEL_GRID:
			return {{{pixelGridTexSize, PixelFmtRGBA8888}, pixelGridPixmapBuff}, Gfx::WrapMode::REPEAT};
		case ImageOverlayId::CRT_MASK ... ImageOverlayId::CRT_MASK_2:
			return {{{crtMaskTexSize, PixelFmtRGBA8888}, crtMaskPixmapBuff}, Gfx::WrapMode::REPEAT};
		case ImageOverlayId::CRT_GRILLE ... ImageOverlayId::CRT_GRILLE_2:
			return {{{crtGrilleTexSize, PixelFmtRGBA8888}, crtGrillePixmapBuff}, Gfx::WrapMode::REPEAT};
	}
	unreachable();
}

constexpr bool isCrtOverlay(ImageOverlayId id)
{
	return id >= ImageOverlayId::CRT_MASK && id <= ImageOverlayId::CRT_GRILLE_2;
}

void VideoImageOverlay::setEffect(Gfx::Renderer &r, ImageOverlayId id, Gfx::ColorSpace colorSpace)
{
	if(overlayId == id)
		return;
	overlayId = id;
	if(!to_underlying(id)) // turn off effect
	{
		quad = {};
		texture = {};
		return;
	}
	quad = {r.mainTask, {.size = 1}};
	multiplyBlend = isCrtOverlay(id);
	auto desc = overlayDesc(id);
	Gfx::TextureSamplerConfig samplerConf{ .mipFilter = Gfx::MipFilter::NEAREST };
	samplerConf.setWrapMode(desc.wrapMode);
	Gfx::TextureConfig texConf{desc.pixView.desc(), samplerConf};
	texConf.colorSpace = colorSpace;
	texConf.setWillGenerateMipmaps(true);
	texture = r.makeTexture(texConf);
	texture.write(0, desc.pixView, {}, {.makeMipmaps = true});
}

void VideoImageOverlay::setIntensity(float i)
{
	intensity = i;
}

void VideoImageOverlay::place(WRect contentRect, WSize videoPixels, Rotation r)
{
	if(!texture || videoPixels.y <= 1)
		return;
	using namespace Gfx;
	const float width2x = videoPixels.x * 2.f;
	const bool is240p = videoPixels.y <= 256;
	const float lines = is240p ? videoPixels.y : videoPixels.y * .5f;
	const float lines2x = is240p ? videoPixels.y * 2.f : videoPixels.y;
	// The mask is tiled against the display grid, not the source one: a phosphor
	// stripe only looks like a stripe if it lands on whole screen pixels. One
	// texel per screen pixel across, two screen pixels per texel down, so the
	// grille's triad is 3px wide over an 8px scanline period and the slot mask's
	// is 6px wide over a 16px one.
	const F2Size grilleDots = {contentRect.xSize() / float(crtGrilleTexSize.x),
		contentRect.ySize() / float(crtGrilleTexSize.y * 2)};
	const F2Size maskDots = {contentRect.xSize() / float(crtMaskTexSize.x),
		contentRect.ySize() / float(crtMaskTexSize.y * 2)};
	auto tex = [&] -> TextureSpan
	{
		switch(overlayId)
		{
			case ImageOverlayId::SCANLINES:
				return {&texture, {{}, {1.f, lines}}};
			case ImageOverlayId::SCANLINES_2:
				return {&texture, {{}, {1.f, lines2x}}};
			case ImageOverlayId::LCD:
				return {&texture, {{}, {width2x, lines2x}}};
			case ImageOverlayId::PIXEL_GRID:
				return {&texture, {{}, {float(videoPixels.x), float(videoPixels.y)}}};
			case ImageOverlayId::CRT_MASK:
				return {&texture, {{}, maskDots}};
			case ImageOverlayId::CRT_GRILLE:
				return {&texture, {{}, grilleDots}};
			// The "0.5x" variants halve the horizontal density, doubling the
			// width of a triad for a coarser, more visible mask.
			case ImageOverlayId::CRT_MASK_2:
				return {&texture, {{}, maskDots / F2Size{2.f, 1.f}}};
			case ImageOverlayId::CRT_GRILLE_2:
				return {&texture, {{}, grilleDots / F2Size{2.f, 1.f}}};
		}
		unreachable();
	}();
	quad.write(0, {.bounds = contentRect.as<int16_t>(), .textureSpan = tex, .rotation = r});
}

void VideoImageOverlay::draw(Gfx::RendererCommands &cmds, Gfx::Vec3 brightness)
{
	if(!texture)
		return;
	using namespace Gfx;
	if(multiplyBlend)
	{
		brightness *= 2.f;
		cmds.setColor({brightness.r, brightness.g, brightness.b, intensity});
		cmds.setBlendFunc(BlendFunc::DST_COLOR, BlendFunc::SRC_ALPHA);
		cmds.setBlend(true);
	}
	else
	{
		cmds.setColor({brightness.r, brightness.g, brightness.b, intensity});
		cmds.set(BlendMode::PREMULT_ALPHA);
	}
	cmds.basicEffect().drawSprite(cmds, quad, 0, texture);
}

}
