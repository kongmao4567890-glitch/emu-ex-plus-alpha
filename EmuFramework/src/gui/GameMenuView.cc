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

#include <emuframework/GameMenuView.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/AppMeta.hh>
#include <emuframework/Cheats.hh>
#include <emuframework/TouchConfigView.hh>
#include <emuframework/MainMenuView.hh>
#include <emuframework/viewUtils.hh>
#include "InputManagerView.hh"
#include "ResetAlertView.hh"
#include <imagine/gui/ScrollView.hh>
#include <imagine/gui/AlertView.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Mat4.hh>
#include <imagine/logger/SystemLogger.hh>
#include <algorithm>
import imagine;

namespace EmuEx
{

[[maybe_unused]] constexpr SystemLogger log{"GameMenuView"};


static Gfx::PackedColor packedColor(float r, float g, float b, float a = 1.f)
{
	return Gfx::PackedColor::format.build(r, g, b, a);
}

static const auto tileColor = [](){ return packedColor(.07f, .13f, .26f, .95f); };
static const auto tileActiveColor = [](){ return packedColor(.16f, .36f, .62f, .95f); };

static void drawColorQuads(Gfx::RendererCommands &cmds, const Gfx::IColQuads &quads, size_t start, size_t count,
	WPt offset = {})
{
	using namespace Gfx;
	if(!count)
		return;
	cmds.basicEffect().disableTexture(cmds);
	cmds.basicEffect().setModelView(cmds, offset == WPt{} ? Mat4::ident() : Mat4::makeTranslate({offset.x, offset.y, 0}));
	cmds.set(BlendMode::ALPHA);
	cmds.setColor(ColorName::WHITE);
	cmds.setVertexArray(quads);
	cmds.setVertexBuffer(quads);
	cmds.drawQuads(start, count);
}

// TileGridView

TileGridView::TileGridView(ViewAttachParams attach, int maxColumns):
	View{attach},
	header{attach.rendererTask, &attach.viewManager.defaultFace},
	quads{attach.rendererTask, {.size = 32}},
	maxColumns{maxColumns} {}

void TileGridView::addTile(std::string label, Action action)
{
	if(tiles.size() == 32)
		return;
	auto tile = std::make_unique<Tile>();
	tile->text = TextMenuItem{label, attachParams()};
	tile->action = std::move(action);
	tiles.emplace_back(std::move(tile));
}

void TileGridView::setTileLabel(size_t idx, std::string label)
{
	if(idx >= tiles.size())
		return;
	tiles[idx]->text.compile(label);
	postDraw();
}

void TileGridView::setHeader(std::string text)
{
	hasHeader = text.size();
	header.resetString(text);
	if(viewRect().xSize() > 0)
		place();
	postDraw();
}

int TileGridView::preferredHeight(int width) const
{
	if(tiles.empty())
		return 0;
	int textH = tiles[0]->text.ySize();
	int pad = std::max(4, textH / 2);
	int cols = std::min<int>(maxColumns, tiles.size());
	while(cols > 1 && (width - pad * (cols + 1)) / cols < textH * 4)
		cols--;
	int rows = (int(tiles.size()) + cols - 1) / cols;
	return pad + rows * (textH * 3 + pad);
}

void TileGridView::place()
{
	auto r = viewRect();
	int textH = tiles.size() ? tiles[0]->text.ySize() : header.nominalHeight();
	int pad = std::max(4, textH / 2);
	int y = r.y + pad;
	if(hasHeader)
	{
		header.compile({.maxLineSize = r.xSize() - pad * 2});
		headerRect = {{r.x + pad, y}, {r.x2 - pad, y + header.fullHeight()}};
		y = headerRect.y2 + pad;
	}
	if(tiles.empty())
		return;
	int cols = std::min<int>(maxColumns, tiles.size());
	while(cols > 1 && (r.xSize() - pad * (cols + 1)) / cols < textH * 4)
		cols--;
	int tileW = (r.xSize() - pad * (cols + 1)) / cols;
	int tileH = textH * 3;
	for(auto &&[i, tile] : enumerate(tiles))
	{
		int col = i % cols, row = i / cols;
		WPt pos{r.x + pad + col * (tileW + pad), y + row * (tileH + pad)};
		tile->rect = {pos, {pos.x + tileW, pos.y + tileH}};
		tile->text.place();
	}
	writeQuads();
}

void TileGridView::writeQuads()
{
	for(auto &&[i, tile] : enumerate(tiles))
	{
		bool active = int(i) == selected || int(i) == pressed;
		quads.write(i, {.bounds = tile->rect.as<int16_t>(), .color = active ? tileActiveColor() : tileColor()});
	}
}

void TileGridView::prepareDraw()
{
	header.makeGlyphs();
	for(auto &tile : tiles)
		tile->text.prepareDraw();
}

void TileGridView::draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams) const
{
	using namespace Gfx;
	if(hasHeader)
		header.draw(cmds, headerRect.pos(LT2DO), LT2DO, Color{.8f, .8f, .8f});
	drawColorQuads(cmds, quads, 0, tiles.size());
	for(auto &tile : tiles)
	{
		tile->text.draw(cmds, {.rect = tile->rect, .color = Color(ColorName::WHITE), .align = C2DO});
	}
}

int TileGridView::tileAt(WPt pos) const
{
	for(auto &&[i, tile] : enumerate(tiles))
	{
		if(tile->rect.overlaps(pos))
			return i;
	}
	return -1;
}

void TileGridView::activate(int idx, const Input::Event &e)
{
	if(idx < 0 || idx >= int(tiles.size()) || !tiles[idx]->action)
		return;
	// The action may close the view that owns this grid, so run a copy and
	// touch nothing afterwards
	auto action = tiles[idx]->action;
	action(e);
}

void TileGridView::onAddedToController(ViewController *, const Input::Event &e)
{
	if(e.keyEvent() && tiles.size())
	{
		selected = 0;
		writeQuads();
	}
}

bool TileGridView::inputEvent(const Input::Event &e, ViewInputEventParams)
{
	if(auto m = e.motionEvent())
	{
		if(!m->isPointer())
			return false;
		if(m->pushed())
		{
			pressed = tileAt(m->pos());
			if(pressed < 0)
				return false;
			selected = -1;
			writeQuads();
			postDraw();
			return true;
		}
		if(m->isOff())
		{
			int idx = std::exchange(pressed, -1);
			if(idx < 0)
				return false;
			writeQuads();
			postDraw();
			if(!m->canceled() && tileAt(m->pos()) == idx)
				activate(idx, e);
			return true;
		}
		return pressed >= 0;
	}
	auto &key = *e.keyEvent();
	if(!key.pushed() || tiles.empty())
		return false;
	if(key.pushed(Input::DefaultKey::CONFIRM))
	{
		if(selected < 0)
			return false;
		activate(selected, e);
		return true;
	}
	int count = tiles.size();
	int cols = std::max(1, count > 1 && tiles[1]->rect.y == tiles[0]->rect.y ?
		int(std::ranges::count_if(tiles, [&](auto &t){ return t->rect.y == tiles[0]->rect.y; })) : 1);
	int next = selected;
	if(key.pushed(Input::DefaultKey::RIGHT))
		next = selected < 0 ? 0 : std::min(count - 1, selected + 1);
	else if(key.pushed(Input::DefaultKey::LEFT))
		next = selected < 0 ? 0 : std::max(0, selected - 1);
	else if(key.pushed(Input::DefaultKey::DOWN))
		next = selected < 0 ? 0 : std::min(count - 1, selected + cols);
	else if(key.pushed(Input::DefaultKey::UP))
		next = selected < 0 ? 0 : std::max(0, selected - cols);
	else
		return false;
	selected = next;
	writeQuads();
	postDraw();
	return true;
}

// Saved states page

class SaveStatesView : public ScrollView, public EmuAppHelper
{
public:
	SaveStatesView(ViewAttachParams attach):
		ScrollView{attach},
		loadLabel{"读档", attach},
		overwriteLabel{"覆盖", attach},
		deleteLabel{"删除", attach},
		renameLabel{"改名", attach},
		newSaveLabel{"新建存档", attach},
		emptyLabel{"还没有存档，点下方「新建存档」保存当前进度", attach},
		quads{attach.rendererTask, {.size = maxQuads}},
		thumbQuads{attach.rendererTask, {.size = maxEntries}} {}

	void place() override
	{
		fullRect = viewRect();
		layout();
	}

	void onShow() override
	{
		ScrollView::onShow();
		reload();
	}

	void prepareDraw() override
	{
		for(auto *l : {&loadLabel, &overwriteLabel, &deleteLabel, &renameLabel, &newSaveLabel, &emptyLabel})
			l->prepareDraw();
		for(auto &e : entries)
		{
			e->name.prepareDraw();
			e->date.prepareDraw();
		}
	}

	void draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams) const override
	{
		using namespace Gfx;
		WPt scroll{0, -scrollOffset()};
		cmds.setClipRect(renderer().makeClipRect(window(), listRect));
		cmds.setClipTest(true);
		if(listQuadCount)
			drawColorQuads(cmds, quads, 0, listQuadCount, scroll);
		cmds.basicEffect().setModelView(cmds, Mat4::makeTranslate({scroll.x, scroll.y, 0}));
		cmds.set(BlendMode::OFF);
		cmds.setColor(ColorName::WHITE);
		for(auto &&[i, e] : enumerate(entries))
		{
			if(e->tex)
				cmds.basicEffect().drawSprite(cmds, thumbQuads, i, Gfx::TextureSpan{&e->tex});
		}
		auto shift = [&](WRect r) { r += scroll; return r; };
		auto white = Color(ColorName::WHITE);
		auto dim = Color{.65f, .65f, .65f};
		for(auto &e : entries)
		{
			if(e->top + scroll.y > listRect.y2 || e->top + entryH + scroll.y < listRect.y)
				continue;
			e->name.draw(cmds, {.rect = shift(e->nameRect), .color = white, .align = LC2DO});
			e->date.draw(cmds, {.rect = shift(e->dateRect), .color = dim, .align = LC2DO});
			for(auto &b : e->buttons)
			{
				label(b.action).draw(cmds, {.rect = shift(b.rect), .color = white, .align = C2DO});
			}
		}
		if(entries.empty())
			emptyLabel.draw(cmds, {.rect = listRect, .color = dim, .align = C2DO});
		ScrollView::drawScrollContent(cmds);
		cmds.setClipTest(false);
		drawColorQuads(cmds, quads, newSaveQuadIdx, 1);
		newSaveLabel.draw(cmds, {.rect = newSaveRect, .color = white, .align = C2DO});
	}

	bool inputEvent(const Input::Event &e, ViewInputEventParams) override
	{
		auto m = e.motionEvent();
		if(!m || !m->isPointer())
			return false;
		if(m->pushed() && newSaveRect.overlaps(m->pos()))
		{
			pressed = {.entry = -2, .action = Action::NewSave};
			return true;
		}
		if(pressed.entry == -2)
		{
			if(m->isOff())
			{
				pressed = {};
				if(!m->canceled() && newSaveRect.overlaps(m->pos()))
					run(-1, Action::NewSave, e);
			}
			return true;
		}
		if(scrollInputEvent(*m))
		{
			pressed = {};
			return true;
		}
		auto contentPos = m->pos() + WPt{0, scrollOffset()};
		if(m->pushed())
		{
			if(!listRect.overlaps(m->pos()))
				return false;
			pressed = hit(contentPos);
			return pressed.entry >= 0;
		}
		if(m->isOff())
		{
			auto p = std::exchange(pressed, {});
			if(p.entry < 0 || m->canceled())
				return false;
			auto h = hit(contentPos);
			if(h.entry == p.entry && h.action == p.action)
				run(p.entry, p.action, e);
			return true;
		}
		return pressed.entry >= 0;
	}

private:
	enum class Action : uint8_t { Load, Overwrite, Delete, Rename, NewSave };
	static constexpr int maxEntries = 11; // 10 slots + autosave
	static constexpr int maxQuads = maxEntries * 6 + 1;

	struct Button
	{
		WRect rect;
		Action action;
	};

	struct Entry
	{
		int slot{}; // -1 for the autosave
		std::string nameStr;
		TextMenuItem name;
		TextMenuItem date;
		Gfx::Texture tex;
		WSize thumbSize{};
		WallClockTimePoint time{};
		int top{};
		WRect thumbRect, nameRect, dateRect;
		StaticArrayList<Button, 4> buttons;
	};

	struct Hit
	{
		int entry{-1};
		Action action{};
	};

	TextMenuItem loadLabel, overwriteLabel, deleteLabel, renameLabel, newSaveLabel, emptyLabel;
	std::vector<std::unique_ptr<Entry>> entries;
	Gfx::IColQuads quads;
	Gfx::ITexQuads thumbQuads;
	WRect fullRect{}, listRect{}, newSaveRect{};
	int entryH{};
	size_t listQuadCount{};
	size_t newSaveQuadIdx{};
	Hit pressed{};

	const TextMenuItem &label(Action a) const
	{
		switch(a)
		{
			case Action::Load: return loadLabel;
			case Action::Overwrite: return overwriteLabel;
			case Action::Delete: return deleteLabel;
			case Action::Rename: return renameLabel;
			case Action::NewSave: return newSaveLabel;
		}
		return loadLabel;
	}

	Hit hit(WPt contentPos) const
	{
		for(auto &&[i, e] : enumerate(entries))
		{
			for(auto &b : e->buttons)
			{
				if(b.rect.overlaps(contentPos))
					return {.entry = int(i), .action = b.action};
			}
		}
		return {};
	}

	void reload()
	{
		entries.clear();
		auto &app = this->app();
		auto &sys = app.system();
		if(!sys.hasContent())
		{
			layout();
			return;
		}
		auto ctx = appContext();
		for(int slot = 0; slot < 10; slot++)
		{
			if(!sys.stateExists(slot))
				continue;
			auto e = std::make_unique<Entry>();
			e->slot = slot;
			auto info = app.stateSlotInfo(slot);
			auto path = sys.statePath(slot);
			e->nameStr = info.name;
			e->name = TextMenuItem{info.name, attachParams()};
			e->date = TextMenuItem{ctx.fileUriFormatLastWriteTimeLocal(path), attachParams()};
			e->time = ctx.fileUriLastWriteTime(path);
			if(info.thumbnail)
			{
				auto pix = info.thumbnail.pixmap();
				e->tex = renderer().makeTexture(Gfx::TextureConfig{pix.desc(), Gfx::SamplerConfigs::noMipClamp});
				e->tex.write(0, pix, {});
				e->thumbSize = {pix.w(), pix.h()};
			}
			entries.emplace_back(std::move(e));
		}
		if(app.autosaveManager.hasState())
		{
			auto e = std::make_unique<Entry>();
			e->slot = -1;
			e->nameStr = "自动存档";
			e->name = TextMenuItem{"自动存档", attachParams()};
			e->date = TextMenuItem{app.autosaveManager.stateTimeAsString(), attachParams()};
			e->time = app.autosaveManager.stateTime();
			entries.emplace_back(std::move(e));
		}
		// newest first
		std::ranges::stable_sort(entries, [](auto &a, auto &b){ return a->time > b->time; });
		layout();
		postDraw();
	}

	void layout()
	{
		if(fullRect.xSize() <= 0)
			return;
		auto r = fullRect;
		int textH = loadLabel.ySize();
		int p = std::max(4, textH / 2);
		int btnH = textH * 2;
		newSaveRect = {{r.x + p, r.y2 - p - btnH}, {r.x2 - p, r.y2 - p}};
		listRect = {{r.x, r.y}, {r.x2, newSaveRect.y - p}};
		int thumbH = textH * 4;
		int thumbW = thumbH * 4 / 3;
		int btnW = textH * 4;
		entryH = p + thumbH + p + btnH + p * 2;
		for(auto *l : {&loadLabel, &overwriteLabel, &deleteLabel, &renameLabel, &newSaveLabel})
			l->place();
		emptyLabel.place();
		size_t q = 0;
		for(auto &&[i, e] : enumerate(entries))
		{
			e->top = listRect.y + int(i) * entryH;
			int y = e->top + p;
			// letterbox the thumbnail into its box
			WRect box{{r.x + p, y}, {r.x + p + thumbW, y + thumbH}};
			if(e->thumbSize.x > 0 && e->thumbSize.y > 0)
			{
				int w = thumbW, h = thumbW * e->thumbSize.y / e->thumbSize.x;
				if(h > thumbH)
				{
					h = thumbH;
					w = thumbH * e->thumbSize.x / e->thumbSize.y;
				}
				e->thumbRect = {{box.x + (thumbW - w) / 2, box.y + (thumbH - h) / 2}, {}};
				e->thumbRect.x2 = e->thumbRect.x + w;
				e->thumbRect.y2 = e->thumbRect.y + h;
				thumbQuads.write(i, {.bounds = e->thumbRect.as<int16_t>(), .textureSpan = Gfx::TextureSpan{&e->tex}});
			}
			// placeholder box behind the picture (and in place of a missing one)
			quads.write(q++, {.bounds = box.as<int16_t>(), .color = packedColor(.12f, .12f, .16f)});
			int textX = box.x2 + p;
			e->nameRect = {{textX, y}, {r.x2 - p, y + thumbH / 2}};
			e->dateRect = {{textX, y + thumbH / 2}, {r.x2 - p, y + thumbH}};
			e->name.place();
			e->date.place();
			e->buttons.clear();
			int bx = r.x + p;
			int by = y + thumbH + p;
			auto addButton = [&](Action a)
			{
				WRect rect{{bx, by}, {bx + btnW, by + btnH}};
				e->buttons.emplace_back(Button{rect, a});
				quads.write(q++, {.bounds = rect.as<int16_t>(), .color = tileColor()});
				bx += btnW + p;
			};
			addButton(Action::Load);
			if(e->slot >= 0)
				addButton(Action::Overwrite);
			addButton(Action::Delete);
			if(e->slot >= 0)
				addButton(Action::Rename);
			// separator
			int sepY = e->top + entryH - 1;
			quads.write(q++, {.bounds = WRect{{r.x + p, sepY}, {r.x2 - p, sepY + 1}}.as<int16_t>(),
				.color = packedColor(.25f, .25f, .3f)});
		}
		listQuadCount = q;
		newSaveQuadIdx = q;
		quads.write(q++, {.bounds = newSaveRect.as<int16_t>(), .color = tileColor()});
		setViewRect(listRect, listRect);
		setContentSize({listRect.xSize(), int(entries.size()) * entryH});
	}

	int freeSlot() const
	{
		auto &sys = app().system();
		for(int slot = 0; slot < 10; slot++)
		{
			if(!sys.stateExists(slot))
				return slot;
		}
		return -1;
	}

	void run(int entryIdx, Action action, const Input::Event &e)
	{
		auto &emuApp = this->app();
		if(action == Action::NewSave)
		{
			int slot = freeSlot();
			if(slot < 0)
			{
				emuApp.postErrorMessage("存档位已满（最多 10 个），请覆盖或删除旧存档");
				return;
			}
			if(emuApp.saveStateWithSlot(slot, false))
				emuApp.postMessage(std::format("已保存「{}」", emuApp.defaultStateSlotName(slot)));
			reload();
			return;
		}
		if(entryIdx < 0 || entryIdx >= int(entries.size()))
			return;
		int slot = entries[entryIdx]->slot;
		std::string name = entries[entryIdx]->nameStr;
		switch(action)
		{
			case Action::Load:
			{
				bool ok = slot >= 0 ? emuApp.loadStateWithSlot(slot) : emuApp.autosaveManager.load(AutosaveActionSource::Manual);
				if(ok)
					emuApp.showEmulation();
				return;
			}
			case Action::Overwrite:
				pushAndShowModal(makeView<YesNoAlertView>(std::format("用当前进度覆盖「{}」？", name),
					YesNoAlertView::Delegates
					{
						.onYes = [this, slot]
						{
							if(app().saveStateWithSlot(slot, false))
								app().postMessage("已覆盖存档");
							reload();
						}
					}), e);
				return;
			case Action::Delete:
				pushAndShowModal(makeView<YesNoAlertView>(std::format("删除「{}」？", name),
					YesNoAlertView::Delegates
					{
						.onYes = [this, slot]
						{
							if(slot >= 0)
								app().deleteStateSlot(slot);
							else
								app().autosaveManager.clearState();
							reload();
						}
					}), e);
				return;
			case Action::Rename:
				pushAndShowNewCollectTextInputView(attachParams(), e, "输入存档名称", name.c_str(),
					[this, slot](CollectTextInputView &, const char *str)
					{
						if(str && std::string_view{str}.size())
						{
							app().renameStateSlot(slot, str);
							reload();
						}
						return true;
					});
				return;
			case Action::NewSave:
				return;
		}
	}
};

// GameMenuView

GameMenuView::GameMenuView(ViewAttachParams attach, GameMenuTab tab_):
	View{attach},
	tabText
	{
		TextMenuItem{"常规", attach},
		TextMenuItem{"金手指", attach},
		TextMenuItem{"存档", attach},
		TextMenuItem{"倒带", attach},
		TextMenuItem{"虚拟按键", attach},
	},
	leftBtn{"L", attach},
	rightBtn{"R", attach},
	quads{attach.rendererTask, {.size = 16}},
	tab{tab_} {}

GameMenuView::~GameMenuView() = default;

std::unique_ptr<View> GameMenuView::makePage(GameMenuTab t)
{
	switch(t)
	{
		case GameMenuTab::General: return makeGeneralPage();
		case GameMenuTab::Cheats:
			if(AppMeta::hasCheats)
			{
				return makeView<CheatsView>();
			}
			else
			{
				auto page = std::make_unique<TileGridView>(attachParams());
				page->setHeader("这个模拟器不支持金手指");
				return page;
			}
		case GameMenuTab::Saves: return std::make_unique<SaveStatesView>(attachParams());
		case GameMenuTab::Rewind: return makeRewindPage();
		case GameMenuTab::VControls: return makeView<TouchConfigView>(app().defaultVController());
	}
	return makeGeneralPage();
}

static std::string fastForwardLabel(EmuApp &app)
{
	return app.viewController().inputView.fastForwardLatched() ? "加速：开" : "加速：关";
}

static std::string floatButtonLabel(EmuApp &app)
{
	if(!app.showFloatButton)
		return "悬浮标：隐藏";
	return app.floatButtonOnRight ? "悬浮标：右" : "悬浮标：左";
}

static std::string systemInfoLabel(EmuApp &app)
{
	return app.showSystemInfo ? "系统信息：开" : "系统信息：关";
}

std::unique_ptr<TileGridView> GameMenuView::makeGeneralPage()
{
	auto page = std::make_unique<TileGridView>(attachParams());
	page->addTile("继续游戏", [this](const Input::Event &) { app().showEmulation(); });
	page->addTile("基本设置", [this](const Input::Event &e) { pushAndShow(makeOptionCategoryView(attachParams()), e); });
	page->addTile("截图", [this](const Input::Event &)
	{
		if(!system().hasContent())
			return;
		app().video.takeGameScreenshot();
		system().runFrame({}, &app().video, nullptr);
	});
	page->addTile(fastForwardLabel(app()), [this](const Input::Event &)
	{
		app().viewController().inputView.toggleFastForwardLatch();
		refreshGeneralLabels();
	});
	page->addTile("按键设置", [this](const Input::Event &e) { pushAndShow(makeView<InputManagerView>(app().inputManager), e); });
	page->addTile("模拟器设置", [this](const Input::Event &e)
	{
		pushAndShow(app().makeView(attachParams(), EmuApp::ViewID::SYSTEM_ACTIONS), e);
	});
	page->addTile("重新加载", [this](const Input::Event &e) { pushAndShowModal(resetAlertView(attachParams(), app()), e); });
	page->addTile("退出游戏", [this](const Input::Event &e) { pushAndShowModal(app().makeCloseContentView(), e); });
	page->addTile("返回游戏列表", [this](const Input::Event &e) { app().viewController().showGameList(e); });
	page->addTile(floatButtonLabel(app()), [this](const Input::Event &)
	{
		auto &app = this->app();
		if(!app.showFloatButton)
		{
			app.showFloatButton = true;
			app.floatButtonOnRight = false;
		}
		else if(!app.floatButtonOnRight)
		{
			app.floatButtonOnRight = true;
		}
		else
		{
			app.showFloatButton = false;
		}
		refreshGeneralLabels();
	});
	page->addTile(systemInfoLabel(app()), [this](const Input::Event &)
	{
		app().showSystemInfo = !app().showSystemInfo;
		refreshGeneralLabels();
	});
	generalPage = page.get();
	return page;
}

void GameMenuView::refreshGeneralLabels()
{
	if(!generalPage)
		return;
	generalPage->setTileLabel(3, fastForwardLabel(app()));
	generalPage->setTileLabel(9, floatButtonLabel(app()));
	generalPage->setTileLabel(10, systemInfoLabel(app()));
}

static std::string rewindStatus(EmuApp &app)
{
	auto &rw = app.rewindManager;
	if(!rw.maxStates)
		return "倒带功能未开启。开启后，游戏运行时会定时记录进度，可以随时退回到之前的画面。";
	return std::format("可倒带 {} 步（每 {} 秒记录一次，最多保留 {} 步）",
		rw.availableStates(), rw.saveTimer.frequency.count(), rw.maxStates);
}

std::unique_ptr<TileGridView> GameMenuView::makeRewindPage()
{
	auto page = std::make_unique<TileGridView>(attachParams());
	auto rewind = [this](int steps)
	{
		auto &app = this->app();
		if(!app.rewindManager.availableStates())
		{
			app.postMessage("没有可以倒带的记录");
			return;
		}
		for(int i = 0; i < steps && app.rewindManager.availableStates(); i++)
			app.rewindManager.rewindState(app);
		app.showEmulation();
	};
	page->addTile("倒带 1 步", [rewind](const Input::Event &) { rewind(1); });
	page->addTile("倒带 5 步", [rewind](const Input::Event &) { rewind(5); });
	page->addTile("倒带 10 步", [rewind](const Input::Event &) { rewind(10); });
	page->addTile("开启 / 关闭倒带", [this, p = page.get()](const Input::Event &)
	{
		auto &app = this->app();
		app.rewindManager.updateMaxStates(app.rewindManager.maxStates ? 0 : 60);
		app.defaultVController().updateEnabledUIButtons();
		p->setHeader(rewindStatus(app));
	});
	page->addTile("倒带设置", [this](const Input::Event &e)
	{
		pushAndShow(app().makeView(attachParams(), EmuApp::ViewID::SYSTEM_OPTIONS), e);
	});
	page->setHeader(rewindStatus(app()));
	return page;
}

View &GameMenuView::page(GameMenuTab t, const Input::Event &e)
{
	auto &p = pages[size_t(t)];
	if(!p)
	{
		p = makePage(t);
		if(controller())
			p->setController(controller(), e);
	}
	return *p;
}

void GameMenuView::onAddedToController(ViewController *c, const Input::Event &e)
{
	auto &p = page(tab, e);
	p.setController(c, e);
}

void GameMenuView::selectTab(GameMenuTab t, const Input::Event &e)
{
	if(t == tab && pages[size_t(t)])
		return;
	if(auto *old = currentPage())
		old->onHide();
	tab = t;
	auto &p = page(t, e);
	if(contentRect.xSize() > 0)
	{
		p.setViewRect(contentRect, contentRect);
		p.place();
	}
	p.onShow();
	if(t == GameMenuTab::Rewind)
		static_cast<TileGridView&>(p).setHeader(rewindStatus(app()));
	writeQuads();
	postDraw();
}

void GameMenuView::step(int dir, const Input::Event &e)
{
	int next = (int(tab) + dir + gameMenuTabCount) % gameMenuTabCount;
	selectTab(GameMenuTab(next), e);
}

void GameMenuView::onShow()
{
	refreshGeneralLabels();
	if(auto *p = currentPage())
	{
		p->onShow();
		if(tab == GameMenuTab::Rewind)
			static_cast<TileGridView*>(p)->setHeader(rewindStatus(app()));
	}
}

void GameMenuView::onHide()
{
	if(auto *p = currentPage())
		p->onHide();
}

void GameMenuView::place()
{
	auto r = viewRect();
	int textH = leftBtn.ySize();
	int barH = textH * 2 + textH / 2;
	barRect = {{r.x, r.y}, {r.x2, r.y + barH}};
	int sideW = textH * 2;
	leftRect = {{r.x, r.y}, {r.x + sideW, r.y + barH}};
	rightRect = {{r.x2 - sideW, r.y}, {r.x2, r.y + barH}};
	int tabW = (rightRect.x - leftRect.x2) / gameMenuTabCount;
	for(int i = 0; i < gameMenuTabCount; i++)
	{
		int x = leftRect.x2 + i * tabW;
		tabRects[i] = {{x, r.y}, {x + tabW, r.y + barH}};
		tabText[i].place();
	}
	// narrow screens: the longest label gets a shorter name
	if(tabText[4].xSize() > tabW * 9 / 10)
		tabText[4].compile("按键");
	leftBtn.place();
	rightBtn.place();
	contentRect = {{r.x, barRect.y2}, {r.x2, r.y2}};
	for(auto &p : pages)
	{
		if(!p)
			continue;
		p->setViewRect(contentRect, contentRect);
		p->place();
	}
	writeQuads();
}

void GameMenuView::writeQuads()
{
	auto r = viewRect();
	size_t q = 0;
	quads.write(q++, {.bounds = r.as<int16_t>(), .color = packedColor(.02f, .03f, .07f, .88f)});
	quads.write(q++, {.bounds = barRect.as<int16_t>(), .color = packedColor(.04f, .07f, .14f, .97f)});
	int inset = std::max(2, barRect.ySize() / 12);
	for(int i = 0; i < gameMenuTabCount; i++)
	{
		auto rect = tabRects[i];
		rect.x += inset; rect.x2 -= inset; rect.y += inset; rect.y2 -= inset;
		bool sel = i == int(tab);
		quads.write(q++, {.bounds = rect.as<int16_t>(),
			.color = sel ? packedColor(.13f, .3f, .56f) : packedColor(.06f, .12f, .25f)});
	}
	for(auto rect : {leftRect, rightRect})
	{
		rect.x += inset; rect.x2 -= inset; rect.y += inset; rect.y2 -= inset;
		quads.write(q++, {.bounds = rect.as<int16_t>(), .color = packedColor(0, 0, 0, .9f)});
	}
}

void GameMenuView::prepareDraw()
{
	for(auto &t : tabText)
		t.prepareDraw();
	leftBtn.prepareDraw();
	rightBtn.prepareDraw();
	if(auto *p = currentPage())
		p->prepareDraw();
}

void GameMenuView::draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams) const
{
	using namespace Gfx;
	drawColorQuads(cmds, quads, 0, 2 + gameMenuTabCount + 2);
	for(int i = 0; i < gameMenuTabCount; i++)
	{
		bool sel = i == int(tab);
		tabText[i].draw(cmds, {.rect = tabRects[i], .color = sel ? Color(ColorName::WHITE) : Color{.55f, .7f, .9f}, .align = C2DO});
	}
	leftBtn.draw(cmds, {.rect = leftRect, .color = Color(ColorName::WHITE), .align = C2DO});
	rightBtn.draw(cmds, {.rect = rightRect, .color = Color(ColorName::WHITE), .align = C2DO});
	if(auto *p = currentPage())
		p->draw(cmds);
}

bool GameMenuView::inputEvent(const Input::Event &e, ViewInputEventParams)
{
	if(auto key = e.keyEvent())
	{
		if(key->pushed(Input::DefaultKey::CANCEL))
		{
			app().showEmulation();
			return true;
		}
		if(key->pushed(Input::Keycode::GAME_L1))
		{
			step(-1, e);
			return true;
		}
		if(key->pushed(Input::Keycode::GAME_R1))
		{
			step(1, e);
			return true;
		}
	}
	else if(auto m = e.motionEvent(); m && m->isPointer() && (barRect.overlaps(m->pos()) || pressedTab != -1))
	{
		auto hitAt = [&](WPt pos)
		{
			if(leftRect.overlaps(pos))
				return -2;
			if(rightRect.overlaps(pos))
				return -3;
			for(int i = 0; i < gameMenuTabCount; i++)
			{
				if(tabRects[i].overlaps(pos))
					return i;
			}
			return -1;
		};
		if(m->pushed())
		{
			pressedTab = hitAt(m->pos());
			return true;
		}
		if(m->isOff())
		{
			int p = std::exchange(pressedTab, -1);
			if(p != -1 && !m->canceled() && hitAt(m->pos()) == p)
			{
				if(p == -2)
					step(-1, e);
				else if(p == -3)
					step(1, e);
				else
					selectTab(GameMenuTab(p), e);
			}
			return true;
		}
		return true;
	}
	// may close this view, so nothing after it
	if(auto *p = currentPage())
		return p->inputEvent(e, {.parentPtr = p});
	return false;
}

// QuickMenuView

QuickMenuView::QuickMenuView(ViewAttachParams attach):
	View{attach},
	grid{attach, 4},
	quads{attach.rendererTask, {.size = 1}}
{
	grid.addTile("继续游戏", [this](const Input::Event &) { close(); });
	grid.addTile("金手指", [this](const Input::Event &e) { openTab(GameMenuTab::Cheats, e); });
	grid.addTile("存档", [this](const Input::Event &e) { openTab(GameMenuTab::Saves, e); });
	grid.addTile("倒带", [this](const Input::Event &e) { openTab(GameMenuTab::Rewind, e); });
	grid.addTile(fastForwardLabel(app()), [this](const Input::Event &)
	{
		app().viewController().inputView.toggleFastForwardLatch();
		grid.setTileLabel(4, fastForwardLabel(app()));
	});
	grid.addTile("截图", [this](const Input::Event &)
	{
		if(!system().hasContent())
			return;
		app().video.takeGameScreenshot();
		system().runFrame({}, &app().video, nullptr);
	});
	grid.addTile("设置", [this](const Input::Event &e) { openTab(GameMenuTab::General, e); });
}

void QuickMenuView::openTab(GameMenuTab t, const Input::Event &e)
{
	auto &vc = app().viewController();
	// this view goes first: the game menu takes its place on the stack
	dismiss(false);
	vc.showGameMenu(t, e);
}

void QuickMenuView::close()
{
	auto &app = this->app();
	dismiss(false);
	app.showEmulation();
}

void QuickMenuView::onAddedToController(ViewController *c, const Input::Event &e)
{
	grid.setController(c, e);
}

void QuickMenuView::place()
{
	auto r = viewRect();
	int w = std::min(r.xSize() * 9 / 10, std::max(r.xSize() / 2, r.ySize() * 3 / 2));
	int h = grid.preferredHeight(w);
	panelRect = {{r.xCenter() - w / 2, r.yCenter() - h / 2}, {}};
	panelRect.x2 = panelRect.x + w;
	panelRect.y2 = panelRect.y + h;
	grid.setViewRect(panelRect, panelRect);
	grid.place();
	quads.write(0, {.bounds = panelRect.as<int16_t>(), .color = packedColor(.02f, .03f, .07f, .92f)});
}

void QuickMenuView::prepareDraw()
{
	grid.prepareDraw();
}

void QuickMenuView::draw(Gfx::RendererCommands &__restrict__ cmds, ViewDrawParams) const
{
	drawColorQuads(cmds, quads, 0, 1);
	grid.draw(cmds);
}

bool QuickMenuView::inputEvent(const Input::Event &e, ViewInputEventParams)
{
	if(auto key = e.keyEvent(); key && key->pushed(Input::DefaultKey::CANCEL))
	{
		close();
		return true;
	}
	if(auto m = e.motionEvent(); m && m->isPointer() && m->pushed() && !panelRect.overlaps(m->pos()))
	{
		// a tap outside the panel goes back to the game
		close();
		return true;
	}
	return grid.inputEvent(e, {.parentPtr = &grid});
}

}
