// Tests 「联机对战」's engine on its own: a few players in one process with a
// small deterministic "emulator", random keys, pauses, players joining and
// leaving, a forced desync, the relay server and the LAN room search. Every
// frame two players both ran in the same epoch must leave the same state.
//
// build: g++ -std=c++23 -O1 -pthread -I../../src/netplay netplay_test.cc ../../src/netplay/NetplayCore.cc -lz
// run:   ./a.out [path to tools/netplay-relay/relay.py]

#include "NetplayCore.hh"
#include <algorithm>
#include <cstdio>
#include <format>
#include <cstring>
#include <random>
#include <map>
#include <set>
#include <csignal>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <poll.h>
#include <mutex>
#include <atomic>
#include <sys/wait.h>

using namespace EmuEx::Netplay;
using namespace std::chrono_literals;

static int failures;
#define CHECK(cond, ...) do { if(!(cond)) { failures++; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while(0)

struct MockEmu : EmuHooks
{
	struct State
	{
		uint64_t frames{}, acc{};
		uint32_t pad[maxSlots]{};
		uint64_t jitter{}; // like a sound resampler's position: differs per device
	} st;
	std::mutex mtx;
	Core *core{};
	bool unstable{}; // saves a field that runs differently on each side
	uint64_t jitterStep{1};
	std::map<std::pair<uint32_t, uint32_t>, uint64_t> history;

	size_t stateSize() override { return sizeof(State); }
	size_t saveState(std::span<uint8_t> b) override
	{
		std::scoped_lock l{mtx};
		auto copy = st;
		if(!unstable)
			copy.jitter = 0;
		std::memcpy(b.data(), &copy, sizeof(copy));
		return sizeof(copy);
	}
	bool loadState(std::span<uint8_t> b, std::string &err) override
	{
		if(b.size() != sizeof(State))
		{
			err = "size";
			return false;
		}
		std::scoped_lock l{mtx};
		std::memcpy(&st, b.data(), sizeof(st));
		return true;
	}
	void clearInput() override
	{
		std::scoped_lock l{mtx};
		std::memset(st.pad, 0, sizeof(st.pad));
	}
	void applyInput(int player, InputEvent e) override
	{
		std::scoped_lock l{mtx};
		auto bit = 1u << (e.code % 32);
		if(e.state)
			st.pad[player] |= bit;
		else
			st.pad[player] &= ~bit;
	}
	void step()
	{
		st.acc = (st.acc ^ (st.pad[0] + 31ull * st.pad[1] + 977ull * st.pad[2] + 7919ull * st.pad[3])) * 6364136223846793005ull + st.frames;
		st.frames++;
		st.jitter += jitterStep;
	}
	void runFrame(bool) override
	{
		std::scoped_lock l{mtx};
		step();
		auto [epoch, frame] = core->emuFrame();
		auto copy = st;
		copy.jitter = 0;
		history[{epoch, frame}] = hashBytes({(const uint8_t*)&copy, sizeof(copy)});
	}
	void freeFrame()
	{
		std::scoped_lock l{mtx};
		step();
	}
};

struct Node
{
	std::string name;
	Core core;
	MockEmu emu;
	std::thread emuThread, inputThread;
	std::atomic_bool run{true}, paused{false}, typing{true};
	std::atomic_int voiceHeard{};
	std::atomic_int ticks{}, stalls{}; // emulation ticks, and the ones spent waiting for someone's keys
	std::mutex evMutex;
	std::vector<Event> events;
	uint32_t seed;

	Node(std::string n, uint32_t seed_): name{std::move(n)}, seed{seed_}
	{
		emu.core = &core;
		core.config.nickname = name;
		core.config.app = "TEST.emu";
		core.config.maxPlayers = 4;
		core.config.portMapping = false; // testPortMapping() turns it on with its own router
		core.onWake = [this]
		{
			auto evs = core.takeEvents();
			std::scoped_lock l{evMutex};
			for(auto &e : evs)
			{
				if(e.type == EventType::chat || e.type == EventType::notice || e.type == EventType::error)
					std::printf("  [%s] %s%s%s\n", name.c_str(), e.name.c_str(), e.name.empty() ? "" : ": ", e.text.c_str());
				events.push_back(std::move(e));
			}
		};
		core.onVoice = [this](int, std::span<const uint8_t> d) { if(d.size() == 164) voiceHeard++; };
	}

	void start()
	{
		emuThread = std::thread{[this]
		{
			std::mt19937 rng{seed};
			auto next = Clock::now();
			while(run)
			{
				next += std::chrono::microseconds(16667);
				// uneven timing, like a real device
				std::this_thread::sleep_until(next + std::chrono::microseconds(rng() % 4000));
				if(paused)
					continue;
				int wanted = (rng() % 8 == 0) ? 2 : 1;
				int k = core.prepareFrames(emu, wanted);
				if(k >= 0)
					ticks++;
				if(k == 0)
					stalls++;
				if(k < 0)
					emu.freeFrame();
				else if(k > 0)
					core.runFrames(emu, k);
			}
		}};
		inputThread = std::thread{[this]
		{
			std::mt19937 rng{seed * 7 + 1};
			while(run)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(20 + rng() % 120));
				if(!typing)
					continue;
				InputEvent e{uint8_t(rng() % 12), 0, uint8_t(rng() % 2)};
				if(!core.captureInput(e))
					emu.applyInput(0, e); // free play, straight to the game
			}
		}};
	}

	void stop()
	{
		run = false;
		if(emuThread.joinable())
			emuThread.join();
		if(inputThread.joinable())
			inputThread.join();
		core.stop();
	}

	bool sawChat(std::string_view text)
	{
		std::scoped_lock l{evMutex};
		for(auto &e : events)
		{
			if(e.type == EventType::chat && e.text == text)
				return true;
		}
		return false;
	}

	bool sawNotice(std::string_view text)
	{
		std::scoped_lock l{evMutex};
		return std::ranges::any_of(events, [&](auto &e){ return e.type == EventType::notice && e.text.find(text) != std::string::npos; });
	}

	bool sawErrorText(std::string_view text)
	{
		std::scoped_lock l{evMutex};
		return std::ranges::any_of(events, [&](auto &e){ return e.type == EventType::error && e.text.find(text) != std::string::npos; });
	}

	~Node() { stop(); }
};

static bool waitFor(auto &&cond, std::chrono::milliseconds timeout)
{
	auto end = Clock::now() + timeout;
	while(Clock::now() < end)
	{
		if(cond())
			return true;
		std::this_thread::sleep_for(20ms);
	}
	return cond();
}

static size_t compareHistories(Node &a, Node &b)
{
	std::scoped_lock la{a.emu.mtx};
	std::scoped_lock lb{b.emu.mtx};
	size_t same = 0, diff = 0;
	for(auto &[k, h] : a.emu.history)
	{
		auto it = b.emu.history.find(k);
		if(it == b.emu.history.end())
			continue;
		if(it->second == h)
			same++;
		else
		{
			if(diff < 3)
				std::printf("  mismatch %s/%s epoch %u frame %u\n", a.name.c_str(), b.name.c_str(), k.first, k.second);
			diff++;
		}
	}
	CHECK(diff == 0, "%zu of %zu shared frames differ between %s and %s", diff, diff + same, a.name.c_str(), b.name.c_str());
	return same;
}

static GameInfo game{true, "TEST", "Some Game (J)", "Some Game (J).nes"};

static void sendVoice(Node &n, int packets)
{
	std::vector<uint8_t> pkt(164, 0x55);
	for(int i = 0; i < packets; i++)
	{
		n.core.sendVoice(pkt);
		std::this_thread::sleep_for(5ms);
	}
}

static void testDirect()
{
	std::printf("== direct: host + 2 clients\n");
	uint16_t port = 46000 + getpid() % 1000;
	Node host{"主机", 1}, a{"小明", 2}, b{"小红", 3};
	std::string err;
	host.core.config.playerSeats = 3;
	host.core.setGame(game);
	CHECK(host.core.startHost(port, err), "host: %s", err.c_str());
	host.start();
	a.start();
	b.start();
	a.core.setGame(game);
	CHECK(a.core.startClient("127.0.0.1:" + std::to_string(port), err), "join: %s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 5s), "a didn't sync");
	CHECK(a.core.localSlot() == 1, "a slot %d", a.core.localSlot());
	std::this_thread::sleep_for(3s);
	a.core.sendChat("你好！");
	host.core.sendChat("开始吧");
	CHECK(waitFor([&]{ return host.sawChat("你好！") && a.sawChat("开始吧"); }, 2s), "chat not delivered");
	sendVoice(a, 20);
	CHECK(waitFor([&]{ return host.voiceHeard >= 20; }, 2s), "voice a->host: %d", host.voiceHeard.load());
	{
		auto sa = a.core.stats(), sh = host.core.stats();
		std::printf("   UDP %s; keys that came by UDP first: a %d, host %d; voice by UDP at the host: %d; delay %d/%d\n",
			sa.udp && sh.udp ? "up" : "down", sa.udpInputs, sh.udpInputs, sh.udpVoice, sh.delay, sa.delay);
		CHECK(sa.udp && sh.udp, "UDP not up");
		CHECK(sa.udpInputs > 0 && sh.udpInputs > 0, "no keys by UDP");
		CHECK(sh.udpVoice >= 20, "voice not by UDP: %d", sh.udpVoice);
	}

	std::printf("-- third player joins\n");
	b.core.setGame(game);
	CHECK(b.core.startClient("127.0.0.1:" + std::to_string(port), err), "b join: %s", err.c_str());
	CHECK(waitFor([&]{ return b.core.inSync(); }, 5s), "b didn't sync");
	CHECK(b.core.localSlot() == 2, "b slot %d", b.core.localSlot());
	std::this_thread::sleep_for(3s);
	sendVoice(b, 10);
	CHECK(waitFor([&]{ return a.voiceHeard >= 10; }, 2s), "voice b->a through host: %d", a.voiceHeard.load());
	CHECK(a.core.stats().udpVoice >= 10, "b's voice not by UDP to a: %d", a.core.stats().udpVoice);
	b.core.sendChat("我来了");
	CHECK(waitFor([&]{ return a.sawChat("我来了"); }, 2s), "chat b->a");
	auto peers = a.core.peers();
	CHECK(peers.size() == 3, "a sees %zu peers", peers.size());

	std::printf("-- a pauses for 2s\n");
	a.paused = true;
	std::this_thread::sleep_for(1500ms);
	auto w = host.core.waitingFor(500ms);
	CHECK(w.find("小明") != std::string::npos, "host waiting for '%s'", w.c_str());
	a.emu.clearInput(); // the game's input cleared while in the menu
	a.core.releaseLocalKeys(); // as the app does on resume
	a.core.notifyInputCleared();
	std::this_thread::sleep_for(500ms);
	a.paused = false;
	std::this_thread::sleep_for(2s);

	std::printf("-- host loads a state\n");
	host.paused = true;
	std::this_thread::sleep_for(100ms);
	{
		std::scoped_lock l{host.emu.mtx};
		host.emu.st.acc ^= 0x1234;
	}
	host.core.notifyStateChanged();
	host.paused = false;
	std::this_thread::sleep_for(3s);

	std::printf("-- forced desync on b, host must notice\n");
	{
		std::scoped_lock l{b.emu.mtx};
		b.emu.st.acc ^= 0xDEAD;
	}
	std::this_thread::sleep_for(8s);
	CHECK(!host.core.autoResyncDisabled(), "auto resync turned off");

	std::printf("-- b leaves\n");
	b.run = false;
	b.stop();
	std::this_thread::sleep_for(3s);
	CHECK(host.core.peers().size() == 2, "host sees %zu peers", host.core.peers().size());
	CHECK(a.core.inSync(), "a lost sync after b left");

	host.typing = a.typing = false;
	std::this_thread::sleep_for(300ms);
	host.run = a.run = false;
	host.emuThread.join(); a.emuThread.join();
	host.inputThread.join(); a.inputThread.join();
	// the desync forced on b stays in b's history before the resync, skip b there
	auto n1 = compareHistories(host, a);
	std::printf("   host/a: %zu frames compared\n", n1);
	CHECK(n1 > 1000, "too few frames compared");
	{
		// b: everything except the epoch it was tampered with
		std::scoped_lock l{b.emu.mtx};
		uint32_t badEpoch = 0;
		std::scoped_lock lh{host.emu.mtx};
		for(auto &[k, h] : b.emu.history)
		{
			auto it = host.emu.history.find(k);
			if(it != host.emu.history.end() && it->second != h)
				badEpoch = std::max(badEpoch, k.first);
		}
		size_t same = 0, diff = 0;
		for(auto &[k, h] : b.emu.history)
		{
			if(k.first == badEpoch)
				continue;
			auto it = host.emu.history.find(k);
			if(it == host.emu.history.end())
				continue;
			(it->second == h ? same : diff)++;
		}
		std::printf("   host/b: %zu frames compared (tampered epoch %u left out)\n", same, badEpoch);
		CHECK(diff == 0, "host/b differ in %zu frames", diff);
		CHECK(same > 500, "too few host/b frames");
		CHECK(badEpoch > 0, "the forced desync never showed");
	}
}

static void testUnstableState()
{
	std::printf("== a state that saves differently on each side\n");
	uint16_t port = 47000 + getpid() % 1000;
	Node host{"主机", 11}, a{"客人", 12};
	host.emu.unstable = a.emu.unstable = true;
	a.emu.jitterStep = 2;
	std::string err;
	host.core.setGame(game);
	a.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	host.start();
	a.start();
	CHECK(a.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync(); }, 5s), "no sync");
	CHECK(waitFor([&]{ return host.core.autoResyncDisabled(); }, 25s), "auto resync never gave up");
	std::this_thread::sleep_for(2s);
	host.run = a.run = false;
	host.emuThread.join(); a.emuThread.join();
	host.inputThread.join(); a.inputThread.join();
	auto n = compareHistories(host, a);
	std::printf("   %zu frames compared\n", n);
}

static void testRelay(const char *relayPath)
{
	std::printf("== relay server\n");
	uint16_t relayPort = 48000 + getpid() % 1000;
	pid_t pid = fork();
	if(pid == 0)
	{
		auto portStr = std::to_string(relayPort);
		execlp("python3", "python3", relayPath, "--port", portStr.c_str(), "--bind", "127.0.0.1", (char*)nullptr);
		_exit(127);
	}
	std::this_thread::sleep_for(800ms);
	Node host{"房主", 21}, a{"远方的朋友", 22};
	std::string err, relay = "127.0.0.1:" + std::to_string(relayPort);
	host.core.setGame(game);
	a.core.setGame(game);
	CHECK(host.core.startHostRelay(relay, err), "%s", err.c_str());
	CHECK(waitFor([&]{ return !host.core.roomCode().empty(); }, 3s), "no room code");
	auto code = host.core.roomCode();
	std::printf("   room code %s\n", code.c_str());
	host.start();
	a.start();
	Node bad{"走错房间", 23};
	CHECK(bad.core.startClientRelay(relay, "000000" == code ? "111111" : "000000", err), "%s", err.c_str());
	CHECK(waitFor([&]{ return bad.core.phase() == Phase::failed; }, 3s), "wrong code didn't fail");
	CHECK(a.core.startClientRelay(relay, code, err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync(); }, 6s), "no sync through relay");
	a.core.sendChat("通过中转服务器");
	CHECK(waitFor([&]{ return host.sawChat("通过中转服务器"); }, 2s), "relay chat");
	std::this_thread::sleep_for(4s);
	host.run = a.run = false;
	host.emuThread.join(); a.emuThread.join();
	host.inputThread.join(); a.inputThread.join();
	auto n = compareHistories(host, a);
	std::printf("   %zu frames compared\n", n);
	CHECK(n > 100, "too few frames");
	host.core.stop();
	a.core.stop();
	kill(pid, SIGTERM);
	waitpid(pid, nullptr, 0);
}

static void testDiscovery()
{
	std::printf("== LAN room search\n");
	uint16_t port = 49000 + getpid() % 500;
	Node host{"局域网主机", 31}, a{"搜索者", 32};
	std::string err;
	host.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	CHECK(a.core.startDiscovery({"127.0.0.1"}), "discovery");
	CHECK(waitFor([&]{ return !a.core.rooms().empty(); }, 4s), "no room found");
	auto rooms = a.core.rooms();
	if(!rooms.empty())
	{
		auto &r = rooms[0];
		std::printf("   found %s:%u %s「%s」%d/%d\n", r.address.c_str(), r.port, r.hostName.c_str(), r.game.c_str(), r.players, r.maxPlayers);
		CHECK(r.port == port && r.hostName == "局域网主机" && r.game == game.contentName, "room info");
	}
	a.core.stopDiscovery();
	CHECK(!a.core.isActive(), "discovery left a session");
}

static void testRejects()
{
	std::printf("== rejects\n");
	uint16_t port = 49600 + getpid() % 300;
	Node host{"主机", 41}, a{"别的模拟器", 42};
	a.core.config.app = "OTHER.emu";
	std::string err;
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	CHECK(a.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.phase() == Phase::failed; }, 3s), "other app not rejected");
	Node c{"连错端口", 43};
	CHECK(c.core.startClient("127.0.0.1:" + std::to_string(port + 1), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return c.core.phase() == Phase::failed; }, 3s), "refused connection not reported");
	std::string h; uint16_t p;
	CHECK(parseHostPort("[240e::1]:1234", 1, h, p) && h == "240e::1" && p == 1234, "v6 port");
	CHECK(parseHostPort("240e::1", 7, h, p) && h == "240e::1" && p == 7, "v6 bare");
	CHECK(parseHostPort(" example.com:80 ", 7, h, p) && h == "example.com" && p == 80, "name");
	CHECK(!parseHostPort("1.2.3.4:99999", 7, h, p), "bad port");
}

static void testAddresses()
{
	std::printf("== addresses and invitations\n");
	// a phone on Wi-Fi with mobile data still up, its hotspot, a VPN and the phone network's own NAT
	std::string_view ifs =
		"wlan0 192.168.1.23 192.168.1.255\n"
		"wlan0 2409:8a1e:6c3b:1::23 -\n"
		"wlan0 fe80::1 -\n"
		"rmnet_data0 10.123.4.5 -\n"
		"rmnet_data0 2409:8900:aaaa::5 -\n"
		"rmnet_data0 2409:8900:aaaa::6 -\n"
		"rmnet_data0 2409:8900:aaaa::7 -\n"
		"v4-rmnet_data0 192.0.0.4 -\n"
		"ap0 192.168.43.1 192.168.43.255\n"
		"tun0 100.101.102.103 -\n"
		"eth0 203.0.113.9 203.0.113.255\n"
		"eth1 100.70.1.2 -\n";
	auto list = joinAddressList(ifs, defaultPort);
	std::string got;
	for(auto &a : list)
		got += std::format("{}:{}{}{} ", int(a.kind), a.text, a.cellular ? "/cell" : "", a.hotspot ? "/ap" : "");
	std::printf("   %s\n", got.c_str());
	CHECK(got == "0:192.168.1.23 0:192.168.43.1/ap 1:100.101.102.103 2:2409:8a1e:6c3b:1::23 "
		"2:2409:8900:aaaa::5/cell 2:2409:8900:aaaa::6/cell 3:203.0.113.9 ", "address list");
	auto withPort = joinAddressList("wlan0 192.168.1.23 -\nwlan0 2409::9 -\n", 6000);
	CHECK(withPort.size() == 2 && withPort[0].text == "192.168.1.23:6000" && withPort[1].text == "[2409::9]:6000", "ports");

	// addresses in chat text, full-width punctuation and all
	auto found = findAddresses("地址：192.168.1.5，还有 [2409:8a00::1]:6000 和 2409:8a00::2。12:30 见，版本 1.2.3");
	std::string f;
	for(auto &a : found)
		f += a + " ";
	CHECK(f == "192.168.1.5 [2409:8a00::1]:6000 2409:8a00::2 ", "found: %s", f.c_str());
	CHECK(findAddresses("127.0.0.1 0.0.0.0 fe80::1 [fe80::2] 999.1.1.1").empty(), "junk addresses");

	// invitation round trips
	auto inv = makeInvitation("NES.emu", "小红", "魂斗罗 (J)", list, "", "");
	std::printf("%s", inv.c_str());
	auto back = parseInvitation(inv);
	CHECK(back.app == "NES.emu" && back.host == "小红" && back.game == "魂斗罗 (J)", "invite names: '%s' '%s' '%s'",
		back.app.c_str(), back.host.c_str(), back.game.c_str());
	CHECK(back.addrs.size() == list.size() && back.roomCode.empty(), "invite addrs %zu", back.addrs.size());
	CHECK(!back.callBack, "an invitation (with its 「请房主连我」 line) taken as a call back");
	auto relayInv = makeInvitation("MD.emu", "阿明", "", {}, "relay.example.com:6000", "123456");
	auto rback = parseInvitation(relayInv);
	CHECK(rback.app == "MD.emu" && rback.roomCode == "123456" && rback.relay == "relay.example.com:6000" && rback.addrs.empty(),
		"relay invite: '%s' '%s'", rback.roomCode.c_str(), rback.relay.c_str());
	CHECK(parseInvitation("房间号:654321").roomCode == "654321", "ascii colon code");
	CHECK(parseInvitation("hello").empty(), "no invite");
	CHECK(parseInvitation("2409:8a00::1").addrs.size() == 1, "bare address");

	// which to try first
	auto order = [](std::vector<std::string> a, std::string_view mine)
	{
		std::string o;
		for(auto &x : orderAddresses(std::move(a), mine))
			o += x + " ";
		return o;
	};
	std::vector<std::string> cand{"192.168.1.23", "192.168.43.1", "2409:8a1e:6c3b:1::23", "203.0.113.9"};
	CHECK(order(cand, "wlan0 192.168.1.50 -\n") == "192.168.1.23 203.0.113.9 192.168.43.1 2409:8a1e:6c3b:1::23 ", "same wifi: %s",
		order(cand, "wlan0 192.168.1.50 -\n").c_str());
	CHECK(order(cand, "rmnet0 10.1.2.3 -\nrmnet0 2409:89::1 -\n") == "2409:8a1e:6c3b:1::23 203.0.113.9 192.168.1.23 192.168.43.1 ",
		"phone network: %s", order(cand, "rmnet0 10.1.2.3 -\nrmnet0 2409:89::1 -\n").c_str());
	CHECK(order(cand, "wlan0 192.168.43.77 -\n").starts_with("192.168.43.1 "), "on the host's hotspot");
}

static void testFallback()
{
	std::printf("== trying an invitation's addresses in turn\n");
	uint16_t port = 49900 + getpid() % 50;
	Node host{"房主", 51}, a{"加入者", 52};
	std::string err;
	host.core.setGame(game);
	a.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	// one that refuses, one that never answers, then the right one
	auto t0 = Clock::now();
	CHECK(a.core.startClient(std::vector<std::string>{"127.0.0.1:" + std::to_string(port + 1), "10.255.255.1:" + std::to_string(port),
		"127.0.0.1:" + std::to_string(port)}, err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.phase() == Phase::open; }, 12s), "didn't reach the host, phase %d", int(a.core.phase()));
	std::printf("   connected after %.1fs\n", std::chrono::duration<double>(Clock::now() - t0).count());
	a.core.stop();

	// an address that takes the connection attempt and never answers: a listener whose queue is full
	int bh = socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in sa{};
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	bind(bh, (sockaddr*)&sa, sizeof(sa));
	listen(bh, 0);
	socklen_t len = sizeof(sa);
	getsockname(bh, (sockaddr*)&sa, &len);
	auto bhPort = ntohs(sa.sin_port);
	std::vector<int> fillers;
	for(int i = 0; i < 3; i++)
	{
		int f = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
		connect(f, (sockaddr*)&sa, sizeof(sa));
		fillers.push_back(f);
	}
	std::this_thread::sleep_for(200ms);
	Node b{"加入者2", 53};
	b.core.setGame(game);
	t0 = Clock::now();
	CHECK(b.core.startClient(std::vector<std::string>{"127.0.0.1:" + std::to_string(bhPort), "127.0.0.1:" + std::to_string(port)}, err),
		"%s", err.c_str());
	CHECK(waitFor([&]{ return b.core.phase() == Phase::open; }, 12s), "silent address: phase %d", int(b.core.phase()));
	auto secs = std::chrono::duration<double>(Clock::now() - t0).count();
	std::printf("   past a silent address after %.1fs\n", secs);
	CHECK(secs >= 3 && secs < 8, "silent address wait %.1fs", secs);
	for(int f : fillers)
		close(f);
	close(bh);
}

// A mobile network between a client and the host: now and then TCP stops for a
// retransmission (everything behind a lost packet waits), UDP loses some packets,
// and both arrive unevenly
struct BadNetwork
{
	uint16_t port{}, hostPort{};
	double tcpStallChance{.02}, udpLoss{.02};
	double udpLossToClient{-1}; // the host's way to the client alone (-1: as udpLoss)
	int tcpListen{-1}, udpFd{-1}, udpHost{-1};
	sockaddr_in udpClient{};
	bool haveClient{};
	struct Pair { int c{-1}, h{-1}; Clock::time_point dueToHost{}, dueToClient{}; };
	std::vector<Pair> pairs;
	struct Pending { int fd; std::vector<uint8_t> data; bool toClientUdp{}; };
	std::multimap<Clock::time_point, Pending> pending;
	std::mt19937 rng{99};
	std::atomic_bool run{true};
	std::thread th;

	BadNetwork(uint16_t hostPort_): hostPort{hostPort_}
	{
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		tcpListen = socket(AF_INET, SOCK_STREAM, 0);
		bind(tcpListen, (sockaddr*)&a, sizeof(a));
		listen(tcpListen, 4);
		socklen_t len = sizeof(a);
		getsockname(tcpListen, (sockaddr*)&a, &len);
		port = ntohs(a.sin_port);
		udpFd = socket(AF_INET, SOCK_DGRAM, 0);
		bind(udpFd, (sockaddr*)&a, sizeof(a)); // the same port, as the client expects
		udpHost = socket(AF_INET, SOCK_DGRAM, 0);
		sockaddr_in h = a;
		h.sin_port = htons(hostPort);
		connect(udpHost, (sockaddr*)&h, sizeof(h));
		th = std::thread{[this]{ loop(); }};
	}

	~BadNetwork()
	{
		run = false;
		th.join();
		for(auto &p : pairs) { close(p.c); close(p.h); }
		close(tcpListen); close(udpFd); close(udpHost);
	}

	Clock::time_point lateBy(Clock::time_point now)
	{
		return now + std::chrono::milliseconds(30 + rng() % 40); // 30-70ms each way
	}

	void loop()
	{
		uint8_t buf[8192];
		while(run)
		{
			auto now = Clock::now();
			while(!pending.empty() && pending.begin()->first <= now)
			{
				auto &pd = pending.begin()->second;
				if(pd.toClientUdp)
					sendto(pd.fd, pd.data.data(), pd.data.size(), 0, (sockaddr*)&udpClient, sizeof(udpClient));
				else
					send(pd.fd, pd.data.data(), pd.data.size(), MSG_NOSIGNAL);
				pending.erase(pending.begin());
			}
			std::vector<pollfd> pfds{{tcpListen, POLLIN, 0}, {udpFd, POLLIN, 0}, {udpHost, POLLIN, 0}};
			for(auto &p : pairs)
			{
				pfds.push_back({p.c, POLLIN, 0});
				pfds.push_back({p.h, POLLIN, 0});
			}
			int timeout = pending.empty() ? 5 : std::clamp(int(std::chrono::duration_cast<std::chrono::milliseconds>(pending.begin()->first - now).count()), 0, 5);
			if(poll(pfds.data(), pfds.size(), timeout) <= 0)
				continue;
			now = Clock::now();
			if(pfds[0].revents & POLLIN)
			{
				Pair p;
				p.c = accept(tcpListen, nullptr, nullptr);
				p.h = socket(AF_INET, SOCK_STREAM, 0);
				sockaddr_in h{};
				h.sin_family = AF_INET;
				h.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
				h.sin_port = htons(hostPort);
				connect(p.h, (sockaddr*)&h, sizeof(h));
				int one = 1;
				setsockopt(p.c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
				setsockopt(p.h, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
				pairs.push_back(p);
				continue;
			}
			if(pfds[1].revents & POLLIN)
			{
				socklen_t len = sizeof(udpClient);
				auto n = recvfrom(udpFd, buf, sizeof(buf), 0, (sockaddr*)&udpClient, &len);
				if(n > 0 && (rng() % 1000) >= udpLoss * 1000)
					pending.emplace(lateBy(now), Pending{udpHost, {buf, buf + n}});
			}
			if(pfds[2].revents & POLLIN)
			{
				auto n = recv(udpHost, buf, sizeof(buf), 0);
				if(n > 0 && (rng() % 1000) >= (udpLossToClient >= 0 ? udpLossToClient : udpLoss) * 1000)
					pending.emplace(lateBy(now), Pending{udpFd, {buf, buf + n}, true});
			}
			for(size_t i = 0; i < pairs.size(); i++)
			{
				for(int dir = 0; dir < 2; dir++)
				{
					auto &pf = pfds[3 + i * 2 + dir];
					if(!(pf.revents & (POLLIN | POLLHUP)))
						continue;
					auto n = recv(pf.fd, buf, sizeof(buf), 0);
					if(n <= 0)
						continue;
					auto &due = dir == 0 ? pairs[i].dueToHost : pairs[i].dueToClient;
					// in order, and sometimes held up by a retransmission
					auto t = std::max(due, lateBy(now));
					if((rng() % 1000) < tcpStallChance * 1000)
						t += 250ms;
					due = t;
					pending.emplace(t, Pending{dir == 0 ? pairs[i].h : pairs[i].c, {buf, buf + n}});
				}
			}
		}
	}
};

static void testBadNetwork()
{
	std::printf("== a bad mobile network (late and lost packets)\n");
	uint16_t port = 49890 + getpid() % 30;
	auto trial = [&](bool udp, uint16_t hostPort)
	{
		BadNetwork net{hostPort};
		Node host{"房主", 91}, a{"手机", 92};
		host.core.config.useUdp = a.core.config.useUdp = udp;
		std::string err;
		host.core.setGame(game);
		a.core.setGame(game);
		CHECK(host.core.startHost(hostPort, err), "%s", err.c_str());
		host.start();
		a.start();
		CHECK(a.core.startClient("127.0.0.1:" + std::to_string(net.port), err), "%s", err.c_str());
		CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 8s), "didn't sync");
		std::this_thread::sleep_for(4s); // the delay settles
		host.ticks = host.stalls = a.ticks = a.stalls = 0;
		std::this_thread::sleep_for(15s);
		double rate = double(host.stalls + a.stalls) / std::max(1, host.ticks + a.ticks);
		auto sh = host.core.stats(), sa = a.core.stats();
		std::printf("   %s: waited for keys %.1f%% of the time, delay %d/%d frames, UDP %s\n", udp ? "UDP + TCP" : "TCP only",
			rate * 100, sh.delay, sa.delay, sh.udp && sa.udp ? "up" : "off");
		host.typing = a.typing = false;
		std::this_thread::sleep_for(300ms);
		host.run = a.run = false;
		host.emuThread.join(); a.emuThread.join();
		host.inputThread.join(); a.inputThread.join();
		auto n = compareHistories(host, a);
		CHECK(n > 500, "%s: only %zu frames compared", udp ? "UDP" : "TCP", n);
		host.core.stop();
		a.core.stop();
		return rate;
	};
	double tcp = trial(false, port);
	double udp = trial(true, port + 1);
	CHECK(udp < tcp / 2, "UDP doesn't help: %.1f%% vs %.1f%%", udp * 100, tcp * 100);
}

// The host's UDP answering from another address than the client sent to (a phone's
// IPv6 has several) or out another network (Wi-Fi and mobile data both up): it has to
// answer from where it was reached. And when its UDP still doesn't reach the client,
// its voice goes by TCP: never heard one way only.
static void testUdpWays()
{
	std::printf("== UDP answered from where it came in, one way only falls back to TCP\n");
	uint16_t port = 49860 + getpid() % 30;
	{
		Node host{"房主", 101}, a{"另一个地址", 102};
		std::string err;
		host.core.setGame(game);
		a.core.setGame(game);
		CHECK(host.core.startHost(port, err), "%s", err.c_str());
		host.start();
		a.start();
		// the host's other loopback address: the system would answer from 127.0.0.1
		CHECK(a.core.startClient("127.0.0.2:" + std::to_string(port), err), "%s", err.c_str());
		CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 5s), "didn't sync");
		CHECK(waitFor([&]{ return a.core.stats().udp && host.core.stats().udp; }, 4s), "UDP not up both ways: client %d host %d",
			a.core.stats().udp, host.core.stats().udp);
		sendVoice(host, 10);
		CHECK(waitFor([&]{ return a.voiceHeard >= 10; }, 2s), "host's voice: %d", a.voiceHeard.load());
		CHECK(a.core.stats().udpVoice >= 10, "host's voice not by UDP: %d", a.core.stats().udpVoice);
		host.run = a.run = false;
		host.stop();
		a.stop();
	}
	{
		BadNetwork net{uint16_t(port + 1)};
		net.tcpStallChance = 0;
		net.udpLoss = 0;
		net.udpLossToClient = 1; // the client's UDP gets to the host, nothing comes back
		Node host{"房主", 103}, a{"单向", 104};
		std::string err;
		host.core.setGame(game);
		a.core.setGame(game);
		CHECK(host.core.startHost(port + 1, err), "%s", err.c_str());
		host.start();
		a.start();
		CHECK(a.core.startClient("127.0.0.1:" + std::to_string(net.port), err), "%s", err.c_str());
		CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 8s), "didn't sync");
		std::this_thread::sleep_for(2s);
		CHECK(!host.core.stats().udp && !a.core.stats().udp, "UDP taken as working one way: host %d client %d",
			host.core.stats().udp, a.core.stats().udp);
		sendVoice(host, 10);
		CHECK(waitFor([&]{ return a.voiceHeard >= 10; }, 3s), "host's voice lost one way: %d", a.voiceHeard.load());
		sendVoice(a, 10);
		CHECK(waitFor([&]{ return host.voiceHeard >= 10; }, 3s), "client's voice: %d", host.voiceHeard.load());
		std::printf("   one way only: both voices heard (by TCP)\n");
		host.run = a.run = false;
		host.stop();
		a.stop();
	}
}

// The host's network lets nobody in (some phone networks): the joiner waits, the
// host connects to it from the joiner's message
static void testCallBack()
{
	std::printf("== the host connects to the joiner instead\n");
	{
		std::vector<JoinAddress> mine{{.kind = AddressKind::internet6, .text = "240e:573:830:d152:2072:52ff:fe42:cf8b", .iface = "rmnet0"},
			{.kind = AddressKind::lan, .text = "192.168.1.69:50000", .iface = "wlan0"}};
		auto msg = makeCallBack("NES.emu", "玩家377", mine);
		auto inv = parseInvitation(msg);
		CHECK(inv.callBack && inv.host == "玩家377" && inv.app == "NES.emu", "call back not read back: %d '%s'", inv.callBack, inv.host.c_str());
		CHECK(inv.addrs.size() == 2 && inv.addrs[0] == mine[0].text && inv.addrs[1] == mine[1].text, "call back addresses: %zu", inv.addrs.size());
		CHECK(!parseInvitation("【NES.emu 联机邀请】x 邀请你一起玩\n不同网络：240e::1\n").callBack, "an invitation taken as a call back");
	}
	uint16_t port = 49820 + getpid() % 30;
	Node host{"移动流量房主", 111}, a{"电信流量", 112};
	std::string err;
	host.core.setGame(game);
	a.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	CHECK(a.core.startClientListen(port + 1, err), "%s", err.c_str());
	host.start();
	a.start();
	std::this_thread::sleep_for(300ms);
	CHECK(a.core.waitingForHost(), "joiner not waiting");
	CHECK(host.core.connectToJoiner({"127.0.0.1:" + std::to_string(port + 1)}, err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 6s), "didn't sync: host %d joiner %d", host.core.inSync(), a.core.inSync());
	CHECK(a.core.localSlot() == 1, "joiner slot %d", a.core.localSlot());
	CHECK(waitFor([&]{ return a.core.stats().udp && host.core.stats().udp; }, 4s), "UDP not up: joiner %d host %d", a.core.stats().udp, host.core.stats().udp);
	sendVoice(host, 10);
	sendVoice(a, 10);
	CHECK(waitFor([&]{ return a.voiceHeard >= 10 && host.voiceHeard >= 10; }, 3s), "voice: joiner heard %d, host heard %d", a.voiceHeard.load(), host.voiceHeard.load());
	std::this_thread::sleep_for(3s);
	host.typing = a.typing = false;
	std::this_thread::sleep_for(300ms);
	host.run = a.run = false;
	host.emuThread.join(); a.emuThread.join();
	host.inputThread.join(); a.inputThread.join();
	auto n = compareHistories(host, a);
	std::printf("   %zu frames compared, UDP up both ways\n", n);
	CHECK(n > 100, "too few frames compared");
	host.core.stop();
	a.core.stop();
	// the joiner knocks at the host while waiting: in when the host's room takes it,
	// and once only when the host connects out at the same time
	for(int both = 0; both < 2; both++)
	{
		Node h{"房主", uint32_t(120 + both)}, j{"敲门的", uint32_t(130 + both)};
		h.core.setGame(game);
		j.core.setGame(game);
		uint16_t hp = port + 10 + both * 2;
		CHECK(h.core.startHost(hp, err), "%s", err.c_str());
		h.start();
		j.start();
		CHECK(j.core.startClientListen(hp + 1, err, {"127.0.0.1:" + std::to_string(hp)}), "%s", err.c_str());
		if(both)
			CHECK(h.core.connectToJoiner({"127.0.0.1:" + std::to_string(hp + 1)}, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return j.core.inSync() && h.core.inSync(); }, 6s), "knock%s: didn't sync", both ? " + call back" : "");
		std::this_thread::sleep_for(2s);
		CHECK(h.core.peers().size() == 2, "knock%s: host sees %zu", both ? " + call back" : "", h.core.peers().size());
		CHECK(j.core.inSync() && h.core.inSync(), "knock%s: lost sync", both ? " + call back" : "");
		std::printf("   knocking%s: in once, in sync\n", both ? " while the host connects out" : "");
		h.run = j.run = false;
		h.stop();
		j.stop();
	}
	// nobody waiting: the host's room carries on, it's told
	Node h2{"房主2", 113};
	h2.core.setGame(game);
	CHECK(h2.core.startHost(port + 2, err), "%s", err.c_str());
	CHECK(h2.core.connectToJoiner({"127.0.0.1:" + std::to_string(port + 3)}, err), "%s", err.c_str());
	CHECK(waitFor([&]{ return h2.sawNotice("连不上好友"); }, 12s), "not told the friend couldn't be reached");
	CHECK(h2.core.phase() == Phase::open, "room closed after a failed call back");
}

// TCP not getting through at all (both phone networks letting nothing in): the UDP each
// side sends the other opens the way, and the session goes over it
static void testUdpPunch()
{
	std::printf("== UDP hole punching: the session over UDP\n");
	uint16_t port = 49870 + getpid() % 20;
	Node host{"移动房主", 141}, a{"联通好友", 142};
	host.core.config.tcpPunch = a.core.config.tcpPunch = false;
	std::string err;
	host.core.setGame(game);
	a.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	host.start();
	a.start();
	CHECK(a.core.startClientListen(port + 1, err, {"127.0.0.1:" + std::to_string(port)}, {"::1"}), "%s", err.c_str());
	std::this_thread::sleep_for(500ms);
	auto ps = a.core.punchStatus();
	CHECK(ps.active && ps.udpSent > 0 && ps.tcpTries == 0, "joiner punching: active %d udp %d tcp %d", ps.active, ps.udpSent, ps.tcpTries);
	CHECK(!ps.udpHeard, "heard a host that isn't punching");
	CHECK(host.core.connectToJoiner({"127.0.0.1:" + std::to_string(port + 1)}, err, {"::1"}), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 8s), "didn't sync over UDP: host %d joiner %d", host.core.inSync(), a.core.inSync());
	CHECK(a.core.connectedVia() == "UDP 打洞", "joiner got through by '%s'", a.core.connectedVia().c_str());
	CHECK(host.core.connectedVia() == "UDP 打洞", "host: the joiner got through by '%s'", host.core.connectedVia().c_str());
	CHECK(a.sawNotice("打洞成功（UDP）"), "joiner not told");
	ps = a.core.punchStatus();
	CHECK(!ps.active && ps.udpHeard, "joiner still punching: active %d heard %d", ps.active, ps.udpHeard);
	CHECK(waitFor([&]{ return !host.core.punchStatus().active; }, 3s), "host still punching");
	sendVoice(host, 10);
	sendVoice(a, 10);
	CHECK(waitFor([&]{ return a.voiceHeard >= 10 && host.voiceHeard >= 10; }, 3s), "voice over the UDP session: joiner heard %d, host heard %d",
		a.voiceHeard.load(), host.voiceHeard.load());
	a.core.sendChat("UDP 打洞成功了吗");
	CHECK(waitFor([&]{ return host.sawChat("UDP 打洞成功了吗"); }, 3s), "chat over the UDP session");
	std::this_thread::sleep_for(3s);
	CHECK(a.core.peers().size() == 2 && a.core.peers()[0].rttMs >= 0, "joiner's view of the room: %zu", a.core.peers().size());
	host.typing = a.typing = false;
	std::this_thread::sleep_for(300ms);
	host.run = a.run = false;
	host.emuThread.join(); a.emuThread.join();
	host.inputThread.join(); a.inputThread.join();
	auto n = compareHistories(host, a);
	std::printf("   %zu frames compared over the UDP session\n", n);
	CHECK(n > 100, "too few frames compared");
	// the host closing the room: the joiner hears of it at once (no TCP to drop)
	host.core.stop();
	CHECK(waitFor([&]{ return a.core.phase() == Phase::failed; }, 3s), "joiner not told the room's gone: phase %d", int(a.core.phase()));
	a.core.stop();
}

// UDP not getting through (or a side without it): everything over TCP as before
static void testNoUdp()
{
	std::printf("== no UDP: all over TCP\n");
	uint16_t port = 49930 + getpid() % 30;
	Node host{"房主", 81}, a{"没UDP", 82};
	a.core.config.useUdp = false;
	std::string err;
	host.core.setGame(game);
	a.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	host.start();
	a.start();
	CHECK(a.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 5s), "didn't sync");
	std::this_thread::sleep_for(3s);
	sendVoice(a, 10);
	CHECK(waitFor([&]{ return host.voiceHeard >= 10; }, 2s), "voice over TCP: %d", host.voiceHeard.load());
	auto sa = a.core.stats(), sh = host.core.stats();
	CHECK(!sa.udp && !sh.udp && sa.udpInputs == 0 && sh.udpInputs == 0, "UDP used anyway");
	host.typing = a.typing = false;
	std::this_thread::sleep_for(300ms);
	host.run = a.run = false;
	host.emuThread.join(); a.emuThread.join();
	host.inputThread.join(); a.inputThread.join();
	auto n = compareHistories(host, a);
	std::printf("   %zu frames compared\n", n);
	CHECK(n > 100, "too few frames compared");
	host.core.stop();
	a.core.stop();
}

// Wi-Fi on, but it can't reach the host: the addresses again through mobile data
static void testAltNetwork()
{
	std::printf("== Wi-Fi can't get through: mobile data instead\n");
	uint16_t port = 49960 + getpid() % 30;
	Node host{"房主", 71};
	std::string err;
	host.core.setGame(game);
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	auto addr = "127.0.0.1:" + std::to_string(port);
	auto hasEvent = [](Node &n, std::string_view text)
	{
		std::scoped_lock l{n.evMutex};
		return std::ranges::any_of(n.events, [&](auto &e){ return e.text.find(text) != std::string::npos; });
	};
	// the default way fails, mobile data is up
	{
		Node a{"流量党", 72};
		a.core.setGame(game);
		std::atomic_int altBinds{};
		a.core.config.bindDefault = [](int){ return false; };
		a.core.config.altNetwork.ready = []{ return true; };
		a.core.config.altNetwork.bind = [&](int){ altBinds++; return true; };
		CHECK(a.core.startClient(std::vector<std::string>{addr}, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return a.core.phase() == Phase::open; }, 8s), "not through mobile data, phase %d", int(a.core.phase()));
		CHECK(a.core.viaAltNetwork(), "not marked as through mobile data");
		CHECK(altBinds > 0, "mobile data's socket binding not used");
		CHECK(hasEvent(a, "已通过手机流量连上"), "no notice about mobile data");
		a.core.stop();
	}
	// Wi-Fi works: mobile data isn't touched
	{
		Node b{"WiFi党", 73};
		b.core.setGame(game);
		std::atomic_int altBinds{};
		b.core.config.altNetwork.ready = []{ return true; };
		b.core.config.altNetwork.bind = [&](int){ altBinds++; return true; };
		CHECK(b.core.startClient(std::vector<std::string>{addr}, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return b.core.phase() == Phase::open; }, 8s), "Wi-Fi join: phase %d", int(b.core.phase()));
		CHECK(!b.core.viaAltNetwork() && altBinds == 0, "used mobile data with Wi-Fi working");
		b.core.stop();
	}
	// mobile data takes a moment to come up
	{
		Node c{"慢流量", 74};
		c.core.setGame(game);
		std::atomic_bool up{};
		c.core.config.bindDefault = [](int){ return false; };
		c.core.config.altNetwork.ready = [&]{ return up.load(); };
		c.core.config.altNetwork.bind = [](int){ return true; };
		auto t0 = Clock::now();
		CHECK(c.core.startClient(std::vector<std::string>{addr}, err), "%s", err.c_str());
		std::this_thread::sleep_for(1500ms);
		CHECK(c.core.phase() != Phase::failed, "gave up before mobile data came up");
		up = true;
		CHECK(waitFor([&]{ return c.core.phase() == Phase::open; }, 8s), "after mobile data came up: phase %d", int(c.core.phase()));
		std::printf("   connected %.1fs after starting, mobile data up after 1.5s\n", std::chrono::duration<double>(Clock::now() - t0).count());
		c.core.stop();
	}
	// no mobile data at all: says so
	{
		Node d{"没流量", 75};
		d.core.setGame(game);
		d.core.config.bindDefault = [](int){ return false; };
		d.core.config.altNetwork.ready = []{ return false; };
		d.core.config.altNetwork.bind = [](int){ return true; };
		d.core.config.altNetwork.waitSecs = 2;
		CHECK(d.core.startClient(std::vector<std::string>{addr}, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return d.core.phase() == Phase::failed; }, 8s), "no mobile data: phase %d", int(d.core.phase()));
		CHECK(hasEvent(d, "移动数据"), "no word about turning on mobile data");
		d.core.stop();
	}
	host.core.stop();
}

// a home router that speaks just enough UPnP
struct FakeRouter
{
	int udpFd{-1}, httpFd{-1};
	uint16_t udpPort{}, httpPort{};
	std::string externalIp{"203.0.113.7"};
	bool permanentOnly{};
	std::atomic_int adds{}, deletes{};
	std::mutex mtx;
	std::string lastAdd;
	std::atomic_bool run{true};
	std::thread th;

	FakeRouter()
	{
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		socklen_t len = sizeof(a);
		udpFd = socket(AF_INET, SOCK_DGRAM, 0);
		bind(udpFd, (sockaddr*)&a, sizeof(a));
		getsockname(udpFd, (sockaddr*)&a, &len);
		udpPort = ntohs(a.sin_port);
		a.sin_port = 0;
		httpFd = socket(AF_INET, SOCK_STREAM, 0);
		bind(httpFd, (sockaddr*)&a, sizeof(a));
		listen(httpFd, 8);
		getsockname(httpFd, (sockaddr*)&a, &len);
		httpPort = ntohs(a.sin_port);
		th = std::thread{[this]{ loop(); }};
	}

	~FakeRouter()
	{
		run = false;
		th.join();
		close(udpFd);
		close(httpFd);
	}

	void loop()
	{
		while(run)
		{
			pollfd p[2]{{udpFd, POLLIN, 0}, {httpFd, POLLIN, 0}};
			if(poll(p, 2, 50) <= 0)
				continue;
			if(p[0].revents & POLLIN)
			{
				char buf[1024];
				sockaddr_in from{};
				socklen_t len = sizeof(from);
				auto n = recvfrom(udpFd, buf, sizeof(buf), 0, (sockaddr*)&from, &len);
				if(n > 0 && std::string_view{buf, size_t(n)}.starts_with("M-SEARCH"))
				{
					auto resp = std::format("HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
						"Location: http://127.0.0.1:{}/rootDesc.xml\r\n\r\n", httpPort);
					sendto(udpFd, resp.data(), resp.size(), 0, (sockaddr*)&from, len);
				}
			}
			if(p[1].revents & POLLIN)
			{
				int c = accept(httpFd, nullptr, nullptr);
				if(c >= 0)
				{
					serve(c);
					close(c);
				}
			}
		}
	}

	void serve(int c)
	{
		std::string req;
		char buf[4096];
		while(true)
		{
			auto n = recv(c, buf, sizeof(buf), 0);
			if(n <= 0)
				break;
			req.append(buf, n);
			auto he = req.find("\r\n\r\n");
			if(he == std::string::npos)
				continue;
			auto cl = req.find("Content-Length: ");
			size_t want = cl == std::string::npos ? 0 : std::atoi(req.c_str() + cl + 16);
			if(req.size() >= he + 4 + want)
				break;
		}
		auto reply = [&](int code, std::string body, bool chunked = false)
		{
			std::string head = std::format("HTTP/1.1 {} {}\r\nContent-Type: text/xml\r\nConnection: close\r\n", code, code == 200 ? "OK" : "Internal Server Error");
			std::string out;
			if(chunked)
			{
				head += "Transfer-Encoding: chunked\r\n\r\n";
				for(size_t i = 0; i < body.size(); i += 100)
				{
					auto part = body.substr(i, 100);
					out += std::format("{:x}\r\n{}\r\n", part.size(), part);
				}
				out += "0\r\n\r\n";
			}
			else
			{
				head += std::format("Content-Length: {}\r\n\r\n", body.size());
				out = body;
			}
			auto all = head + out;
			send(c, all.data(), all.size(), MSG_NOSIGNAL);
		};
		auto soapOk = [](std::string_view action, std::string_view inner)
		{
			return std::format("<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
				"<u:{}Response xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\">{}</u:{}Response></s:Body></s:Envelope>", action, inner, action);
		};
		if(req.starts_with("GET /rootDesc.xml"))
		{
			reply(200, "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device>"
				"<deviceType>urn:schemas-upnp-org:device:InternetGatewayDevice:1</deviceType><deviceList><device>"
				"<deviceType>urn:schemas-upnp-org:device:WANDevice:1</deviceType><serviceList><service>"
				"<serviceType>urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1</serviceType><controlURL>/ctl/CmnIfCfg</controlURL>"
				"</service></serviceList><deviceList><device><deviceType>urn:schemas-upnp-org:device:WANConnectionDevice:1</deviceType>"
				"<serviceList><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>"
				"<serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId><controlURL>/ctl/IPConn</controlURL></service></serviceList>"
				"</device></deviceList></device></deviceList></device></root>", true);
		}
		else if(req.find("#AddPortMapping") != std::string::npos)
		{
			{
				std::scoped_lock l{mtx};
				lastAdd = req;
			}
			if(permanentOnly && req.find("<NewLeaseDuration>0<") == std::string::npos)
			{
				reply(500, "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>725</errorCode>"
					"<errorDescription>OnlyPermanentLeasesSupported</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>");
				return;
			}
			adds++;
			reply(200, soapOk("AddPortMapping", ""));
		}
		else if(req.find("#GetExternalIPAddress") != std::string::npos)
		{
			reply(200, soapOk("GetExternalIPAddress", std::format("<NewExternalIPAddress>{}</NewExternalIPAddress>", externalIp)));
		}
		else if(req.find("#DeletePortMapping") != std::string::npos)
		{
			deletes++;
			reply(200, soapOk("DeletePortMapping", ""));
		}
		else
		{
			reply(404, "");
		}
	}
};

static void testPortMapping()
{
	std::printf("== router port forwarding (UPnP)\n");
	uint16_t port = 50100 + getpid() % 200;
	{
		FakeRouter router;
		router.permanentOnly = true;
		Node host{"开房的人", 61};
		host.core.config.portMapping = true;
		host.core.config.portMapSearchAddr = std::format("127.0.0.1:{}", router.udpPort);
		std::string err;
		CHECK(host.core.startHost(port, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return host.core.portMapStatus().state == PortMapStatus::State::mapped; }, 6s),
			"not mapped, state %d", int(host.core.portMapStatus().state));
		auto st = host.core.portMapStatus();
		std::printf("   forwarded %s:%u\n", st.externalIp.c_str(), st.externalPort);
		CHECK(st.externalIp == "203.0.113.7" && st.externalPort == port, "external %s:%u", st.externalIp.c_str(), st.externalPort);
		{
			std::scoped_lock l{router.mtx};
			CHECK(router.lastAdd.find(std::format("<NewInternalPort>{}<", port)) != std::string::npos &&
				router.lastAdd.find("<NewInternalClient>127.0.0.1<") != std::string::npos &&
				router.lastAdd.find("<NewLeaseDuration>0<") != std::string::npos, "AddPortMapping request");
		}
		{
			std::scoped_lock l{router.mtx};
			CHECK(router.lastAdd.find("<NewProtocol>UDP<") != std::string::npos, "UDP not forwarded too");
		}
		host.core.stop();
		CHECK(router.deletes == 2, "forwards not removed on close: %d", router.deletes.load());
	}
	{
		// the router itself behind the provider's NAT
		FakeRouter router;
		router.externalIp = "100.64.3.4";
		Node host{"内网宽带", 62};
		host.core.config.portMapping = true;
		host.core.config.portMapSearchAddr = std::format("127.0.0.1:{}", router.udpPort);
		std::string err;
		CHECK(host.core.startHost(port + 1, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return host.core.portMapStatus().state == PortMapStatus::State::noPublicIp; }, 6s),
			"CGNAT not noticed, state %d", int(host.core.portMapStatus().state));
		CHECK(waitFor([&]{ return router.deletes == 1; }, 2s), "useless forward left on the router");
	}
	{
		// nobody answers
		Node host{"没有路由器", 63};
		host.core.config.portMapping = true;
		host.core.config.portMapSearchAddr = "127.0.0.1:9";
		std::string err;
		CHECK(host.core.startHost(port + 2, err), "%s", err.c_str());
		CHECK(waitFor([&]{ return host.core.portMapStatus().state == PortMapStatus::State::noRouter; }, 6s),
			"no router not noticed, state %d", int(host.core.portMapStatus().state));
		auto t0 = Clock::now();
		host.core.stop();
		CHECK(Clock::now() - t0 < 1s, "closing took long");
	}
}

static bool sawEvent(Node &n, EventType type)
{
	std::scoped_lock l{n.evMutex};
	return std::ranges::any_of(n.events, [&](auto &e){ return e.type == type; });
}

static void testFileTransfer()
{
	std::printf("== sending the host's game\n");
	uint16_t port = 50400 + getpid() % 200;
	Node host{"有游戏的人", 71}, a{"没游戏的人", 72};
	GameInfo hostGame{true, "TEST", "传过去的游戏", "../evil/传过去的游戏.nes"};
	host.core.setGame(hostGame);
	std::string err;
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	CHECK(a.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.hostGame().hasGame; }, 3s), "no game info");
	CHECK(!a.core.wantsReady(), "client shouldn't match the host's game");
	// the host can't read it the first time
	a.core.requestGameFile();
	CHECK(waitFor([&]{ return sawEvent(host, EventType::fileRequest); }, 3s), "host not asked for the file");
	host.core.refuseGameFile("游戏文件太大");
	CHECK(waitFor([&]{ return sawEvent(a, EventType::error); }, 3s), "refusal not reported");
	CHECK(!a.core.fileProgress().active, "still waiting after a refusal");
	// then it sends it: 3MB, more than many chunks
	{
		std::scoped_lock l{host.evMutex};
		host.events.clear();
	}
	auto data = std::make_shared<std::vector<uint8_t>>(3 * 1024 * 1024 + 123);
	std::mt19937 rng{5};
	for(auto &b : *data)
		b = rng();
	a.core.requestGameFile();
	CHECK(a.core.fileProgress().waiting, "not shown as waiting");
	CHECK(waitFor([&]{ return sawEvent(host, EventType::fileRequest); }, 3s), "host not asked again");
	host.core.provideGameFile("../evil/传过去的游戏.nes", data);
	auto t0 = Clock::now();
	CHECK(waitFor([&]{ return sawEvent(a, EventType::fileReceived); }, 15s), "file not received, %zu of %zu",
		a.core.fileProgress().done, a.core.fileProgress().total);
	auto got = a.core.takeReceivedFile();
	CHECK(got.has_value(), "nothing to take");
	if(got)
	{
		std::printf("   %zu bytes as \"%s\" in %.2fs\n", got->second.size(), got->first.c_str(),
			std::chrono::duration<double>(Clock::now() - t0).count());
		CHECK(got->second == *data, "file content differs");
		CHECK(got->first == "传过去的游戏.nes", "name not cleaned: %s", got->first.c_str());
	}
	CHECK(!a.core.takeReceivedFile().has_value(), "taken twice");
	// with the file, the client matches the host's game and they play
	a.core.setGame(hostGame);
	CHECK(a.core.wantsReady(), "same file name doesn't match");
}

static void testSpectators()
{
	std::printf("== spectators\n");
	uint16_t port = 50700 + getpid() % 200;
	Node host{"房主", 81}, a{"对手", 82}, w1{"观众甲", 83}, w2{"观众乙", 84};
	std::string err;
	host.core.setGame(game); // 2 seats by default
	CHECK(host.core.startHost(port, err), "%s", err.c_str());
	for(auto *n : {&host, &a, &w1, &w2})
		n->start();
	a.core.setGame(game);
	CHECK(a.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return a.core.inSync() && host.core.inSync(); }, 5s), "players didn't sync");
	std::this_thread::sleep_for(2s);
	auto epochBefore = host.core.emuFrame().first;

	std::printf("-- two join to watch a game going on\n");
	w1.core.setGame(game);
	w2.core.setGame(game);
	CHECK(w1.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(w2.core.startClient("127.0.0.1:" + std::to_string(port), err), "%s", err.c_str());
	CHECK(waitFor([&]{ return w1.core.inSync() && w2.core.inSync(); }, 6s), "spectators didn't sync");
	CHECK(w1.core.localSlot() == -1 && w2.core.localSlot() == -1, "spectator slots %d %d", w1.core.localSlot(), w2.core.localSlot());
	CHECK(host.core.emuFrame().first == epochBefore && a.core.emuFrame().first == epochBefore,
		"players were resynced: epoch %u -> %u", epochBefore, host.core.emuFrame().first);
	CHECK(w1.core.playerSeats() == 2, "client sees %d seats", w1.core.playerSeats());
	w1.core.sendChat("加油！");
	CHECK(waitFor([&]{ return a.sawChat("加油！") && w2.sawChat("加油！") && host.sawChat("加油！"); }, 2s), "spectator chat");
	sendVoice(w2, 10);
	CHECK(waitFor([&]{ return a.voiceHeard >= 10; }, 2s), "spectator voice: %d", a.voiceHeard.load());
	std::this_thread::sleep_for(4s);
	size_t joinFrames = compareHistories(host, w1) + compareHistories(host, w2);
	std::printf("   %zu frames compared with the spectators\n", joinFrames);
	CHECK(joinFrames > 200, "too few frames: %zu", joinFrames);

	std::printf("-- a spectator stalls: the players carry on\n");
	w1.paused = true;
	auto f0 = host.core.emuFrame().second;
	std::this_thread::sleep_for(1500ms);
	CHECK(host.core.emuFrame().second > f0 + 40, "host waited for a spectator (%u -> %u)", f0, host.core.emuFrame().second);
	CHECK(host.core.waitingFor(500ms).empty(), "waiting for '%s'", host.core.waitingFor(500ms).c_str());
	w1.paused = false;

	std::printf("-- seats: a spectator asks for one that's taken, then the host swaps them\n");
	w2.core.requestSeat(1);
	CHECK(waitFor([&]{ return w2.sawNotice("2P 已经有人了"); }, 2s), "taken seat not refused");
	int w2id = w2.core.selfId(), aid = a.core.selfId();
	CHECK(host.core.setPeerSeat(w2id, 1), "host couldn't move");
	CHECK(waitFor([&]{ return w2.core.inSync() && w2.core.localSlot() == 1 && a.core.inSync() && a.core.localSlot() == -1; }, 6s),
		"swap: w2 slot %d a slot %d", w2.core.localSlot(), a.core.localSlot());
	std::this_thread::sleep_for(3s);
	compareHistories(host, w2);
	compareHistories(host, a);

	std::printf("-- the host lets a spectator go\n");
	host.core.kickPeer(w1.core.selfId());
	CHECK(waitFor([&]{ return w1.core.phase() == Phase::failed; }, 3s), "kick not applied");
	CHECK(w1.sawErrorText("你被房主请出了房间"), "kick reason not shown");
	CHECK(waitFor([&]{ return host.core.peers().size() == 3; }, 3s), "host still lists %zu", host.core.peers().size());
	(void)aid;
	std::this_thread::sleep_for(2s);
	compareHistories(host, w2);
}

int main(int argc, char **argv)
{
	signal(SIGPIPE, SIG_IGN);
	testAddresses();
	testRejects();
	testFallback();
	testAltNetwork();
	testNoUdp();
	testUdpWays();
	testCallBack();
	testUdpPunch();
	testBadNetwork();
	testPortMapping();
	testFileTransfer();
	testSpectators();
	testDiscovery();
	testDirect();
	testUnstableState();
	if(argc > 1)
		testRelay(argv[1]);
	std::printf(failures ? "\n%d FAILED\n" : "\nALL PASSED\n", failures);
	return failures ? 1 : 0;
}
