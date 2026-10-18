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

#include <emuframework/AssetManager.hh>
import imagine;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"AssetManager"};

constexpr AssetDesc assetDesc[enumCount<AssetID>]
{
	// arrow, accept, close, more
	{AssetFileID::ui, {{},       {.25, .25}}},
	{AssetFileID::ui, {{.25, 0}, {.5,  .25}}},
	{AssetFileID::ui, {{.5,  0}, {.75, .25}}},
	{AssetFileID::ui, {{.75, 0}, {1.,  .25}}},
	// fast, slow, speed, menu
	{AssetFileID::ui, {{0,   .25}, {.25, .5}}},
	{AssetFileID::ui, {{.25, .25}, {.5,  .5}}},
	{AssetFileID::ui, {{.5,  .25}, {.75, .5}}},
	{AssetFileID::ui, {{.75, .25}, {1.,  .5}}},
	// leftSwitch, rightSwitch, load, save
	{AssetFileID::ui, {{0,   .5}, {.25, .75}}},
	{AssetFileID::ui, {{.25, .5}, {.5,  .75}}},
	{AssetFileID::ui, {{.5,  .5}, {.75, .75}}},
	{AssetFileID::ui, {{.75, .5}, {1.,  .75}}},
	// display, screenshot, openFile, rewind
	{AssetFileID::ui, {{0,   .75}, {.25, 1.}}},
	{AssetFileID::ui, {{.25, .75}, {.5,  1.}}},
	{AssetFileID::ui, {{.5,  .75}, {.75, 1.}}},
	{AssetFileID::ui, {{.75, .75}, {1.,  1.}}},
	{AssetFileID::gamepadOverlay, {{}, {1.f, 1.f}}},
	{AssetFileID::keyboardOverlay, {{}, {1.f, 1.f}}},
	{AssetFileID::gameMenu, {{}, {1.f, 1.f}}},
};

Gfx::TextureSpan AssetManager::get(Gfx::Renderer& r, AssetID assetID) const
{
	assume(to_underlying(assetID) < enumCount<AssetID>);
	return get(r, assetDesc[to_underlying(assetID)]);
}

Gfx::TextureSpan AssetManager::get(Gfx::Renderer& r, AssetDesc desc) const
{
	auto &res = assetBuffImg[desc.fileIdx()];
	if(!res)
	{
		bool skinned = desc.fileID == AssetFileID::gamepadOverlay && gamepadSkin.size();
		try
		{
			res = r.makeTexture(pixmapReader.loadAsset(skinned ? gamepadSkin.c_str() : desc.filename()), View::imageSamplerConfig);
		}
		catch(...)
		{
			log.error("error loading asset:{}", skinned ? gamepadSkin.c_str() : desc.filename());
			if(skinned) // a skin the system doesn't ship: its own picture
			{
				try { res = r.makeTexture(pixmapReader.loadAsset(desc.filename()), View::imageSamplerConfig); }
				catch(...) {}
			}
		}
	}
	return {&res, desc.texBounds};
}

void AssetManager::setGamepadSkin(Gfx::Renderer &r, std::string_view file)
{
	if(file == gamepadSkin)
		return;
	gamepadSkin = file;
	// reloaded in place, so texture spans pointing at it stay valid
	auto &res = assetBuffImg[to_underlying(AssetFileID::gamepadOverlay)];
	if(res)
	{
		res = {};
		get(r, AssetDesc{AssetFileID::gamepadOverlay, {{}, {1.f, 1.f}}});
	}
}

bool AssetManager::hasAsset(const char *name) const
{
	try
	{
		return bool(appCtx.openAsset(name, {.test = true}));
	}
	catch(...)
	{
		return false;
	}
}

Gfx::TextureSpan AssetManager::collectTextCloseAsset(Gfx::Renderer& r) const
{
	return Config::envIsAndroid ? Gfx::TextureSpan{} : get(r, AssetID::close);
}

}
