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

#include "GameMenuUI.hh"
#include <emuframework/EmuApp.hh>
#include <emuframework/EmuViewController.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Renderer.hh>
#include <imagine/gfx/BasicEffect.hh>
#include <imagine/gfx/Mat4.hh>
#include <imagine/gfx/GlyphTextureSet.hh>
#include <imagine/input/Event.hh>
#include <imagine/gui/ViewManager.hh>
#include <algorithm>
#include <ctime>
#include <format>
import imagine;

namespace EmuEx::GM
{

constexpr int atlasCellPx = 128;
constexpr int atlasPx = 1024;
constexpr int atlasCols = atlasPx / atlasCellPx;

Metrics metrics(const Gfx::GlyphTextureSet &face)
{
	// the reference design's body text is 18 units, a line of it about 21
	return {std::max(.5f, face.nominalHeight() / 21.f)};
}

Metrics screenMetrics(const Window &win)
{
	auto size = win.size();
	return {std::max(.5f, std::min(size.x, size.y) / 540.f)};
}

Gfx::TextureSpan atlas(EmuApp &app)
{
	return app.asset(AssetID::gameMenu);
}

Faces faces(EmuApp &app, ViewAttachParams attach)
{
	auto &mgr = attach.viewManager;
	bool made = app.menuFace.nominalHeight();
	return
	{
		.normal = made ? &app.menuFace : &mgr.defaultFace,
		.bold = made ? &app.menuBoldFace : &mgr.defaultBoldFace,
		.small = made ? &app.menuSmallFace : &mgr.defaultFace,
	};
}

std::string formatLocalTime(WallClockTimePoint t, bool withSeconds)
{
	auto secs = std::chrono::system_clock::to_time_t(t);
	std::tm tm{};
	localtime_r(&secs, &tm);
	if(withSeconds)
		return std::format("{:02}:{:02}:{:02}", tm.tm_hour, tm.tm_min, tm.tm_sec);
	return std::format("{}/{:02}/{:02} {:02}:{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
}

FRect centerCropUV(WSize image, WSize box)
{
	if(image.x <= 0 || image.y <= 0 || box.x <= 0 || box.y <= 0)
		return {{}, {1.f, 1.f}};
	float imageAR = float(image.x) / image.y, boxAR = float(box.x) / box.y;
	if(imageAR > boxAR)
	{
		float w = boxAR / imageAR;
		return {{(1.f - w) / 2, 0}, {(1.f + w) / 2, 1.f}};
	}
	float h = imageAR / boxAR;
	return {{0, (1.f - h) / 2}, {1.f, (1.f + h) / 2}};
}

// Painter

static FRect cellUV(int idx)
{
	constexpr float cellF = float(atlasCellPx) / atlasPx;
	constexpr float halfTexel = .5f / atlasPx;
	float x = (idx % atlasCols) * cellF, y = (idx / atlasCols) * cellF;
	return {{x + halfTexel, y + halfTexel}, {x + cellF - halfTexel, y + cellF - halfTexel}};
}

void Painter::add(WRect r, FRect uv, Gfx::Color c)
{
	if(r.xSize() <= 0 || r.ySize() <= 0)
		return;
	quads.emplace_back(Gfx::ILitTexQuad::InitParams{.bounds = r.as<int16_t>(), .color = c.multiplyAlpha(),
		.textureBounds = Gfx::ILitTexQuad::remapTexCoordRect(uv)});
}

void Painter::shape(WRect r, Shape s, Gfx::Color c, int corner)
{
	auto uv = cellUV(int(s));
	if(corner <= 0)
	{
		add(r, uv, c);
		return;
	}
	corner = std::min({corner, r.xSize() / 2, r.ySize() / 2});
	if(corner <= 0)
	{
		add(r, uv, c);
		return;
	}
	// the cell's corners are a quarter of it
	float uq = (uv.x2 - uv.x) / 4, vq = (uv.y2 - uv.y) / 4;
	int xs[4]{r.x, r.x + corner, r.x2 - corner, r.x2};
	int ys[4]{r.y, r.y + corner, r.y2 - corner, r.y2};
	float us[4]{uv.x, uv.x + uq, uv.x2 - uq, uv.x2};
	float vs[4]{uv.y, uv.y + vq, uv.y2 - vq, uv.y2};
	for(int row = 0; row < 3; row++)
	{
		for(int col = 0; col < 3; col++)
		{
			add({{xs[col], ys[row]}, {xs[col + 1], ys[row + 1]}}, {{us[col], vs[row]}, {us[col + 1], vs[row + 1]}}, c);
		}
	}
}

void Painter::icon(WRect r, Icon i, Gfx::Color c)
{
	add(r, cellUV(atlasCols + int(i)), c);
}

void Painter::cornerMasks(WRect r, Gfx::Color c, int radius)
{
	radius = std::min({radius, r.xSize() / 2, r.ySize() / 2});
	if(radius <= 0)
		return;
	auto uv = cellUV(int(Shape::cornerMask));
	auto flipX = [](FRect f) { std::swap(f.x, f.x2); return f; };
	auto flipY = [](FRect f) { std::swap(f.y, f.y2); return f; };
	add({{r.x, r.y}, {r.x + radius, r.y + radius}}, uv, c);
	add({{r.x2 - radius, r.y}, {r.x2, r.y + radius}}, flipX(uv), c);
	add({{r.x, r.y2 - radius}, {r.x + radius, r.y2}}, flipY(uv), c);
	add({{r.x2 - radius, r.y2 - radius}, {r.x2, r.y2}}, flipX(flipY(uv)), c);
}

void Painter::upload(Gfx::RendererTask &task)
{
	if(quads.empty())
		return;
	if(capacity < quads.size())
	{
		capacity = std::max<size_t>(512, std::bit_ceil(quads.size()));
		indices = {task, capacity};
		buff = {task, {.size = capacity}, indices};
	}
	auto map = buff.map(Gfx::BufferMapMode::indirect);
	for(auto &&[i, q] : enumerate(quads))
		q.write(map, i);
}

void Painter::draw(Gfx::RendererCommands &cmds, Gfx::TextureSpan atlas, WPt offset) const
{
	draw(cmds, atlas, 0, quads.size(), offset);
}

void Painter::draw(Gfx::RendererCommands &cmds, Gfx::TextureSpan atlas, size_t start, size_t count, WPt offset) const
{
	using namespace Gfx;
	if(!count || !capacity || start + count > quads.size())
		return;
	cmds.basicEffect().enableTexture(cmds, atlas);
	cmds.basicEffect().setModelView(cmds, offset == WPt{} ? Mat4::ident() : Mat4::makeTranslate({offset.x, offset.y, 0}));
	cmds.set(BlendMode::PREMULT_ALPHA);
	cmds.setColor(ColorName::WHITE);
	cmds.drawQuads<uint16_t>(buff, start, count);
}

// Labels

Labels::Label &Labels::add(std::string_view str, Font, const Gfx::GlyphTextureSet &face, WRect rect, Gfx::Color color,
	_2DOrigin align, bool scroll, int maxLines)
{
	if(used == items.size())
	{
		auto l = std::make_unique<Label>();
		l->text = Gfx::Text{*task, const_cast<Gfx::GlyphTextureSet*>(&face)};
		items.emplace_back(std::move(l));
	}
	auto &l = *items[used++];
	l.text.setFace(const_cast<Gfx::GlyphTextureSet*>(&face));
	l.text.resetString(str);
	Gfx::TextLayoutConfig conf{.maxLineSize = std::max(1, rect.xSize()), .maxLines = maxLines};
	if(align.isXCentered())
		conf.alignment = Gfx::TextAlignment::center;
	else if(align.onRight())
		conf.alignment = Gfx::TextAlignment::right;
	l.text.compile(conf);
	l.rect = rect;
	l.align = align;
	l.color = color;
	l.scroll = scroll;
	return l;
}

void Labels::prepareDraw()
{
	for(size_t i = 0; i < used; i++)
		items[i]->text.makeGlyphs();
}

void Labels::draw(Gfx::RendererCommands &cmds, bool scroll, WPt offset, std::optional<WRect> clip) const
{
	bool enabled{};
	for(size_t i = 0; i < used; i++)
	{
		auto &l = *items[i];
		if(l.scroll != scroll)
			continue;
		WRect rect = l.rect;
		rect += offset;
		if(clip && (rect.y > clip->y2 || rect.y2 < clip->y))
			continue;
		if(!enabled)
		{
			cmds.basicEffect().enableAlphaTexture(cmds);
			enabled = true;
		}
		l.text.draw(cmds, rect.pos(l.align), l.align, l.color);
	}
}

// CanvasView

CanvasView::CanvasView(ViewAttachParams attach):
	ScrollView{attach},
	fonts{faces(app(), attach)},
	fixedBg{attach.rendererTask}, scrollBg{attach.rendererTask}, scrollFg{attach.rendererTask}, fixedFg{attach.rendererTask},
	labels{attach.rendererTask},
	imageQuads{attach.rendererTask, {.size = 1}},
	measure{attach.rendererTask, fonts.normal} {}

CanvasView::~CanvasView() = default;

void CanvasView::place()
{
	// ScrollView's view rect is narrowed to the scrolling area after a build,
	// so a place() without a new rect from the parent keeps the whole page
	if(viewRect() != appliedScrollRect || fullRect.xSize() <= 0)
		fullRect = viewRect();
	rebuild();
}

void CanvasView::onAddedToController(ViewController *, const Input::Event &e)
{
	keyNav = bool(e.keyEvent());
	focus = -1;
}

int CanvasView::textWidth(std::string_view str, Font f)
{
	measure.setFace(const_cast<Gfx::GlyphTextureSet*>(&fonts.get(f)));
	measure.resetString(str);
	measure.compile();
	return measure.width();
}

void CanvasView::rebuild()
{
	if(fullRect.xSize() <= 0 || fullRect.ySize() <= 0)
		return;
	m = screenMetrics(window());
	fixedBg.clear(); scrollBg.clear(); scrollFg.clear(); fixedFg.clear();
	labels.reset();
	images.clear();
	targets.clear();
	scrollRect = {};
	contentHeight = 0;
	build();
	finishBuild();
	postDraw();
}

void CanvasView::finishBuild()
{
	if(scrollRect.xSize() <= 0 || scrollRect.ySize() <= 0)
		scrollRect = fullRect;
	if(focus >= int(targets.size()))
		focus = targets.empty() ? -1 : int(targets.size()) - 1;
	if(pressed >= int(targets.size()))
		pressed = -1;
	if(dragging >= int(targets.size()))
		dragging = -1;
	// outline of the item in focus (keys) or under the finger
	int outlined = pressed >= 0 ? pressed : (keyNav ? focus : -1);
	if(outlined >= 0 && targets[outlined].focusOutline)
	{
		auto &t = targets[outlined];
		auto &p = t.scroll ? scrollFg : fixedFg;
		p.roundStroke(t.rect, Colors::text, std::max(m.px(8), t.radius));
	}
	auto &task = rendererTask();
	for(auto *p : {&fixedBg, &scrollBg, &scrollFg, &fixedFg})
		p->upload(task);
	if(images.size())
	{
		if(imageQuads.size() < images.size())
			imageQuads = {task, {.size = images.size()}};
		auto map = imageQuads.map(Gfx::BufferMapMode::indirect);
		for(auto &&[i, img] : enumerate(images))
		{
			Gfx::ILitTexQuad{{.bounds = img.rect.as<int16_t>(), .color = Gfx::Color{1.f}, .textureSpan = Gfx::TextureSpan{img.tex, img.uv}}}.write(map, i);
		}
	}
	// the scroll gesture area is the view rect as far as ScrollView knows
	View::setViewRect(scrollRect, displayRect());
	appliedScrollRect = scrollRect;
	setContentSize({scrollRect.xSize(), std::max(contentHeight, 1)});
	if(scrollOffset() > std::max(0, contentHeight - scrollRect.ySize()))
		setScrollOffset(std::max(0, contentHeight - scrollRect.ySize()));
}

void CanvasView::prepareDraw()
{
	// the view under a dialog only gets drawn, its text may have changed
	// meanwhile (a sheet's setting rebuilding the editor under it)
	if(underlay)
		const_cast<View*>(underlay)->prepareDraw();
	labels.prepareDraw();
}

void CanvasView::draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams) const
{
	using namespace Gfx;
	if(underlay)
		underlay->draw(cmds);
	auto tex = atlas(app());
	fixedBg.draw(cmds, tex);
	WPt scroll{0, -scrollOffset()};
	bool hasScrollContent = scrollBg.size() || scrollFg.size() || images.size() || contentHeight > 0;
	if(hasScrollContent)
	{
		cmds.setClipRect(renderer().makeClipRect(window(), scrollRect));
		cmds.setClipTest(true);
		scrollBg.draw(cmds, tex, scroll);
		if(images.size())
		{
			cmds.basicEffect().setModelView(cmds, Mat4::makeTranslate({0, scroll.y, 0}));
			cmds.set(BlendMode::PREMULT_ALPHA);
			cmds.setColor(ColorName::WHITE);
			for(auto &&[i, img] : enumerate(images))
			{
				if(!img.scroll)
					continue;
				cmds.basicEffect().drawSprite(cmds, imageQuads, i, TextureSpan{img.tex});
			}
		}
		scrollFg.draw(cmds, tex, scroll);
		labels.draw(cmds, true, scroll, scrollRect);
		const_cast<CanvasView*>(this)->drawScrollContent(cmds);
		cmds.setClipTest(false);
	}
	if(images.size())
	{
		cmds.basicEffect().setModelView(cmds, Mat4::ident());
		cmds.set(BlendMode::PREMULT_ALPHA);
		cmds.setColor(ColorName::WHITE);
		for(auto &&[i, img] : enumerate(images))
		{
			if(img.scroll)
				continue;
			cmds.basicEffect().drawSprite(cmds, imageQuads, i, TextureSpan{img.tex});
		}
	}
	fixedFg.draw(cmds, tex);
	labels.draw(cmds, false);
}

int CanvasView::targetAt(WPt pos) const
{
	// last added wins, so a button drawn over a row takes the touch
	for(int i = int(targets.size()) - 1; i >= 0; i--)
	{
		auto &t = targets[i];
		if(t.scroll)
		{
			if(!scrollRect.overlaps(pos))
				continue;
			if(t.rect.overlaps(toContent(pos)))
				return i;
		}
		else if(t.rect.overlaps(pos))
		{
			return i;
		}
	}
	return -1;
}

void CanvasView::resetInputState()
{
	focus = pressed = dragging = -1;
}

void CanvasView::scrollToShow(WRect r)
{
	int top = r.y - scrollRect.y;
	int bottom = r.y2 - scrollRect.y;
	int off = scrollOffset();
	int pad = m.px(10);
	if(top - pad < off)
		off = top - pad;
	else if(bottom + pad > off + scrollRect.ySize())
		off = bottom + pad - scrollRect.ySize();
	off = std::clamp(off, 0, std::max(0, contentHeight - scrollRect.ySize()));
	if(off != scrollOffset())
		setScrollOffset(off);
}

void CanvasView::moveFocus(int dx, int dy)
{
	auto screenRect = [&](const Target &t)
	{
		WRect r = t.rect;
		if(t.scroll)
			r -= WPt{0, scrollOffset()};
		return r;
	};
	auto from = screenRect(targets[focus]);
	auto fc = from.center();
	int best = -1;
	long bestScore = std::numeric_limits<long>::max();
	for(auto &&[i, t] : enumerate(targets))
	{
		if(int(i) == focus || !t.focusable)
			continue;
		auto r = screenRect(t);
		auto c = r.center();
		long ddx = c.x - fc.x, ddy = c.y - fc.y;
		long primary, secondary;
		if(dx)
		{
			if((dx > 0 && r.x < from.x2 - 1 && c.x <= fc.x) || (dx < 0 && r.x2 > from.x + 1 && c.x >= fc.x))
				continue;
			if((dx > 0 && ddx <= 0) || (dx < 0 && ddx >= 0))
				continue;
			primary = std::abs(ddx);
			// rows: prefer staying on the same line
			bool overlapY = r.y < from.y2 && r.y2 > from.y;
			secondary = overlapY ? 0 : std::abs(ddy);
		}
		else
		{
			if((dy > 0 && ddy <= 0) || (dy < 0 && ddy >= 0))
				continue;
			bool overlapX = r.x < from.x2 && r.x2 > from.x;
			primary = std::abs(ddy);
			secondary = overlapX ? std::abs(ddx) / 4 : std::abs(ddx) * 2;
		}
		long score = primary + secondary * 2;
		if(score < bestScore)
		{
			bestScore = score;
			best = i;
		}
	}
	if(best < 0)
		return;
	focus = best;
	if(targets[focus].scroll)
		scrollToShow(targets[focus].rect);
	rebuild();
}

bool CanvasView::inputEvent(const Input::Event &e, ViewInputEventParams)
{
	if(auto key = e.keyEvent())
	{
		if(keyEvent(*key, e))
			return true;
		if(!key->pushed() || targets.empty())
			return false;
		using namespace Input;
		bool dirKey = key->pushed(DefaultKey::UP) || key->pushed(DefaultKey::DOWN) ||
			key->pushed(DefaultKey::LEFT) || key->pushed(DefaultKey::RIGHT);
		if(dirKey && (!keyNav || focus < 0 || focus >= int(targets.size())))
		{
			keyNav = true;
			// start from the first thing on screen
			focus = 0;
			for(auto &&[i, t] : enumerate(targets))
			{
				if(t.focusable && (!t.scroll || t.rect.y2 - scrollOffset() > scrollRect.y))
				{
					focus = i;
					break;
				}
			}
			if(targets[focus].scroll)
				scrollToShow(targets[focus].rect);
			rebuild();
			return true;
		}
		if(focus < 0 || focus >= int(targets.size()))
			return false;
		auto &t = targets[focus];
		if(t.onAdjust && (key->pushed(DefaultKey::LEFT) || key->pushed(DefaultKey::RIGHT)))
		{
			auto adjust = t.onAdjust;
			adjust(key->pushed(DefaultKey::LEFT) ? -1 : 1);
			return true;
		}
		if(key->pushed(DefaultKey::CONFIRM))
		{
			if(t.onClick)
			{
				auto click = t.onClick;
				click(e);
				return true;
			}
			if(t.onAdjust)
			{
				auto adjust = t.onAdjust;
				adjust(1);
				return true;
			}
			return false;
		}
		auto prevFocus = focus;
		if(key->pushed(DefaultKey::UP)) moveFocus(0, -1);
		else if(key->pushed(DefaultKey::DOWN)) moveFocus(0, 1);
		else if(key->pushed(DefaultKey::LEFT)) moveFocus(-1, 0);
		else if(key->pushed(DefaultKey::RIGHT)) moveFocus(1, 0);
		else return false;
		return focus != prevFocus;
	}
	auto &m = *e.motionEvent();
	if(!m.isPointer())
		return false;
	if(dragging >= int(targets.size()))
		dragging = -1;
	if(dragging >= 0)
	{
		auto drag = targets[dragging].onDrag;
		bool end = m.isOff();
		if(end)
			dragging = -1;
		auto pos = m.pos();
		if(drag)
			drag(pos, end, e);
		return true;
	}
	if(m.pushed())
	{
		keyNav = false;
		focus = -1;
		int idx = targetAt(m.pos());
		if(idx >= 0 && targets[idx].onDrag)
		{
			dragging = idx;
			auto drag = targets[idx].onDrag;
			drag(m.pos(), false, e);
			return true;
		}
		pressed = idx;
		scrollInputEvent(m);
		if(pressed >= 0)
			rebuild();
		return pressed >= 0 || fullRect.overlaps(m.pos());
	}
	bool scrolling = scrollInputEvent(m);
	if(scrolling && pressed >= 0)
	{
		pressed = -1;
		rebuild();
	}
	if(m.isOff())
	{
		int p = std::exchange(pressed, -1);
		if(p >= 0 && p < int(targets.size()))
		{
			bool hit = !m.canceled() && targetAt(m.pos()) == p;
			auto click = targets[p].onClick;
			rebuild();
			// may close this view, nothing after it
			if(hit && click)
				click(e);
			return true;
		}
		return fullRect.overlaps(m.pos());
	}
	return pressed >= 0 || scrolling || fullRect.overlaps(m.pos());
}

// widgets

int CanvasView::button(WRect r, std::string_view label, Action action, bool scroll, bool enabled)
{
	bg(scroll).round(r, Colors::button, m.px(8));
	text(label, r, enabled ? Colors::text : Colors::disabledText, C2DO, Font::normal, scroll);
	if(!enabled)
		return -1;
	return addTarget({.rect = r, .scroll = scroll, .radius = m.px(8), .onClick = std::move(action)});
}

void CanvasView::divider(int y, int x, int x2, bool scroll)
{
	bg(scroll).rect({{x, y}, {x2, y + std::max(1, m.px(1.5f))}}, Colors::divider);
}

int CanvasView::switchHeight() const
{
	return std::max(m.px(30), fonts.small->nominalHeight() + m.px(8));
}

int CanvasView::switchWidth() const
{
	return m.px(96);
}

void CanvasView::switchWidget(WRect r, bool on, std::string_view onText, std::string_view offText, bool scroll)
{
	auto &p = bg(scroll);
	int h = r.ySize();
	p.round(r, on ? Colors::switchOnTrack : Colors::switchOffTrack, h / 2);
	int margin = m.px(6);
	int thumb = h - margin * 2;
	WRect thumbRect = on ?
		WRect{{r.x2 - margin - thumb, r.y + margin}, {r.x2 - margin, r.y2 - margin}} :
		WRect{{r.x + margin, r.y + margin}, {r.x + margin + thumb, r.y2 - margin}};
	p.circle(thumbRect, on ? Colors::switchOnThumb : Colors::switchOffThumb);
	WRect textRect = on ?
		WRect{{r.x + margin, r.y}, {thumbRect.x - margin / 2, r.y2}} :
		WRect{{thumbRect.x2 + margin / 2, r.y}, {r.x2 - margin, r.y2}};
	text(on ? onText : offText, textRect, on ? Colors::switchOnThumb : Colors::switchOffText, C2DO, Font::small, scroll);
}

void CanvasView::checkbox(WRect r, bool on, bool scroll)
{
	auto &p = bg(scroll);
	int radius = std::max(2, r.xSize() / 5);
	if(on)
	{
		p.round(r, Colors::accent, radius);
		int inset = r.xSize() / 8;
		p.icon({{r.x + inset, r.y + inset}, {r.x2 - inset, r.y2 - inset}}, Icon::check, Colors::black);
	}
	else
	{
		p.roundStroke(r, Colors::tabStroke, radius);
	}
}

void CanvasView::slider(WRect r, float pos, bool scroll)
{
	auto &p = bg(scroll);
	pos = std::clamp(pos, 0.f, 1.f);
	int trackH = m.px(8);
	int thumb = m.px(18);
	int x = r.x + thumb / 2, x2 = r.x2 - thumb / 2;
	int cy = r.yCenter();
	WRect track{{x, cy - trackH / 2}, {x2, cy + trackH / 2}};
	p.round(track, Colors::seekTrack, trackH / 2);
	int tx = x + int((x2 - x) * pos);
	p.round({{x, track.y}, {std::max(tx, x + trackH), track.y2}}, Colors::seekFill, trackH / 2);
	p.circle({{tx - thumb / 2, cy - thumb / 2}, {tx + thumb / 2, cy + thumb / 2}}, Colors::switchOnThumb);
}

void CanvasView::roundedImage(const Gfx::Texture &tex, WRect r, FRect uv, int radius, Gfx::Color bgColor, bool scroll)
{
	image(tex, r, uv, scroll);
	(scroll ? scrollFg : fixedFg).cornerMasks(r, bgColor, radius);
}

// DialogView

DialogView::DialogView(ViewAttachParams attach, std::string title, std::string message, std::vector<Button> buttons):
	CanvasView{attach},
	title{std::move(title)}, message{std::move(message)}, buttons{std::move(buttons)} 
{
	underlay = &app().viewController().top();
}

std::unique_ptr<DialogView> DialogView::confirm(ViewAttachParams attach, std::string message, Action onYes, std::string title)
{
	return std::make_unique<DialogView>(attach, std::move(title), std::move(message), std::vector<Button>
	{
		{"确定", std::move(onYes), true},
		{"取消", {}, false},
	});
}

void DialogView::build()
{
	auto r = fullRect;
	fixedBg.rect(r, rgb(0, .55f));
	// a tap outside the box closes it
	addTarget({.rect = r, .scroll = false, .onClick = [this](const Input::Event &e)
		{
			if(auto m = e.motionEvent(); m && boxRect.overlaps(m->pos()))
				return;
			dismiss();
		}, .focusOutline = false, .focusable = false});
	int w = std::min(r.xSize() - m.px(30), m.px(520));
	int pad = m.px(22);
	int innerW = w - pad * 2;
	int titleH = lineHeight(Font::bold);
	// measure the message first
	auto &msg = text(message, {{0, 0}, {innerW, 1}}, Colors::text, LT2DO, Font::normal, false, 10);
	int msgH = std::max(msg.text.height(), lineHeight());
	int btnH = lineHeight() + m.px(24);
	int gap = m.px(16);
	int h = pad + titleH + gap + m.px(2) + gap + msgH + gap * 2 + int(buttons.size()) * (btnH + gap) - gap + pad;
	boxRect = {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {r.xCenter() + w / 2, r.yCenter() + h / 2}};
	fixedBg.round(boxRect, Colors::dialog, m.px(15));
	int x = boxRect.x + pad, x2 = boxRect.x2 - pad;
	int y = boxRect.y + pad;
	text(title, {{x, y}, {x2, y + titleH}}, Colors::text, LC2DO, Font::bold, false);
	y += titleH + gap;
	divider(y, x, x2, false);
	y += m.px(2) + gap;
	msg.rect = {{x, y}, {x2, y + msgH}};
	y += msgH + gap * 2;
	for(auto &&[i, b] : enumerate(buttons))
	{
		WRect br{{x, y}, {x2, y + btnH}};
		if(b.primary)
			fixedBg.round(br, Colors::button, m.px(8));
		else
			fixedBg.roundStroke(br, Colors::button, m.px(8));
		text(b.label, br, Colors::text, C2DO, Font::normal, false);
		addTarget({.rect = br, .scroll = false, .radius = m.px(8), .onClick = [this, i](const Input::Event &e)
		{
			auto action = buttons[i].action;
			dismiss();
			if(action)
				action(e);
		}});
		y += btnH + gap;
	}
	scrollRect = boxRect;
	if(keyNav && focus <= 0 && targets.size() > 1)
		focus = 1;
}

bool DialogView::keyEvent(const Input::KeyEvent &key, const Input::Event &)
{
	if(key.pushed(Input::DefaultKey::CANCEL))
	{
		dismiss();
		return true;
	}
	return false;
}

// ChoiceView

ChoiceView::ChoiceView(ViewAttachParams attach, std::string title, std::vector<std::string> items, int selected, OnSelect onSelect):
	CanvasView{attach},
	title{std::move(title)}, items{std::move(items)}, selected{selected}, onSelect{std::move(onSelect)} 
{
	underlay = &app().viewController().top();
}

void ChoiceView::build()
{
	auto r = fullRect;
	fixedBg.rect(r, rgb(0, .55f));
	// a tap outside the box closes it
	addTarget({.rect = r, .scroll = false, .onClick = [this](const Input::Event &e)
		{
			if(auto m = e.motionEvent(); m && boxRect.overlaps(m->pos()))
				return;
			dismiss();
		}, .focusOutline = false, .focusable = false});
	int w = std::min(r.xSize() - m.px(30), m.px(520));
	int pad = m.px(22);
	int titleH = lineHeight(Font::bold);
	int rowH = lineHeight() + m.px(28);
	int headH = pad + titleH + m.px(16) + m.px(2);
	int listH = int(items.size()) * rowH;
	int maxH = r.ySize() * 85 / 100;
	int h = std::min(maxH, headH + m.px(8) + listH + pad);
	boxRect = {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {r.xCenter() + w / 2, r.yCenter() + h / 2}};
	fixedBg.round(boxRect, Colors::dialog, m.px(15));
	int x = boxRect.x + pad, x2 = boxRect.x2 - pad;
	text(title, {{x, boxRect.y + pad}, {x2, boxRect.y + pad + titleH}}, Colors::text, LC2DO, Font::bold, false);
	int y = boxRect.y + pad + titleH + m.px(16);
	divider(y, x, x2, false);
	y += m.px(2) + m.px(8);
	scrollRect = {{boxRect.x, y}, {boxRect.x2, boxRect.y2 - pad}};
	contentHeight = listH;
	int iconSize = m.px(26);
	for(auto &&[i, item] : enumerate(items))
	{
		WRect row{{x - m.px(8), y}, {x2 + m.px(8), y + rowH}};
		bool sel = int(i) == selected;
		text(item, {{x, row.y}, {x2 - iconSize - m.px(8), row.y2}}, sel ? Colors::accent : Colors::text, LC2DO);
		if(sel)
			scrollBg.icon({{x2 - iconSize, row.yCenter() - iconSize / 2}, {x2, row.yCenter() + iconSize / 2}}, Icon::check, Colors::accent);
		addTarget({.rect = row, .radius = m.px(8), .onClick = [this, i](const Input::Event &e)
		{
			auto select = onSelect;
			dismiss();
			if(select)
				select(i, e);
		}});
		y += rowH;
	}
	if(!scrolledToSelected && selected >= 0 && selected < int(items.size()))
	{
		scrolledToSelected = true;
		int selTop = selected * rowH;
		if(selTop + rowH > scrollRect.ySize())
			setScrollOffset(std::min(selTop - scrollRect.ySize() / 2, std::max(0, listH - scrollRect.ySize())));
		if(keyNav)
			focus = selected + 1; // after the backdrop
	}
}

bool ChoiceView::keyEvent(const Input::KeyEvent &key, const Input::Event &)
{
	if(key.pushed(Input::DefaultKey::CANCEL))
	{
		dismiss();
		return true;
	}
	return false;
}

// MultiChoiceView

MultiChoiceView::MultiChoiceView(ViewAttachParams attach, std::string title, std::vector<std::string> items,
	std::vector<bool> checked, OnDone onDone, size_t minChecked):
	CanvasView{attach},
	title{std::move(title)}, items{std::move(items)}, checked{std::move(checked)},
	onDone{std::move(onDone)}, minChecked{minChecked}
{
	underlay = &app().viewController().top();
	this->checked.resize(this->items.size());
}

void MultiChoiceView::build()
{
	auto r = fullRect;
	fixedBg.rect(r, rgb(0, .55f));
	// a tap outside the box closes it
	addTarget({.rect = r, .scroll = false, .onClick = [this](const Input::Event &e)
		{
			if(auto m = e.motionEvent(); m && boxRect.overlaps(m->pos()))
				return;
			dismiss();
		}, .focusOutline = false, .focusable = false});
	int w = std::min(r.xSize() - m.px(30), m.px(520));
	int pad = m.px(22);
	int titleH = lineHeight(Font::bold);
	int rowH = lineHeight() + m.px(28);
	int btnH = lineHeight() + m.px(24);
	int headH = pad + titleH + m.px(16) + m.px(2) + m.px(8);
	int listH = int(items.size()) * rowH;
	int footH = m.px(16) + btnH + pad;
	int maxH = r.ySize() * 85 / 100;
	int h = std::min(maxH, headH + listH + footH);
	boxRect = {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {r.xCenter() + w / 2, r.yCenter() + h / 2}};
	fixedBg.round(boxRect, Colors::dialog, m.px(15));
	int x = boxRect.x + pad, x2 = boxRect.x2 - pad;
	text(title, {{x, boxRect.y + pad}, {x2, boxRect.y + pad + titleH}}, Colors::text, LC2DO, Font::bold, false);
	int y = boxRect.y + pad + titleH + m.px(16);
	divider(y, x, x2, false);
	y += m.px(2) + m.px(8);
	scrollRect = {{boxRect.x, y}, {boxRect.x2, boxRect.y2 - footH}};
	contentHeight = listH;
	int box = m.px(22);
	for(auto &&[i, item] : enumerate(items))
	{
		WRect row{{x - m.px(8), y}, {x2 + m.px(8), y + rowH}};
		text(item, {{x, row.y}, {x2 - box - m.px(8), row.y2}}, Colors::text, LC2DO);
		checkbox({{x2 - box, row.yCenter() - box / 2}, {x2, row.yCenter() + box / 2}}, checked[i]);
		addTarget({.rect = row, .radius = m.px(8), .onClick = [this, i](const Input::Event &)
		{
			if(checked[i] && size_t(std::ranges::count(checked, true)) <= minChecked)
			{
				app().postMessage("该选项至少需要选择一项！");
				return;
			}
			checked[i] = !checked[i];
			rebuild();
		}});
		y += rowH;
	}
	int by = boxRect.y2 - pad - btnH;
	int half = (x2 - x - m.px(16)) / 2;
	WRect okRect{{x, by}, {x + half, by + btnH}};
	WRect cancelRect{{x2 - half, by}, {x2, by + btnH}};
	button(okRect, "确定", [this](const Input::Event &)
	{
		auto done = onDone;
		auto result = checked;
		dismiss();
		if(done)
			done(result);
	}, false);
	fixedBg.roundStroke(cancelRect, Colors::button, m.px(8));
	text("取消", cancelRect, Colors::text, C2DO, Font::normal, false);
	addTarget({.rect = cancelRect, .scroll = false, .radius = m.px(8), .onClick = [this](const Input::Event &) { dismiss(); }});
}

bool MultiChoiceView::keyEvent(const Input::KeyEvent &key, const Input::Event &)
{
	if(key.pushed(Input::DefaultKey::CANCEL))
	{
		dismiss();
		return true;
	}
	return false;
}

}
