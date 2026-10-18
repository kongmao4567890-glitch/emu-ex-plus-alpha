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

#include "GameMenuUI.hh"
#include <emuframework/GameMenuView.hh>

namespace EmuEx
{

std::unique_ptr<GM::CanvasView> makeGameMenuTabPage(ViewAttachParams, GameMenuView &, GameMenuTab);
std::unique_ptr<GM::CanvasView> makeGameMenuSubPage(ViewAttachParams, GameMenuView &, GameMenuPage);
// the on-screen controls editor, saving into the config in use
std::unique_ptr<View> makeVControlsEditor(ViewAttachParams);

// actions shared by the menu's pages and the in-game floating bar
namespace GameActions
{
void screenshot(EmuApp &);
// steps through off and the enabled fast-forward speeds
void cycleSpeed(EmuApp &);
std::string speedLabel(EmuApp &);
void toggleSound(EmuApp &);
void confirmReload(View &, const Input::Event &);
void confirmExit(View &, const Input::Event &);
}

}
