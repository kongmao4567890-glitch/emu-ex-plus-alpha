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

#include "TranslationOverlay.hh"
#include <emuframework/EmuApp.hh>
#include <emuframework/EmuInputView.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/input/Event.hh>
#include <algorithm>
import imagine;

namespace EmuEx
{

using namespace GM;

TranslationOverlay::TranslationOverlay(ViewAttachParams attach, EmuInputView &view):
	view{view},
	painter{attach.rendererTask},
	labels{attach.rendererTask} {}

void TranslationOverlay::setResult(int frameWidth, int frameHeight, std::vector<ApplicationContext::TranslatedText> result)
{
	{
		std::scoped_lock lock{layoutMutex};
		frameSize = {frameWidth, frameHeight};
		texts = std::move(result);
		std::erase_if(texts, [](auto &t){ return t.dst.empty(); });
		hasTexts = !texts.empty();
		dirty = true;
		prepareLocked();
	}
	view.postDraw();
}

void TranslationOverlay::clear()
{
	{
		std::scoped_lock lock{layoutMutex};
		if(texts.empty())
			return;
		texts.clear();
		hasTexts = false;
		dirty = true;
		prepareLocked();
	}
	view.postDraw();
}

void TranslationOverlay::place(WRect r)
{
	{
		std::scoped_lock lock{layoutMutex};
		gameRect = r;
		dirty = true;
	}
	requestPrepare();
}

Gfx::GlyphTextureSet &TranslationOverlay::faceForSize(int px)
{
	auto &app = view.appContext().applicationAs<EmuApp>();
	if(!face || facePx != px)
	{
		face.emplace(app.renderer, app.fontManager.makeSystem(), Data::FontSettings{px});
		facePx = px;
	}
	return *face;
}

void TranslationOverlay::requestPrepare()
{
	if(!hasTexts || prepareRequested.exchange(true))
		return;
	view.appContext().runOnMainThread([](ApplicationContext ctx)
	{
		auto &o = EmuApp::get(ctx).viewController().inputView.translationOverlay();
		o.prepareRequested = false;
		std::scoped_lock lock{o.layoutMutex};
		o.prepareLocked();
		o.view.postDraw();
	});
}

void TranslationOverlay::prepareLocked()
{
	if(!dirty)
		return;
	dirty = false;
	layout();
}

// main thread only: makes glyph textures and GPU buffers, which the renderer
// thread can't do from inside a draw
void TranslationOverlay::layout()
{
	painter.clear();
	labels.reset();
	boxes.clear();
	if(texts.empty() || gameRect.xSize() <= 0 || frameSize.x <= 0 || frameSize.y <= 0)
	{
		painter.upload(view.rendererTask());
		return;
	}
	auto &app = view.appContext().applicationAs<EmuApp>();
	auto &settings = app.gameMenu;
	auto m = screenMetrics(view.window());
	float sx = float(gameRect.xSize()) / frameSize.x, sy = float(gameRect.ySize()) / frameSize.y;
	auto toScreen = [&](const ApplicationContext::TranslatedText &t)
	{
		WRect r{{gameRect.x + int(t.x * sx), gameRect.y + int(t.y * sy)}, {}};
		r.x2 = r.x + std::max(1, int(t.w * sx));
		r.y2 = r.y + std::max(1, int(t.h * sy));
		return r;
	};
	// text size: fit the original lines, or the size picked in the settings
	int basePx = (app.menuFace.nominalHeight() ? app.menuFace : view.defaultFace()).nominalHeight();
	int px;
	if(settings.translateTextSize == 0)
	{
		std::vector<int> heights;
		for(auto &t : texts)
			heights.push_back(toScreen(t).ySize());
		std::ranges::sort(heights);
		px = std::clamp(heights[heights.size() / 2] * 3 / 4, basePx * 2 / 3, basePx * 2);
	}
	else
	{
		static constexpr float scales[]{.6f, .8f, 1.f, 1.25f, 1.5f};
		px = std::max(8, int(basePx * scales[std::clamp(int(settings.translateTextSize) - 1, 0, 4)]));
	}
	auto &f = faceForSize(px);
	auto bg = rgb(0, settings.translateBgAlpha / 100.f);
	int pad = m.px(6);
	if(settings.translateLayout == TranslateLayout::overSource)
	{
		for(auto &t : texts)
		{
			auto src = toScreen(t);
			int maxW = std::max(src.xSize(), gameRect.xSize() / 3);
			maxW = std::min(maxW, gameRect.x2 - src.x - pad * 2);
			maxW = std::max(maxW, m.px(60));
			auto &l = labels.add(t.dst, Font::normal, f, {{0, 0}, {maxW, 1}}, Colors::white, LT2DO, false, 6);
			int w = l.text.width() + pad * 2, h = l.text.height() + pad * 2;
			WRect box{{src.x, src.y}, {src.x + w, src.y + h}};
			// keep it on the game picture
			if(box.x2 > gameRect.x2) box -= WPt{box.x2 - gameRect.x2, 0};
			if(box.y2 > gameRect.y2) box -= WPt{0, box.y2 - gameRect.y2};
			if(box.x < gameRect.x) box += WPt{gameRect.x - box.x, 0};
			if(box.y < gameRect.y) box += WPt{0, gameRect.y - box.y};
			l.rect = {{box.x + pad, box.y + pad}, {box.x2 - pad, box.y2 - pad}};
			painter.round(box, bg, m.px(6));
			boxes.push_back(box);
		}
	}
	else
	{
		int maxW = gameRect.xSize() * 2 / 3;
		int x = gameRect.x + m.px(8), y = gameRect.y + m.px(8);
		int w = 0, h = 0;
		std::vector<Labels::Label*> added;
		for(auto &t : texts)
		{
			auto &l = labels.add(t.dst, Font::normal, f, {{0, 0}, {maxW, 1}}, Colors::white, LT2DO, false, 6);
			added.push_back(&l);
			w = std::max(w, l.text.width());
			h += l.text.height() + pad;
		}
		WRect box{{x, y}, {x + w + pad * 2, y + h + pad}};
		painter.round(box, bg, m.px(6));
		boxes.push_back(box);
		int ly = y + pad;
		for(auto *l : added)
		{
			l->rect = {{x + pad, ly}, {x + pad + w, ly + l->text.height()}};
			ly += l->text.height() + pad;
		}
	}
	painter.upload(view.rendererTask());
	labels.prepareDraw();
}

void TranslationOverlay::draw(Gfx::RendererCommands &__restrict__ cmds) const
{
	if(!hasTexts)
		return;
	auto &self = const_cast<TranslationOverlay&>(*this);
	std::unique_lock lock{self.layoutMutex, std::try_to_lock};
	if(!lock.owns_lock() || dirty)
	{
		self.requestPrepare();
		return;
	}
	if(texts.empty() || !painter.size())
		return;
	auto &app = view.appContext().applicationAs<EmuApp>();
	painter.draw(cmds, atlas(app));
	labels.draw(cmds, false);
}

bool TranslationOverlay::pointerEvent(const Input::MotionEvent &m)
{
	if(!hasTexts || !m.pushed())
		return false;
	auto pos = m.pos();
	{
		std::scoped_lock lock{layoutMutex};
		if(!std::ranges::any_of(boxes, [&](auto &b){ return b.overlaps(pos); }))
			return false;
	}
	auto now = SteadyClock::now();
	if(hasTime(lastTapTime) && now - lastTapTime < Milliseconds{400})
	{
		lastTapTime = {};
		clear();
		return true;
	}
	lastTapTime = now;
	return true;
}

}
