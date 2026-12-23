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

// Drawing kit of the in-game menu: a dark navy theme with rounded panels,
// line icons in circles and pill switches. Shapes and icons come from one
// white-on-transparent atlas (res/ui/gameMenu.png, made by
// tools/gen-game-menu-atlas.mjs) tinted per quad, so a whole page is a
// handful of draw calls.

#include <emuframework/EmuAppHelper.hh>
#include <imagine/gui/ScrollView.hh>
#include <imagine/gfx/GfxText.hh>
#include <imagine/gfx/GlyphTextureSet.hh>
#include <imagine/gfx/Quads.hh>
#include <imagine/gfx/Texture.hh>
#include <imagine/util/rectangle2.h>
#include <functional>
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace IG::Input
{
class Event;
class MotionEvent;
}

namespace EmuEx::GM
{

using namespace IG;

// atlas row 0
enum class Shape : uint8_t
{
	roundFill, roundStroke, topRoundFill, topRoundStroke, circleFill, circleStroke, cornerMask, solid
};

// atlas rows 1+, same order as the icon list in tools/gen-game-menu-atlas.mjs
enum class Icon : uint8_t
{
	settings, crop, zap, navigation, pointer, gamepad, refresh, power,
	floatButton, info, archive, rewind, translate, chevronLeft, chevronRight, edit,
	close, grip, check, trash, plus, minus, save, history,
	play, grid, volume, inbox, monitor, clock, image, keyboard,
	pencil, chevronDown, chevronUp, wand, listChecks, swap, move, pause,
	users, mic, messageCircle, // tools/ui/addMenuIcons.py
};

constexpr Gfx::Color rgb(uint32_t c, float a = 1.f)
{
	return {((c >> 16) & 0xFF) / 255.f, ((c >> 8) & 0xFF) / 255.f, (c & 0xFF) / 255.f, a};
}

namespace Colors
{
	constexpr auto panel = rgb(0x030811, .95f);
	constexpr auto dialog = rgb(0x09101D);
	constexpr auto floatPanel = rgb(0x030811, .8f);
	constexpr auto text = rgb(0x8095AA);
	constexpr auto accent = rgb(0x5091D4);
	constexpr auto tabText = rgb(0x4987C6);
	constexpr auto tip = rgb(0x406080);
	constexpr auto subtle = rgb(0x6E7686);
	constexpr auto disabledText = rgb(0x3A5269);
	constexpr auto button = rgb(0x0E1C35);
	constexpr auto divider = rgb(0x18253D);
	constexpr auto tabFill = rgb(0x04305E);
	constexpr auto tabStroke = rgb(0x43608A);
	constexpr auto tabSelFill = rgb(0x081F38);
	constexpr auto tabSelStroke = rgb(0x154881);
	constexpr auto switchOnTrack = rgb(0x04305E);
	constexpr auto switchOnThumb = rgb(0x43608A);
	constexpr auto switchOffTrack = rgb(0x081F38);
	constexpr auto switchOffThumb = rgb(0x0C345F);
	constexpr auto switchOffText = rgb(0x2C537E);
	constexpr auto seekTrack = rgb(0x162B52);
	constexpr auto seekFill = rgb(0x1F3B6F);
	constexpr auto seekThumb = rgb(0x04305E);
	constexpr auto thumbBg = rgb(0x0C1629);
	constexpr auto battery = rgb(0x30EB7A);
	constexpr auto white = rgb(0xFFFFFF);
	constexpr auto black = rgb(0x000000);
}

// The menu's own sizes are in the reference design's units, about 1/18 of a line of text
struct Metrics
{
	float unit{1};
	int px(float u) const { return std::max(1, int(u * unit + .5f)); }
};

Metrics metrics(const Gfx::GlyphTextureSet &face);
// sizes from the screen alone, like the reference design's own (1 unit = 1/540 of the short side)
Metrics screenMetrics(const Window &);
Gfx::TextureSpan atlas(EmuApp &);

class Painter
{
public:
	Painter() = default;
	Painter(Gfx::RendererTask &) {}
	void clear() { quads.clear(); }
	size_t size() const { return quads.size(); }
	// 9-sliced shape with corners `corner` pixels big, or stretched whole when corner is 0
	void shape(WRect r, Shape, Gfx::Color, int corner = 0);
	void rect(WRect r, Gfx::Color c) { shape(r, Shape::solid, c); }
	void round(WRect r, Gfx::Color c, int radius) { shape(r, Shape::roundFill, c, radius); }
	void roundStroke(WRect r, Gfx::Color c, int radius) { shape(r, Shape::roundStroke, c, radius); }
	void circle(WRect r, Gfx::Color c) { shape(r, Shape::circleFill, c); }
	void ring(WRect r, Gfx::Color c) { shape(r, Shape::circleStroke, c); }
	void icon(WRect r, Icon, Gfx::Color);
	// covers the corners of r outside a rounded rectangle (rounds a picture over a solid background)
	void cornerMasks(WRect r, Gfx::Color, int radius);
	void upload(Gfx::RendererTask &);
	void draw(Gfx::RendererCommands &, Gfx::TextureSpan atlas, WPt offset = {}) const;
	void draw(Gfx::RendererCommands &, Gfx::TextureSpan atlas, size_t start, size_t count, WPt offset = {}) const;

private:
	std::vector<Gfx::ILitTexQuad> quads;
	// own 16-bit indices: the renderer's shared quad indices only cover 32 quads
	Gfx::QuadIndexArray<uint16_t> indices;
	Gfx::ILitTexQuads buff;
	size_t capacity{};

	void add(WRect r, FRect uv, Gfx::Color);
};

enum class Font : uint8_t { normal, bold, small };

// Pool of text labels re-filled by every rebuild
class Labels
{
public:
	struct Label
	{
		Gfx::Text text;
		WRect rect{};
		_2DOrigin align{};
		Gfx::Color color{};
		bool scroll{};
	};

	Labels() = default;
	Labels(Gfx::RendererTask &task): task{&task} {}
	void reset() { used = 0; }
	// lays out the text now so callers can size around it
	Label &add(std::string_view str, Font, const Gfx::GlyphTextureSet &face, WRect rect, Gfx::Color color,
		_2DOrigin align = LC2DO, bool scroll = false, int maxLines = 1);
	void prepareDraw();
	void draw(Gfx::RendererCommands &, bool scroll, WPt offset = {}, std::optional<WRect> clip = {}) const;

private:
	Gfx::RendererTask *task{};
	std::vector<std::unique_ptr<Label>> items;
	size_t used{};
};

// Faces the menu draws with
struct Faces
{
	Gfx::GlyphTextureSet *normal{}, *bold{}, *small{};
	const Gfx::GlyphTextureSet &get(Font f) const
	{
		switch(f)
		{
			case Font::bold: return *bold;
			case Font::small: return *small;
			default: return *normal;
		}
	}
};

Faces faces(EmuApp &, ViewAttachParams);

using Action = std::function<void(const Input::Event &)>;

// A clickable/draggable area of a page
struct Target
{
	WRect rect{};
	bool scroll{true};
	int radius{}; // of the focus outline
	Action onClick{};
	// a held pointer is dragging (x/y pos in the target's coordinates), end = released
	std::function<void(WPt pos, bool end, const Input::Event &)> onDrag{};
	// left/right on a focused target (sliders, switches)
	std::function<void(int dir)> onAdjust{};
	bool focusOutline{true};
	bool focusable{true}; // keys skip it (e.g. the backdrop of a dialog)
};

// Base of the menu's pages: an immediate-mode canvas rebuilt whenever its
// state changes. Subclasses fill it in build(); content added with
// scroll = true sits in the scrolling area (scrollRect) and the rest is fixed.
class CanvasView : public ScrollView, public EmuAppHelper
{
public:
	CanvasView(ViewAttachParams);
	~CanvasView() override;
	void place() override;
	void prepareDraw() override;
	void draw(Gfx::RendererCommands &__restrict__, ViewDrawParams p = {}) const override;
	bool inputEvent(const Input::Event &, ViewInputEventParams p = {}) override;
	void onAddedToController(ViewController *, const Input::Event &) override;
	void rebuild();
	// drop focus/press state when the page goes out of view
	void resetInputState();

protected:
	struct Image
	{
		const Gfx::Texture *tex;
		WRect rect;
		FRect uv;
		bool scroll;
	};

	Metrics m;
	Faces fonts;
	WRect fullRect{};
	WRect appliedScrollRect{};
	Painter fixedBg, scrollBg, scrollFg, fixedFg;
	Labels labels;
	std::vector<Image> images;
	Gfx::ILitTexQuads imageQuads;
	std::vector<Target> targets;
	WRect scrollRect{};
	int contentHeight{};
	int focus{-1};
	int pressed{-1};
	int dragging{-1};
	bool keyNav{};
	// what a dialog shows behind it: the view stack only draws its top view
	const View *underlay{};

	virtual void build() = 0;
	virtual bool keyEvent(const Input::KeyEvent &, const Input::Event &) { return false; }
	// helpers for build()
	Labels::Label &text(std::string_view str, WRect rect, Gfx::Color color, _2DOrigin align = LC2DO,
		Font f = Font::normal, bool scroll = true, int maxLines = 1)
	{
		return labels.add(str, f, fonts.get(f), rect, color, align, scroll, maxLines);
	}
	int textWidth(std::string_view str, Font f = Font::normal);
	int lineHeight(Font f = Font::normal) const { return fonts.get(f).nominalHeight(); }
	Painter &bg(bool scroll) { return scroll ? scrollBg : fixedBg; }
	int addTarget(Target t) { targets.emplace_back(std::move(t)); return targets.size() - 1; }
	void image(const Gfx::Texture &tex, WRect rect, FRect uv = {{}, {1.f, 1.f}}, bool scroll = true) { images.emplace_back(&tex, rect, uv, scroll); }
	// common widgets
	int button(WRect r, std::string_view label, Action, bool scroll = true, bool enabled = true);
	void divider(int y, int x, int x2, bool scroll = true);
	void switchWidget(WRect r, bool on, std::string_view onText = "开启", std::string_view offText = "关闭", bool scroll = true);
	int switchWidth() const;
	int switchHeight() const;
	void checkbox(WRect r, bool on, bool scroll = true);
	void slider(WRect r, float pos, bool scroll = true);
	void roundedImage(const Gfx::Texture &tex, WRect r, FRect uv, int radius, Gfx::Color bgColor, bool scroll = true);
	bool isFocused(int targetIdx) const { return targetIdx == focus || targetIdx == pressed; }
	void scrollToShow(WRect r);
	WPt toContent(WPt windowPos) const { return windowPos + WPt{0, scrollOffset()}; }

	int targetAt(WPt pos) const;

private:
	Gfx::Text measure;

	void moveFocus(int dx, int dy);
	void finishBuild();
};

// Modal dialog in the menu's style: title, message, stacked buttons
class DialogView : public CanvasView
{
public:
	struct Button
	{
		std::string label;
		Action action;
		bool primary{true};
	};

	DialogView(ViewAttachParams, std::string title, std::string message, std::vector<Button>);
	static std::unique_ptr<DialogView> confirm(ViewAttachParams, std::string message, Action onYes,
		std::string title = "温馨提示");

protected:
	std::string title, message;
	std::vector<Button> buttons;
	WRect boxRect{};

	void build() override;
	bool keyEvent(const Input::KeyEvent &, const Input::Event &) override;
};

// Pick one item of a list
class ChoiceView : public CanvasView
{
public:
	using OnSelect = std::function<void(int idx, const Input::Event &)>;

	ChoiceView(ViewAttachParams, std::string title, std::vector<std::string> items, int selected, OnSelect);

protected:
	std::string title;
	std::vector<std::string> items;
	int selected;
	OnSelect onSelect;
	WRect boxRect{};
	bool scrolledToSelected{};

	void build() override;
	bool keyEvent(const Input::KeyEvent &, const Input::Event &) override;
};

// Tick any number of items of a list
class MultiChoiceView : public CanvasView
{
public:
	using OnDone = std::function<void(const std::vector<bool> &)>;

	MultiChoiceView(ViewAttachParams, std::string title, std::vector<std::string> items, std::vector<bool> checked,
		OnDone, size_t minChecked = 1);

protected:
	std::string title;
	std::vector<std::string> items;
	std::vector<bool> checked;
	OnDone onDone;
	size_t minChecked;
	WRect boxRect{};

	void build() override;
	bool keyEvent(const Input::KeyEvent &, const Input::Event &) override;
};

std::string formatLocalTime(WallClockTimePoint, bool withSeconds = false);
// texture coordinates showing the middle of an image filling a box (Android's centerCrop)
FRect centerCropUV(WSize image, WSize box);

}
