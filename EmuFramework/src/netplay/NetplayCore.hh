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

// 「联机对战」's engine: rooms over TCP (on the LAN, straight to an address, or
// through a relay server for the internet), chat and voice transport, and
// lockstep play. It only uses the C++ library and POSIX sockets so it can be
// tested on its own (see EmuFramework/tests/netplay).
//
// Lockstep: every side runs the same frames with the same input. Each player
// sends the keys pressed before frame F tagged for frame F + delay, a frame
// only runs once everyone's input for it has arrived. The host is the hub:
// clients send to it, it passes everything on. Whenever the set of players
// changes or the host's game state is changed from outside (a state loaded,
// a reset), the host sends its whole state again and everyone starts over
// from frame 0 of a new "epoch".

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "PortMap.hh"
#include <netinet/in.h>
#include <sys/socket.h>

struct sockaddr_storage;

namespace EmuEx::Netplay
{

using Clock = std::chrono::steady_clock;

inline constexpr uint16_t defaultPort = 55435;
inline constexpr uint16_t discoveryPort = 55436;
inline constexpr int protocolVersion = 3; // 3: voice in Opus
inline constexpr size_t maxGameFileSize = 64 * 1024 * 1024;
inline constexpr int maxSlots = 8;
inline constexpr int maxPeers = 16; // the host included, spectators too

struct InputEvent
{
	uint8_t code{}, flags{}, state{};
	uint32_t meta{};

	constexpr bool operator==(const InputEvent &) const = default;
};

enum class Role : uint8_t { none, host, client };

enum class Phase : uint8_t
{
	idle,
	connecting,  // client: reaching the host or relay
	waitingRoom, // host via relay: waiting for the room code
	open,        // host: room open / client: in the room
	failed,
};

struct PeerInfo
{
	int id{-1};
	int slot{-1}; // player number - 1, -1 for a spectator
	std::string name;
	int rttMs{-1};
	bool ready{};   // has the host's game and takes part in play
	bool talking{};
	bool isHost{}, isSelf{};
};

struct GameInfo
{
	bool hasGame{};
	std::string system, contentName, fileName;

	bool operator==(const GameInfo &) const = default;
};

struct RoomInfo
{
	std::string address;
	uint16_t port{};
	std::string hostName, app, game;
	int players{}, maxPlayers{};
	Clock::time_point seen;
};

enum class EventType : uint8_t
{
	status,   // connection state or peer list changed, refresh the UI
	chat,     // fromId/name/text
	notice,   // text worth showing in-game
	error,    // text, the session ended or an action failed
	gameInfo, // the host's game changed
	fileRequest,  // host: someone asked for the game's file, answer with provideGameFile()/refuseGameFile()
	fileReceived, // client: the host's game file arrived, takeReceivedFile()
};

struct Event
{
	EventType type{};
	std::string text;
	std::string name;
	int fromId{-1};
};

// What lockstep needs from the emulator, called on the emulation thread
class EmuHooks
{
public:
	virtual ~EmuHooks() = default;
	virtual size_t stateSize() = 0;
	virtual size_t saveState(std::span<uint8_t>) = 0;
	virtual bool loadState(std::span<uint8_t>, std::string &err) = 0;
	virtual void clearInput() = 0;
	virtual void applyInput(int player, InputEvent) = 0;
	virtual void runFrame(bool render) = 0;
};

uint64_t hashBytes(std::span<const uint8_t>);

class Core
{
public:
	struct Config
	{
		std::string nickname{"玩家"};
		std::string app; // rooms only accept the same emulator
		int maxPlayers{2};
		// host: seats for players (no more than the game has), everyone after them watches
		int playerSeats{2};
		int inputDelay{}; // frames, 0 = from the measured ping
		double frameMs{1000. / 60.};
		bool autoResync{true};
		// host: ask the home router to forward the port (UPnP)
		bool portMapping{true};
		std::string portMapSearchAddr{PortMapper::defaultSearchAddr};
		// Another way out, tried with every address once they've all failed the system's
		// default way (Android: mobile data while on a Wi-Fi that can't get through).
		// Called on the network thread; leave the functions empty for none.
		struct AltNetwork
		{
			std::function<bool()> ready;      // up and usable now
			std::function<bool(int fd)> bind; // send this socket that way
			std::string name{"手机流量"};
			int waitSecs{10};                 // how long to wait for it to come up
		};
		AltNetwork altNetwork;
		std::function<bool(int fd)> bindDefault; // tests: false makes the default way fail
		// voice, and keys sent again in every packet, over UDP next to TCP (which keeps
		// carrying everything, and alone when UDP doesn't get through)
		bool useUdp{true};
		// tests: off to see the UDP hole punching (the session over UDP) alone
		bool tcpPunch{true};
	};

	using WakeDelegate = std::function<void()>;
	using VoiceDelegate = std::function<void(int fromId, std::span<const uint8_t>)>;

	Core();
	~Core();
	Core(const Core &) = delete;
	Core &operator=(const Core &) = delete;

	// set before starting a session
	Config config;
	// called on the network thread when takeEvents() has something
	WakeDelegate onWake;
	// called on the network thread for each voice packet heard
	VoiceDelegate onVoice;

	// main thread
	bool startHost(uint16_t port, std::string &err);
	bool startHostRelay(const std::string &relayAddr, std::string &err);
	bool startClient(const std::string &addr, std::string &err);
	// tries each address in turn until one answers (an invitation's LAN and internet addresses)
	bool startClient(const std::vector<std::string> &addrs, std::string &err);
	bool startClientRelay(const std::string &relayAddr, const std::string &roomCode, std::string &err);
	// When the host's network lets no connection in (some phone networks), the host
	// connects to the joiner instead: the joiner listens on the port (and sends the host
	// makeCallBack()'s message), the host calls connectToJoiner() with its addresses
	// knock: the host's addresses (from its invitation): connections to them keep being
	// started from the same port meanwhile, so when the host connects out at the same
	// time both phone networks see their own side starting it and let it through, even
	// when neither lets anything in ("hole punching")
	// Every way at once, until one gets through: TCP from the listening port (the room's
	// at the host) to every address of the other side, from each of this side's addresses
	// (a phone's network only lets in what answers what went out from that very address)
	// and through config.altNetwork, connected again every second or two; and UDP sent
	// back and forth between the same ports, which phone networks let through more often
	// than TCP: once both sides hear each other, the session goes over it (a UdpStream)
	// unless TCP got through within 2s.
	// localAddrs: this side's addresses to punch from (empty: the system chooses)
	bool startClientListen(uint16_t port, std::string &err, const std::vector<std::string> &knock = {},
		const std::vector<std::string> &localAddrs = {});
	bool waitingForHost() const;
	bool connectToJoiner(const std::vector<std::string> &addrs, std::string &err, const std::vector<std::string> &localAddrs = {});
	struct PunchStatus
	{
		bool active{};   // trying to get through to the other side
		int tcpTries{};  // TCP connections started
		int udpSent{};   // UDP punches sent
		bool udpHeard{}; // the other side's UDP got through
		int secs{};
	};
	PunchStatus punchStatus() const;
	// how the connection to the host (a client), or the last one in (the host), got through
	std::string connectedVia() const;
	void stop();
	// LAN room search, the extra broadcast addresses are the interfaces' own
	bool startDiscovery(std::vector<std::string> broadcastAddrs);
	void stopDiscovery();
	bool isDiscovering() const;
	std::vector<RoomInfo> rooms() const;

	Role role() const;
	bool isActive() const { return role() != Role::none; }
	bool isHost() const { return role() == Role::host; }
	Phase phase() const;
	uint16_t port() const;
	std::string roomCode() const;
	std::string relayAddress() const;
	// connected to the host through config.altNetwork
	bool viaAltNetwork() const;
	// joining: the host was reached (hello sent), whatever came of it after
	bool reachedHost() const { return reachedHost_; }
	std::vector<PeerInfo> peers() const;
	int selfId() const;
	GameInfo hostGame() const;
	std::vector<Event> takeEvents();
	void sendChat(const std::string &text);
	// the game this side has loaded (or none)
	void setGame(GameInfo);
	// client: take part with the loaded game even though its name differs from the host's
	void setForceReady(bool);
	bool forceReady() const;
	// client: wants to play (has a game the host accepts)
	bool wantsReady() const;
	void requestResync();
	// this side's frames are run by lockstep
	bool inSync() const;
	int localSlot() const;
	int inputDelay() const;
	// player names lockstep is waiting on, empty if none
	std::string waitingFor(std::chrono::milliseconds minWait) const;
	bool autoResyncDisabled() const;
	PortMapStatus portMapStatus() const;

	// the host's game file for someone who doesn't have it
	struct FileProgress
	{
		bool active{};
		bool waiting{}; // asked, nothing received yet
		std::string name, peer;
		size_t done{}, total{};
	};
	void requestGameFile(); // client

	// who plays and who watches: slot -1 to watch
	void requestSeat(int slot);              // client, the host decides
	bool setPeerSeat(int peerId, int slot);  // host, a seat someone has is swapped
	void kickPeer(int peerId);               // host
	void setPlayerSeats(int seats);          // host
	int playerSeats() const;
	FileProgress fileProgress() const;
	void provideGameFile(std::string name, std::shared_ptr<const std::vector<uint8_t>>); // host
	void refuseGameFile(const std::string &reason); // host
	std::optional<std::pair<std::string, std::vector<uint8_t>>> takeReceivedFile(); // client
	// for the log: how play is going
	struct Stats
	{
		uint32_t frame{}, epoch{};
		int hashMatches{}, hashMismatches{}, syncs{}, delay{};
		bool synced{};
		bool udp{};                // the UDP way works (to the host, or to a client)
		int udpInputs{}, udpVoice{}; // frames of keys and voice packets that came by UDP first
		uint32_t ticksRun{}, ticksWaited{}; // the emulation's turns: frames run, or waiting for someone's keys
		std::array<uint32_t, maxSlots> slotWaits{}; // the turns waited for each player's keys
	};
	Stats stats() const;

	// any thread
	// key from this side's player: false when not playing in sync, apply it directly then
	bool captureInput(InputEvent);
	// voice data to send to everyone
	void sendVoice(std::span<const uint8_t> packet);
	void setTalking(bool);
	// the emulator's input state was cleared outside of lockstep (the game paused…)
	void notifyInputCleared();
	// this side's player let go of everything (the keys' releases may have been
	// lost, like when the menu opens): sends the releases so no key stays held
	void releaseLocalKeys();
	// host: the game state was changed outside of play, send it to everyone again
	void notifyStateChanged();
	// a load/reset this side may do while playing (clients can't, their state is the host's)
	bool allowsLocalStateChange() const;

	// emulation thread
	// frames up to `wanted` that can run now, 0 to wait, -1 when lockstep isn't running
	int prepareFrames(EmuHooks &, int wanted);
	void runFrames(EmuHooks &, int frames);
	// the epoch and frame being run, for tests
	std::pair<uint32_t, uint32_t> emuFrame() const { return {emuEpoch, frame}; }

	struct Conn;

private:
	struct FrameInput
	{
		uint32_t frame{};
		std::vector<InputEvent> events;
	};

	struct SyncData
	{
		uint32_t epoch{};
		int delay{};
		uint8_t activeMask{};
		int yourSlot{-1};
		int hashInterval{};
		bool hashChecks{};
		std::array<std::vector<InputEvent>, maxSlots> held;
		uint32_t rawSize{};
		std::vector<uint8_t> data; // zlib
		// a spectator joining a game in progress: the frame the state is from, and the
		// keys the host already has from there on
		uint32_t startFrame{};
		std::array<std::vector<FrameInput>, maxSlots> queued;
	};

	mutable std::mutex m;
	std::thread netThread;
	std::atomic_bool running{};
	int wakePipe[2]{-1, -1};

	// network thread data, under m
	Role role_{};
	Phase phase_{};
	std::map<int, std::unique_ptr<Conn>> conns; // by local handle
	int nextHandle{1};
	int nextPeerId{1};
	std::vector<int> listenFds;
	int discoveryFd{-1}; // host: answers searches
	int scanFd{-1};      // client: searches
	std::vector<std::string> scanAddrs;
	std::map<std::string, RoomInfo> roomList;
	Clock::time_point lastScan{}, lastPing{}, lastPeerList{}, lastRelayPing{};
	uint16_t port_{};
	std::string relayAddr_, relayHost_, roomCode_;
	std::vector<std::pair<std::string, uint16_t>> connectTargets_;
	uint16_t relayPort_{};
	int selfId_{-1};
	int localSlot_{-1};
	GameInfo myGame, hostGame_;
	bool forceReady_{};
	bool sentReady{};
	std::vector<PeerInfo> peerList; // client: from the host
	std::vector<Event> events;
	bool wakePending{};
	bool wakeSent{};
	std::vector<std::pair<int, std::vector<uint8_t>>> voiceOut; // heard, delivered outside the lock
	Clock::time_point talkingSent{};
	bool talking_{};
	bool viaAlt_{};
	// UDP next to the TCP connections, on the room's port at the host
	int udpFd{-1};
	bool udpV6{};                                 // host: an IPv6 (dual stack) socket
	bool listening_{};                            // client: waiting for the host to connect here
	Clock::time_point listenStart{};
	std::vector<sockaddr_storage> knockTargets;   // client: the host's addresses, knocked on meanwhile
	std::vector<Clock::time_point> knockNext;
	std::vector<sockaddr_storage> knockLocals;    // client: the address each knock goes from (family 0: any)
	std::vector<uint8_t> knockAlt;                // client: that knock goes through config.altNetwork
	// where a datagram came in, to answer from there
	struct PathLocal
	{
		bool has{};
		int ifindex{};
		in6_addr a6{};
		in_addr a4{};
	};
	// hole punching: UDP to every address of the other side, from each of this side's
	int punchFd{-1};                              // client waiting for the host: UDP on the listening port
	bool punchV6{};
	std::vector<sockaddr_storage> punchTargets, punchLocals;
	Clock::time_point punchStart{}, punchUntil{}, lastPunch{}, punchHeardAt{};
	sockaddr_storage punchPeer{};                 // where the other side's punch came from
	socklen_t punchPeerLen{};
	PathLocal punchLocal{};
	bool punchHeard{};
	int punchTcpTries{}, punchUdpSent{};
	// host: connecting out to a joiner from each of this side's addresses, again and again
	std::vector<sockaddr_storage> revTargets, revLocals;
	std::vector<uint8_t> revAlt;
	std::vector<Clock::time_point> revNext;
	int revRefused{};                             // host: the joiner's address answered nobody's there
	std::string via_;                             // client: how the connection got through
	uint16_t hostUdpPort_{};                      // client: the host's room port, for UDP
	uint32_t udpToken_{};                         // client: given by the host
	Clock::time_point udpHeard_{}, lastUdpPing{}; // client: last heard from the host
	int udpInputsIn{}, udpVoiceIn{};
	std::deque<FrameInput> sentInputs;            // this side's last frames of keys, sent again each time
	// input delay following the network: wanted (network thread), in use (emulation thread)
	int wantDelay_{2}, syncDelay_{2};
	Clock::time_point lastDelayUp{}, lastDelayDown{}, lastDelayCheck{};

	// lockstep, shared with the emulation thread under m
	bool synced{};
	uint32_t epoch{};
	int delay_{2};
	uint8_t activeMask{};
	std::array<std::deque<FrameInput>, maxSlots> queues;
	std::array<uint32_t, maxSlots> queueNext{};
	std::optional<SyncData> pendingSync;
	bool resyncWanted{};
	int hashInterval{180};
	bool hashChecks{true};
	std::map<uint32_t, uint64_t> myHashes;
	std::map<std::pair<int, uint32_t>, uint64_t> peerHashes; // (peer id, frame)
	uint64_t syncHash{};
	Clock::time_point lastAutoResync{};
	int desyncStreak{};
	bool autoResyncOff{};
	int hashMatches{}, hashMismatches{}, syncCount{};
	uint8_t waitMask{};
	uint32_t ticksRun{}, ticksWaited{};
	std::array<uint32_t, maxSlots> slotWaits{};
	Clock::time_point waitSince{};
	bool waiting{};

	// emulation thread only
	uint32_t frame{};
	uint32_t nextCommit{};
	uint32_t emuEpoch{};
	std::array<std::vector<InputEvent>, maxSlots> held;
	std::vector<uint8_t> hashBuf; // stateHash()
	size_t hashLen{};
	std::unique_ptr<PortMapper> portMapper;
	// game file transfers: the host's file and who's waiting for it, the client's download
	std::shared_ptr<const std::vector<uint8_t>> gameFile_;
	std::string gameFileName_;
	std::vector<int> fileWaiters;
	bool fileRequested{};
	bool recvActive{};
	std::string recvName;
	std::vector<uint8_t> recvData;
	size_t recvDone{}, recvReported{};
	std::optional<std::pair<std::string, std::vector<uint8_t>>> received;
	void pumpFiles();
	std::vector<int> spectatorJoins; // host: ready spectators to bring in without a resync
	int seats_{2};                   // client: from the host's peer list
	void sendJoinSync(EmuHooks &);
	bool moveSeat(Conn &, int slot);

	// main thread input, under inputMutex
	std::mutex inputMutex;
	std::vector<InputEvent> localPending;
	std::vector<InputEvent> localHeld;
	std::atomic_bool inputCleared{};
	std::atomic_bool reachedHost_{};

	bool startCommon(Role, std::string &err);
	void netLoop();
	void wake();
	void post(EventType, std::string text = {}, std::string name = {}, int fromId = -1);
	void flushCallbacks(std::unique_lock<std::mutex> &);
	Conn *addConn(int fd, int kind);
	Conn *peerConn(int peerId) const;
	Conn *hostConn() const;
	void closeConn(Conn &, const std::string &reason);
	void onConnClosed(Conn &, const std::string &reason);
	void queueSend(Conn &, uint8_t type, std::span<const uint8_t> payload);
	void broadcast(uint8_t type, std::span<const uint8_t> payload, int exceptId = -1, bool syncedOnly = false);
	void handleReadable(Conn &);
	void handleWritable(Conn &);
	bool handleRelayLine(Conn &, const std::string &line);
	void handleMessage(Conn &, uint8_t type, std::span<const uint8_t>);
	void hostHandle(Conn &, uint8_t type, std::span<const uint8_t>);
	void clientHandle(Conn &, uint8_t type, std::span<const uint8_t>);
	void acceptClient(int listenFd);
	bool connectTo(const std::string &host, uint16_t port, int kind, std::string &err);
	bool connectToAddrs(std::vector<sockaddr_storage> addrs, int kind, const std::string &name, std::string &err, bool reverse = false);
	bool tryNextAddress(Conn &);
	void sendHello(Conn &);
	int openSocketTo(const sockaddr_storage &, bool alt, uint16_t localPort = 0, const sockaddr_storage *localAddr = {});
	void prefillUdp(Conn &);
	void knockHost(Clock::time_point now);
	bool hasAltNetwork() const;
	void checkAltWait(Conn &, Clock::time_point now);
	void sendPeerList();
	void sendGameInfo(Conn *only = nullptr);
	void updateReady();
	void handleDiscovery();
	void handleScanReply();
	void sendScan();
	void periodic(Clock::time_point now);
	int assignSlot() const;
	int computeDelay() const;
	int targetDelay() const;
	void updateDelay(Clock::time_point now);
	void openHostUdp(uint16_t port);
	void openClientUdp(Conn &host);
	void handleUdp(int fd);
	int openPunchUdp(uint16_t port, bool &v6);
	void sendFrom(int fd, sockaddr_storage dst, const PathLocal &, std::span<const uint8_t> data);
	void sendPunch(int fd, const sockaddr_storage &dst, const PathLocal &, bool heard);
	void handlePunchPacket(int fd, const sockaddr_storage &src, const PathLocal &, std::span<const uint8_t> pkt);
	void punch(Clock::time_point now);
	void reverseKnock(Clock::time_point now);
	void stopPunching();
	void openStream(Clock::time_point now);
	void sendStreamCtl(Conn &, uint8_t ctl);
	void pumpStream(Conn &, Clock::time_point now);
	void parseIn(Conn &);
	bool udpUp(const Conn &) const;
	void sendUdp(const Conn &, uint8_t kind, int from, std::span<const uint8_t> body);
	void broadcastVoice(int fromId, std::span<const uint8_t> data, int exceptId);
	void sendInputBatch();
	int storeInputBatch(std::span<const uint8_t> body, int mustBeSlot);
	void pingUdp(Clock::time_point now);
	std::string peerName(int peerId) const;
	void onDesync();
	void storeInput(int slot, uint32_t frameNum, std::vector<InputEvent>);
	void compareHashes();
	void dropSync();
	void broadcastState(EmuHooks &);
	void applySync(EmuHooks &, SyncData &);
	void setLocalCorrections(int slot);
	void applyHeld(EmuHooks &);
	uint64_t stateHash(EmuHooks &);
};

// address helpers
bool parseHostPort(const std::string &addr, uint16_t defaultPort, std::string &host, uint16_t &port);

// Where others can reach this device, from "interface address broadcast" lines
// (ApplicationContext::networkAddresses()), sorted by kind. The phone network's
// own IPv4 addresses (carrier NAT, unreachable from outside) are left out.
enum class AddressKind : uint8_t
{
	lan,       // same Wi-Fi or hotspot
	vpn,       // a virtual LAN (Tailscale, ZeroTier, ...)
	internet6, // public IPv6: reachable from any network with IPv6
	internet4, // public IPv4 (a computer with its own, or a forwarded port)
};

struct JoinAddress
{
	AddressKind kind{};
	std::string text; // what to type in to join
	std::string iface;
	bool cellular{};  // the phone network, not Wi-Fi
	bool hotspot{};   // this device's own hotspot
};

std::vector<JoinAddress> joinAddressList(std::string_view ifaceList, uint16_t port);

// The invitation a host sends through a chat app, and reading one back from
// whatever got copied (the whole message, or just an address in it)
struct Invitation
{
	std::string app, host, game;
	std::vector<std::string> addrs; // direct addresses, as written
	std::string relay, roomCode;    // a room on a relay server
	bool callBack{};                // a friend asking the host to connect to them (addrs are theirs)
	bool empty() const { return addrs.empty() && roomCode.empty(); }
};

std::string makeInvitation(std::string_view app, std::string_view hostName, std::string_view game,
	std::span<const JoinAddress> addrs, std::string_view relay, std::string_view roomCode);
Invitation parseInvitation(std::string_view text);
// a joiner who can't get into the host's room asking the host to connect to them
std::string makeCallBack(std::string_view app, std::string_view name, std::span<const JoinAddress> addrs);
// addresses written in text: IPv4 with an optional port, IPv6 bare or as [addr]:port
std::vector<std::string> findAddresses(std::string_view text);
// the order to try an invitation's addresses in from this device: its own LAN
// first, then the internet, other LANs last
std::vector<std::string> orderAddresses(std::vector<std::string> addrs, std::string_view myIfaceList);

}
