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

#include <emuframework/defs.hh>
#include <emuframework/EmuTiming.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/gui/View.hh>
#include <imagine/time/Time.hh>
#include <imagine/gfx/GfxText.hh>
#include <imagine/gfx/Quads.hh>
#endif
#include <memory>
#include <vector>
#include <mutex>
#include <string>

namespace EmuEx
{

using namespace IG;
namespace GM { class Painter; }
class EmuInputView;
class EmuVideoLayer;
class EmuSystem;
struct FrameTimingStats;
struct FrameRateConfig;
struct AudioStats;

struct FrameTimingViewStats
{
	FrameTimingStats stats;
	SteadyClockTimePoint lastFrameTime;
	FrameRate inputRate, outputRate;
};

class EmuView : public View
{
public:
	EmuView(ViewAttachParams, EmuVideoLayer *, EmuSystem &);
	~EmuView();
	void place() final;
	void prepareDraw() final;
	void draw(Gfx::RendererCommands &__restrict__, ViewDrawParams p = {}) const final;
	void drawStatsText(Gfx::RendererCommands& __restrict__);
	bool hasLayer() const { return layer; }
	void setLayoutInputView(EmuInputView *view) { inputView = view; }
	void setShowFrameTimingStats(bool);
	void setShowAudioStats(bool);
	bool showingFrameTimingStats() const { return showFrameTimingStats; }
	bool showingAudioStats() const { return showAudioStats; }
	void setFrameTimingStats(FrameTimingViewStats);
	void setAudioStats(AudioStats);
	// strip with the time, memory use, battery, FPS and CPU load/temperature,
	// refreshed once a second by updateSystemInfo() on the thread drawing frames
	void setShowSystemInfo(bool);
	void updateSystemInfo();
	void applySystemInfo();
	// drags the info strip around the screen, a tap opens its settings, on the main thread
	bool systemInfoPointerEvent(const Input::MotionEvent &, const Input::Event &);
	EmuVideoLayer *videoLayer() const { return layer; }
	auto& system(this auto&& self) { return *self.sysPtr; }

private:
	struct StatsDisplay
	{
		Gfx::Text text;
		Gfx::IQuads bgQuads;
		WRect rect{};
	};

	EmuVideoLayer *layer{};
	EmuInputView *inputView{};
	EmuSystem *sysPtr{};
	std::string frameTimingStatsStr;
	std::string audioStatsStr;
	std::string statsStr;
	StatsDisplay statsDisplay;
	// the info strip: one text per differently colored piece, on a rounded box
	struct SysInfoPiece
	{
		Gfx::Text text;
		Gfx::Color color{};
		WPt pos{};
	};
	std::vector<std::unique_ptr<SysInfoPiece>> sysInfoPieces;
	size_t sysInfoPieceCount{};
	std::unique_ptr<GM::Painter> sysInfoBg;
	std::vector<std::pair<std::string, Gfx::Color>> sysInfoPending;
	std::mutex sysInfoMutex;
	WRect sysInfoBox{};
	WPt sysInfoGrab{}, sysInfoDownPos{};
	bool sysInfoPressed{}, sysInfoDragging{};
	SteadyClockTimePoint sysInfoLastTime{};
	long long sysInfoLastCpuTicks{};
	int sysInfoFrames{};
	int sysInfoUpdates{};
	int batteryLevel{-1};
	float batteryTemp{};
	bool showSystemInfo{};
	bool showStats{};
	bool showFrameTimingStats{};
	bool showAudioStats{};

	void updateShowStats()
	{
		showStats = showFrameTimingStats || showAudioStats;
		if(!showStats)
		{
			statsStr = {};
			statsDisplay.text.resetString();
		}
	}

	void placeSystemInfo();
	void updateStatsDisplay();
	void placeStats();
};

}
