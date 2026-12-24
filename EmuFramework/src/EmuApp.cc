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
#include "gui/TranslationOverlay.hh"
#include <emuframework/MainMenuView.hh>
#include <emuframework/LoadProgressView.hh>
#include <emuframework/SystemActionsView.hh>
#include <emuframework/SystemOptionView.hh>
#include <emuframework/VideoOptionView.hh>
#include <emuframework/AudioOptionView.hh>
#include <emuframework/GUIOptionView.hh>
#include <emuframework/FilePathOptionView.hh>
#include <emuframework/FilePicker.hh>
#include <emuframework/GameBrowserView.hh>
#include <emuframework/Option.hh>
#include "gui/AutosaveSlotView.hh"
#include "WindowData.hh"
#include "InputDeviceData.hh"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <zlib.h>
import imagine;
import configFile;
import pathUtils;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"App"};
static EmuApp *gAppPtr{};
constexpr float pausedVideoBrightnessScale = .75f;

EmuApp::EmuApp(ApplicationInitParams initParams, ApplicationContext &ctx):
	Application{initParams},
	fontManager{ctx},
	renderer{ctx},
	audio{ctx},
	videoLayer{video, defaultVideoAspectRatio()},
	inputManager{ctx},
	assetManager{ctx},
	vibrationManager{ctx},
	gameManager{ctx.gameManager()},
	bluetoothAdapter{ctx},
	pixmapWriter{ctx},
	perfHintManager{ctx.performanceHintManager()},
	layoutBehindSystemUI{ctx.hasTranslucentSysUI()}
{
	if(ctx.registerInstance(initParams))
	{
		ctx.exit();
		return;
	}
	if(AppMeta::needsGlobalInstance)
		gAppPtr = this;
	log.info("SET PTR:{}", (void*)gAppPtr);
	ctx.setAcceptIPC(true);
	onEvent = [this](ApplicationContext, const ApplicationEvent& appEvent)
	{
		appEvent.visit(overloaded
		{
			[&](const DocumentPickerEvent& e)
			{
				log.info("document picked with URI:{}", e.uri);
				system().setInitialLoadPath(e.uri);
			},
			[](auto &) {}
		});
	};
	initOptions(ctx);
}

class ExitConfirmAlertView : public AlertView, public EmuAppHelper
{
public:
	ExitConfirmAlertView(ViewAttachParams attach, bool hasEmuContent):
		AlertView
		{
			attach,
			"确定退出？（再次按返回/Escape键确认）",
			hasEmuContent ? 3u : 2u
		}
	{
		item.emplace_back("是", attach, [this](){ appContext().exit(); });
		item.emplace_back("否", attach, [](){});
		if(hasEmuContent)
		{
			item.emplace_back("关闭菜单", attach, [this](){ app().showEmulation(); });
		}
	}

	bool inputEvent(const Input::Event &e, ViewInputEventParams) final
	{
		if(e.keyEvent() && e.keyEvent()->pushed(Input::DefaultKey::CANCEL))
		{
			if(!e.keyEvent()->repeated())
			{
				appContext().exit();
			}
			return true;
		}
		return AlertView::inputEvent(e);
	}
};

EmuViewController &EmuApp::viewController() { return mainWindowData().viewController; }
const EmuViewController &EmuApp::viewController() const { return mainWindowData().viewController; }
ToastView &EmuApp::toastView() { return viewController().popup; }
const Screen &EmuApp::emuScreen() const { return *viewController().emuWindowScreen(); }
Window &EmuApp::emuWindow() { return viewController().emuWindow(); }
const Window &EmuApp::emuWindow() const { return viewController().emuWindow(); }

void EmuApp::setCPUNeedsLowLatency(ApplicationContext ctx, bool needed)
{
	#ifdef __ANDROID__
	if(useNoopThread)
		ctx.setNoopThreadActive(needed);
	#endif
	if(useSustainedPerformanceMode)
		ctx.setSustainedPerformanceMode(needed);
	applyCPUAffinity(needed);
}

static void suspendEmulation(EmuApp &app)
{
	if(!app.system().hasContent())
		return;
	app.autosaveManager.save();
	app.system().flushBackupMemory(app);
}

void EmuApp::closeSystem()
{
	systemTask.stop();
	showUI();
	system().closeRuntimeSystem(*this);
	updateBackgroundService();
	autosaveManager.resetSlot();
	rewindManager.clear();
	viewController().onSystemClosed();
	netplay.onContentChanged();
}

void EmuApp::closeSystemWithoutSave()
{
	autosaveManager.resetSlot(noAutosaveName);
	closeSystem();
}

void EmuApp::applyOSNavStyle(ApplicationContext ctx, bool inEmu)
{
	SystemUIStyleFlags flags;
	if(lowProfileOSNav > (inEmu ? InEmuTristate::Off : InEmuTristate::InEmu))
		flags.dimNavigation = true;
	if(hidesOSNav > (inEmu ? InEmuTristate::Off : InEmuTristate::InEmu))
		flags.hideNavigation = true;
	if(hidesStatusBar > (inEmu ? InEmuTristate::Off : InEmuTristate::InEmu))
		flags.hideStatus = true;
	ctx.setSysUIStyle(flags);
}

void EmuApp::showSystemActionsViewFromSystem(ViewAttachParams attach, const Input::Event &e)
{
	viewController().showSystemActionsView(attach, e);
}

void EmuApp::showLastViewFromSystem(ViewAttachParams attach, const Input::Event &e)
{
	if(systemActionsIsDefaultMenu)
	{
		showSystemActionsViewFromSystem(attach, e);
	}
	else
	{
		showUI();
	}
}

void EmuApp::showExitAlert(ViewAttachParams attach, const Input::Event &e)
{
	viewController().pushAndShowModal(std::make_unique<ExitConfirmAlertView>(
		attach, system().hasContent()), e, false);
}

static const char *parseCommandArgs(CommandArgs arg)
{
	if(arg.c < 2)
	{
		return nullptr;
	}
	auto launchPath = arg.v[1];
	log.info("starting content from command line:{}", launchPath);
	return launchPath;
}

bool EmuApp::setWindowDrawableConfig(Gfx::DrawableConfig conf)
{
	windowDrawableConfig = conf;
	auto ctx = appContext();
	for(auto &w : ctx.windows())
	{
		if(!renderer.setDrawableConfig(*w, conf))
			return false;
	}
	applyRenderPixelFormat();
	return true;
}

PixelFormat EmuApp::windowPixelFormat() const
{
	auto fmt = windowDrawableConfig.pixelFormat.value();
	if(fmt)
		return fmt;
	return appContext().defaultWindowPixelFormat();
}

void EmuApp::setRenderPixelFormat(PixelFormat fmt)
{
	renderPixelFormat = fmt;
	applyRenderPixelFormat();
}

void EmuApp::applyRenderPixelFormat()
{
	if(!video.hasRendererTask())
		return;
	auto fmt = renderPixelFormat.value();
	if(!fmt)
		fmt = windowPixelFormat();
	if(!AppMeta::canRenderRGBA8888 && fmt != PixelFmtRGB565)
	{
		log.info("Using RGB565 render format since emulated system can't render RGBA8888");
		fmt = PixelFmtRGB565;
	}
	videoLayer.setFormat(system(), fmt, videoEffectPixelFormat(), windowDrawableConfig.colorSpace);
}

void EmuApp::renderSystemFramebuffer(EmuVideo &video)
{
	if(!system().hasContent())
	{
		video.clear();
		return;
	}
	log.info("updating video with current framebuffer content");
	system().renderFramebuffer(video);
}

void EmuApp::startAudio()
{
	audio.start(system().frameRate().duration());
}

void EmuApp::updateLegacySavePath(ApplicationContext ctx, CStringView path)
{
	auto oldSaveSubDirs = subDirectoryStrings(ctx, path);
	if(oldSaveSubDirs.empty())
	{
		log.info("no legacy save folders in:{}", path);
		return;
	}
	flattenSubDirectories(ctx, oldSaveSubDirs, path);
}

static bool hasExtraWindow(ApplicationContext ctx)
{
	return ctx.windows().size() == 2;
}

static void dismissExtraWindow(ApplicationContext ctx)
{
	if(!hasExtraWindow(ctx))
		return;
	ctx.windows()[1]->dismiss();
}

static bool extraWindowIsFocused(ApplicationContext ctx)
{
	if(!hasExtraWindow(ctx))
		return false;
	return windowData(*ctx.windows()[1]).focused;
}

static Screen *extraWindowScreen(ApplicationContext ctx)
{
	if(!hasExtraWindow(ctx))
		return nullptr;
	return ctx.windows()[1]->screen();
}

// Milliseconds since this process was forked. /proc/self/stat field 22 holds the
// start time in clock ticks since boot and /proc/uptime holds the current
// uptime, so the difference covers what ran before any of our code did: process
// creation and loading the native library. -1 where /proc isn't available.
static int64_t processAgeMs()
{
	auto slurp = [](const char *path, char *buff, size_t size)
	{
		auto f = fopen(path, "re");
		if(!f)
			return false;
		auto got = fread(buff, 1, size - 1, f);
		fclose(f);
		buff[got] = '\0';
		return got > 0;
	};
	char buff[1024];
	if(!slurp("/proc/uptime", buff, sizeof(buff)))
		return -1;
	double uptimeSecs = strtod(buff, nullptr);
	if(!slurp("/proc/self/stat", buff, sizeof(buff)))
		return -1;
	// The comm field is parenthesised and may itself contain spaces and
	// parentheses, so start counting fields after its final ')'
	auto s = strrchr(buff, ')');
	if(!s)
		return -1;
	s++;
	// The first field after comm is field 3, so field 22 is the 20th one along
	unsigned long long startTicks = 0;
	for(int field = 1; field <= 20; field++)
	{
		while(*s == ' ')
			s++;
		if(!*s)
			return -1;
		if(field == 20)
		{
			startTicks = strtoull(s, nullptr, 10);
			break;
		}
		while(*s && *s != ' ')
			s++;
	}
	auto hz = sysconf(_SC_CLK_TCK);
	if(hz <= 0)
		return -1;
	return int64_t((uptimeSecs - double(startTicks) / double(hz)) * 1000.);
}

// Startup happens behind the system's placeholder window, so a slow phase shows
// up only as the app taking a while to appear. This times each phase, and
// records how much of the wait was already over before any of our code ran.
struct StartupTimer
{
	SteadyClockTimePoint begin{SteadyClock::now()};
	SteadyClockTimePoint last{begin};
	// How much of the wait was already over before this object existed
	int64_t ageBeforeUs{processAgeMs()};

	void phase(const char *name)
	{
		auto now = SteadyClock::now();
		log.info("startup: {} took {}ms ({}ms total)", name,
			duration_cast<Milliseconds>(now - last).count(), totalMs());
		last = now;
	}

	int64_t totalMs() const { return duration_cast<Milliseconds>(SteadyClock::now() - begin).count(); }

	// The system's placeholder window stays up until the app presents a frame,
	// so the wait the user sees ends here, not when init returns.
	void firstFrameDrawn()
	{
		// Called from the render thread, so the once-only guard has to be atomic
		if(sawFirstFrame.exchange(true))
			return;
		log.info("startup: first frame presented {}ms after process start ({}ms of that before our code ran)",
			processAgeMs(), ageBeforeUs);
	}

	std::atomic<bool> sawFirstFrame{};
};

// Namespace scope on purpose. The window's init callback doesn't run inline on
// Android (shouldRunOnInitAfterAddingWindow is false there), it runs once the
// system hands over a native window -- long after mainInitCommon has returned.
// A timer on that function's stack would be dead by then. Living here also
// means `begin` is set when the library loads, so the total covers everything
// from that point to the game list being on screen.
StartupTimer startupTimer;

void EmuApp::noteFirstFrameDrawn()
{
	startupTimer.firstFrameDrawn();
}

void EmuApp::mainInitCommon(ApplicationInitParams initParams, ApplicationContext ctx)
{
	startupTimer.phase("载入到入口");
	loadConfigFile(ctx);
	startupTimer.phase("配置");
	system().onOptionsLoaded();
	loadSystemOptions();
	startupTimer.phase("选项");
	updateLegacySavePathOnStoragePath(ctx, system());
	startupTimer.phase("旧存档路径");
	system().setInitialLoadPath(parseCommandArgs(initParams.commandArgs()));
	audio.manager.setMusicVolumeControlHint();
	if(!renderer.supportsColorSpace())
		windowDrawableConfig.colorSpace = {};
	applyOSNavStyle(ctx, false);

	ctx.addOnResume(
		[this](ApplicationContext, [[maybe_unused]] bool focused)
		{
			audio.manager.startSession();
			audio.open();
			return true;
		});

	// a game left running in the background stops before anything else is torn down
	ctx.addOnExit(
		[this](ApplicationContext, bool)
		{
			if(isRunningInBackground())
				stopBackgroundRun();
			return true;
		}, APP_ON_EXIT_PRIORITY - 100);
	ctx.addOnResume(
		[this](ApplicationContext, bool)
		{
			if(isRunningInBackground())
			{
				stopBackgroundRun();
				log.info("back from running in the background");
			}
			return true;
		}, APP_ON_RESUME_PRIORITY - 100);

	ctx.addOnExit(
		[this](ApplicationContext ctx, bool backgrounded)
		{
			bool runOn = backgrounded && willRunInBackground();
			if(backgrounded)
			{
				suspendEmulation(*this);
				if(showsNotificationIcon && !runOn)
				{
					auto title = std::format("{} 已挂起", ApplicationMeta::name);
					ctx.addNotification(title, title, system().contentDisplayName());
				}
			}
			if(!runOn)
			{
				audio.close();
				audio.manager.endSession();
			}
			saveConfigFile(ctx);
			saveSystemOptions();
			if(!backgrounded || (backgrounded && !keepBluetoothActive))
				closeBluetoothConnections();
			if(!runOn)
				onEvent(ctx, FreeCachesEvent{false});
			return true;
		});
	// after the rest of the app is done with going to the background
	ctx.addOnExit(
		[this](ApplicationContext, bool backgrounded)
		{
			if(backgrounded && willRunInBackground())
				startBackgroundRun();
			return true;
		}, APP_ON_EXIT_PRIORITY + 100);

	startupTimer.phase("事件");
	WindowConfig winConf{ .title = ApplicationMeta::name };
	winConf.setFormat(windowDrawableConfig.pixelFormat);
	ctx.makeWindow(winConf,
		[this](ApplicationContext ctx, Window &win)
		{
			// Everything up to here was waiting on the system for a window
			startupTimer.phase("等窗口");
			renderer.initMainTask(&win, windowDrawableConfig);
			startupTimer.phase("渲染器");
			textureBufferMode = renderer.validateTextureBufferMode(textureBufferMode);
			viewManager.defaultFace = {renderer, fontManager.makeSystem(), fontSettings(win)};
			viewManager.defaultBoldFace = {renderer, fontManager.makeBoldSystem(), fontSettings(win)};
			makeMenuFaces(win);
			startupTimer.phase("字体");
			ViewAttachParams viewAttach{viewManager, win, renderer.task()};
			auto &vController = inputManager.vController;
			auto &winData = win.makeAppData<MainWindowData>(viewAttach, vController, videoLayer, system());
			winData.updateWindowViewport(win, makeViewport(win), renderer);
			win.setAcceptDnd(true);
			renderer.setWindowValidOrientations(win, menuOrientation);
			inputManager.updateInputDevices(ctx);
			assetManager.setGamepadSkin(renderer, gamepadSkins[std::min<size_t>(gameMenu.vctrlSkin, gamepadSkins.size() - 1)].second);
			vController.configure(win, renderer, viewManager.defaultFace);
			// the in-game menu's icons: loaded now, never from inside a draw
			asset(AssetID::gameMenu);
			if(AppMeta::inputHasKeyboard)
			{
				vController.setKeyboardImage(asset(AssetID::keyboardOverlay));
			}
			startupTimer.phase("输入");
			winData.viewController.placeElements();
			winData.viewController.pushAndShow(makeView(viewAttach, ViewID::MAIN_MENU));
			// Every distinct character of every menu item is rasterised and
			// uploaded as its own texture the first time it's laid out, so this
			// covers the cost of the UI's glyphs as well as the views.
			startupTimer.phase("主菜单");
			configureSecondaryScreens();
			video.setRendererTask(renderer.task());
			video.setTextureBufferMode(system(), textureBufferMode);
			videoLayer.setRendererTask(renderer.task());
			applyRenderPixelFormat();
			videoLayer.updateEffect(system(), videoEffectPixelFormat());
			videoLayer.updateOverlay();
			if((frameClockSource == FrameClockSource::Screen   && !emuWindow().supportsFrameClockSource(FrameClockSource::Screen)) ||
				 (frameClockSource == FrameClockSource::Renderer && !emuWindow().supportsFrameClockSource(FrameClockSource::Renderer)))
			{
				frameClockSource = {};
			}
			if(emuScreen().supportedFrameRates().size() == 1)
			{
				overrideScreenFrameRate = {};
			}

			win.onEvent = [this](Window& win, const WindowEvent& winEvent)
			{
				return winEvent.visit(overloaded
				{
					[&](const Input::Event& e) { return viewController().inputEvent(e); },
					[&](const DrawEvent& e)
					{
						return viewController().drawMainWindow(win, e.params, renderer.task());
					},
					[&](const WindowSurfaceChangeEvent& e)
					{
						if(e.change.resized())
						{
							viewController().updateMainWindowViewport(win, makeViewport(win), renderer.task());
						}
						renderer.task().updateDrawableForSurfaceChange(win, e.change);
						return true;
					},
					[&](const DragDropEvent& e)
					{
						log.info("got DnD:{}", e.filename);
						handleOpenFileCommand(e.filename);
						return true;
					},
					[&](const FocusChangeEvent& e)
					{
						windowData(win).focused = e.in;
						onFocusChange(e.in);
						return true;
					},
					[](auto&){ return false; }
				});
			};

			onMainWindowCreated(viewAttach, ctx.defaultInputEvent());

			// Android 11+ only lets "all files access" be turned on from its system
			// settings page: open it at every start until it's granted, so games can be
			// listed and their saves kept in the game's folder
			if(ctx.usesPermission(Permission::WRITE_EXT_STORAGE) && !ctx.requestPermission(Permission::WRITE_EXT_STORAGE))
			{
				postMessage(6, false, "请为本应用开启「所有文件访问权限」（授予管理所有文件的权限），以便读取游戏、并把存档保存在游戏所在文件夹");
			}

			onEvent = [this](ApplicationContext ctx, const ApplicationEvent& appEvent)
			{
				appEvent.visit(overloaded
				{
					[&](const DocumentPickerEvent& e)
					{
						log.info("document picked with URI:{}", e.uri);
						if(onDocumentPick)
						{
							auto del = std::exchange(onDocumentPick, {});
							del(e.uri, e.displayName);
							return;
						}
						if(!viewController().isShowingEmulation() && viewController().top().onDocumentPicked(e))
							return;
						handleOpenFileCommand(e.uri);
					},
					[&](const ScreenChangeEvent &e)
					{
						if(e.change == ScreenChange::added)
						{
							log.info("screen added");
							if(showOnSecondScreen && ctx.screens().size() > 1)
								setEmuViewOnExtraWindow(true, e.screen);
						}
						else if(e.change == ScreenChange::removed)
						{
							log.info("screen removed");
							if(hasExtraWindow(appContext()) && *extraWindowScreen(appContext()) == e.screen)
								setEmuViewOnExtraWindow(false, e.screen);
						}
						else if(e.change == ScreenChange::frameRate && e.screen == emuScreen())
						{
							if(viewController().isShowingEmulation())
							{
								if(perfHintSession)
								{
									auto targetDuration = e.screen.targetFrameDuration();
									perfHintSession.updateTargetWorkDuration(targetDuration);
									log.info("updated performance hint session with target duration:{}", targetDuration);
								}
								auto _ = suspendEmulationThread();
								systemTask.updateScreenFrameRate(e.screen.frameRate());
							}
						}
					},
					[&](const Input::DevicesEnumeratedEvent &)
					{
						log.info("input devs enumerated");
						inputManager.updateInputDevices(ctx);
					},
					[&](const Input::DeviceChangeEvent &e)
					{
						log.info("got input dev change");
						inputManager.updateInputDevices(ctx);
						if(notifyOnInputDeviceChange && (e.change == Input::DeviceChange::added || e.change == Input::DeviceChange::removed))
						{
							postMessage(2, 0, std::format("{} {}", inputDevData(e.device).displayName, e.change == Input::DeviceChange::added ? "已连接" : "已断开"));
						}
						else if(e.change == Input::DeviceChange::connectError)
						{
							postMessage(2, 1, std::format("{} 连接出错", e.device.name()));
						}
						viewController().onInputDevicesChanged();
					},
					[&](const FreeCachesEvent &e)
					{
						viewManager.defaultFace.freeCaches();
						viewManager.defaultBoldFace.freeCaches();
						if(e.running)
							viewController().prepareDraw();
					},
					[](auto &) {}
				});
			};

			ctx.addOnExit(
				[this](ApplicationContext ctx, bool backgrounded)
				{
					if(backgrounded && willRunInBackground())
					{
						// keeps going on its own, see startBackgroundRun()
					}
					else if(backgrounded)
					{
						showUI();
						if(showOnSecondScreen && ctx.screens().size() > 1)
						{
							setEmuViewOnExtraWindow(false, *ctx.screens()[1]);
						}
						viewController().onHide();
						ctx.addOnResume(
							[this](ApplicationContext, bool focused)
							{
								configureSecondaryScreens();
								viewController().prepareDraw();
								if(viewController().isShowingEmulation() && focused && system().isPaused())
								{
									log.info("resuming emulation due to app resume");
									viewController().inputView.resetInput();
									startEmulation();
								}
								return false;
							}, 10);
					}
					else
					{
						closeSystem();
					}
					return true;
				}, -10);

			win.show();

			if(contentSearchPath.empty())
			{
				auto sharedPath = ctx.sharedStoragePath();
				if(sharedPath.size())
					contentSearchPath = sharedPath;
			}
			winData.viewController.pushAndShow(std::make_unique<GameBrowserView>(viewAttach), appContext().defaultInputEvent(), false);
			startupTimer.phase("游戏列表");
			log.info("startup: {}ms total since process start, {}ms of it before our code ran",
				processAgeMs(), startupTimer.ageBeforeUs);
			if(auto launchPathStr = system().contentLocation();
				launchPathStr.size())
			{
				system().setInitialLoadPath("");
				handleOpenFileCommand(launchPathStr);
			}
		});
}

Viewport EmuApp::makeViewport(const Window &win) const
{
	return win.viewport(layoutBehindSystemUI ? win.bounds() : win.contentBounds());
}

void WindowData::updateWindowViewport(const Window &win, Viewport viewport, const Gfx::Renderer &r)
{
	windowRect = viewport.bounds();
	contentRect = viewport.bounds().intersection(win.contentBounds());
	projM = Gfx::Mat4::makePerspectiveFovRH(std::numbers::pi / 4.0, viewport.realAspectRatio(), .1f, 100.f)
		.projectionPlane(viewport, .5f, r.projectionRollAngle(win));
}

void EmuApp::launchSystem(const Input::Event &e)
{
	if(autosaveManager.autosaveLaunchMode == AutosaveLaunchMode::Ask)
	{
		autosaveManager.resetSlot(noAutosaveName);
		autosaveManager.load();
		viewController().pushAndShow(EmuApp::makeView(attachParams(), EmuApp::ViewID::SYSTEM_ACTIONS), e);
		viewController().pushAndShow(std::make_unique<AutosaveSlotView>(attachParams()), e);
	}
	else
	{
		auto loadMode = autosaveManager.autosaveLaunchMode == AutosaveLaunchMode::LoadNoState ? LoadAutosaveMode::NoState : LoadAutosaveMode::Normal;
		if(autosaveManager.autosaveLaunchMode == AutosaveLaunchMode::NoSave)
			autosaveManager.resetSlot(noAutosaveName);
		static auto finishLaunch = [](EmuApp &app, LoadAutosaveMode mode)
		{
			app.autosaveManager.load(mode);
			if(!app.system().hasContent())
			{
				log.error("system was closed while trying to load autosave");
				return;
			}
			app.showEmulation();
		};
		auto stateIsOlderThanBackupMemory = [&]
		{
			auto stateTime = autosaveManager.stateTime();
			return hasTime(stateTime) && (autosaveManager.backupMemoryTime() - stateTime) > Seconds{1};
		};
		if(system().usesBackupMemory() && loadMode == LoadAutosaveMode::Normal &&
			!autosaveManager.saveOnlyBackupMemory && stateIsOlderThanBackupMemory())
		{
			viewController().pushAndShowModal(std::make_unique<YesNoAlertView>(attachParams(),
				"自动存档时间戳早于备份内存内容，确定读取吗？进度可能会丢失",
				YesNoAlertView::Delegates
				{
					.onYes = [this]{ finishLaunch(*this, LoadAutosaveMode::Normal); },
					.onNo = [this]{ finishLaunch(*this, LoadAutosaveMode::NoState); }
				}), e, false);
		}
		else
		{
			finishLaunch(*this, loadMode);
		}
	}
}

void EmuApp::onSelectFileFromPicker(IO io, CStringView path, std::string_view displayName,
	const Input::Event &e, EmuSystemCreateParams params, ViewAttachParams attachParams)
{
	createSystemWithMedia(std::move(io), path, displayName, e, params, attachParams,
		[this](const Input::Event &e)
		{
			recentContent.add(system());
			saveConfigFile(appContext()); // the list survives a crash
			launchSystem(e);
		});
}

void EmuApp::handleOpenFileCommand(CStringView path)
{
	auto name = appContext().fileUriDisplayName(path);
	if(name.empty())
	{
		postErrorMessage(std::format("无法读取路径名称：\n{}", path));
		return;
	}
	if(appContext().fileUriType(path) == FS::file_type::directory)
	{
		log.info("changing to dir {} from external command", path);
		showUI(false);
		viewController().popToRoot();
		contentSearchPath = path;
		viewController().pushAndShow(
			FilePicker::forLoading(attachParams(), appContext().defaultInputEvent()),
			appContext().defaultInputEvent(),
			false);
	}
	else
	{
		log.info("opening file {} from external command", path);
		showUI();
		viewController().popToRoot();
		onSelectFileFromPicker({}, path, name, Input::KeyEvent{}, {}, attachParams());
	}
}

void EmuApp::runBenchmarkOneShot(EmuVideo &video)
{
	log.info("starting benchmark");
	auto time = system().benchmark(video);
	autosaveManager.resetSlot(noAutosaveName);
	closeSystem();
	auto timeSecs = duration_cast<FloatSeconds>(time);
	log.info("done in:{}", timeSecs);
	postMessage(2, 0, std::format("{:.2f} fps", 180. / timeSecs.count()));
}

void EmuApp::showEmulation()
{
	if(viewController().isShowingEmulation() || !system().hasContent())
		return;
	configureAppForEmulation(true);
	resetInput();
	inputManager.vController.applySavedButtonAlpha();
	viewController().emuView.setShowFrameTimingStats(showFrameTimingStats);
	viewController().emuView.setShowSystemInfo(showSystemInfo);
	viewController().showEmulationView();
	startEmulation();
}

void EmuApp::startEmulation()
{
	if(!viewController().isShowingEmulation())
		return;
	videoLayer.setBrightnessScale(1.f);
	frameTimingStats = {};
	system().start(*this);
	systemTask.start(emuWindow());
	updateBackgroundService();
	setCPUNeedsLowLatency(appContext(), true);
	gameManager.setGameState({.mode = GameStateMode::GameplayInterruptible});
}

void EmuApp::showUI(bool updateTopView)
{
	if(!viewController().isShowingEmulation())
		return;
	pauseEmulation();
	configureAppForEmulation(false);
	videoLayer.setBrightnessScale(menuVideoBrightness());
	viewController().showMenuView(updateTopView);
	if(system().hasContent())
	{
		viewController().setPreviewMode(true);
		viewController().placeEmuViews();
		emuWindow().postDraw();
	}
}

bool EmuApp::pickDocument(DocumentPickDelegate del)
{
	auto ctx = appContext();
	if(!ctx.hasSystemDocumentPicker())
		return false;
	onDocumentPick = std::move(del);
	if(!ctx.showSystemDocumentPicker())
	{
		onDocumentPick = {};
		return false;
	}
	return true;
}

bool EmuApp::willRunInBackground()
{
	return gameMenu.runInBackground && system().hasContent() && viewController().isShowingEmulation();
}

void EmuApp::startBackgroundRun()
{
	if(isRunningInBackground())
		return;
	auto &sys = system();
	systemTask.stop();
	// unfocusing may have paused it already
	if(sys.isPaused())
		sys.start(*this);
	// their timers fire on this thread, which no longer owns the system
	autosaveManager.pauseTimer();
	rewindManager.pauseTimer();
	// Android wakes a backgrounded thread late, tens of milliseconds at times,
	// more than the in-game buffer of a couple of frames covers: give the sound
	// a quarter second, it goes back to normal when the game is started again
	static constexpr FloatSeconds bgAudioBuffer{.25};
	bool paceBySound = audio && audio.isEnabled();
	if(paceBySound)
	{
		audio.stop();
		audio.start(bgAudioBuffer / std::max(1, int(audio.soundBuffers)));
	}
	log.info("running in the background");
	bgRunActive.store(true, std::memory_order_relaxed);
	bgRunThread = std::thread{[this, paceBySound]
	{
		auto &sys = system();
		if(paceBySound)
		{
			// Frames go out as fast as the sound plays them, kept topped up to
			// the buffer's target: a clock of its own would drift from the
			// sound card's and run the buffer dry or over, which clicks
			auto targetFrames = size_t(audio.format().rate * bgAudioBuffer.count());
			auto lastDrained = SteadyClock::now();
			auto lastFill = audio.framesWritten();
			while(bgRunActive.load(std::memory_order_relaxed))
			{
				for(int i = 0; i < 8 && audio.framesWritten() < targetFrames &&
					bgRunActive.load(std::memory_order_relaxed); i++)
				{
					if(!runBackgroundFrame(&audio))
						break;
				}
				std::this_thread::sleep_for(Milliseconds{5});
				// nothing plays the sound (no output device): go by the clock below
				auto fill = audio.framesWritten();
				auto now = SteadyClock::now();
				if(fill < lastFill || fill < targetFrames)
					lastDrained = now;
				else if(now - lastDrained > Milliseconds{500})
				{
					log.warn("sound isn't playing, running the game by its frame rate");
					break;
				}
				lastFill = fill;
			}
			if(!bgRunActive.load(std::memory_order_relaxed))
				return;
		}
		// no sound: the game's own frame rate
		auto frameTime = sys.frameRate().duration();
		if(frameTime <= SteadyClockDuration{})
			frameTime = duration_cast<SteadyClockDuration>(Milliseconds{16});
		auto next = SteadyClock::now();
		while(bgRunActive.load(std::memory_order_relaxed))
		{
			runBackgroundFrame(audio ? &audio : nullptr);
			next += frameTime;
			auto now = SteadyClock::now();
			// fell far behind (the device slept): don't try to catch up
			if(now - next > Milliseconds{250})
				next = now;
			std::this_thread::sleep_until(next);
		}
	}};
}

bool EmuApp::runBackgroundFrame(EmuAudio *audioPtr)
{
	// 「联机对战」 keeps going in the background too, at the pace of everyone's keys
	int frames = netplay.prepareFrames(1);
	if(frames == 0)
		return false;
	if(frames > 0)
	{
		netplay.runFrames({&systemTask}, nullptr, audioPtr, frames);
		inputManager.turboActions.update(*this);
		return true;
	}
	system().runFrames({&systemTask}, nullptr, audioPtr, 1);
	return true;
}

void EmuApp::resetSystem(EmuSystem::ResetMode mode)
{
	if(!netplay.allowLocalStateChange())
		return;
	auto suspendCtx = suspendEmulationThread();
	system().reset(*this, mode);
	netplay.onLocalStateChanged();
}

void EmuApp::stopBackgroundRun()
{
	if(!bgRunThread.joinable())
		return;
	bgRunActive.store(false, std::memory_order_relaxed);
	bgRunThread.join();
	// back where going to the background would have left it: paused, the
	// window's focus starts it again
	pauseEmulation();
}

float EmuApp::menuVideoBrightness() const
{
	return std::clamp(1.2f - gameMenu.menuAlpha / 100.f, menuVideoBrightnessScale, .8f);
}

void EmuApp::setRunInBackground(bool on)
{
	gameMenu.runInBackground = on;
	updateBackgroundService();
}

void EmuApp::updateBackgroundService()
{
	bool on = gameMenu.runInBackground && system().hasContent();
	if(on == backgroundServiceOn)
		return;
	backgroundServiceOn = on;
	appContext().setBackgroundService(on, std::format("{} 后台运行中", ApplicationMeta::name),
		on ? system().contentDisplayName() : std::string{});
}

void EmuApp::pauseEmulation()
{
	systemTask.stop();
	setCPUNeedsLowLatency(appContext(), false);
	gameManager.setGameState({.mode = GameStateMode::None});
	system().pause(*this);
	setRunSpeed(1.);
	videoLayer.setBrightnessScale(pausedVideoBrightnessScale);
}

void EmuApp::startPreviewEmulation()
{
	if(!system().hasContent())
		return;
	videoLayer.setBrightnessScale(1.f);
	system().start(*this);
	systemTask.start(emuWindow());
	setCPUNeedsLowLatency(appContext(), true);
	viewController().setPreviewMode(true);
	viewController().placeEmuViews();
	emuWindow().postDraw();
}

void EmuApp::stopPreviewEmulation()
{
	if(!viewController().isPreviewMode())
		return;
	systemTask.stop();
	setCPUNeedsLowLatency(appContext(), false);
	system().pause(*this);
	viewController().setPreviewMode(false);
	emuWindow().postDraw();
}

EmuSystemTask::SuspendContext EmuApp::suspendPreviewDrawing()
{
	if(!viewController().isPreviewMode() || viewController().isShowingEmulation())
		return {};
	return systemTask.suspend();
}

void EmuApp::enterGameFromPreview(const Input::Event &e)
{
	if(!system().hasContent())
		return;
	if(viewController().isPreviewMode())
	{
		systemTask.stop();
		setCPUNeedsLowLatency(appContext(), false);
		system().pause(*this);
	}
	viewController().setPreviewMode(false);
	// Entering a game picked in the game list is playing it, so it goes in
	// 「最近游戏」 like one opened with the file picker (onSelectFileFromPicker()).
	// Only previewing a game doesn't.
	recentContent.add(system());
	saveConfigFile(appContext());
	launchSystem(e);
}

bool EmuApp::hasArchiveExtension(std::string_view name)
{
	return FS::hasArchiveExtension(name);
}

void EmuApp::pushAndShowModalView(std::unique_ptr<View> v, const Input::Event &e)
{
	viewController().pushAndShowModal(std::move(v), e, false);
}

void EmuApp::pushAndShowModalView(std::unique_ptr<View> v)
{
	auto e = v->appContext().defaultInputEvent();
	pushAndShowModalView(std::move(v), e);
}

void EmuApp::popModalViews()
{
	viewController().popModalViews();
}

void EmuApp::popMenuToRoot()
{
	viewController().popToRoot();
}

void EmuApp::reloadSystem(EmuSystemCreateParams params)
{
	if(!system().hasContent())
		return;
	pauseEmulation();
	viewController().popToSystemActionsMenu();
	auto ctx = appContext();
	try
	{
		system().createWithMedia({}, system().contentLocation(),
			ctx.fileUriDisplayName(system().contentLocation()), params,
			[](int, int, const char*){ return true; });
		onSystemCreated();
		system().loadBackupMemory(*this);
		netplay.onLocalStateChanged();
	}
	catch(...)
	{
		log.error("Error reloading system");
		system().clearGamePaths();
	}
}

bool EmuApp::savesInFallbackDirectory()
{
	return system().hasContent() && system().userSaveDirectory().empty()
		&& (system().contentDirectory().size() || system().contentRealDirectory().size())
		&& system().contentSaveDirectory() == system().fallbackSaveDirectory();
}

void EmuApp::onSystemCreated()
{
	updateVideoContentRotation();
	if(savesInFallbackDirectory())
	{
		// the settings page was already opened when the app started
		postMessage(5, false, "游戏所在文件夹无法写入，存档暂存在应用目录。请在 系统设置 中为本应用开启「所有文件访问权限」，存档即可与游戏放在同一文件夹");
	}
	if(!rewindManager.reset(system().stateSize()))
	{
		postErrorMessage(4, "回退（倒带）功能内存不足");
	}
	viewController().onSystemCreated();
	netplay.onContentChanged();
}

void EmuApp::promptSystemReloadDueToSetOption(ViewAttachParams attach, const Input::Event &e, EmuSystemCreateParams params)
{
	if(!system().hasContent())
		return;
	viewController().pushAndShowModal(std::make_unique<YesNoAlertView>(attach,
		"此选项需要重新载入游戏才会生效，现在重新载入吗？",
		YesNoAlertView::Delegates
		{ .onYes = [this, params]
			{
				reloadSystem(params);
				showEmulation();
				return false;
			}
		}), e, false);
}

void EmuApp::unpostMessage()
{
	viewController().popup.clear();
}

void EmuApp::printScreenshotResult(bool success)
{
	postMessage(3, !success, std::format("{}{}",
		success ? "截图已保存于 " : "截图保存失败于 ",
		appContext().formatDateAndTime(WallClock::now())));
}

[[gnu::weak]] bool EmuApp::willCreateSystem(ViewAttachParams, const Input::Event&) { return true; }

void EmuApp::createSystemWithMedia(IO io, CStringView path, std::string_view displayName,
	const Input::Event &e, EmuSystemCreateParams params, ViewAttachParams attachParams,
	CreateSystemCompleteDelegate onComplete, GameBrowserView *loadingBackground)
{
	assume(std::strlen(path));
	if(!EmuApp::hasArchiveExtension(displayName) && !AppMeta::defaultFsFilter(displayName))
	{
		postErrorMessage("文件没有有效的扩展名");
		return;
	}
	if(!EmuApp::willCreateSystem(attachParams, e))
	{
		return;
	}
	// Construct fixed-size path/name strings early so if they exceed capacity,
	// we can handle the error gracefully before modifying any app state
	FS::PathString pathStr;
	FS::FileString nameStr;
	try
	{
		pathStr = FS::PathString{path};
		nameStr = FS::FileString{displayName};
	}
	catch(std::length_error &)
	{
		postErrorMessage(std::format("路径或文件名过长，无法加载:\n{}", path));
		return;
	}
	closeSystem();
	auto loadProgressView = std::make_unique<LoadProgressView>(attachParams, e, onComplete, loadingBackground);
	auto &msgPort = loadProgressView->messagePort();
	// The game list draws behind the progress without a title bar of its own:
	// giving the progress one would push the list down by its height while a
	// game loads, so the whole screen jumped on every tap
	viewController().pushAndShowModal(std::move(loadProgressView), e, false);
	gameManager.setGameState({.mode = GameStateMode::None, .isLoading = true});
	makeDetachedThread(
		[this, io{std::move(io)}, pathStr, nameStr, &msgPort, params]() mutable
		{
			log.info("starting loader thread");
			try
			{
				system().createWithMedia(std::move(io), pathStr, nameStr, params,
					[&msgPort](int pos, int max, const char *label)
					{
						int len = label ? std::string_view{label}.size() : -1;
						auto msg = EmuSystem::LoadProgressMessage{EmuSystem::LoadProgress::UPDATE, pos, max, len};
						msgPort.sendWithExtraData(msg, std::span{label, len > 0 ? size_t(len) : 0});
						return true;
					});
				msgPort.send({EmuSystem::LoadProgress::OK, 0, 0, 0});
				log.info("loader thread finished");
			}
			catch(std::exception &err)
			{
				system().clearGamePaths();
				std::string_view errStr{err.what()};
				auto len = errStr.size();
				if(len > 1024)
				{
					log.warn("truncating long error size:{}", len);
					len = 1024;
				}
				msgPort.sendWithExtraData({EmuSystem::LoadProgress::FAILED, 0, 0, int(len)}, std::span{errStr.data(), len});
				log.error("loader thread failed");
				return;
			}
		});
}

FS::PathString EmuApp::contentSavePath(std::string_view name) const
{
	auto slotName = autosaveManager.slotName();
	if(slotName.size() && slotName != noAutosaveName)
		return system().contentLocalSaveDirectory(slotName, name);
	else
		return system().contentSavePath(name);
}

FS::PathString EmuApp::contentSaveFilePath(std::string_view ext) const
{
	auto slotName = autosaveManager.slotName();
	if(slotName.size() && slotName != noAutosaveName)
		return system().contentLocalSaveDirectory(slotName, FS::FileString{"auto"}.append(ext));
	else
		return system().contentSaveFilePath(ext);
}

void EmuApp::setupStaticBackupMemoryFile(FileIO &io, std::string_view ext, size_t size, uint8_t initValue) const
{
	if(io)
		return;
	io = system().openStaticBackupMemoryFile(system().contentSaveFilePath(ext), size, initValue);
	if(!io) [[unlikely]]
		throw std::runtime_error(std::format("打开 {} 失败，请确认存档路径有写入权限", system().contentNameExt(ext)));
}

void EmuApp::readState(std::span<uint8_t> buff)
{
	// 「联机对战」: a client's game is the host's, the host's loads go to everyone
	if(!netplay.allowLocalStateChange(true))
		return;
	auto suspendCtx = suspendEmulationThread();
	system().readState(*this, buff);
	system().clearInputBuffers();
	autosaveManager.resetTimer();
	netplay.onLocalStateChanged();
}

size_t EmuApp::writeState(std::span<uint8_t> buff, SaveStateFlags flags)
{
	auto suspendCtx = suspendEmulationThread();
	return system().writeState(buff, flags);
}

DynArray<uint8_t> EmuApp::saveState()
{
	auto suspendCtx = suspendEmulationThread();
	return system().saveState();
}

bool EmuApp::saveState(CStringView path, bool notify)
{
	if(!system().hasContent())
	{
		postErrorMessage("没有正在运行的游戏");
		return false;
	}
	log.info("saving state {}", path);
	auto suspendCtx = suspendEmulationThread();
	try
	{
		system().saveState(path);
		if(notify)
			postMessage("即时存档已保存");
		return true;
	}
	catch(std::exception &err)
	{
		postErrorMessage(4, std::format("无法保存即时存档：\n{}", err.what()));
		return false;
	}
}

bool EmuApp::saveStateWithSlot(int slot, bool notify)
{
	if(!saveState(system().statePath(slot), notify))
		return false;
	// keep the name it already had, with the picture of this save
	auto name = stateSlotInfo(slot).name;
	writeStateSlotInfo(slot, name, video.lastFrameThumbnail());
	return true;
}

// A save's picture and name: "<state>.png", the picture as a plain PNG
// with the name in an iTXt "Title" chunk. Older builds wrote "<state>.thumb"
// ("EXST", version, 0, width, height, name length as little endian uint16,
// the UTF-8 name, then RGB565 pixels), still read when there's no PNG.
static constexpr std::string_view stateThumbMagic{"EXST"};
static constexpr std::array<uint8_t, 8> pngSignature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
static constexpr std::string_view pngTitleKey{"Title"};

static uint32_t readBE32(const uint8_t *p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }

static void putBE32(std::vector<uint8_t> &out, uint32_t v)
{
	for(int s = 24; s >= 0; s -= 8)
		out.push_back((v >> s) & 0xFF);
}

static void putPngChunk(std::vector<uint8_t> &out, std::string_view type, std::span<const uint8_t> data)
{
	putBE32(out, data.size());
	auto start = out.size();
	out.insert(out.end(), type.begin(), type.end());
	out.insert(out.end(), data.begin(), data.end());
	auto crc = crc32(0, out.data() + start, out.size() - start);
	putBE32(out, crc);
}

// Save pictures are the frame scaled up 4x (2x for hi-res frames, so the
// larger side stays around 1024), whole pixels so they stay sharp
static int statePictureScale(int w, int h)
{
	return std::clamp(1280 / std::max({w, h, 1}), 1, 4);
}

static std::vector<uint8_t> encodePng(const VideoThumbnail &thumb, std::string_view title)
{
	std::vector<uint8_t> out{pngSignature.begin(), pngSignature.end()};
	int srcW = thumb ? thumb.w : 1, srcH = thumb ? thumb.h : 1;
	// a picture read back from a file (renaming) is already scaled
	int scale = thumb && srcW <= EmuVideo::thumbnailMaxSize / 2 ? statePictureScale(srcW, srcH) : 1;
	int w = srcW * scale, h = srcH * scale;
	std::vector<uint8_t> ihdr;
	putBE32(ihdr, w);
	putBE32(ihdr, h);
	ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0}); // 8-bit RGB
	putPngChunk(out, "IHDR", ihdr);
	if(title.size())
	{
		std::vector<uint8_t> text{pngTitleKey.begin(), pngTitleKey.end()};
		text.insert(text.end(), {0, 0, 0, 0, 0}); // uncompressed, no language or translated key
		text.insert(text.end(), title.begin(), title.end());
		putPngChunk(out, "iTXt", text);
	}
	std::vector<uint8_t> raw;
	raw.reserve(size_t(h) * (1 + w * 3));
	for(int y = 0; y < h; y++)
	{
		raw.push_back(0); // no filter
		int sy = y * srcH / h;
		for(int x = 0; x < w; x++)
		{
			uint16_t p = thumb ? thumb.pixels[sy * srcW + x * srcW / w] : 0;
			int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
			raw.push_back((r << 3) | (r >> 2));
			raw.push_back((g << 2) | (g >> 4));
			raw.push_back((b << 3) | (b >> 2));
		}
	}
	uLongf zSize = compressBound(raw.size());
	std::vector<uint8_t> z(zSize);
	// fast: the autosave writes one every time the game is paused
	if(compress2(z.data(), &zSize, raw.data(), raw.size(), 1) != Z_OK)
		return {};
	z.resize(zSize);
	putPngChunk(out, "IDAT", z);
	putPngChunk(out, "IEND", {});
	return out;
}

// reads 8-bit RGB/RGBA PNGs (what encodePng() writes, or a picture the player
// put there), returns false for anything else
static bool decodePng(std::span<const uint8_t> data, VideoThumbnail &thumb, std::string &title)
{
	if(data.size() < 8 || !std::equal(pngSignature.begin(), pngSignature.end(), data.begin()))
		return false;
	int w{}, h{}, channels{};
	std::vector<uint8_t> z;
	for(size_t pos = 8; pos + 12 <= data.size();)
	{
		auto len = readBE32(&data[pos]);
		if(pos + 12 + len > data.size())
			return false;
		std::string_view type{reinterpret_cast<const char*>(&data[pos + 4]), 4};
		auto body = data.subspan(pos + 8, len);
		if(type == "IHDR" && len >= 13)
		{
			w = readBE32(&body[0]);
			h = readBE32(&body[4]);
			if(body[8] != 8 || body[12] != 0 || (body[9] != 2 && body[9] != 6))
				return false;
			channels = body[9] == 2 ? 3 : 4;
		}
		else if(type == "iTXt" || type == "tEXt")
		{
			std::string_view s{reinterpret_cast<const char*>(body.data()), body.size()};
			auto keyEnd = s.find('\0');
			if(keyEnd != s.npos && s.substr(0, keyEnd) == pngTitleKey)
			{
				if(type == "tEXt")
					title = s.substr(keyEnd + 1);
				else if(keyEnd + 2 < s.size() && s[keyEnd + 1] == 0) // uncompressed only
				{
					auto langEnd = s.find('\0', keyEnd + 3);
					auto transEnd = langEnd == s.npos ? s.npos : s.find('\0', langEnd + 1);
					if(transEnd != s.npos)
						title = s.substr(transEnd + 1);
				}
			}
		}
		else if(type == "IDAT")
		{
			z.insert(z.end(), body.begin(), body.end());
		}
		else if(type == "IEND")
		{
			break;
		}
		pos += 12 + len;
	}
	if(w <= 0 || h <= 0 || w > 4096 || h > 4096 || z.empty())
		return false;
	size_t stride = size_t(w) * channels;
	std::vector<uint8_t> raw(size_t(h) * (1 + stride));
	uLongf rawSize = raw.size();
	if(uncompress(raw.data(), &rawSize, z.data(), z.size()) != Z_OK || rawSize != raw.size())
		return false;
	// undo the per-row filters in place
	auto paeth = [](int a, int b, int c)
	{
		int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
		return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
	};
	for(int y = 0; y < h; y++)
	{
		auto *row = &raw[y * (1 + stride)];
		auto filter = row[0];
		auto *cur = row + 1;
		const uint8_t *prev = y ? &raw[(y - 1) * (1 + stride) + 1] : nullptr;
		for(size_t i = 0; i < stride; i++)
		{
			int a = i >= size_t(channels) ? cur[i - channels] : 0;
			int b = prev ? prev[i] : 0;
			int c = prev && i >= size_t(channels) ? prev[i - channels] : 0;
			switch(filter)
			{
				case 0: break;
				case 1: cur[i] += a; break;
				case 2: cur[i] += b; break;
				case 3: cur[i] += (a + b) / 2; break;
				case 4: cur[i] += paeth(a, b, c); break;
				default: return false;
			}
		}
	}
	thumb.w = w;
	thumb.h = h;
	thumb.pixels.resize(size_t(w) * h);
	for(int y = 0; y < h; y++)
	{
		auto *px = &raw[y * (1 + stride) + 1];
		for(int x = 0; x < w; x++, px += channels)
			thumb.pixels[y * w + x] = uint16_t(((px[0] >> 3) << 11) | ((px[1] >> 2) << 5) | (px[2] >> 3));
	}
	return true;
}

FS::PathString EmuApp::stateThumbnailPath(int slot) const
{
	return stateInfoPath(system().statePath(slot));
}

FS::PathString EmuApp::stateInfoPath(std::string_view statePath)
{
	FS::PathString path{statePath};
	path += ".png";
	return path;
}

FS::PathString EmuApp::legacyStateInfoPath(std::string_view statePath)
{
	FS::PathString path{statePath};
	path += ".thumb";
	return path;
}

FS::PathString EmuApp::quickStatePath() const
{
	// next to the autosave state, in the game's save folder
	auto path = system().statePath(-1);
	path += ".quick";
	return path;
}

std::string EmuApp::defaultStateSlotName(int slot) const
{
	return std::format("存档 {}", slot + 1);
}

EmuApp::StateSlotInfo EmuApp::stateSlotInfo(int slot) const
{
	return stateInfo(system().statePath(slot), defaultStateSlotName(slot));
}

EmuApp::StateSlotInfo EmuApp::stateInfo(std::string_view statePath, std::string defaultName) const
{
	StateSlotInfo info;
	info.name = std::move(defaultName);
	{
		auto png = FileUtils::bufferFromUri(appContext(), stateInfoPath(statePath), {.test = true});
		std::string title;
		if(png.size() && decodePng(png.span(), info.thumbnail, title))
		{
			if(title.size())
				info.name = std::move(title);
			return info;
		}
	}
	auto buff = FileUtils::bufferFromUri(appContext(), legacyStateInfoPath(statePath), {.test = true});
	auto data = buff.span();
	auto u16 = [&](size_t offset) { return uint16_t(data[offset] | (data[offset + 1] << 8)); };
	if(data.size() < 12 || std::string_view{reinterpret_cast<const char*>(data.data()), 4} != stateThumbMagic)
		return info;
	int w = u16(6), h = u16(8);
	size_t nameLen = u16(10);
	if(data.size() < 12 + nameLen)
		return info;
	if(nameLen)
		info.name = std::string{reinterpret_cast<const char*>(data.data()) + 12, nameLen};
	size_t pixBytes = size_t(w) * h * 2;
	if(w > 0 && h > 0 && w <= 1024 && h <= 1024 && data.size() >= 12 + nameLen + pixBytes)
	{
		info.thumbnail.w = w;
		info.thumbnail.h = h;
		info.thumbnail.pixels.resize(w * h);
		std::memcpy(info.thumbnail.pixels.data(), data.data() + 12 + nameLen, pixBytes);
	}
	return info;
}

bool EmuApp::writeStateSlotInfo(int slot, std::string_view name, const VideoThumbnail &thumb)
{
	return writeStateInfo(system().statePath(slot), name, thumb);
}

bool EmuApp::writeStateInfo(std::string_view statePath, std::string_view name, const VideoThumbnail &thumb)
{
	name = name.substr(0, std::min<size_t>(name.size(), 255));
	auto out = encodePng(thumb, name);
	if(out.empty())
		return false;
	try
	{
		auto io = appContext().openFileUri(stateInfoPath(statePath), OpenFlags::newFile());
		bool ok = io.write(std::span<const uint8_t>{out}).bytes == ssize_t(out.size());
		// the old format would otherwise go stale next to it
		if(ok)
			appContext().removeFileUri(legacyStateInfoPath(statePath));
		return ok;
	}
	catch(std::exception &err)
	{
		log.error("error writing state picture:{}", err.what());
		return false;
	}
}

bool EmuApp::renameStateSlot(int slot, std::string_view name)
{
	auto info = stateSlotInfo(slot);
	return writeStateSlotInfo(slot, name, info.thumbnail);
}

bool EmuApp::deleteStateSlot(int slot)
{
	return deleteState(system().statePath(slot));
}

bool EmuApp::deleteState(CStringView statePath)
{
	auto ctx = appContext();
	ctx.removeFileUri(stateInfoPath(statePath));
	ctx.removeFileUri(legacyStateInfoPath(statePath));
	return ctx.removeFileUri(statePath);
}

bool EmuApp::quickSave()
{
	auto path = quickStatePath();
	if(!saveState(path, false))
		return false;
	writeStateInfo(path, "快速存档", video.lastFrameThumbnail());
	postMessage("快速存档已保存");
	return true;
}

bool EmuApp::quickLoad()
{
	auto path = quickStatePath();
	if(!appContext().fileUriExists(path))
	{
		postMessage("暂无快速存档");
		return false;
	}
	if(!loadState(path))
		return false;
	postMessage("已读取快速存档");
	return true;
}

void EmuApp::translateScreen()
{
	if(!system().hasContent())
		return;
	auto &settings = gameMenu;
	if(!settings.translateEnabled)
	{
		postMessage("请先启用翻译功能!（常规 → 翻译设置）");
		return;
	}
	if(settings.baiduAppId.empty() || settings.baiduSecret.empty())
	{
		postMessage("请先输入百度图片翻译API的APP ID和密钥！");
		return;
	}
	if(translationPending)
	{
		postMessage("正在翻译中，请稍候…");
		return;
	}
	if constexpr(!Config::envIsAndroid)
	{
		postErrorMessage("当前平台不支持翻译");
		return;
	}
	translationPending = true;
	postMessage("正在识别翻译…");
	viewController().inputView.translationOverlay().clear();
	video.captureNextFrame();
	// a paused game runs one frame to have one to send (not in 「联机对战」, everyone's game would differ)
	if(!viewController().isShowingEmulation() && !netplay.inSync())
		system().runFrame({}, &video, nullptr);
}

void EmuApp::onFrameCaptured(std::vector<uint32_t> argb, int width, int height)
{
	static constexpr std::string_view langCodes[]{"auto", "en", "jp", "kor", "de"};
	auto ctx = appContext();
	// this runs on the thread finishing frames, messages go out from the main thread
	auto fail = [this, ctx]() mutable
	{
		translationPending = false;
		ctx.runOnMainThread([](ApplicationContext ctx)
		{
			EmuApp::get(ctx).postErrorMessage("翻译失败：无法读取或发送游戏画面");
		});
	};
	if(argb.empty())
	{
		fail();
		return;
	}
	auto &s = gameMenu;
	bool sent = ctx.translatePicture(argb, width, height,
		{
			.appId = s.baiduAppId, .secret = s.baiduSecret,
			.from = langCodes[int(s.translateFrom)], .to = "zh",
		},
		[width, height](ApplicationContext ctx, ApplicationContext::PictureTranslation result)
		{
			auto &app = EmuApp::get(ctx);
			app.translationPending = false;
			if(result.error.size())
			{
				app.postErrorMessage(4, result.error);
				return;
			}
			if(result.texts.empty())
			{
				app.postMessage("未识别到文字");
				return;
			}
			app.unpostMessage();
			app.viewController().inputView.translationOverlay().setResult(width, height, std::move(result.texts));
		});
	if(!sent)
		fail();
}

bool EmuApp::loadState(CStringView path)
{
	if(!system().hasContent()) [[unlikely]]
	{
		postErrorMessage("没有正在运行的游戏");
		return false;
	}
	if(!netplay.allowLocalStateChange())
		return false;
	log.info("loading state {}", path);
	auto suspendCtx = suspendEmulationThread();
	try
	{
		system().loadState(*this, path);
		autosaveManager.resetTimer();
		netplay.onLocalStateChanged();
		return true;
	}
	catch(std::exception &err)
	{
		if(system().hasContent() && !hasWriteAccessToDir(system().contentSaveDirectory()))
			postErrorMessage(8, "存档文件夹不可访问，请在 选项➔文件路径➔存档 中设置");
		else
			postErrorMessage(4, std::format("无法读取即时存档：\n{}", err.what()));
		return false;
	}
}

bool EmuApp::loadStateWithSlot(int slot)
{
	assume(slot != -1);
	return loadState(system().statePath(slot));
}

FS::PathString EmuApp::inContentSearchPath(std::string_view name) const
{
	return FS::uriString(contentSearchPath, name);
}

FS::PathString EmuApp::validSearchPath(const FS::PathString &path) const
{
	if(path.empty())
		return contentSearchPath;
	return hasArchiveExtension(path) ? FS::dirnameUri(path) : path;
}

[[gnu::weak]] void EmuApp::onMainWindowCreated(ViewAttachParams, const Input::Event &) {}

[[gnu::weak]] std::unique_ptr<View> EmuApp::makeCustomView(ViewAttachParams, EmuApp::ViewID)
{
	return nullptr;
}

std::unique_ptr<YesNoAlertView> EmuApp::makeCloseContentView()
{
	return std::make_unique<YesNoAlertView>(attachParams(), "确定关闭当前游戏？",
		YesNoAlertView::Delegates
		{
			.onYes = [this]
			{
				closeSystem(); // pops any System Actions views in the stack
				viewController().popModalViews();
				return false;
			}
		});
}

void EmuApp::resetInput()
{
	inputManager.turboModifierActive = false;
	inputManager.turboActions = {};
	setRunSpeed(1.);
}

void EmuApp::setRunSpeed(double speed)
{
	assume(speed > 0.);
	auto _ = suspendEmulationThread();
	system().frameRateMultiplier = speed;
	// music at real speed: its sound CPU is slowed or sped up against the game,
	// and what it makes needs no squeezing to fit
	bool realTime = realTimeSound && system().supportsRealTimeSound();
	double audioSpeed = speed;
	if(realTime)
		audioSpeed = system().setSoundTimeScale(speed);
	else if(system().supportsRealTimeSound())
		system().setSoundTimeScale(1.);
	audio.setSpeedMultiplier(audioSpeed);
	systemTask.updateSystemFrameRate();
}

FS::PathString EmuApp::sessionConfigPath()
{
	return system().contentSaveFilePath(".config");
}

bool EmuApp::hasSavedSessionOptions()
{
	return system().sessionOptionsAreSet() || appContext().fileUriExists(sessionConfigPath());
}

void EmuApp::resetSessionOptions()
{
	inputManager.resetSessionOptions(appContext());
	saveStateSlot.reset();
	system().resetSessionOptions(*this);
}

void EmuApp::deleteSessionOptions()
{
	if(!hasSavedSessionOptions())
	{
		return;
	}
	resetSessionOptions();
	system().resetSessionOptionsSet();
	appContext().removeFileUri(sessionConfigPath());
}

void EmuApp::saveSessionOptions()
{
	if(!system().sessionOptionsAreSet())
		return;
	auto configFilePath = sessionConfigPath();
	try
	{
		auto ctx = appContext();
		auto configFile = ctx.openFileUri(configFilePath, OpenFlags::newFile());
		writeConfigHeader(configFile);
		system().writeConfig(ConfigType::SESSION, configFile);
		writeOptionValueIfNotDefault(configFile, saveStateSlot);
		inputManager.writeSessionConfig(configFile);
		system().resetSessionOptionsSet();
		if(configFile.size() == 1)
		{
			// delete file if only header was written
			configFile = {};
			ctx.removeFileUri(configFilePath);
			log.info("deleted empty session config file:{}", configFilePath);
		}
		else
		{
			log.info("wrote session config file:{}", configFilePath);
		}
	}
	catch(...)
	{
		log.info("error creating session config file:{}", configFilePath);
	}
}

void EmuApp::loadSessionOptions()
{
	resetSessionOptions();
	auto ctx = appContext();
	if(readConfigKeys(FileUtils::bufferFromUri(ctx, sessionConfigPath(), {.test = true}),
		[this, ctx](auto key, auto& io) -> bool
		{
			if(key == CFGKEY_SAVE_STATE_SLOT)
			{
				readOptionValue(io, saveStateSlot);
				return true;
			}
			if(inputManager.readSessionConfig(ctx, io, key))
				return true;
			if(system().readConfig(ConfigType::SESSION, io, key))
				return true;
			log.info("skipping unknown key {}", key);
			return false;
		}))
	{
		system().onSessionOptionsLoaded(*this);
	}
}

void EmuApp::loadSystemOptions()
{
	auto configName = system().configName();
	if(configName.empty())
		return;
	readConfigKeys(FileUtils::bufferFromPath(FS::pathString(appContext().supportPath(), configName), {.test = true}),
		[this](uint16_t key, auto &io)
		{
			if(!system().readConfig(ConfigType::CORE, io, key))
			{
				log.info("skipping unknown system config key:{}", key);
			}
		});
}

void EmuApp::saveSystemOptions()
{
	auto configName = system().configName();
	if(configName.empty())
		return;
	try
	{
		auto configFilePath = FS::pathString(appContext().supportPath(), configName);
		auto configFile = FileIO{configFilePath, OpenFlags::newFile()};
		saveSystemOptions(configFile);
		if(configFile.size() == 1)
		{
			// delete file if only header was written
			configFile = {};
			FS::remove(configFilePath);
			log.info("deleted empty system config file");
		}
	}
	catch(...)
	{
		log.error("error writing system config file");
	}
}

void EmuApp::saveSystemOptions(FileIO &configFile)
{
	writeConfigHeader(configFile);
	system().writeConfig(ConfigType::CORE, configFile);
}

EmuSystemTask::SuspendContext EmuApp::suspendEmulationThread() { return systemTask.suspend(); }

void EmuApp::updateFrameRate() { systemTask.updateSystemFrameRate(); }

bool EmuApp::writeScreenshot(PixmapView pix, CStringView path)
{
	return pixmapWriter.writeToFile(pix, path);
}

FS::PathString EmuApp::makeNextScreenshotFilename()
{
	static constexpr std::string_view subDirName = "screenshots";
	auto &sys = system();
	auto userPath = sys.userPath(userScreenshotPath);
	sys.createContentLocalDirectory(userPath, subDirName);
	return sys.contentLocalDirectory(userPath, subDirName,
		appContext().formatDateAndTimeAsFilename(WallClock::now()).append(".png"));
}

void EmuApp::setMogaManagerActive(bool on, bool notify)
{
	doIfUsed(mogaManagerPtr,
		[&](auto &mogaManagerPtr)
		{
			if(on)
				mogaManagerPtr = std::make_unique<Input::MogaManager>(appContext(), notify);
			else
				mogaManagerPtr.reset();
		});
}

ViewAttachParams EmuApp::attachParams()
{
	return viewController().inputView.attachParams();
}

bool EmuApp::setFontSize(int size)
{
	if(!fontSize.set(size))
		return false;
	applyFontSize(viewController().emuWindow());
	viewController().placeElements();
	return true;
}

void EmuApp::configureAppForEmulation(bool running)
{
	appContext().setIdleDisplayPowerSave(running ? idleDisplayPowerSave.value() : true);
	applyOSNavStyle(appContext(), running);
	appContext().setHintKeyRepeat(!running);
}

void EmuApp::onFocusChange(bool in)
{
	// "all files access" granted while away: move the saves to the game's folder
	if(in && savesInFallbackDirectory())
	{
		// write out what the game has so far, so the newer of it and any save
		// already in the game's folder is the one that ends up there
		system().flushBackupMemory(*this);
		system().setUserSaveDirectory("");
		if(!savesInFallbackDirectory())
		{
			try { system().loadBackupMemory(*this); } catch(...) {}
			postMessage(4, false, "已获得文件访问权限，存档已改为保存在游戏所在文件夹");
		}
	}
	if(viewController().isShowingEmulation())
	{
		if(in && system().isPaused())
		{
			log.info("resuming emulation due to window focus");
			viewController().inputView.resetInput();
			startEmulation();
		}
		// 「联机对战」 keeps going under a dialog (typing a chat message): pausing stops everyone
		else if(pauseUnfocused && !netplay.inSync() && !system().isPaused() && !allWindowsAreFocused())
		{
			log.info("pausing emulation with all windows unfocused");
			pauseEmulation();
			viewController().postDrawToEmuWindows();
		}
	}
}

bool EmuApp::allWindowsAreFocused() const
{
	return windowData(appContext().mainWindow()).focused && (!hasExtraWindow(appContext()) || extraWindowIsFocused(appContext()));
}

void EmuApp::setEmuViewOnExtraWindow(bool on, Screen &screen)
{
	auto ctx = appContext();
	if(on && !hasExtraWindow(ctx))
	{
		log.info("setting emu view on extra window");
		WindowConfig winConf{ .title = ApplicationMeta::name };
		winConf.setScreen(screen);
		winConf.setFormat(windowDrawableConfig.pixelFormat);
		auto extraWin = ctx.makeWindow(winConf,
			[this](ApplicationContext, Window &win)
			{
				renderer.attachWindow(win, windowDrawableConfig);
				auto &extraWinData = win.makeAppData<WindowData>();
				extraWinData.hasPopup = false;
				extraWinData.focused = true;
				auto suspendCtx = systemTask.setWindow(win);
				mainWindow().setFrameEventsOnThisThread();
				mainWindow().setDrawEventEnabled(true);
				extraWinData.updateWindowViewport(win, makeViewport(win), renderer);
				viewController().moveEmuViewToWindow(win);

				win.onEvent = [this](Window& win, const WindowEvent& winEvent)
				{
					return winEvent.visit(overloaded
					{
						[&](const Input::Event& e) { return viewController().extraWindowInputEvent(e); },
						[&](const DrawEvent& e)
						{
							return viewController().drawExtraWindow(win, e.params, renderer.task());
						},
						[&](const WindowSurfaceChangeEvent& e)
						{
							if(e.change.resized())
							{
								viewController().updateExtraWindowViewport(win, makeViewport(win), renderer.task());
							}
							renderer.task().updateDrawableForSurfaceChange(win, e.change);
							return true;
						},
						[&](const DragDropEvent& e)
						{
							log.info("got DnD:{}", e.filename);
							handleOpenFileCommand(e.filename);
							return true;
						},
						[&](const FocusChangeEvent& e)
						{
							windowData(win).focused = e.in;
							onFocusChange(e.in);
							return true;
						},
						[&](const DismissRequestEvent&)
						{
							win.dismiss();
							return true;
						},
						[&](const DismissEvent&)
						{
							auto suspendCtx = systemTask.setWindow(mainWindow());
							system().resetFrameTiming();
							log.info("setting emu view on main window");
							viewController().moveEmuViewToWindow(appContext().mainWindow());
							viewController().movePopupToWindow(appContext().mainWindow());
							viewController().placeEmuViews();
							suspendCtx.resume();
							mainWindow().postDraw();
							return true;
						},
						[](auto&){ return false; }
					});
				};

				win.show();
				viewController().placeEmuViews();
				suspendCtx.resume();
				mainWindow().postDraw();
			});
		if(!extraWin)
		{
			log.error("error creating extra window");
			return;
		}
	}
	else if(!on && hasExtraWindow(ctx))
	{
		dismissExtraWindow(ctx);
	}
}

void EmuApp::configureSecondaryScreens()
{
	if(showOnSecondScreen && appContext().screens().size() > 1)
	{
		setEmuViewOnExtraWindow(true, *appContext().screens()[1]);
	}
}

void EmuApp::record(FrameTimingStatEvent event, SteadyClockTimePoint t)
{
	if(!viewController().emuView.showingFrameTimingStats())
			return;
	auto setTime = [](auto& var, SteadyClockTimePoint t)
	{
		if(!used(var))
			return;
		var = hasTime(t) ? t : SteadyClock::now();
	};
	switch(event)
	{
		case FrameTimingStatEvent::startOfFrame: return setTime(frameTimingStats.startOfFrame, t);
		case FrameTimingStatEvent::startOfEmulation: return setTime(frameTimingStats.startOfEmulation, t);
		case FrameTimingStatEvent::waitForPresent: return setTime(frameTimingStats.waitForPresent, t);
		case FrameTimingStatEvent::endOfFrame: return setTime(frameTimingStats.endOfFrame, t);
	}
	std::unreachable();
}

bool EmuApp::setAltSpeed(AltSpeedMode mode, int16_t speed)
{
	if(mode == AltSpeedMode::slow)
		return slowModeSpeed.set(speed);
	else
		return fastModeSpeed.set(speed);
}

void EmuApp::applyCPUAffinity(bool active)
{
	if(cpuAffinityMode.value() == CPUAffinityMode::Any)
		return;
	auto frameThreadGroup = std::vector{systemTask.threadId(), renderer.task().threadId()};
	system().addThreadGroupIds(frameThreadGroup);
	if(cpuAffinityMode.value() == CPUAffinityMode::Auto && perfHintManager)
	{
		if(active)
		{
			auto targetDuration = emuScreen().targetFrameDuration();
			perfHintSession = perfHintManager.session(frameThreadGroup, targetDuration);
			if(perfHintSession)
				log.info("made performance hint session with target duration:{}", targetDuration);
			else
				log.error("error making performance hint session with target duration:{}", targetDuration);
		}
		else
		{
			perfHintSession = {};
			log.info("closed performance hint session");
		}
		return;
	}
	auto mask = active ?
		(cpuAffinityMode.value() == CPUAffinityMode::Auto ? appContext().performanceCPUMask() : cpuAffinityMask.value()) : 0;
	log.info("applying CPU affinity mask {:X}", mask);
	setThreadCPUAffinityMask(frameThreadGroup, mask);
}

void EmuApp::setCPUAffinity(int cpuNumber, bool on)
{
	doIfUsed(cpuAffinityMask, [&](auto &cpuAffinityMask)
	{
		cpuAffinityMask = setOrClearBits(cpuAffinityMask, bit(cpuNumber), on);
	});
}

bool EmuApp::cpuAffinity(int cpuNumber) const
{
	return doIfUsed(cpuAffinityMask, [&](auto &cpuAffinityMask) { return cpuAffinityMask & bit(cpuNumber); }, false);
}

void EmuApp::setLowLatencyVideo(bool on)
{
	lowLatencyVideo = on;
	video.resetImage();
}

std::unique_ptr<View> EmuApp::makeView(ViewAttachParams attach, ViewID id)
{
	auto view = makeCustomView(attach, id);
	if(view)
		return view;
	switch(id)
	{
		case ViewID::MAIN_MENU: return std::make_unique<MainMenuView>(attach);
		case ViewID::SYSTEM_ACTIONS: return std::make_unique<SystemActionsView>(attach);
		case ViewID::VIDEO_OPTIONS: return std::make_unique<VideoOptionView>(attach, videoLayer);
		case ViewID::AUDIO_OPTIONS: return std::make_unique<AudioOptionView>(attach, audio);
		case ViewID::SYSTEM_OPTIONS: return std::make_unique<SystemOptionView>(attach);
		case ViewID::FILE_PATH_OPTIONS: return std::make_unique<FilePathOptionView>(attach);
		case ViewID::GUI_OPTIONS: return std::make_unique<GUIOptionView>(attach);
		default: unreachable();
	}
}

void EmuApp::closeBluetoothConnections()
{
	Bluetooth::closeBT(bluetoothAdapter);
}

void EmuApp::reportFrameWorkDuration(Nanoseconds nSecs)
{
	perfHintSession.reportActualWorkDuration(nSecs);
}

MainWindowData &EmuApp::mainWindowData() const
{
	return EmuEx::mainWindowData(appContext().mainWindow());
}

EmuApp &EmuApp::get(ApplicationContext ctx)
{
	return ctx.applicationAs<EmuApp>();
}

EmuApp &gApp() { return *gAppPtr; }

ApplicationContext gAppContext() { return gApp().appContext(); }

void pushAndShowModalView(std::unique_ptr<View> v, const Input::Event &e)
{
	v->appContext().applicationAs<EmuApp>().viewController().pushAndShowModal(std::move(v), e, false);
}

void pushAndShowNewYesNoAlertView(ViewAttachParams attach, const Input::Event &e, const char *label,
	const char *choice1, const char *choice2, TextMenuItem::SelectDelegate onYes, TextMenuItem::SelectDelegate onNo)
{
	attach.appContext().applicationAs<EmuApp>().pushAndShowModalView(std::make_unique<YesNoAlertView>(attach, label, choice1, choice2, YesNoAlertView::Delegates{onYes, onNo}), e);
}

Gfx::TextureSpan collectTextCloseAsset(ApplicationContext ctx)
{
	return ctx.applicationAs<const EmuApp>().collectTextCloseAsset();
}

void postErrorMessage(ApplicationContext ctx, std::string_view s)
{
	ctx.applicationAs<EmuApp>().postErrorMessage(s);
}

}
