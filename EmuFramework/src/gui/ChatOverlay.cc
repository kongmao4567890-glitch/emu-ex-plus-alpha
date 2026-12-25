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

#include "ChatOverlay.hh"
#include <emuframework/EmuApp.hh>
#include <emuframework/EmuInputView.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <algorithm>
#include <format>
import imagine;

namespace EmuEx
{

using namespace GM;

static constexpr size_t maxLines = 4;
static constexpr Seconds showTime{10};

ChatOverlay::ChatOverlay(ViewAttachParams attach, EmuInputView &view):
	view{view},
	painter{attach.rendererTask},
	labels{attach.rendererTask},
	expireTimer{{.debugLabel = "ChatOverlay::expireTimer"}, [this]{ return expire(); }} {}

void ChatOverlay::add(std::string_view name, std::string_view text, bool self)
{
	{
		std::scoped_lock lock{layoutMutex};
		lines.push_back({.text = name.empty() ? std::string{text} : std::format("{}：{}", name, text), .self = self,
			.expires = SteadyClock::now() + showTime});
		if(lines.size() > maxLines)
			lines.erase(lines.begin(), lines.end() - maxLines);
		hasLines = true;
		dirty = true;
		prepareLocked();
	}
	if(!expireTimer.isArmed())
		expireTimer.runIn(Seconds{1}, Seconds{1});
	view.postDraw();
}

void ChatOverlay::clear()
{
	{
		std::scoped_lock lock{layoutMutex};
		if(lines.empty() && status.empty())
			return;
		lines.clear();
		status.clear();
		hasLines = false;
		dirty = true;
		prepareLocked();
	}
	expireTimer.cancel();
	view.postDraw();
}

void ChatOverlay::setStatus(std::string s)
{
	{
		std::scoped_lock lock{layoutMutex};
		if(s == status)
			return;
		status = std::move(s);
		hasLines = !lines.empty() || !status.empty();
		dirty = true;
		prepareLocked();
	}
	view.postDraw();
}

// the timer, once a second while there's something shown
bool ChatOverlay::expire()
{
	bool changed{}, any{};
	{
		std::scoped_lock lock{layoutMutex};
		auto now = SteadyClock::now();
		changed = std::erase_if(lines, [&](auto &l){ return now >= l.expires; });
		any = !lines.empty();
		hasLines = any || !status.empty();
		if(changed)
		{
			dirty = true;
			prepareLocked();
		}
	}
	if(changed)
		view.postDraw();
	return any;
}

void ChatOverlay::place(WRect r)
{
	{
		std::scoped_lock lock{layoutMutex};
		gameRect = r;
		dirty = true;
	}
	requestPrepare();
}

Gfx::GlyphTextureSet &ChatOverlay::faceForSize(int px)
{
	auto &app = view.appContext().applicationAs<EmuApp>();
	if(!face || facePx != px)
	{
		face.emplace(app.renderer, app.fontManager.makeSystem(), Data::FontSettings{px});
		facePx = px;
	}
	return *face;
}

void ChatOverlay::requestPrepare()
{
	if(!hasLines || prepareRequested.exchange(true))
		return;
	view.appContext().runOnMainThread([](ApplicationContext ctx)
	{
		auto &o = EmuApp::get(ctx).viewController().inputView.chatOverlay();
		o.prepareRequested = false;
		std::scoped_lock lock{o.layoutMutex};
		o.prepareLocked();
		o.view.postDraw();
	});
}

void ChatOverlay::prepareLocked()
{
	if(!dirty)
		return;
	dirty = false;
	layout();
}

// main thread only: glyph textures and GPU buffers can't be made from inside a draw
void ChatOverlay::layout()
{
	painter.clear();
	labels.reset();
	if((lines.empty() && status.empty()) || gameRect.xSize() <= 0)
	{
		painter.upload(view.rendererTask());
		return;
	}
	auto &app = view.appContext().applicationAs<EmuApp>();
	auto m = screenMetrics(view.window());
	int basePx = (app.menuFace.nominalHeight() ? app.menuFace : view.defaultFace()).nominalHeight();
	auto &f = faceForSize(std::max(10, basePx));
	int pad = m.px(6);
	if(!status.empty())
	{
		// the connection's state: a small line at the top right
		int statusMaxW = std::max(m.px(120), gameRect.xSize() - m.px(12) - pad * 2);
		auto &label = labels.add(status, Font::normal, f, {{0, 0}, {statusMaxW, 1}}, Colors::white, LT2DO, false, 4);
		int sw = label.text.width(), sh = label.text.height();
		int sx = gameRect.x2 - m.px(6) - sw - pad * 2, sy = gameRect.y + m.px(6);
		painter.round({{sx, sy}, {sx + sw + pad * 2, sy + sh + pad}}, rgb(0, .45f), m.px(5));
		label.rect = {{sx + pad, sy + pad / 2}, {sx + pad + sw, sy + pad / 2 + sh}};
	}
	if(lines.empty())
	{
		painter.upload(view.rendererTask());
		labels.prepareDraw();
		return;
	}
	int maxW = std::max(m.px(120), std::min(gameRect.xSize() * 3 / 5, view.viewRect().xSize() - m.px(16)));
	int x = gameRect.x + m.px(6), y = gameRect.y + m.px(6);
	int w = 0, h = 0;
	std::vector<Labels::Label*> added;
	for(auto &l : lines)
	{
		auto color = l.self ? rgb(0xA8D8FF) : Colors::white;
		auto &label = labels.add(l.text, Font::normal, f, {{0, 0}, {maxW, 1}}, color, LT2DO, false, 2);
		added.push_back(&label);
		w = std::max(w, label.text.width());
		h += label.text.height() + pad / 2;
	}
	WRect box{{x, y}, {x + w + pad * 2, y + h + pad * 3 / 2}};
	painter.round(box, rgb(0, .45f), m.px(6));
	int ly = y + pad;
	for(auto *l : added)
	{
		l->rect = {{x + pad, ly}, {x + pad + w, ly + l->text.height()}};
		ly += l->text.height() + pad / 2;
	}
	painter.upload(view.rendererTask());
	labels.prepareDraw();
}

void ChatOverlay::draw(Gfx::RendererCommands &__restrict__ cmds) const
{
	if(!hasLines)
		return;
	auto &self = const_cast<ChatOverlay&>(*this);
	std::unique_lock lock{self.layoutMutex, std::try_to_lock};
	if(!lock.owns_lock() || dirty)
	{
		self.requestPrepare();
		return;
	}
	if((lines.empty() && status.empty()) || !painter.size())
		return;
	auto &app = view.appContext().applicationAs<EmuApp>();
	painter.draw(cmds, atlas(app));
	labels.draw(cmds, false);
}

}
