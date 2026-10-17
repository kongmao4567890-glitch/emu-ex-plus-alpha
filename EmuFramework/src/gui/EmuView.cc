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

#include <emuframework/EmuView.hh>
#include <emuframework/EmuSystem.hh>
#include <emuframework/EmuAudio.hh>
#include <emuframework/EmuVideoLayer.hh>
#include <emuframework/Option.hh>
#include <imagine/gfx/RendererCommands.hh>
#include <imagine/gfx/Mat4.hh>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <unistd.h>
import imagine;

namespace EmuEx
{

[[maybe_unused]]
constexpr SystemLogger log{"EmuView"};

EmuView::EmuView(ViewAttachParams attach, EmuVideoLayer *layer, EmuSystem &sys):
	View{attach},
	layer{layer},
	sysPtr{&sys},
	statsDisplay{Gfx::Text{attach.rendererTask, &defaultFace()}, Gfx::IQuads{attach.rendererTask, {.size = 1}}},
	sysInfoDisplay{Gfx::Text{attach.rendererTask, &defaultFace()}, Gfx::IQuads{attach.rendererTask, {.size = 1}}} {}

void EmuView::prepareDraw()
{
	if(showStats)
	{
		statsDisplay.text.makeGlyphs();
		statsDisplay.text.face()->precacheAlphaNum(renderer());
	}
}

void EmuView::draw(Gfx::RendererCommands&__restrict__ cmds, ViewDrawParams) const
{
	using namespace Gfx;
	if(layer && system().isStarted())
	{
		layer->draw(cmds);
	}
}

void EmuView::drawStatsText(Gfx::RendererCommands &__restrict__ cmds)
{
	if(showSystemInfo && sysInfoDisplay.text.isVisible())
	{
		using namespace Gfx;
		cmds.basicEffect().disableTexture(cmds);
		cmds.basicEffect().setModelView(cmds, Mat4::ident());
		cmds.set(BlendMode::ALPHA);
		cmds.setColor({0., 0., 0., .35});
		cmds.drawQuad(sysInfoDisplay.bgQuads, 0);
		cmds.basicEffect().enableAlphaTexture(cmds);
		sysInfoDisplay.text.draw(cmds, sysInfoDisplay.rect.pos(C2DO), C2DO, ColorName::WHITE);
	}
	if(!showStats)
		return;
	if(!statsDisplay.text.isVisible())
		return;
	using namespace Gfx;
	cmds.basicEffect().disableTexture(cmds);
	cmds.set(BlendMode::ALPHA);
	cmds.setColor({0., 0., 0., .25});
	cmds.drawQuad(statsDisplay.bgQuads, 0);
	cmds.basicEffect().enableAlphaTexture(cmds);
	statsDisplay.text.draw(cmds, statsDisplay.rect.pos(LC2DO) + WPt{statsDisplay.text.spaceWidth(), 0}, LC2DO, ColorName::WHITE);
}

void EmuView::place()
{
	if(layer)
	{
		layer->place(viewRect(), displayRect(), inputView, system());
	}
	placeStats();
}

void EmuView::updateStatsDisplay()
{
	statsStr.clear();
	if(showFrameTimingStats)
		statsStr += frameTimingStatsStr;
	if(showAudioStats)
	{
		if(statsStr.size())
			statsStr += "\n\n";
		statsStr += audioStatsStr;
	}
	statsDisplay.text.resetString(statsStr);
}

void EmuView::placeStats()
{
	if(!showStats)
		return;
	if(statsDisplay.text.compile())
	{
		WRect rect = {{},
			{statsDisplay.text.pixelSize().x + statsDisplay.text.spaceWidth() * 2, statsDisplay.text.fullHeight()}};
		rect.setPos(viewRect().pos(LC2DO), LC2DO);
		statsDisplay.rect = rect;
		statsDisplay.bgQuads.write(0, {.bounds = rect.as<int16_t>()});
	}
}

void EmuView::setShowFrameTimingStats(bool on)
{
	showFrameTimingStats = on;
	updateShowStats();
}

void EmuView::setShowAudioStats(bool on)
{
	showAudioStats = on;
	updateShowStats();
}

void EmuView::setFrameTimingStats(FrameTimingViewStats viewStats)
{
	if(!showFrameTimingStats)
		return;
	const Screen& emuScreen = *screen();
	auto& stats = viewStats.stats;
	SteadyClockDuration deltaDuration{};
	Milliseconds deltaDurationMS{};
	if(hasTime(viewStats.lastFrameTime))
	{
		deltaDuration = stats.startOfFrame - viewStats.lastFrameTime;
		deltaDurationMS = duration_cast<Milliseconds>(stats.startOfFrame - viewStats.lastFrameTime);
	}
	auto frameDuration = duration_cast<Milliseconds>(stats.endOfFrame - stats.startOfFrame);
	auto clockHz = emuScreen.frameTimerRate().hz();
	frameTimingStatsStr.clear();
	std::format_to(std::back_inserter(frameTimingStatsStr), "帧时序统计\n\n"
		"屏幕：{:g}Hz\n"
		"时钟：{:g}Hz\n"
		"输入：{:g}Hz\n"
		"输出：{:g}Hz\n"
		"帧间隔：{} ({:.2f}Hz)\n"
		"帧耗时：{}",
		emuScreen.frameRate().hz(), clockHz,
		viewStats.inputRate.hz(), viewStats.outputRate.hz(),
		deltaDurationMS, toHz(deltaDuration), frameDuration);
	if(enableFullFrameTimingStats)
	{
		auto callbackOverhead = duration_cast<Milliseconds>(stats.startOfEmulation - stats.startOfFrame);
		auto emulationTime = duration_cast<Milliseconds>(stats.waitForPresent - stats.startOfEmulation);
		auto presentTime = duration_cast<Milliseconds>(stats.endOfFrame - SteadyClockTimePoint{stats.waitForPresent});
		frameTimingStatsStr += std::format("\n回调/模拟/呈现：{} {} {}\n"
			"丢帧数：{}",
			callbackOverhead, emulationTime, presentTime, int(stats.missedFrameCallbacks));
	}
	updateStatsDisplay();
	placeStats();
}

void EmuView::setShowSystemInfo(bool on)
{
	if(showSystemInfo == on)
		return;
	showSystemInfo = on;
	sysInfoFrames = 0;
	sysInfoUpdates = 0;
	sysInfoLastTime = {};
	if(!on)
		sysInfoDisplay.text.resetString();
}

static long long readProcessCpuTicks()
{
	// /proc/self/stat: utime and stime are fields 14 and 15, after the
	// parenthesized command name that may itself contain spaces
	auto f = std::fopen("/proc/self/stat", "r");
	if(!f)
		return -1;
	char buff[1024]{};
	auto len = std::fread(buff, 1, sizeof(buff) - 1, f);
	std::fclose(f);
	buff[len] = 0;
	auto p = std::strrchr(buff, ')');
	if(!p)
		return -1;
	unsigned long long utime{}, stime{};
	// skip state (field 3) through cstime precursors (fields 4-13)
	if(std::sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &utime, &stime) != 2)
		return -1;
	return (long long)(utime + stime);
}

static int readResidentMB()
{
	auto f = std::fopen("/proc/self/statm", "r");
	if(!f)
		return -1;
	long size{}, resident{};
	int n = std::fscanf(f, "%ld %ld", &size, &resident);
	std::fclose(f);
	if(n != 2)
		return -1;
	return int(resident * sysconf(_SC_PAGESIZE) / (1024 * 1024));
}

static float readThermalZoneC()
{
	auto f = std::fopen("/sys/class/thermal/thermal_zone0/temp", "r");
	if(!f)
		return 0;
	long milli{};
	int n = std::fscanf(f, "%ld", &milli);
	std::fclose(f);
	if(n != 1 || milli <= 0)
		return 0;
	return milli > 1000 ? milli / 1000.f : float(milli);
}

void EmuView::updateSystemInfo()
{
	if(!showSystemInfo)
		return;
	sysInfoFrames++;
	auto now = SteadyClock::now();
	if(!hasTime(sysInfoLastTime))
	{
		sysInfoLastTime = now;
		sysInfoLastCpuTicks = readProcessCpuTicks();
		return;
	}
	auto elapsed = duration_cast<FloatSeconds>(now - sysInfoLastTime).count();
	if(elapsed < 1.)
		return;
	int fps = int(sysInfoFrames / elapsed + .5);
	sysInfoFrames = 0;
	sysInfoLastTime = now;
	auto ticks = readProcessCpuTicks();
	int cpuPercent = 0;
	if(ticks >= 0 && sysInfoLastCpuTicks >= 0)
	{
		auto cores = std::max(1, int(appContext().cpuCount()));
		double cpuSecs = double(ticks - sysInfoLastCpuTicks) / sysconf(_SC_CLK_TCK);
		cpuPercent = std::clamp(int(cpuSecs / elapsed / cores * 100. + .5), 0, 100);
	}
	sysInfoLastCpuTicks = ticks;
	if(sysInfoUpdates++ % 5 == 0) // the battery changes slowly and costs a system call
	{
		auto battery = appContext().batteryInfo();
		batteryLevel = battery.level;
		batteryTemp = battery.temperatureC;
	}
	float temp = readThermalZoneC();
	if(temp <= 0)
		temp = batteryTemp;
	std::time_t t = std::time(nullptr);
	std::tm tm{};
	localtime_r(&t, &tm);
	auto str = std::format("{:02}:{:02}:{:02} | MEM {}MB | BATT {}% | FPS {} | CPU {}% {:.0f}°C",
		tm.tm_hour, tm.tm_min, tm.tm_sec, readResidentMB(), batteryLevel, fps, cpuPercent, temp);
	sysInfoDisplay.text.resetString(str);
	if(sysInfoDisplay.text.compile())
	{
		sysInfoDisplay.text.makeGlyphs();
		auto pad = sysInfoDisplay.text.spaceWidth();
		WRect rect = {{}, {sysInfoDisplay.text.pixelSize().x + pad * 2, sysInfoDisplay.text.fullHeight() + pad}};
		auto top = viewRect().pos(CT2DO) + WPt{0, pad};
		rect.setPos(top, CT2DO);
		sysInfoDisplay.rect = rect;
		sysInfoDisplay.bgQuads.write(0, {.bounds = rect.as<int16_t>()});
	}
}

void EmuView::setAudioStats(AudioStats stats)
{
	if(!showAudioStats)
		return;
	audioStatsStr.clear();
	std::format_to(std::back_inserter(audioStatsStr), "音频统计\n\n"
		"缓冲欠载：{}\n"
		"缓冲溢出：{}\n"
		"每秒回调数：{}\n"
		"每次回调帧数：{:g}\n"
		"总帧数：{}",
		stats.underruns, stats.overruns, stats.callbacks, stats.avgCallbackFrames, stats.frames);
	updateStatsDisplay();
	placeStats();
}

}
