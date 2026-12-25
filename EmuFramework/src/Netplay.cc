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

#include <emuframework/NetplayManager.hh>
#include <emuframework/EmuApp.hh>
#include <emuframework/EmuSystem.hh>
#include <emuframework/EmuViewController.hh>
#include "netplay/NetplayCore.hh"
#include "netplay/Voice.hh"
#include "gui/ChatOverlay.hh"
#include <emuframework/EmuInputView.hh>
#include <algorithm>
#include <array>
#include <atomic>
#include <optional>
#include <span>
#include <bit>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <format>
#include <map>
#include <random>
#include <sstream>
#include <utility>
#ifdef __ANDROID__
#include <dlfcn.h>
#endif
import imagine;

namespace EmuEx
{

constexpr SystemLogger log{"Netplay"};

// settings

std::string NetplaySettings::serialize() const
{
	auto clean = [](std::string s)
	{
		std::ranges::replace(s, '\n', ' ');
		std::ranges::replace(s, '\r', ' ');
		return s;
	};
	return std::format("nick={}\nrelay={}\naddr={}\ncode={}\nport={}\ndelay={}\nvoice={}\nptt={}\nvvol={}\nmvol={}\nresync={}\nupnp={}\nduck={}\nchatov={}\n",
		clean(nickname), clean(relayAddr), clean(lastAddr), clean(lastRoomCode), port, inputDelay,
		int(voice), int(pushToTalk), voiceVolume, micVolume, int(autoResync), int(portMapping), duckVolume, int(chatOverlay))
		+ std::format("seats={}\nmobile={}\ncall={}\nstat={}\nautocb={}\n", playerSeats, int(mobileFallback), int(callMode),
			int(statusOverlay), int(autoCallBack));
}

void NetplaySettings::parse(std::string_view str)
{
	auto num = [](std::string_view v, int lo, int hi, int def)
	{
		int n{};
		auto [ptr, ec] = std::from_chars(v.data(), v.data() + v.size(), n);
		return ec == std::errc{} ? std::clamp(n, lo, hi) : def;
	};
	while(!str.empty())
	{
		auto end = str.find('\n');
		auto line = str.substr(0, end);
		str = end == std::string_view::npos ? std::string_view{} : str.substr(end + 1);
		auto eq = line.find('=');
		if(eq == std::string_view::npos)
			continue;
		auto k = line.substr(0, eq);
		auto v = line.substr(eq + 1);
		if(k == "nick") nickname = v;
		else if(k == "relay") relayAddr = v;
		else if(k == "addr") lastAddr = v;
		else if(k == "code") lastRoomCode = v;
		else if(k == "port") port = num(v, 1024, 65535, 55435);
		else if(k == "delay") inputDelay = num(v, 0, 8, 0);
		else if(k == "voice") voice = num(v, 0, 1, 1);
		else if(k == "ptt") pushToTalk = num(v, 0, 1, 1);
		else if(k == "vvol") voiceVolume = num(v, 0, 300, 100);
		else if(k == "mvol") micVolume = num(v, 0, 400, 100);
		else if(k == "resync") autoResync = num(v, 0, 1, 1);
		else if(k == "upnp") portMapping = num(v, 0, 1, 1);
		else if(k == "duck") duckVolume = num(v, 0, 100, 30);
		else if(k == "chatov") chatOverlay = num(v, 0, 1, 1);
		else if(k == "seats") playerSeats = num(v, 1, 8, 2);
		else if(k == "mobile") mobileFallback = num(v, 0, 1, 1);
		else if(k == "call") callMode = num(v, 0, 1, 1);
		else if(k == "stat") statusOverlay = num(v, 0, 1, 1);
		else if(k == "autocb") autoCallBack = num(v, 0, 1, 1);
	}
}

// the emulator as the netplay engine sees it, used on the emulation thread
class AppHooks final : public Netplay::EmuHooks
{
public:
	AppHooks(EmuApp &app): app{app} {}
	EmuSystemTaskContext task{};
	EmuVideo *video{};
	EmuAudio *audio{};
	bool rendered{};

	size_t stateSize() final { return app.system().stateSize(); }

	size_t saveState(std::span<uint8_t> buff) final
	{
		return app.system().writeState(buff, {.uncompressed = true, .netplay = true});
	}

	bool loadState(std::span<uint8_t> buff, std::string &err) final
	{
		try
		{
			app.system().readState(app, buff);
			return true;
		}
		catch(std::exception &e)
		{
			err = e.what();
			return false;
		}
	}

	void clearInput() final
	{
		app.system().clearInputBuffers();
	}

	void applyInput(int player, Netplay::InputEvent e) final
	{
		auto flags = std::bit_cast<KeyFlags>(e.flags);
		flags.deviceId = player;
		flags.turbo = flags.toggle = flags.appCode = 0;
		// the engine's events are pressed (non-zero) or released (zero)
		app.system().handleInputAction(&app, {e.code, flags, e.state ? Input::Action::PUSHED : Input::Action::RELEASED, e.meta});
	}

	void runFrame(bool render) final
	{
		auto v = render ? video : nullptr;
		auto &sys = app.system();
		sys.netplayFrames = true;
		sys.runFrame(task, v, audio);
		sys.netplayFrames = false;
		if(v)
			rendered = true;
	}

private:
	EmuApp &app;
};

// China Mobile's and China Unicom's phone networks let no connection in from outside (China
// Telecom's do): the carrier of a room whose internet IPv6 addresses are all on those
static const char *carrierLettingNoneIn(std::span<const std::string> addrs)
{
	const char *carrier{};
	for(std::string_view a : addrs)
	{
		if(a.starts_with('['))
			a.remove_prefix(1);
		if(!(a.starts_with('2') || a.starts_with('3')) || !a.contains(':'))
			continue; // not an internet IPv6 address
		const char *c = a.starts_with("2409:8") ? "移动" : a.starts_with("2408:8") ? "联通" : nullptr;
		if(!c)
			return nullptr;
		if(carrier && std::string_view{carrier} != c)
			carrier = "移动 / 联通";
		else if(!carrier)
			carrier = c;
	}
	return carrier;
}

// this phone's internet IPv6 addresses, to hole punch from each
static std::vector<std::string> punchAddresses(const NetplayManager &np)
{
	std::vector<std::string> out;
	for(auto &a : Netplay::joinAddressList(np.networkAddresses(), Netplay::defaultPort))
	{
		if(a.kind == Netplay::AddressKind::internet6)
			out.push_back(a.text);
	}
	return out;
}

// a friend's 「请房主连我」, told apart from the next one by where it asks to be connected
static std::string callBackKey(const Netplay::Invitation &inv)
{
	std::string key;
	for(auto &a : inv.addrs)
		key += a + ' ';
	return key;
}

struct NetplayManager::Impl
{
	Impl(EmuApp &app, NetplayManager &mgr):
		hooks{app},
		tickTimer{{.debugLabel = "NetplayManager::tickTimer"}, [&mgr]
		{
			mgr.tick();
			return true;
		}},
		resumeTimer{{.debugLabel = "NetplayManager::resumeTimer"}, [&mgr]
		{
			mgr.onResumed();
			return false;
		}} {}
	Netplay::Core core;
	AppHooks hooks;
	Netplay::VoiceEngine voice;
	Timer tickTimer;
	// a moment after the app comes back to the front (the clipboard can be read once the
	// window has the focus)
	Timer resumeTimer;
	std::atomic_bool eventsPosted{};
	std::atomic_bool active{};
	std::map<const void*, std::function<void()>> listeners;
	bool micPermissionAsked{};
	bool multicastLocked{};
	bool wasInSync{};
	std::string lastWaitMsg;
	SteadyClockTimePoint waitMsgTime{};
	bool lastTalking{};
	bool micMuted{};
	unsigned ticks{};
	Netplay::PortMapStatus::State lastPortMap{};
	// mobile data alongside Wi-Fi: asked for while in a session, its handle once it's up
	bool mobileAsked{};
	std::atomic<uint64_t> mobileNet{};
	bool callModeOn{}; // the phone's call mode, for its echo cancelling
	int pendingShare{}; // 1: the invitation, 2: a call back, once mobile data's address is there
	SteadyClockTimePoint shareDeadline{};
	bool joining{};     // a join that hasn't got in yet
	std::vector<std::string> lastJoinAddrs; // the host's, knocked at while waiting for it
	// the last 10s of the emulation's turns (run, or waiting and for whom) and frames, for
	// the status over the game
	struct Second
	{
		uint32_t run{}, waited{}, frames{}, drawn{};
		std::array<uint32_t, Netplay::maxSlots> slots{};
	};
	std::array<Second, 10> seconds{};
	size_t secondPos{}, secondsKept{};
	Netplay::Core::Stats lastStats{};
	std::atomic<uint32_t> drawn{}; // frames run that went to the screen (the emulation's thread)
	uint32_t lastDrawn{};
	bool resumeWatched{};
	bool callBackPending{};       // a join that never reached the host: wait for it and ask it to connect
	std::optional<SteadyClockTimePoint> callBackShareAt; // when to ask it, unless in by then
	std::string handledCallBack;  // the friend's request last connected to (its addresses)
};

// sends a socket through the network with that handle (Android 6+'s android_setsocknetwork)
static bool bindSocketToNetwork([[maybe_unused]] int fd, [[maybe_unused]] uint64_t handle)
{
	#ifdef __ANDROID__
	using SetSockNetwork = int (*)(uint64_t, int);
	static SetSockNetwork setSockNetwork = []() -> SetSockNetwork
	{
		auto lib = dlopen("libandroid.so", RTLD_NOW);
		return lib ? reinterpret_cast<SetSockNetwork>(dlsym(lib, "android_setsocknetwork")) : nullptr;
	}();
	return handle && setSockNetwork && setSockNetwork(handle, fd) == 0;
	#else
	return false;
	#endif
}

NetplayManager::NetplayManager(EmuApp &app):
	app{app},
	impl{std::make_unique<Impl>(app, *this)}
{
	auto &c = impl->core;
	c.onWake = [this]
	{
		if(impl->eventsPosted.exchange(true))
			return;
		this->app.runOnMainThread([this](ApplicationContext)
		{
			impl->eventsPosted = false;
			processEvents();
		});
	};
	c.onVoice = [this](int fromId, std::span<const uint8_t> pkt)
	{
		impl->voice.receive(fromId, pkt);
	};
	// the game quieter while anyone talks (from the audio threads, the level is atomic)
	impl->voice.setActivityDelegate([this](bool active)
	{
		this->app.audio.setDuckLevel(active && settings.duckVolume < 100 ? settings.duckVolume / 100.f : 1.f);
	});
}

NetplayManager::~NetplayManager()
{
	impl->tickTimer.cancel();
	impl->voice.stop();
	if(impl->callModeOn)
		app.appContext().setVoiceCallMode(false);
	impl->core.onWake = {};
	impl->core.stop();
}

Netplay::Core &NetplayManager::core() { return impl->core; }
bool NetplayManager::isActive() const { return impl->active.load(std::memory_order_relaxed); }
bool NetplayManager::inSync() const { return isActive() && impl->core.inSync(); }
bool NetplayManager::isHost() const { return impl->core.isHost(); }

std::string NetplayManager::nickname() const
{
	if(!settings.nickname.empty())
		return settings.nickname;
	return "玩家";
}

static Netplay::GameInfo gameInfo(EmuApp &app)
{
	auto &sys = app.system();
	if(!sys.hasContent())
		return {};
	return {.hasGame = true, .system = std::string{sys.shortSystemName()},
		.contentName = sys.contentDisplayName(), .fileName = std::string{std::string_view{sys.contentFileName()}}};
}

void NetplayManager::setActive(bool on)
{
	log.info("netplay session {}", on ? "started" : "ended");
	impl->active = on;
	if(on)
	{
		impl->tickTimer.runIn(Seconds{1}, Seconds{1});
		applyVoiceSettings();
	}
	else
	{
		impl->tickTimer.cancel();
		impl->voice.stop();
		if(impl->callModeOn)
			impl->callModeOn = app.appContext().setVoiceCallMode(false); // back to how the phone was
		useMobileNetwork(false);
		app.audio.setDuckLevel(1.f);
		app.viewController().inputView.chatOverlay().clear();
		impl->wasInSync = false;
		impl->lastWaitMsg.clear();
	}
	updateMulticastLock();
	notify();
}

static void prepareCore(NetplayManager &mgr, Netplay::Core &c, EmuApp &app)
{
	if(mgr.settings.nickname.empty())
	{
		std::random_device rd;
		mgr.settings.nickname = std::format("玩家{}", 100 + rd() % 900);
	}
	c.config.nickname = mgr.settings.nickname;
	c.config.app = ApplicationMeta::name;
	c.config.maxPlayers = std::clamp(AppMeta::maxPlayers, 2, Netplay::maxSlots);
	c.config.playerSeats = mgr.settings.playerSeats;
	c.config.inputDelay = mgr.settings.inputDelay;
	c.config.autoResync = mgr.settings.autoResync;
	c.config.portMapping = mgr.settings.portMapping;
	double hz = app.system().hasContent() ? app.system().frameRate().hz() : 60.;
	c.config.frameMs = 1000. / std::clamp(hz, 30., 120.);
}

// On Wi-Fi with mobile data also on, mobile data is brought up next to it: a host's
// mobile data address goes in the invitation (it can be reached that way when the Wi-Fi
// lets nothing in), and a joiner tries the addresses again that way when none answers
// through the Wi-Fi.
void NetplayManager::useMobileNetwork(bool on)
{
	auto ctx = app.appContext();
	bool want = on && settings.mobileFallback;
	if(want || impl->mobileAsked)
		impl->mobileAsked = ctx.setMobileNetwork(want);
	impl->mobileNet = impl->mobileAsked ? ctx.mobileNetwork() : 0;
	auto &alt = impl->core.config.altNetwork;
	if(impl->mobileAsked)
	{
		log.info("mobile data asked for alongside Wi-Fi");
		alt.ready = [this]{ return impl->mobileNet.load(std::memory_order_relaxed) != 0; };
		alt.bind = [this](int fd){ return bindSocketToNetwork(fd, impl->mobileNet.load(std::memory_order_relaxed)); };
	}
	else
	{
		alt.ready = {};
		alt.bind = {};
	}
}

bool NetplayManager::hostRoom(std::string &err)
{
	auto &c = impl->core;
	c.stop();
	prepareCore(*this, c, app);
	useMobileNetwork(true);
	c.setGame(gameInfo(app));
	if(!c.startHost(settings.port, err))
	{
		useMobileNetwork(false);
		return false;
	}
	chat.clear();
	unreadChat = 0;
	addSystemLine(std::format("房间已创建，端口 {}", settings.port));
	setActive(true);
	watchResume();
	return true;
}

bool NetplayManager::hostRelayRoom(std::string &err)
{
	if(settings.relayAddr.empty())
	{
		err = "请先设置中转服务器地址";
		return false;
	}
	auto &c = impl->core;
	c.stop();
	prepareCore(*this, c, app);
	useMobileNetwork(true);
	c.setGame(gameInfo(app));
	if(!c.startHostRelay(settings.relayAddr, err))
	{
		useMobileNetwork(false);
		return false;
	}
	chat.clear();
	unreadChat = 0;
	addSystemLine("正在通过中转服务器创建房间…");
	setActive(true);
	return true;
}

bool NetplayManager::joinRoom(const std::string &addr, std::string &err)
{
	auto &c = impl->core;
	c.stop();
	prepareCore(*this, c, app);
	useMobileNetwork(true);
	c.setGame(gameInfo(app));
	if(!c.startClient(addr, err))
	{
		useMobileNetwork(false);
		return false;
	}
	settings.lastAddr = addr;
	impl->lastJoinAddrs = {addr};
	chat.clear();
	unreadChat = 0;
	impl->joining = true;
	addSystemLine(std::format("正在连接 {}…", addr));
	setActive(true);
	return true;
}

bool NetplayManager::joinRoom(std::vector<std::string> addrs, std::string &err)
{
	if(addrs.size() == 1)
		return joinRoom(addrs.front(), err);
	if(addrs.empty())
	{
		err = "没有找到联机地址";
		return false;
	}
	addrs = Netplay::orderAddresses(std::move(addrs), networkAddresses());
	auto &c = impl->core;
	c.stop();
	prepareCore(*this, c, app);
	useMobileNetwork(true);
	c.setGame(gameInfo(app));
	if(!c.startClient(addrs, err))
	{
		useMobileNetwork(false);
		return false;
	}
	settings.lastAddr = addrs.front();
	impl->lastJoinAddrs = addrs;
	chat.clear();
	unreadChat = 0;
	impl->joining = true;
	addSystemLine(std::format("正在连接 {}…", addrs.front()));
	setActive(true);
	return true;
}

std::string NetplayManager::invitationText() const
{
	auto &c = impl->core;
	std::string game = app.system().hasContent() ? app.system().contentDisplayName() : std::string{};
	if(!c.roomCode().empty())
		return Netplay::makeInvitation(ApplicationMeta::name, nickname(), game, {}, c.relayAddress(), c.roomCode());
	return Netplay::makeInvitation(ApplicationMeta::name, nickname(), game, roomAddresses(), {}, {});
}

void NetplayManager::shareInvitation()
{
	shareWhenReady(false);
}

// mobile data comes up a moment after it's asked for, its address belongs in the message
void NetplayManager::shareWhenReady(bool callBack)
{
	if(impl->mobileAsked && !impl->mobileNet.load())
	{
		impl->pendingShare = callBack ? 2 : 1;
		impl->shareDeadline = SteadyClock::now() + Seconds{4};
		app.postMessage(3, false, "正在准备手机流量的地址…");
		return;
	}
	shareNow(callBack ? callBackText() : invitationText());
}

void NetplayManager::shareNow(const std::string &text)
{
	auto ctx = app.appContext();
	if(ctx.shareText(text))
		return;
	ctx.setClipboardText(text);
	app.postMessage(4, false, "已复制，粘贴发给好友即可");
}

std::string NetplayManager::callBackText() const
{
	return Netplay::makeCallBack(ApplicationMeta::name, nickname(), Netplay::joinAddressList(networkAddresses(), roomPort()));
}

bool NetplayManager::waitForHost(std::string &err, bool shareLater)
{
	auto &c = impl->core;
	c.stop();
	prepareCore(*this, c, app);
	useMobileNetwork(true);
	c.setGame(gameInfo(app));
	// knocking at the host's addresses meanwhile: with the host connecting out at the same
	// time, both networks let it through even when neither lets anything in
	if(!c.startClientListen(settings.port, err, impl->lastJoinAddrs, punchAddresses(*this)))
	{
		useMobileNetwork(false);
		return false;
	}
	chat.clear();
	unreadChat = 0;
	lastJoinFailed = false;
	impl->joining = false;
	addSystemLine("等房主连过来…");
	setActive(true);
	impl->callBackShareAt.reset();
	if(shareLater)
		impl->callBackShareAt = SteadyClock::now() + Seconds{3};
	else
		shareWhenReady(true);
	return true;
}

bool NetplayManager::joinInvitation(const Netplay::Invitation &inv, std::string &err)
{
	if(!inv.app.empty() && inv.app != std::string_view{ApplicationMeta::name})
	{
		err = std::format("这是 {} 的联机邀请，请用 {} 打开", inv.app, inv.app);
		return false;
	}
	if(inv.callBack)
	{
		// a friend who couldn't get into this side's room: connect to them (a room opens if needed)
		if(isActive() && !isHost())
		{
			err = "你现在在别人的房间里，先退出联机再连好友";
			return false;
		}
		if(isActive() && !impl->core.roomCode().empty())
		{
			err = "中转服务器的房间不用这样连，好友直接加入就行";
			return false;
		}
		if(!isActive() && !hostRoom(err))
			return false;
		if(!impl->core.connectToJoiner(inv.addrs, err, punchAddresses(*this)))
			return false;
		impl->handledCallBack = callBackKey(inv);
		addSystemLine(std::format("正在连 {}…", inv.host.empty() ? std::string{"好友"} : inv.host));
		return true;
	}
	if(!inv.roomCode.empty())
	{
		if(!inv.relay.empty())
			settings.relayAddr = inv.relay;
		return joinRelayRoom(inv.roomCode, err);
	}
	// a room on a phone network letting nobody in: knock at it (gets in if it does let this
	// side in) and meanwhile have the host connect here, asked by a message in a few seconds
	if(auto carrier = carrierLettingNoneIn(inv.addrs); carrier && settings.autoCallBack)
	{
		impl->lastJoinAddrs = inv.addrs;
		if(!waitForHost(err, true))
			return false;
		app.postMessage(6, false, std::format("正在打洞… 对方是{}的流量，要两边一起打才通：3 秒内没连上会弹出一条消息，"
			"发给房主，他复制后回到模拟器就会一起打洞", carrier));
		return true;
	}
	return joinRoom(inv.addrs, err);
}

bool NetplayManager::joinRelayRoom(const std::string &code, std::string &err)
{
	if(settings.relayAddr.empty())
	{
		err = "请先设置中转服务器地址";
		return false;
	}
	auto &c = impl->core;
	c.stop();
	prepareCore(*this, c, app);
	useMobileNetwork(true);
	c.setGame(gameInfo(app));
	if(!c.startClientRelay(settings.relayAddr, code, err))
	{
		useMobileNetwork(false);
		return false;
	}
	settings.lastRoomCode = code;
	chat.clear();
	unreadChat = 0;
	addSystemLine(std::format("正在加入房间 {}…", code));
	setActive(true);
	return true;
}

void NetplayManager::leave()
{
	if(!isActive())
		return;
	// the emulation thread may be inside the engine
	{
		auto suspendCtx = app.suspendEmulationThread();
		impl->core.stop();
	}
	setActive(false);
	addSystemLine("已退出联机");
	app.postMessage("已退出联机");
}

bool NetplayManager::startSearch()
{
	std::vector<std::string> bcast;
	auto list = app.appContext().networkAddresses();
	std::istringstream in{list};
	std::string iface, addr, b;
	while(in >> iface >> addr >> b)
	{
		if(b != "-" && b.find(':') == std::string::npos)
			bcast.push_back(b);
	}
	bool ok = impl->core.startDiscovery(std::move(bcast));
	updateMulticastLock();
	return ok;
}

void NetplayManager::stopSearch()
{
	impl->core.stopDiscovery();
	updateMulticastLock();
}

void NetplayManager::updateMulticastLock()
{
	bool want = impl->core.isDiscovering() || (isActive() && impl->core.isHost() && impl->core.relayAddress().empty());
	if(want != impl->multicastLocked)
	{
		impl->multicastLocked = want;
		app.appContext().setMulticastLock(want);
	}
}

std::string NetplayManager::networkAddresses() const
{
	return app.appContext().networkAddresses();
}

uint16_t NetplayManager::roomPort() const
{
	return impl->core.port() ? impl->core.port() : settings.port;
}

std::vector<Netplay::JoinAddress> NetplayManager::roomAddresses() const
{
	auto list = Netplay::joinAddressList(networkAddresses(), roomPort());
	auto pm = impl->core.portMapStatus();
	if(pm.state == Netplay::PortMapStatus::State::mapped && !pm.externalIp.empty())
	{
		auto text = pm.externalPort == Netplay::defaultPort ? pm.externalIp : std::format("{}:{}", pm.externalIp, pm.externalPort);
		if(std::ranges::none_of(list, [&](auto &a){ return a.text == text; }))
			list.push_back({.kind = Netplay::AddressKind::internet4, .text = text, .iface = "upnp"});
	}
	return list;
}

void NetplayManager::requestGameFile()
{
	impl->core.requestGameFile();
	addSystemLine("正在请房主发送游戏…");
}

// host: read the game being played and send it to whoever asked
void NetplayManager::sendGameFile()
{
	auto &c = impl->core;
	auto &sys = app.system();
	if(!sys.hasContent())
	{
		c.refuseGameFile("房主还没有打开游戏");
		return;
	}
	auto ctx = app.appContext();
	auto &loc = sys.contentLocation();
	std::string name{ctx.fileUriDisplayName(loc)};
	if(name.empty())
		name = std::string{std::string_view{sys.contentFileName()}};
	auto dot = name.rfind('.');
	std::string ext;
	for(char ch : dot == std::string::npos ? std::string{} : name.substr(dot))
		ext += char(std::tolower(uint8_t(ch)));
	// disc games are a list file plus the tracks it names: one file alone won't play
	static constexpr std::string_view multiFile[]{".cue", ".ccd", ".toc", ".m3u", ".gdi", ".mds"};
	if(std::ranges::find(multiFile, ext) != std::end(multiFile))
	{
		c.refuseGameFile("光盘游戏由多个文件组成，不能直接发送");
		addSystemLine("光盘游戏由多个文件组成，不能发送给好友");
		return;
	}
	try
	{
		auto io = ctx.openFileUri(loc, {.accessHint = IOAccessHint::All});
		size_t size = io.size();
		if(!size)
			throw std::runtime_error("empty");
		if(size > Netplay::maxGameFileSize)
		{
			auto msg = std::format("游戏文件太大（{} MB），超过 {} MB 不能发送", size >> 20, Netplay::maxGameFileSize >> 20);
			c.refuseGameFile(msg);
			addSystemLine(msg);
			return;
		}
		auto data = std::make_shared<std::vector<uint8_t>>(size);
		if(io.read(data->data(), size, 0) != ssize_t(size))
			throw std::runtime_error("short read");
		log.info("sending game file {} ({} bytes)", name, size);
		c.provideGameFile(name, std::move(data));
	}
	catch(...)
	{
		c.refuseGameFile("房主读取游戏文件失败");
		addSystemLine("读取游戏文件失败，没能发给好友");
	}
}

// client: keep the game the host sent and open it, which also joins the play
void NetplayManager::openReceivedFile()
{
	auto f = impl->core.takeReceivedFile();
	if(!f)
		return;
	auto dir = FS::createDirectorySegments(app.appContext().storagePath(), "联机收到的游戏");
	auto path = FS::pathString(dir, f->first);
	bool saved = false;
	if(auto fp = std::fopen(path.c_str(), "wb"))
	{
		saved = std::fwrite(f->second.data(), 1, f->second.size(), fp) == f->second.size();
		saved = std::fclose(fp) == 0 && saved;
	}
	if(!saved)
	{
		addSystemLine("保存房主发来的游戏失败");
		app.postErrorMessage(4, "保存房主发来的游戏失败，请检查存储空间");
		return;
	}
	log.info("received game file saved to {}", path);
	addSystemLine(std::format("已收到游戏：{}，正在打开…", f->first));
	app.postMessage(3, false, std::format("已收到游戏：{}，正在打开…", f->first));
	app.createSystemWithMedia({}, path, f->first, Input::Event{}, {}, app.attachParams(),
		[this](const Input::Event &e)
		{
			// in 「最近游戏」 like any game opened, to find it again later
			app.recentContent.add(app.system());
			app.launchSystem(e);
		});
}

std::string NetplayManager::statusText() const
{
	auto &c = impl->core;
	if(!isActive())
		return "未联机";
	if(auto fp = c.fileProgress(); fp.active)
	{
		auto pct = fp.total ? int(fp.done * 100 / fp.total) : 0;
		if(c.isHost())
			return std::format("正在把游戏发给 {} {}%", fp.peer, pct);
		if(fp.waiting)
			return "正在请房主发送游戏…";
		return std::format("正在接收游戏 {}%（{:.1f}/{:.1f} MB）", pct, fp.done / 1048576., fp.total / 1048576.);
	}
	if(c.waitingForHost())
		return std::format("等房主连过来（端口 {}）：把消息发给房主", c.port());
	switch(c.phase())
	{
		case Netplay::Phase::idle: return "未联机";
		case Netplay::Phase::failed: return "连接已断开";
		case Netplay::Phase::connecting: return "正在连接…";
		case Netplay::Phase::waitingRoom: return "正在创建房间…";
		case Netplay::Phase::open: break;
	}
	auto peers = c.peers();
	int players = peers.size();
	if(c.isHost())
	{
		std::string where = c.roomCode().empty() ? std::format("端口 {}", c.port()) : std::format("房间号 {}", c.roomCode());
		if(players <= 1)
			return std::format("房间已开（{}），等待玩家加入", where);
		int watching = std::ranges::count_if(peers, [](auto &p){ return p.slot < 0; });
		bool someoneNotIn = std::ranges::any_of(peers, [](auto &p){ return !p.isHost && !p.ready; });
		return std::format("房主（{}）· {} 人{}{}", where, players, watching ? std::format("（{} 人观战）", watching) : std::string{},
			c.inSync() ? " · 对战中" : someoneNotIn ? " · 等对方打开同一个游戏" : "");
	}
	auto clientStatus = [&]() -> std::string
	{
		if(c.inSync())
			return c.localSlot() >= 0 ? std::format("已加入 · {}P · {} 人 · 延迟 {} 帧", c.localSlot() + 1, players, c.inputDelay()) :
				std::format("观战中 · {} 人 · 点自己的名字可以上场", players);
		auto host = c.hostGame();
		if(!host.hasGame)
			return std::format("已加入 · {} 人 · 等待房主打开游戏", players);
		if(!c.wantsReady())
			return std::format("已加入 · 请打开与房主相同的游戏：{}", host.contentName);
		return std::format("已加入 · {} 人 · 正在同步…", players);
	};
	auto status = clientStatus();
	if(c.viaAltNetwork())
	{
		// up front, the end of a long line gets cut off on a narrow screen
		auto sep = status.find(" · ");
		status.insert(sep == std::string::npos ? status.size() : sep, "（走手机流量）");
	}
	return status;
}

std::string NetplayManager::linkText() const
{
	auto &c = impl->core;
	if(!isActive())
		return {};
	if(auto ps = c.punchStatus(); ps.active)
	{
		return std::format("打洞中 {} 秒：TCP {} 次 · UDP {} 包{}", ps.secs, ps.tcpTries, ps.udpSent,
			ps.udpHeard ? " · 收到对方了" : "");
	}
	if(c.phase() != Netplay::Phase::open || (c.isHost() && c.peers().size() <= 1))
		return {};
	auto via = c.connectedVia();
	return via.empty() ? std::string{} : std::format("连接方式：{}", via);
}

void NetplayManager::sendChat(std::string_view text)
{
	std::string t{text};
	while(!t.empty() && (t.back() == '\n' || t.back() == ' '))
		t.pop_back();
	if(t.empty() || !isActive())
		return;
	impl->core.sendChat(t);
	chat.push_back({.name = nickname(), .text = t, .self = true});
	if(settings.chatOverlay)
		app.viewController().inputView.chatOverlay().add("我", t, true);
	if(chat.size() > 300)
		chat.erase(chat.begin(), chat.begin() + 100);
	notify();
}

void NetplayManager::addSystemLine(std::string text)
{
	chat.push_back({.text = std::move(text), .system = true});
	if(chat.size() > 300)
		chat.erase(chat.begin(), chat.begin() + 100);
	notify();
}

void NetplayManager::applyVoiceSettings()
{
	auto &v = impl->voice;
	v.setPushToTalk(settings.pushToTalk);
	v.setVolumes(settings.voiceVolume / 100.f, settings.micVolume / 100.f);
	auto ctx = app.appContext();
	if(!isActive() || !settings.voice)
	{
		v.stop();
		impl->core.setTalking(false);
		if(impl->callModeOn)
			impl->callModeOn = ctx.setVoiceCallMode(false);
		return;
	}
	bool micAllowed = !ctx.usesPermission(Permission::RECORD_AUDIO) || ctx.hasPermission(Permission::RECORD_AUDIO);
	if(!micAllowed && !impl->micPermissionAsked)
	{
		impl->micPermissionAsked = true;
		micAllowed = ctx.requestPermission(Permission::RECORD_AUDIO);
	}
	// talking over the speaker: the phone's call mode, as other games' voice chat does, so the
	// phone's own echo cancelling takes what the speaker plays (the game too) out of the microphone
	bool wantCall = settings.callMode && micAllowed;
	if(wantCall != impl->callModeOn)
		impl->callModeOn = ctx.setVoiceCallMode(wantCall);
	std::string err;
	if(!v.start(app.audio.manager, [this](std::span<const uint8_t> pkt){ impl->core.sendVoice(pkt); }, micAllowed, impl->callModeOn, err))
	{
		if(!err.empty())
		{
			addSystemLine(std::format("语音：{}", err));
			app.postErrorMessage(4, std::format("语音：{}", err));
		}
	}
}

void NetplayManager::toggleMic()
{
	auto &v = impl->voice;
	if(!v.micRunning())
	{
		if(settings.voice)
			app.postMessage(4, false, "麦克风未开启，请允许本应用使用麦克风");
		applyVoiceSettings();
		return;
	}
	if(settings.pushToTalk)
	{
		v.setTalkKey(!v.talkKey());
	}
	else
	{
		impl->micMuted = !impl->micMuted;
		v.setMuted(impl->micMuted);
	}
}

bool NetplayManager::micLive() const
{
	return settings.pushToTalk ? impl->voice.talkKey() : !impl->micMuted;
}

bool NetplayManager::voiceActive() const { return impl->voice.isRunning(); }
bool NetplayManager::micActive() const { return impl->voice.micRunning(); }
bool NetplayManager::talking() const { return impl->voice.isTalking(); }

void NetplayManager::setTalkKey(bool down)
{
	impl->voice.setTalkKey(down);
	if(down && isActive() && settings.voice && !micActive())
	{
		if(!settings.pushToTalk)
			return;
		app.postMessage("麦克风未开启，请在联机对战页面打开语音并允许使用麦克风");
	}
}

void NetplayManager::addListener(const void *owner, std::function<void()> f)
{
	impl->listeners[owner] = std::move(f);
}

void NetplayManager::removeListener(const void *owner)
{
	impl->listeners.erase(owner);
}

void NetplayManager::notify()
{
	auto copy = impl->listeners;
	for(auto &[owner, f] : copy)
	{
		if(impl->listeners.contains(owner))
			f();
	}
}

void NetplayManager::processEvents()
{
	auto &c = impl->core;
	auto events = c.takeEvents();
	bool changed = false;
	for(auto &e : events)
	{
		switch(e.type)
		{
			case Netplay::EventType::status:
				changed = true;
				break;
			case Netplay::EventType::chat:
				log.info("chat {}: {}", e.name, e.text);
				if(e.fromId == c.selfId())
					break; // sendChat() already put it in the log
				chat.push_back({.name = e.name, .text = e.text});
				if(chat.size() > 300)
					chat.erase(chat.begin(), chat.begin() + 100);
				unreadChat++;
				// over the game where it can be read while playing, or a message in the menus
				if(settings.chatOverlay)
				{
					auto peers = c.peers();
					bool watching = std::ranges::any_of(peers, [&](auto &p){ return p.id == e.fromId && p.slot < 0; });
					app.viewController().inputView.chatOverlay().add(watching ? e.name + "（观战）" : e.name, e.text, false);
				}
				if(!settings.chatOverlay || !app.viewController().isShowingEmulation())
					app.postMessage(4, false, std::format("{}：{}", e.name, e.text));
				changed = true;
				break;
			case Netplay::EventType::notice:
				if(e.text.starts_with("已加入房间"))
				{
					impl->joining = false;
					lastJoinFailed = false;
				}
				log.info("notice: {}", e.text);
				addSystemLine(e.text);
				app.postMessage(3, false, e.text);
				break;
			case Netplay::EventType::error:
			{
				log.warn("error: {}", e.text);
				auto text = e.text;
				if(impl->joining)
				{
					// never got in: likely the host's network letting nobody in
					impl->joining = false;
					lastJoinFailed = true;
					// the host never answered: wait for it to connect here instead, and share the message asking it to
					impl->callBackPending = settings.autoCallBack && !c.reachedHost();
					auto carrier = carrierLettingNoneIn(impl->lastJoinAddrs);
					text += carrier ? std::format("。对方用的是{}的流量，不让别人连进去（不是你的问题）", carrier) :
						std::string{"。对方的网络可能不让别人连进去（移动、联通的手机流量常常这样）"};
					text += impl->callBackPending ? "：要两边一起打洞，把弹出的消息发给房主，他复制后回到模拟器就会一起打" :
						"：点「请房主连我」把消息发给房主，或者换你来开房间";
				}
				addSystemLine(text);
				app.postErrorMessage(8, text);
				changed = true;
				break;
			}
			case Netplay::EventType::fileRequest:
				sendGameFile();
				break;
			case Netplay::EventType::fileReceived:
				openReceivedFile();
				changed = true;
				break;
			case Netplay::EventType::gameInfo:
			{
				auto g = c.hostGame();
				if(g.hasGame && !c.isHost())
				{
					auto msg = c.wantsReady() ? std::format("房主打开了游戏：{}", g.contentName) :
						std::format("房主打开了游戏：{}，请打开相同的游戏", g.contentName);
					addSystemLine(msg);
					app.postMessage(4, false, msg);
				}
				changed = true;
				break;
			}
		}
	}
	if(isActive() && (!c.isActive() || c.phase() == Netplay::Phase::failed))
	{
		// the session ended (host gone, rejected, ...), the chat keeps the reason
		{
			auto suspendCtx = app.suspendEmulationThread();
			c.stop();
		}
		setActive(false);
		changed = true;
	}
	bool sync = c.inSync();
	if(sync != impl->wasInSync)
	{
		impl->wasInSync = sync;
		if(sync)
		{
			auto msg = c.localSlot() >= 0 ? std::format("联机开始，你是 {}P", c.localSlot() + 1) : std::string{"联机开始（观战）"};
			addSystemLine(msg);
			app.postMessage(3, false, msg);
		}
		changed = true;
	}
	if(std::exchange(impl->callBackPending, false))
	{
		std::string err;
		if(!waitForHost(err))
			app.postErrorMessage(5, err);
		changed = true;
	}
	if(changed)
		notify();
}

void NetplayManager::tick()
{
	auto &c = impl->core;
	if(!isActive())
		return;
	// someone fell behind: say who's being waited for
	auto who = c.waitingFor(Milliseconds{1500});
	if(!who.empty() && app.viewController().isShowingEmulation())
	{
		auto now = SteadyClock::now();
		if(who != impl->lastWaitMsg || now - impl->waitMsgTime > Seconds{4})
		{
			impl->lastWaitMsg = who;
			impl->waitMsgTime = now;
			app.postMessage(3, false, std::format("正在等待 {}…", who));
		}
	}
	else if(who.empty())
	{
		impl->lastWaitMsg.clear();
	}
	// the microphone was allowed after asking
	if(settings.voice && impl->voice.isRunning() && !impl->voice.micRunning() && impl->micPermissionAsked &&
		app.appContext().hasPermission(Permission::RECORD_AUDIO))
	{
		impl->micPermissionAsked = false;
		applyVoiceSettings();
	}
	// mobile data comes up (or goes away) a little after it's asked for
	if(impl->mobileAsked)
	{
		auto net = app.appContext().mobileNetwork();
		if(net != impl->mobileNet.exchange(net))
			log.info("mobile data alongside Wi-Fi: {}", net ? "up" : "down");
	}
	if(impl->callBackShareAt && SteadyClock::now() >= *impl->callBackShareAt)
	{
		impl->callBackShareAt.reset();
		if(!c.isHost() && !c.reachedHost())
			shareWhenReady(true);
	}
	if(impl->pendingShare && (impl->mobileNet.load() || SteadyClock::now() > impl->shareDeadline))
	{
		bool callBack = impl->pendingShare == 2;
		impl->pendingShare = 0;
		shareNow(callBack ? callBackText() : invitationText());
	}
	if(auto pm = c.portMapStatus(); pm.state != impl->lastPortMap)
	{
		impl->lastPortMap = pm.state;
		log.info("router port forward: state:{} {}:{} {}", int(pm.state), pm.externalIp, pm.externalPort, pm.detail);
	}
	if(++impl->ticks % 5 == 0)
	{
		auto st = c.stats();
		log.info("{} frame:{} epoch:{} synced:{} delay:{} hash ok:{} bad:{} syncs:{} udp:{} udp keys:{} udp voice:{}", c.isHost() ? "host" : "client",
			st.frame, st.epoch, st.synced, st.delay, st.hashMatches, st.hashMismatches, st.syncs, st.udp, st.udpInputs, st.udpVoice);
	}
	bool talking = impl->voice.isTalking();
	if(talking != impl->lastTalking)
	{
		impl->lastTalking = talking;
		c.setTalking(talking);
	}
	// the connection's state over the game
	{
		auto st = c.stats();
		auto &last = impl->lastStats;
		auto &sec = impl->seconds[impl->secondPos];
		sec.run = st.ticksRun - last.ticksRun;
		sec.waited = st.ticksWaited - last.ticksWaited;
		sec.frames = st.frame >= last.frame && st.epoch == last.epoch ? st.frame - last.frame : st.frame;
		for(int s = 0; s < Netplay::maxSlots; s++)
			sec.slots[s] = st.slotWaits[s] - last.slotWaits[s];
		auto drawn = impl->drawn.load(std::memory_order_relaxed);
		sec.drawn = drawn - impl->lastDrawn;
		impl->lastDrawn = drawn;
		impl->secondPos = (impl->secondPos + 1) % impl->seconds.size();
		impl->secondsKept = std::min(impl->secondsKept + 1, impl->seconds.size());
		// a second this phone wasn't playing (in the menu, out of sync) starts the count over
		if(!st.synced || !app.system().isActive())
		{
			impl->secondsKept = 0;
			impl->secondPos = 0;
		}
		last = st;
		auto &overlay = app.viewController().inputView.chatOverlay();
		if(settings.statusOverlay && st.synced)
		{
			uint32_t run{}, waited{}, frames{}, drawnFrames{};
			std::array<uint32_t, Netplay::maxSlots> slots{};
			for(size_t i = 0; i < impl->secondsKept; i++)
			{
				auto &e = impl->seconds[i];
				run += e.run;
				waited += e.waited;
				frames += e.frames;
				drawnFrames += e.drawn;
				for(int s = 0; s < Netplay::maxSlots; s++)
					slots[s] += e.slots[s];
			}
			double waitedPct = run + waited ? waited * 100. / (run + waited) : 0.;
			int ping = -1;
			auto peers = c.peers();
			for(auto &p : peers)
			{
				if(!p.isSelf)
					ping = std::max(ping, p.rttMs);
			}
			// whose keys it waits for most, and this phone falling behind with nobody to wait for
			// (a heavy video filter, say): either side slows everyone, the other side's waiting shows it
			std::string who;
			if(waitedPct >= 2)
			{
				auto slot = int(std::ranges::max_element(slots) - slots.begin());
				for(auto &p : peers)
				{
					if(p.slot == slot && !p.isSelf)
						who = std::format("在等{}", p.name);
				}
			}
			// this phone not keeping up, with nobody to wait for: its game runs slow and everyone
			// waits for it (or its picture skips frames), a heavy video filter for one
			std::string slow;
			if(impl->secondsKept >= 5)
			{
				double fps = double(frames) / impl->secondsKept, drawnFps = double(drawnFrames) / impl->secondsKept;
				double wantFps = 1000. / std::max(c.config.frameMs, 1.);
				if(waitedPct < 3 && fps < wantFps * .93)
					slow = std::format("本机跟不上（{:.0f}帧/秒），拖慢了大家：关掉滤镜试试", fps);
				else if(waitedPct < 3 && drawnFrames < frames * .85)
					slow = std::format("本机画面掉帧（{:.0f}帧/秒）：关掉滤镜试试", drawnFps);
			}
			// the numbers, then on a line of its own what's slowing the game
			// the way it goes, and how it got through when that took hole punching or the host calling back
			auto via = c.connectedVia();
			std::string way = st.udp ? "UDP" : "TCP";
			if(via == "UDP 打洞")
				way = "UDP打洞";
			else if(via.contains("打洞"))
				way += "（打洞）";
			else if(via == "房主连过来")
				way += "（回连）";
			auto line = std::format("{}ms · {} · 输入延迟{}帧 · 等待{:.1f}%{}", ping, way, st.delay,
				waitedPct, c.viaAltNetwork() ? " · 流量" : "");
			if(!who.empty() || !slow.empty())
				line += std::format("\n{}{}{}", who, who.empty() || slow.empty() ? "" : " · ", slow);
			overlay.setStatus(std::move(line));
		}
		else
		{
			overlay.setStatus({});
		}
	}
	notify(); // ping times and who's talking
}

void NetplayManager::watchResume()
{
	if(impl->resumeWatched)
		return;
	impl->resumeWatched = true;
	app.appContext().addOnResume([this](ApplicationContext, bool)
	{
		impl->resumeTimer.runIn(Milliseconds{600});
		return true;
	});
}

void NetplayManager::onResumed()
{
	resumeCount++;
	// the host back from the chat app with a friend's 「请房主连我」 copied: connect to them
	auto &c = impl->core;
	if(settings.autoCallBack && isActive() && isHost() && c.phase() == Netplay::Phase::open && c.roomCode().empty())
	{
		auto inv = Netplay::parseInvitation(app.appContext().clipboardText());
		if(inv.callBack && (inv.app.empty() || inv.app == std::string_view{ApplicationMeta::name}) &&
			callBackKey(inv) != impl->handledCallBack)
		{
			std::string err;
			if(joinInvitation(inv, err))
				app.postMessage(4, false, std::format("发现{}的请求，正在连过去…", inv.host.empty() ? std::string{"好友"} : inv.host));
			else
				app.postErrorMessage(5, err);
		}
	}
	notify();
}

bool NetplayManager::captureInput(const InputAction &a)
{
	if(!isActive())
		return false;
	KeyFlags f = a.flags;
	f.deviceId = 0;
	return impl->core.captureInput({.code = a.code, .flags = std::bit_cast<uint8_t>(f),
		.state = uint8_t(a.state == Input::Action::PUSHED ? 1 : 0), .meta = a.metaState});
}

int NetplayManager::prepareFrames(int wanted)
{
	if(!isActive())
		return -1;
	return impl->core.prepareFrames(impl->hooks, wanted);
}

bool NetplayManager::runFrames(EmuSystemTaskContext task, EmuVideo *video, EmuAudio *audio, int frames)
{
	auto &h = impl->hooks;
	h.task = task;
	h.video = video;
	h.audio = audio;
	h.rendered = false;
	impl->core.runFrames(h, frames);
	if(video)
		impl->drawn.fetch_add(1, std::memory_order_relaxed);
	app.system().updateBackupMemoryCounter();
	return h.rendered;
}

void NetplayManager::onContentChanged()
{
	if(!isActive())
		return;
	auto &c = impl->core;
	double hz = app.system().hasContent() ? app.system().frameRate().hz() : 60.;
	c.config.frameMs = 1000. / std::clamp(hz, 30., 120.);
	c.setGame(gameInfo(app));
	// the same game loaded again starts over: everyone takes the host's state
	if(c.inSync())
		c.requestResync();
	notify();
}

bool NetplayManager::allowLocalStateChange(bool quiet)
{
	if(!isActive() || impl->core.allowsLocalStateChange())
		return true;
	if(!quiet)
		app.postMessage(3, false, "联机对战中，只有房主可以读档或重启");
	return false;
}

void NetplayManager::onInputCleared()
{
	if(!isActive())
		return;
	impl->core.releaseLocalKeys();
	impl->core.notifyInputCleared();
}

void NetplayManager::onLocalStateChanged()
{
	if(isActive())
		impl->core.notifyStateChanged();
}

}
