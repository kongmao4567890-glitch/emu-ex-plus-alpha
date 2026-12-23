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
#include <emuframework/EmuSystem.hh>
#include <emuframework/EmuSystemTask.hh>
#include <emuframework/EmuAudio.hh>
#include <emuframework/EmuVideo.hh>
#include <emuframework/EmuVideoLayer.hh>
#include <emuframework/EmuInput.hh>
#include <emuframework/EmuOptions.hh>
#include <emuframework/AutosaveManager.hh>
#include <emuframework/GameMenuSettings.hh>
#include <atomic>
#include <thread>
#include <emuframework/RecentContent.hh>
#include <emuframework/RewindManager.hh>
#include <emuframework/NetplayManager.hh>
#include <emuframework/AssetManager.hh>
#include <emuframework/InputManager.hh>
#include <emuframework/AppMeta.hh>
#ifndef IG_USE_MODULE_IMAGINE
#include <imagine/input/inputDefs.hh>
#include <imagine/input/android/MogaManager.hh>
#include <imagine/gui/ViewManager.hh>
#include <imagine/gui/ToastView.hh>
#include <imagine/gui/AlertView.hh>
#include <imagine/fs/FSDefs.hh>
#include <imagine/base/ApplicationContext.hh>
#include <imagine/base/Application.hh>
#include <imagine/base/VibrationManager.hh>
#include <imagine/base/PerformanceHintManager.hh>
#include <imagine/base/GameManager.hh>
#include <imagine/audio/Manager.hh>
#include <imagine/gfx/Renderer.hh>
#include <imagine/data-type/image/PixmapWriter.hh>
#include <imagine/bluetooth/BluetoothAdapter.hh>
#include <imagine/font/Font.hh>
#include <imagine/util/used.hh>
#include <imagine/util/enum.hh>
#endif
#ifndef IG_USE_MODULE_STD
#include <cstring>
#include <span>
#include <string>
#endif

#ifndef IG_USE_MODULE_IMAGINE
namespace IG
{
class FileIO;
class BasicNavView;
}
#endif

namespace EmuEx
{

class GameBrowserView;

struct MainWindowData;
class EmuMainMenuView;
class EmuViewController;
class Cheat;
class CheatsView;
class BaseEditCheatsView;

struct DrawableConfig
{
	Property<PixelFormat, CFGKEY_WINDOW_PIXEL_FORMAT> pixelFormat;
	Property<Gfx::ColorSpace, CFGKEY_VIDEO_COLOR_SPACE> colorSpace;

	constexpr DrawableConfig() = default;
	constexpr DrawableConfig(Gfx::DrawableConfig c)
	{
		pixelFormat.setUnchecked(c.pixelFormat);
		colorSpace.setUnchecked(c.colorSpace);
	}
	constexpr operator Gfx::DrawableConfig() const { return {.pixelFormat = pixelFormat, .colorSpace = colorSpace}; }
};

class EmuApp : public Application
{
public:
	using CreateSystemCompleteDelegate = DelegateFunc<void (const Input::Event &)>;
	using NavView = AppNavView;

	enum class ViewID
	{
		MAIN_MENU,
		SYSTEM_ACTIONS,
		VIDEO_OPTIONS,
		AUDIO_OPTIONS,
		SYSTEM_OPTIONS,
		FILE_PATH_OPTIONS,
		GUI_OPTIONS,
	};

	EmuApp(ApplicationInitParams, ApplicationContext &);

	// optional sub-class API functions
	bool willCreateSystem(ViewAttachParams, const Input::Event &);

	void mainInitCommon(ApplicationInitParams, ApplicationContext);
	void createSystemWithMedia(IO, CStringView path, std::string_view displayName,
		const Input::Event &, EmuSystemCreateParams, ViewAttachParams, CreateSystemCompleteDelegate, GameBrowserView *loadingBackground = nullptr);
	void closeSystem();
	void closeSystemWithoutSave();
	void reloadSystem(EmuSystemCreateParams params = {});
	bool savesInFallbackDirectory();
	void onSystemCreated();
	void promptSystemReloadDueToSetOption(ViewAttachParams, const Input::Event &, EmuSystemCreateParams params = {});
	void pushAndShowModalView(std::unique_ptr<View> v, const Input::Event &);
	void pushAndShowModalView(std::unique_ptr<View> v);
	void popModalViews();
	void popMenuToRoot();
	void showSystemActionsViewFromSystem(ViewAttachParams, const Input::Event &);
	void showLastViewFromSystem(ViewAttachParams, const Input::Event &);
	void showExitAlert(ViewAttachParams, const Input::Event &);
	void showEmulation();
	// a reset from the menu or a key, 「联机对战」 decides if it's allowed
	void resetSystem(EmuSystem::ResetMode);
	// 「联机对战」's page and its chat
	void showNetplay(const Input::Event &);
	void showNetplayChat(const Input::Event &);
	void startEmulation();
	void pauseEmulation();
	// 「后台运行」: the game keeps going on its own thread (sound only) while the
	// app is in the background, a foreground service keeps the process alive
	void setRunInBackground(bool on);
	bool runBackgroundFrame(EmuAudio *);
	// how bright the game shows behind the menu: the more see-through the
	// menu is made, the less the game is dimmed
	float menuVideoBrightness() const;
	void updateBackgroundService();
	bool isRunningInBackground() const { return bgRunActive.load(std::memory_order_relaxed); }
	// The system's document picker with the file going to del rather than
	// being opened as a game; false where there's no such picker
	using DocumentPickDelegate = std::function<void(std::string_view uri, std::string_view displayName)>;
	bool pickDocument(DocumentPickDelegate del);
	DocumentPickDelegate onDocumentPick;
	void showUI(bool updateTopView = true);
	void startPreviewEmulation();
	void stopPreviewEmulation();
	// While the game list's preview runs, the emulation thread draws the whole
	// UI (the window's draws move to it), so the main thread must not change the
	// UI under it: hold this across such changes. Empty when there's no preview.
	// Main thread only.
	EmuSystemTask::SuspendContext suspendPreviewDrawing();
	void enterGameFromPreview(const Input::Event &e);
	void launchSystem(const Input::Event &);
	static bool hasArchiveExtension(std::string_view name);
	void unpostMessage();
	void printScreenshotResult(bool success);
	FS::PathString contentSavePath(std::string_view name) const;
	FS::PathString contentSaveFilePath(std::string_view ext) const;
	void setupStaticBackupMemoryFile(FileIO &, std::string_view ext, size_t staticSize, uint8_t initValue = 0) const;
	void readState(std::span<uint8_t> buff);
	size_t writeState(std::span<uint8_t> buff, SaveStateFlags = {});
	DynArray<uint8_t> saveState();
	bool saveState(CStringView path, bool notify);
	bool saveStateWithSlot(int slot, bool notify);
	bool loadState(CStringView path);
	bool loadStateWithSlot(int slot);
	// Save state slots shown in the game menu: each has a thumbnail of the frame
	// it was saved on and a name the player can change, kept in a small file
	// next to the state (statePath(slot) + ".thumb").
	struct StateSlotInfo
	{
		std::string name;
		VideoThumbnail thumbnail;
	};
	StateSlotInfo stateSlotInfo(int slot) const;
	std::string defaultStateSlotName(int slot) const;
	bool renameStateSlot(int slot, std::string_view name);
	bool deleteStateSlot(int slot);
	FS::PathString stateThumbnailPath(int slot) const;
	bool writeStateSlotInfo(int slot, std::string_view name, const VideoThumbnail &);
	// the same for any state file: the autosave, the quick save
	static FS::PathString stateInfoPath(std::string_view statePath);
	static FS::PathString legacyStateInfoPath(std::string_view statePath);
	StateSlotInfo stateInfo(std::string_view statePath, std::string defaultName) const;
	bool writeStateInfo(std::string_view statePath, std::string_view name, const VideoThumbnail &);
	bool deleteState(CStringView statePath);
	// one-tap save/load of the floating bar, a state of its own beside the slots
	FS::PathString quickStatePath() const;
	bool quickSave();
	bool quickLoad();
	// 「翻译」: sends the current frame to Baidu's picture translation and shows
	// the translated text over the game
	void translateScreen();
	// EmuVideo's copy of the frame asked for by translateScreen()
	void onFrameCaptured(std::vector<uint32_t> argb, int width, int height);
	bool shouldOverwriteExistingState() const;
	int stateSlot() const { return saveStateSlot; }
	void setStateSlot(int slot)
	{
		if(slot < 0) slot = 9;
		if(slot > 9) slot = 0;
		system().sessionOptionSet();
		saveStateSlot = slot;
	}
	void decStateSlot() { setStateSlot(saveStateSlot - 1); }
	void incStateSlot() { setStateSlot(saveStateSlot + 1); }
	std::string_view stateSlotName() { return system().stateSlotName(stateSlot()); }
	FS::PathString inContentSearchPath(std::string_view name) const;
	FS::PathString validSearchPath(const FS::PathString &) const;
	static void updateLegacySavePath(ApplicationContext, CStringView path);
	auto screenshotDirectory() const { return system().userPath(userScreenshotPath); }
	std::unique_ptr<View> makeCustomView(ViewAttachParams attach, ViewID id);
	bool handleKeyInput(KeyInfo i, const Input::Event &srcEvent) { return inputManager.handleKeyInput(*this, i, srcEvent); }
	bool handleAppActionKeyInput(InputAction a, const Input::Event &srcEvent) { return inputManager.handleAppActionKeyInput(*this, a, srcEvent); }
	void handleSystemKeyInput(KeyInfo i, Input::Action a, uint32_t metaState = 0, SystemKeyInputFlags flags = {}) { inputManager.handleSystemKeyInput(*this, i, a, metaState, flags); }
	void resetInput();
	void setRunSpeed(double speed);
	void saveSessionOptions();
	void loadSessionOptions();
	bool hasSavedSessionOptions();
	void resetSessionOptions();
	void deleteSessionOptions();
	[[nodiscard]]
	EmuSystemTask::SuspendContext suspendEmulationThread();
	void startAudio();
	EmuViewController &viewController();
	const EmuViewController &viewController() const;
	ToastView &toastView();
	const Screen &emuScreen() const;
	Window &emuWindow();
	const Window &emuWindow() const;
	void updateFrameRate();
	void setDisabledInputKeys(std::span<const KeyCode> keys);
	void unsetDisabledInputKeys();
	Gfx::TextureSpan asset(AssetID id) const { return assetManager.get(renderer, id); }
	Gfx::TextureSpan asset(AssetDesc desc) const { return assetManager.get(renderer, desc); }
	Gfx::TextureSpan collectTextCloseAsset() const { return assetManager.collectTextCloseAsset(renderer); }
	VController &defaultVController() { return inputManager.vController; }
	std::unique_ptr<View> makeView(ViewAttachParams, ViewID);
	std::unique_ptr<YesNoAlertView> makeCloseContentView();
	void applyOSNavStyle(ApplicationContext, bool inEmu);
	void setCPUNeedsLowLatency(ApplicationContext, bool needed);
	void reportFrameWorkDuration(Nanoseconds);
	void renderSystemFramebuffer(EmuVideo &);
	void renderSystemFramebuffer() { renderSystemFramebuffer(video); }
	bool writeScreenshot(PixmapView, CStringView path);
	FS::PathString makeNextScreenshotFilename();
	bool mogaManagerIsActive() const { return bool(mogaManagerPtr); }
	void setMogaManagerActive(bool on, bool notify);
	void closeBluetoothConnections();
	ViewAttachParams attachParams();
	Viewport makeViewport(const Window &win) const;
	void setEmuViewOnExtraWindow(bool on, Screen &);
	void record(FrameTimingStatEvent, SteadyClockTimePoint t = {});
	void runBenchmarkOneShot(EmuVideo &);
	void onSelectFileFromPicker(IO, CStringView path, std::string_view displayName,
		const Input::Event &, EmuSystemCreateParams, ViewAttachParams);
	void handleOpenFileCommand(CStringView path);
	EmuSystem &system();
	const EmuSystem &system() const;
	ApplicationContext appContext() const { return system().appContext(); }
	static EmuApp &get(ApplicationContext);
	MainWindowData &mainWindowData() const;

	// Video Options
	bool setWindowDrawableConfig(Gfx::DrawableConfig);
	PixelFormat windowPixelFormat() const;
	void setRenderPixelFormat(PixelFormat);
	bool setVideoAspectRatio(float val);
	float videoAspectRatio() const;
	float defaultVideoAspectRatio() const;
	PixelFormat videoEffectPixelFormat() const;
	bool setContentScale(uint8_t val);
	bool setMenuScale(int8_t val);
	bool supportsShowOnSecondScreen(ApplicationContext ctx) { return ctx.androidSDK() >= 17; }
	void setContentRotation(Rotation);
	void updateVideoContentRotation();
	void updateContentRotation();
	Gfx::PresentMode effectivePresentMode() const
	{
		if(effectiveFrameClockSource() == FrameClockSource::Renderer)
			return Gfx::PresentMode::Auto;
		return presentMode;
	};
	FrameClockSource effectiveFrameClockSource() const
	{
		return emuWindow().evalFrameClockSource(frameClockSource, FrameClockUsage::fixedRate);
	};
	OutputFrameRateMode effectiveOutputFrameRateMode() const
	{
		return outputFrameRateMode == OutputFrameRateMode::Auto ?
			(emuScreen().frameRateIsReliable() ? OutputFrameRateMode::Screen : OutputFrameRateMode::Detect) : outputFrameRateMode;
	};

	// System Options
	bool setAltSpeed(AltSpeedMode mode, int16_t speed);
	int16_t altSpeed(AltSpeedMode mode) const { return mode == AltSpeedMode::slow ? slowModeSpeed.value() : fastModeSpeed.value(); }
	double altSpeedAsDouble(AltSpeedMode mode) const { return altSpeed(mode) / 100.; }
	void setCPUAffinity(int cpuNumber, bool on);
	bool cpuAffinity(int cpuNumber) const;
	void applyCPUAffinity(bool active);

	// GUI Options
	void setIdleDisplayPowerSave(bool on);
	bool setFontSize(int size); // size in micro-meters
	void applyFontSize(Window &win);
	Data::FontSettings fontSettings(Window &win) const;
	void setShowsTitleBar(bool on);
	void setLowProfileOSNavMode(InEmuTristate mode);
	void setHideOSNavMode(InEmuTristate mode);
	void setHideStatusBarMode(InEmuTristate mode);
	void setEmuOrientation(Orientations);
	void setMenuOrientation(Orientations);
	void setShowsBundledGames(bool);
	auto canShowNotificationIcon(ApplicationContext ctx) { return Config::envIsAndroid && ctx.androidSDK() < 17; }
	void setShowsBluetoothScanItems(bool on);
	void setLayoutBehindSystemUI(bool);
	bool doesLayoutBehindSystemUI() const { return layoutBehindSystemUI; };
	void setLowLatencyVideo(bool);

	void postMessage(UTF16Convertible auto &&msg)
	{
		postMessage(false, IG_forward(msg));
	}

	void postMessage(bool error, UTF16Convertible auto &&msg)
	{
		postMessage(3, error, IG_forward(msg));
	}

	// Called from the draw path; the first call records how long the app took
	// to put anything on screen
	void noteFirstFrameDrawn();

	void postMessage(int secs, bool error, UTF16Convertible auto &&msg)
	{
		auto suspendCtx = suspendEmulationThread();
		toastView().post(IG_forward(msg), secs, error);
	}

	void postErrorMessage(UTF16Convertible auto &&msg)
	{
		postMessage(true, IG_forward(msg));
	}

	void postErrorMessage(int secs, UTF16Convertible auto &&msg)
	{
		postMessage(secs, true, IG_forward(msg));
	}

	void forEachKeyConfig(Input::Map map, auto&& func) const
	{
		for(auto& confPtr : inputManager.customKeyConfigs)
		{
			auto& conf = *confPtr;
			if(conf.desc().map == map)
			{
				func(conf);
			}
		}
		for(const auto& conf: AppMeta::defaultKeyConfigs())
		{
			if(conf.map == map)
			{
				func(conf);
			}
		}
	}

public:
	Data::FontManager fontManager;
	// captions and the in-game info strip, a bit smaller than the menus' text
	// the in-game menu's own text, sized from the screen like the reference
	// design (18, 20 bold and 15 units, a unit being 1/540 of the short side)
	Gfx::GlyphTextureSet menuFace, menuBoldFace, menuSmallFace;
	void makeMenuFaces(Window &);
	mutable Gfx::Renderer renderer;
	ViewManager viewManager;
	EmuAudio audio;
	EmuVideo video;
	EmuVideoLayer videoLayer;
	AutosaveManager autosaveManager{*this};
	InputManager inputManager;
	RewindManager rewindManager{*this};
	NetplayManager netplay{*this};
	AssetManager assetManager;
	FrameTimingStats frameTimingStats;
	OutputTimingManager outputTimingManager;
	EmuSystemTask systemTask{*this};
	[[no_unique_address]] VibrationManager vibrationManager;
	[[no_unique_address]] GameManager gameManager;
	DrawableConfig windowDrawableConfig;
	BluetoothAdapter bluetoothAdapter;
	RecentContent recentContent;
	FS::PathString contentSearchPath;
	// The folder the user picked for the game list, and nothing else. Kept apart
	// from contentSearchPath, which is just wherever the file picker was last
	// left: browsing somewhere must not turn that folder into a scan target, and
	// an empty value here means no folder was chosen, so nothing is scanned.
	FS::PathString gameListPath;
	std::string userScreenshotPath;
	Property<PixelFormat, CFGKEY_RENDER_PIXEL_FORMAT,
	{
		.isValid = renderPixelFormatIsValid
	}> renderPixelFormat;
	ConditionalProperty<Config::cpuAffinity, CPUMask, CFGKEY_CPU_AFFINITY_MASK> cpuAffinityMask;
	Property<int16_t, CFGKEY_FAST_MODE_SPEED,
	{
		.defaultValue = 800, .isValid = isValidFastSpeed
	}> fastModeSpeed;
	Property<int16_t, CFGKEY_SLOW_MODE_SPEED,
	{
		.defaultValue = 50, .isValid = isValidSlowSpeed
	}> slowModeSpeed;
	Property<int16_t, CFGKEY_FONT_Y_SIZE,
	{
		.defaultValue = Config::MACHINE_IS_PANDORA ? 6500 : (Config::envIsIOS || Config::envIsAndroid) ? 3000 : 8000,
		.mutableDefault = true,
		.isValid = isValidFontSize
	}> fontSize;
	Property<int8_t, CFGKEY_FRAME_INTERVAL,
	{
		.defaultValue = 1, .isValid = isValidFrameInterval
	}> frameInterval;
	ConditionalProperty<Config::envIsAndroid, bool, CFGKEY_NOTIFICATION_ICON,
	{
		.defaultValue = true, .mutableDefault = true
	}> showsNotificationIcon;
	ConditionalProperty<CAN_HIDE_TITLE_BAR, bool, CFGKEY_TITLE_BAR,
	{
		.defaultValue = true
	}> showsTitleBar;
	ConditionalProperty<Config::NAVIGATION_BAR, InEmuTristate, CFGKEY_LOW_PROFILE_OS_NAV,
	{
		.defaultValue = InEmuTristate::InEmu
	}> lowProfileOSNav;
	ConditionalProperty<Config::NAVIGATION_BAR, InEmuTristate, CFGKEY_HIDE_OS_NAV,
	{
		.defaultValue = InEmuTristate::Off, .mutableDefault = true
	}> hidesOSNav;
	ConditionalProperty<Config::STATUS_BAR, InEmuTristate, CFGKEY_HIDE_STATUS_BAR,
	{
		.defaultValue = InEmuTristate::InEmu
	}> hidesStatusBar;
	Property<Orientations, CFGKEY_GAME_ORIENTATION> emuOrientation;
	Property<Orientations, CFGKEY_MENU_ORIENTATION> menuOrientation;
	Property<bool, CFGKEY_SHOW_BUNDLED_GAMES,
	{
		.defaultValue = true
	}> showsBundledGames;
	ConditionalProperty<Config::Input::BLUETOOTH, bool, CFGKEY_SHOW_BLUETOOTH_SCAN,
	{
		.defaultValue = true, .mutableDefault = true
	}> showsBluetoothScan;
	Property<PixelFormatId, CFGKEY_IMAGE_EFFECT_PIXEL_FORMAT,
	{
		.defaultValue = PixelFormatId::Unset, .isValid = imageEffectPixelFormatIsValid
	}> imageEffectPixelFormat;
	Property<int8_t, CFGKEY_MENU_SCALE,
	{
		.defaultValue = 100, .isValid = optionMenuScaleIsValid
	}> menuScale;
	ConditionalProperty<Config::BASE_MULTI_WINDOW && Config::BASE_MULTI_SCREEN, bool, CFGKEY_SHOW_ON_2ND_SCREEN> showOnSecondScreen;
	Property<Gfx::TextureBufferMode, CFGKEY_TEXTURE_BUFFER_MODE> textureBufferMode;
	Property<Rotation, CFGKEY_CONTENT_ROTATION,
	{
		.defaultValue = Rotation::ANY
	}> contentRotation;
	Property<bool, CFGKEY_IDLE_DISPLAY_POWER_SAVE> idleDisplayPowerSave;
	// 「加速时音乐保持原速」 where the system supports it, see EmuSystem::supportsRealTimeSound()
	Property<bool, CFGKEY_REAL_TIME_SOUND> realTimeSound;
	Property<bool, CFGKEY_SHOW_HIDDEN_FILES> showHiddenFilesInPicker;
	Property<bool, CFGKEY_CONFIRM_OVERWRITE_STATE,
	{
		.defaultValue = true
	}> confirmOverwriteState;
	Property<int8_t, CFGKEY_SAVE_STATE_SLOT,
	{
		.isValid = isValidWithMinMax<0, 9>
	}> saveStateSlot;
	Property<bool, CFGKEY_SYSTEM_ACTIONS_IS_DEFAULT_MENU,
	{
		.defaultValue = true
	}> systemActionsIsDefaultMenu;
	ConditionalProperty<Config::windowFocus, bool, CFGKEY_PAUSE_UNFOCUSED,
	{
		.defaultValue = true
	}> pauseUnfocused;
	ConditionalProperty<Config::envIsAndroid, bool, CFGKEY_SUSTAINED_PERFORMANCE_MODE> useSustainedPerformanceMode;
	ConditionalProperty<Config::Input::BLUETOOTH && Config::BASE_CAN_BACKGROUND_APP, bool, CFGKEY_KEEP_BLUETOOTH_ACTIVE> keepBluetoothActive;
	ConditionalProperty<Config::Input::DEVICE_HOTSWAP, bool, CFGKEY_NOTIFY_INPUT_DEVICE_CHANGE,
	{
		.defaultValue = true
	}> notifyOnInputDeviceChange;
	ConditionalMember<Config::multipleScreenFrameRates, double> overrideScreenFrameRate{};
	Property<FrameClockSource, CFGKEY_FRAME_CLOCK,
	{
		.defaultValue = FrameClockSource::Unset
	}> frameClockSource;
	ConditionalProperty<Config::cpuAffinity, CPUAffinityMode, CFGKEY_CPU_AFFINITY_MODE,
	{
		.defaultValue = CPUAffinityMode::Auto
	}> cpuAffinityMode;
	ConditionalMember<Config::envIsAndroid && Config::DEBUG_BUILD, bool> useNoopThread{};
	ConditionalProperty<Gfx::supportsPresentModes, Gfx::PresentMode, CFGKEY_RENDERER_PRESENT_MODE,
	{
		.defaultValue = Gfx::PresentMode::Auto
	}> presentMode;
	Property<bool, CFGKEY_BLANK_FRAME_INSERTION> allowBlankFrameInsertion;
	Property<bool, CFGKEY_SHOW_FRAME_TIMING_STATS> showFrameTimingStats;
	// in-game floating button that opens the quick menu, and on which side
	bool showFloatButton{true};
	bool floatButtonOnRight{};
	// in-game strip with the time, memory, battery, FPS and CPU load
	bool showSystemInfo{};
	GameMenuSettings gameMenu;
	// the controls editor's grid and backdrop, kept for the session
	struct GameMenuEditorPrefs
	{
		bool snapToGrid{true};
		int gridCount{16};
		int background{};
	} gameMenuEditor;
	std::atomic_bool translationPending{};
	Property<OutputFrameRateMode, CFGKEY_OUTPUT_FRAME_RATE_MODE,
	{
		.defaultValue = OutputFrameRateMode::Auto
	}> outputFrameRateMode;
	Property<bool, CFGKEY_LOW_LATENCY_VIDEO,
	{
		.defaultValue = true
	}> lowLatencyVideo;

protected:
	struct ConfigParams
	{
		Gfx::DrawableConfig windowDrawableConf;
	};

	[[no_unique_address]] Data::PixmapWriter pixmapWriter;
	[[no_unique_address]] PerformanceHintManager perfHintManager;
	[[no_unique_address]] PerformanceHintSession perfHintSession;
	ConditionalMember<MOGA_INPUT, std::unique_ptr<Input::MogaManager>> mogaManagerPtr;
	ConditionalMember<Config::TRANSLUCENT_SYSTEM_UI, bool> layoutBehindSystemUI{};

	void onMainWindowCreated(ViewAttachParams, const Input::Event &);
	ConfigParams loadConfigFile(ApplicationContext);
	void saveConfigFile(ApplicationContext);
	void saveConfigFile(FileIO &);
	void initOptions(ApplicationContext);
	void applyRenderPixelFormat();
	FS::PathString sessionConfigPath();
	void loadSystemOptions();
	void saveSystemOptions();
	void saveSystemOptions(FileIO &);
	bool allWindowsAreFocused() const;
	void configureSecondaryScreens();
	void onFocusChange(bool in);
	bool willRunInBackground();
	void startBackgroundRun();
	void stopBackgroundRun();
	std::thread bgRunThread;
	std::atomic_bool bgRunActive{};
	bool backgroundServiceOn{};
	void configureAppForEmulation(bool running);
};

// Global instance access if required by the emulated system, valid if EmuApp::needsGlobalInstance initialized to true
EmuApp& gApp();
ApplicationContext gAppContext();

}
