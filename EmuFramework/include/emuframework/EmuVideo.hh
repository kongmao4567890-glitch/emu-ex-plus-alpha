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

#include <emuframework/EmuAppHelper.hh>
#include <emuframework/EmuSystemTask.hh>
#include <emuframework/EmuSystemTaskContext.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gfx/PixmapBufferTexture.hh>
#endif
#ifndef IG_USE_MODULE_STD
#include <mutex>
#include <atomic>
#include <vector>
#endif

namespace EmuEx
{

using namespace IG;
class EmuVideo;
class EmuSystem;

class [[nodiscard]] EmuVideoImage
{
public:
	constexpr EmuVideoImage() = default;
	EmuVideoImage(EmuSystemTaskContext, EmuVideo&, Gfx::LockedTextureBuffer);
	MutablePixmapView pixmap() const;
	explicit operator bool() const;
	void endFrame();

protected:
	EmuSystemTaskContext taskCtx;
	EmuVideo* emuVideo{};
	Gfx::LockedTextureBuffer texBuff;
};

// A small RGB565 copy of a frame, for save state thumbnails
struct VideoThumbnail
{
	int w{}, h{};
	std::vector<uint16_t> pixels;

	explicit operator bool() const { return w && h; }
	PixmapView pixmap() const { return {{{w, h}, PixelFmtRGB565}, pixels.data()}; }

	// a nearest-neighbour copy whose larger side is at most maxSize
	VideoThumbnail scaledDown(int maxSize) const
	{
		int largest = std::max(w, h);
		if(!*this || largest <= maxSize)
			return *this;
		VideoThumbnail out;
		out.w = std::max(1, w * maxSize / largest);
		out.h = std::max(1, h * maxSize / largest);
		out.pixels.resize(out.w * out.h);
		for(int y = 0; y < out.h; y++)
		{
			auto row = &pixels[(y * h / out.h) * w];
			for(int x = 0; x < out.w; x++)
				out.pixels[y * out.w + x] = row[x * w / out.w];
		}
		return out;
	}
};

class EmuVideo : public EmuAppHelper
{
public:
	// the last frame is kept at its own size (consoles' frames are well under
	// this), save pictures are scaled up from it
	static constexpr int thumbnailMaxSize = 1024;
	constexpr EmuVideo() = default;
	void setRendererTask(Gfx::RendererTask&);
	bool hasRendererTask() const;
	bool setFormat(PixmapDesc, EmuSystemTaskContext _ = {});
	void resetImage(PixelFormat newFmt = {});
	PixmapDesc deleteImage();
	EmuVideoImage startFrame(EmuSystemTaskContext);
	void startFrame(EmuSystemTaskContext, PixmapView);
	EmuVideoImage startFrameWithFormat(EmuSystemTaskContext, PixmapDesc);
	void startFrameWithFormat(EmuSystemTaskContext, PixmapView);
	void startFrameWithAltFormat(EmuSystemTaskContext, PixmapView);
	void startUnchangedFrame(EmuSystemTaskContext);
	void finishFrame(EmuSystemTaskContext, Gfx::LockedTextureBuffer);
	void finishFrame(EmuSystemTaskContext, PixmapView);
	void clear();
	void takeGameScreenshot();
	bool isExternalTexture() const;
	Gfx::PixmapBufferTexture& image();
	Gfx::Renderer& renderer() const;
	ApplicationContext appContext() const;
	WSize size() const;
	bool formatIsEqual(PixmapDesc desc) const;
	void setTextureBufferMode(EmuSystem&, Gfx::TextureBufferMode);
	void setSampler(Gfx::TextureSamplerConfig);
	constexpr auto colorSpace() const { return colSpace; }
	bool setRenderPixelFormat(EmuSystem&, PixelFormat, Gfx::ColorSpace);
	PixelFormat renderPixelFormat() const;
	PixelFormat internalRenderPixelFormat() const;
	static Gfx::TextureSamplerConfig samplerConfigForLinearFilter(bool useLinearFilter);
	static MutablePixmapView takeInterlacedFields(MutablePixmapView, bool isOddField);
	// the latest finished frame, scaled down
	VideoThumbnail lastFrameThumbnail() const;
	// hands a full size copy of the next frame (0xAARRGGBB) to
	// EmuApp::onFrameCaptured(), on the thread finishing frames
	void captureNextFrame() { captureNextFrame_ = true; }

protected:
	Gfx::RendererTask* rTask{};
	Gfx::PixmapBufferTexture vidImg;
	PixelFormat renderFmt;
	Gfx::TextureBufferMode bufferMode{};
	bool screenshotNextFrame{};
	std::atomic_bool captureNextFrame_{};
	Gfx::ColorSpace colSpace{Gfx::ColorSpace::LINEAR};
	bool useLinearFilter{true};

	mutable std::mutex thumbMutex;
	VideoThumbnail thumb;

	void doScreenshot(EmuSystemTaskContext, PixmapView);
	void captureThumbnail(PixmapView);
	void captureFrame(PixmapView);
	void postFrameFinished(EmuSystemTaskContext);
	Gfx::TextureSamplerConfig samplerConfig() const { return samplerConfigForLinearFilter(useLinearFilter); }

public:
	bool isOddField{};
};

}
