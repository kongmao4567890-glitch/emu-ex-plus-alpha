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

#include <emuframework/EmuApp.hh>
#include <emuframework/EmuAppHelper.hh>
#include <emuframework/AppMeta.hh>
#include <emuframework/CheatDatabase.hh>
#include <emuframework/viewUtils.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gui/TableView.hh>
#include <imagine/gui/AlertView.hh>
#include <imagine/gui/MenuItem.hh>
#endif
#ifndef IG_USE_MODULE_STD
#include <algorithm>
#include <string>
#include <vector>
#endif

namespace EmuEx
{

using namespace IG;

// Deletes many cheats at once: tick the ones to go, or clear all / all
// switched-off cheats in one step
class BulkDeleteCheatsView : public TableView, public EmuAppHelper
{
public:
	BulkDeleteCheatsView(ViewAttachParams attach, DelegateFunc<void()> onChanged_):
		TableView{"批量删除金手指", attach, items},
		onChanged{onChanged_},
		deleteSelected
		{
			"删除所选", attach,
			[this](const Input::Event& e)
			{
				auto idxs = selectedIndexes();
				if(idxs.empty())
				{
					app().postMessage("请先勾选要删除的金手指");
					return;
				}
				confirmDelete(std::move(idxs), e);
			}
		},
		deleteDisabled
		{
			"删除所有已关闭的", attach,
			[this](const Input::Event& e)
			{
				std::vector<size_t> idxs;
				for(size_t i = 0; i < enabled.size(); i++)
				{
					if(!enabled[i])
						idxs.push_back(i);
				}
				if(idxs.empty())
				{
					app().postMessage("没有已关闭的金手指");
					return;
				}
				confirmDelete(std::move(idxs), e);
			}
		},
		deleteAll
		{
			"删除全部", attach,
			[this](const Input::Event& e)
			{
				std::vector<size_t> idxs(checks.size());
				for(size_t i = 0; i < idxs.size(); i++)
					idxs[i] = i;
				confirmDelete(std::move(idxs), e);
			}
		},
		selectAll
		{
			"全选", attach,
			[this]()
			{
				bool any = std::ranges::any_of(checks, [](auto& c){ return !c.boolValue(); });
				for(auto& c: checks)
					c.setBoolValue(any);
				updateLabels();
				postDraw();
			}
		}
	{
		loadItems();
	}

protected:
	DelegateFunc<void()> onChanged;
	TextMenuItem deleteSelected, deleteDisabled, deleteAll, selectAll;
	std::vector<BoolMenuItem> checks;
	std::vector<bool> enabled;
	std::vector<size_t> pendingDelete;
	std::vector<MenuItem*> items;

	void loadItems()
	{
		checks.clear();
		enabled.clear();
		system().forEachCheat([this](Cheat& c, std::string_view name)
		{
			bool on = system().isCheatEnabled(c);
			enabled.push_back(on);
			// right-hand text: whether it's ticked for deletion, and whether it's on
			checks.emplace_back(name, attachParams(), false,
				on ? "开启中" : "", on ? "已选（开启中）" : "已选",
				[this](BoolMenuItem& item)
				{
					item.flipBoolValue(*this);
					updateLabels();
				});
			return true;
		});
		items.clear();
		items.emplace_back(&deleteSelected);
		items.emplace_back(&deleteDisabled);
		items.emplace_back(&deleteAll);
		items.emplace_back(&selectAll);
		for(auto& c: checks)
			items.emplace_back(&c);
		updateLabels();
	}

	std::vector<size_t> selectedIndexes() const
	{
		std::vector<size_t> idxs;
		for(size_t i = 0; i < checks.size(); i++)
		{
			if(checks[i].boolValue())
				idxs.push_back(i);
		}
		return idxs;
	}

	void updateLabels()
	{
		auto disabled = std::ranges::count(enabled, false);
		deleteSelected.compile("删除所选（" + std::to_string(selectedIndexes().size()) + " 个）");
		deleteDisabled.compile("删除所有已关闭的（" + std::to_string(disabled) + " 个）");
		deleteAll.compile("删除全部（" + std::to_string(checks.size()) + " 个）");
		bool all = !checks.empty() && std::ranges::all_of(checks, [](auto& c){ return c.boolValue(); });
		selectAll.compile(all ? "全不选" : "全选");
	}

	void confirmDelete(std::vector<size_t> idxs, const Input::Event& e)
	{
		auto msg = "确定删除 " + std::to_string(idxs.size()) + " 个金手指？此操作不可撤销。";
		// menu delegates only hold two pointers' worth of captures
		pendingDelete = std::move(idxs);
		pushAndShowModal(makeView<YesNoAlertView>(msg,
			YesNoAlertView::Delegates{.onYes = [this]{ removeAt(pendingDelete); }}), e);
	}

	// idxs ascending; removing from the back keeps the earlier positions valid
	// whatever container the core keeps its cheats in
	void removeAt(const std::vector<size_t>& idxs)
	{
		size_t removed{};
		for(auto it = idxs.rbegin(); it != idxs.rend(); ++it)
		{
			// one reference only: the delegate holds two pointers' worth of captures
			struct { size_t want, i; Cheat* target; } find{*it, 0, nullptr};
			system().forEachCheat([&find](Cheat& c, std::string_view)
			{
				if(find.i++ == find.want)
				{
					find.target = &c;
					return false;
				}
				return true;
			});
			if(find.target && system().removeCheat(*find.target))
				removed++;
		}
		app().postMessage("已删除 " + std::to_string(removed) + " 个金手指");
		if(onChanged)
			onChanged();
		loadItems();
		resetScroll();
		place();
		postDraw();
	}
};

class CheatsView : public TableView, public EmuAppHelper
{
public:
	CheatsView(ViewAttachParams attach):
		TableView
		{
			"金手指",
			attach,
			[this](ItemMessage msg) -> ItemReply
			{
				return msg.visit(overloaded
				{
					[&](const ItemsMessage&) -> ItemReply { return headerItems() + cheats.size(); },
					[&](const GetItemMessage& m) -> ItemReply
					{
						size_t idx = m.idx;
						if(idx == 0)
							return &edit;
						if(hasLocalDb && idx == 1)
							return &local;
						if(!cheats.empty() && idx == headerItems() - 1)
							return &bulkDelete;
						return &cheats[idx - headerItems()];
					},
				});
			}
		},
		edit
		{
			"添加/编辑", attach,
			[this](const Input::Event& e)
			{
				auto editCheatsView = AppMeta::makeEditCheatsView(attachParams(), *this);
				pushAndShow(std::move(editCheatsView), e);
			}
		},
		local
		{
			"本地金手指库", attach,
			[this](const Input::Event& e)
			{
				pushAndShow(makeView<LocalCheatsView>([this]{ onCheatsChanged(); }), e);
			}
		},
		bulkDelete
		{
			"批量删除", attach,
			[this](const Input::Event& e)
			{
				pushAndShow(makeView<BulkDeleteCheatsView>([this]{ onCheatsChanged(); }), e);
			}
		}
	{
		hasLocalDb = CheatDatabase::exists(appContext());
		loadCheatItems();
	}

	void onCheatsChanged()
	{
		auto selectedCell = selected;
		loadCheatItems();
		highlightCell(selectedCell);
		place();
	}

protected:
	TextMenuItem edit, local, bulkDelete;
	std::vector<BoolMenuItem> cheats;
	bool hasLocalDb{};

	size_t headerItems() const { return (hasLocalDb ? 2 : 1) + (cheats.empty() ? 0 : 1); }

	void loadCheatItems()
	{
		cheats.clear();
		system().forEachCheat([this](auto& c, std::string_view name)
		{
			cheats.emplace_back(name, attachParams(), system().isCheatEnabled(c), [this, &c](BoolMenuItem& item)
			{
				system().setCheatEnabled(c, item.flipBoolValue(*this));
			});
			return true;
		});
	}
};

class BaseEditCheatsView : public TableView, public EmuAppHelper
{
public:
	BaseEditCheatsView(ViewAttachParams attach, CheatsView& cheatsView, TableView::ItemSourceDelegate itemSrc):
		TableView
		{
			"编辑金手指",
			attach,
			itemSrc
		},
		cheatsViewPtr{&cheatsView}
	{
		loadCheatItems();
	}

	void onCheatsChanged()
	{
		auto selectedCell = selected;
		loadCheatItems();
		highlightCell(selectedCell);
		place();
		cheatsViewPtr->onCheatsChanged();
	}

protected:
	std::vector<TextMenuItem> cheats;
	CheatsView* cheatsViewPtr;

	void loadCheatItems()
	{
		cheats.clear();
		system().forEachCheat([this](Cheat& c, std::string_view name)
		{
			cheats.emplace_back(name, attachParams(), [this, &c](const Input::Event& e)
			{
				pushAndShow(AppMeta::makeEditCheatView(attachParams(), c, *this), e);
			});
			return true;
		});
	}

	void addNewCheat(const char* promptStr, const Input::Event& e, unsigned flags = 0)
	{
		pushAndShowNewCollectTextInputView(attachParams(), e, promptStr, "",
			[this, flags](CollectTextInputView& view, const char* str)
			{
				auto cheatPtr = system().newCheat(app(), "", {str, flags});
				if(!cheatPtr)
					return true;
				onCheatsChanged();
				view.dismiss();
				pushAndShowNewCollectTextInputView(attachParams(), {}, "输入描述", "",
					[this, &cheat = *cheatPtr](CollectTextInputView &view, const char *str)
					{
						if(!system().setCheatName(cheat, str))
						{
							app().postMessage(true, "同名金手指已存在");
							return true;
						}
						onCheatsChanged();
						view.dismiss();
						return false;
					});
				return false;
			});
	}
};

class BaseEditCheatView : public TableView, public EmuAppHelper
{
public:
	BaseEditCheatView(UTF16Convertible auto &&viewName, ViewAttachParams attach, Cheat& cheat,
		BaseEditCheatsView& editCheatsView_):
		TableView
		{
			IG_forward(viewName),
			attach,
			items
		},
		cheatPtr{&cheat},
		editCheatsView{editCheatsView_},
		name
		{
			system().cheatName(cheat), attach,
			[this](const Input::Event &e)
			{
				pushAndShowNewCollectValueInputView<const char*>(attachParams(), e,
					"输入描述", system().cheatName(*cheatPtr),
					[this](CollectTextInputView&, auto str)
					{
						if(!system().setCheatName(*cheatPtr, str))
						{
							app().postMessage(true, "同名金手指已存在");
							return false;
						}
						name.compile(str);
						onCheatsChanged();
						postDraw();
						return true;
					});
			}
		},
		remove
		{
			"删除", attach,
			[this](const Input::Event &e)
			{
				pushAndShowModal(makeView<YesNoAlertView>("确定删除此金手指？",
					YesNoAlertView::Delegates{.onYes = [this]{ removeCheat(); }}), e);
			}
		} {}

	void onCheatsChanged() { editCheatsView.onCheatsChanged(); }

	void removeCheat()
	{
		system().removeCheat(*cheatPtr);
		onCheatsChanged();
		dismiss();
	}

	void removeCheatCode(this auto&& self, CheatCode& c)
	{
		self.cheatPtr = self.system().removeCheatCode(*self.cheatPtr, c);
		self.onCheatsChanged();
		if(!self.cheatPtr)
			self.dismiss();
		else
			self.loadItems();
	}

	bool modifyCheatCode(this auto&& self, CheatCode& c, CheatCodeDesc desc)
	{
		if(!std::strlen(desc.str))
		{
			self.removeCheatCode(c);
			return true;
		}
		if(!self.system().modifyCheatCode(self.app(), *self.cheatPtr, c, desc))
		{
			self.postDraw();
			return false;
		}
		self.onCheatsChanged();
		self.loadItems();
		self.place();
		self.postDraw();
		return true;
	}

protected:
	Cheat* cheatPtr;
	BaseEditCheatsView& editCheatsView;
	std::vector<MenuItem*> items;
	std::vector<DualTextMenuItem> codes;
	TextMenuItem name, remove;

	void addNewCheatCode(this auto&& self, const char* promptStr, const Input::Event& e, unsigned flags = 0)
	{
		pushAndShowNewCollectTextInputView(self.attachParams(), e, promptStr, "",
			[&self, flags](CollectTextInputView& view, const char* str)
			{
				if(!self.system().addCheatCode(self.app(), self.cheatPtr, {str, flags}))
					return true;
				self.loadItems();
				self.onCheatsChanged();
				view.dismiss();
				return false;
			});
	}
};

}
