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

#include "NetplayCore.hh"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>
#include <random>
#include <string_view>
#include <utility>
#include <zlib.h>
#include "UdpStream.hh"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

namespace EmuEx::Netplay
{

using namespace std::chrono_literals;
using namespace std::string_view_literals;

namespace
{

enum Msg : uint8_t
{
	mHello = 1,
	mWelcome,
	mReject,
	mPeerList,
	mChat,
	mVoice,
	mGameInfo,
	mReady,
	mSyncState,
	mSyncDone,
	mSyncFailed,
	mInput,
	mHash,
	mPing,
	mPong,
	mResyncRequest,
	mNotice,
	mFileRequest, // client -> host: send me the game
	mFileChunk,   // host -> client: total, offset, file name, bytes
	mFileFail,    // host -> client: why not
	mSeatRequest, // client -> host: the seat wanted, -1 to watch
};

enum ConnKind : int { kPeer, kRelayControl, kRelayAccept, kRelayJoin };

// UDP datagrams next to the TCP connection: [kind][token u32][from peer id][body]
enum UdpKind : uint8_t
{
	uPing = 1, // u64 time: keeps the way open (and lets the host learn the client's address)
	uPong,     // the ping's time back
	uVoice,    // a voice packet
	uInputs,   // epoch u32, slot, first frame u32, count, then each frame's keys
	// hole punching, between the room's port at the host and the listening one at a
	// joiner waiting for it, with no token (not in the room yet)
	uPunch = 0x70, // magic u32, from (0 host, 1 joiner), heard u8: opens the way through both networks
	uStream,       // id u32, then a UdpStream packet or a control byte: the session over UDP
};
constexpr uint32_t punchMagic = 0x4E504558;
enum StreamCtl : uint8_t { ctlSyn = 0x10, ctlSynAck, ctlRst };
constexpr auto udpFresh = 3s;        // heard from within this: the UDP way works
constexpr auto udpPingInterval = 500ms;
constexpr size_t udpResend = 8;      // frames of keys in every packet (a lost one is in the next)
constexpr size_t maxDatagram = 1400;
// where a datagram came in (IPV6_PKTINFO / IP_PKTINFO), so the answer leaves the same way:
// the same network on a phone with Wi-Fi and mobile data both up, and the same address
// when there are several (IPv6's temporary ones), as the client only takes it from there
#ifndef IPV6_RECVPKTINFO
#define IPV6_RECVPKTINFO 49
#endif
#ifndef IPV6_PKTINFO
#define IPV6_PKTINFO 50
#endif
#ifndef IP_PKTINFO
#define IP_PKTINFO 8
#endif
struct Pktinfo6 { in6_addr addr; unsigned ifindex; };       // struct in6_pktinfo
struct Pktinfo4 { int ifindex; in_addr specDst, addr; };     // struct in_pktinfo

// a port shared by the room's listener and the connections started from it (hole punching)
void reusePort(int fd)
{
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
	setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
}

bool sameHost(const sockaddr_storage &a, const sockaddr_storage &b)
{
	auto v4 = [](const sockaddr_storage &s, in_addr &out)
	{
		if(s.ss_family == AF_INET)
		{
			out = ((const sockaddr_in&)s).sin_addr;
			return true;
		}
		auto &a6 = ((const sockaddr_in6&)s).sin6_addr;
		if(s.ss_family == AF_INET6 && IN6_IS_ADDR_V4MAPPED(&a6))
		{
			std::memcpy(&out, &a6.s6_addr[12], 4);
			return true;
		}
		return false;
	};
	in_addr x{}, y{};
	bool ax = v4(a, x), by = v4(b, y);
	if(ax || by)
		return ax && by && x.s_addr == y.s_addr;
	return a.ss_family == AF_INET6 && b.ss_family == AF_INET6 &&
		!std::memcmp(&((const sockaddr_in6&)a).sin6_addr, &((const sockaddr_in6&)b).sin6_addr, sizeof(in6_addr));
}

// CMSG_NXTHDR(), whose function armv7's old sysroot lacks
cmsghdr *nextCmsg(msghdr &msg, cmsghdr *cm)
{
	if(cm->cmsg_len < sizeof(cmsghdr))
		return nullptr;
	auto next = (cmsghdr*)((uint8_t*)cm + CMSG_ALIGN(cm->cmsg_len));
	auto end = (uint8_t*)msg.msg_control + msg.msg_controllen;
	if((uint8_t*)next + sizeof(cmsghdr) > end || (uint8_t*)next + CMSG_ALIGN(next->cmsg_len) > end)
		return nullptr;
	return next;
}

constexpr size_t maxMessageSize = 96 * 1024 * 1024;
constexpr size_t maxNameBytes = 30;
constexpr size_t maxChatBytes = 600;
constexpr auto connectTimeout = 10s;
constexpr auto relayJoinTimeout = 30s;
constexpr auto idleTimeout = 20s;
constexpr auto roomLifetime = 4s;
constexpr auto talkingHold = 400ms;
constexpr std::string_view discoveryMagic = "EMUEXNP1";
constexpr std::string_view relayMagic = "EMUEXRELAY1";

struct Writer
{
	std::vector<uint8_t> b;

	void u8(uint8_t v) { b.push_back(v); }
	void u16(uint16_t v) { u8(v); u8(v >> 8); }
	void u32(uint32_t v) { u16(v); u16(v >> 16); }
	void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); }
	void str(std::string_view s)
	{
		auto n = std::min(s.size(), size_t(0xFFFF));
		u16(n);
		b.insert(b.end(), s.begin(), s.begin() + n);
	}
	void bytes(std::span<const uint8_t> s) { b.insert(b.end(), s.begin(), s.end()); }
	void event(const InputEvent &e)
	{
		u8(e.code); u8(e.flags); u8(e.state); u32(e.meta);
	}
};

struct Reader
{
	std::span<const uint8_t> d;
	size_t p{};
	bool ok{true};

	bool need(size_t n)
	{
		if(!ok || p + n > d.size())
		{
			ok = false;
			return false;
		}
		return true;
	}
	uint8_t u8() { return need(1) ? d[p++] : 0; }
	uint16_t u16() { uint16_t v = u8(); return v | uint16_t(u8()) << 8; }
	uint32_t u32() { uint32_t v = u16(); return v | uint32_t(u16()) << 16; }
	uint64_t u64() { uint64_t v = u32(); return v | uint64_t(u32()) << 32; }
	std::string str()
	{
		auto n = u16();
		if(!need(n))
			return {};
		std::string s{(const char*)d.data() + p, n};
		p += n;
		return s;
	}
	std::span<const uint8_t> rest()
	{
		if(!ok)
			return {};
		auto s = d.subspan(p);
		p = d.size();
		return s;
	}
	InputEvent event()
	{
		InputEvent e;
		e.code = u8(); e.flags = u8(); e.state = u8(); e.meta = u32();
		return e;
	}
};

// cuts at a whole UTF-8 character
std::string truncateUtf8(std::string s, size_t maxBytes)
{
	if(s.size() <= maxBytes)
		return s;
	size_t n = maxBytes;
	while(n > 0 && (uint8_t(s[n]) & 0xC0) == 0x80)
		n--;
	s.resize(n);
	return s;
}

std::string cleanText(std::string s, size_t maxBytes)
{
	for(auto &c : s)
	{
		if(uint8_t(c) < 0x20 && c != '\n')
			c = ' ';
	}
	while(!s.empty() && (s.back() == ' ' || s.back() == '\n'))
		s.pop_back();
	size_t start = 0;
	while(start < s.size() && (s[start] == ' ' || s[start] == '\n'))
		start++;
	return truncateUtf8(s.substr(start), maxBytes);
}

void setNonBlocking(int fd)
{
	int flags = fcntl(fd, F_GETFL, 0);
	fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	fcntl(fd, F_SETFD, FD_CLOEXEC);
}

void setTcpOptions(int fd)
{
	int one = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
	setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
#ifdef SO_NOSIGPIPE
	setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}

uint64_t nowMicros()
{
	return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch()).count();
}

bool isPushed(const InputEvent &e) { return e.state != 0; }

bool sameKey(const InputEvent &a, const InputEvent &b) { return a.code == b.code && a.flags == b.flags; }

void trackHeld(std::vector<InputEvent> &held, InputEvent e)
{
	auto it = std::ranges::find_if(held, [&](auto &h){ return sameKey(h, e); });
	if(isPushed(e))
	{
		if(it == held.end())
		{
			e.state = 1;
			held.push_back(e);
		}
	}
	else if(it != held.end())
	{
		held.erase(it);
	}
}

std::vector<uint8_t> encodeInput(uint32_t epoch, int slot, uint32_t frameNum, std::span<const InputEvent> evs)
{
	Writer w;
	w.u32(epoch);
	w.u8(slot);
	w.u32(frameNum);
	auto n = std::min(evs.size(), size_t(255));
	w.u8(n);
	for(size_t i = 0; i < n; i++)
		w.event(evs[i]);
	return std::move(w.b);
}

std::string relayErrorText(std::string_view code)
{
	if(code.starts_with("noroom"))
		return "房间不存在或已关闭，请检查房间码";
	if(code.starts_with("full"))
		return "中转服务器上的房间已满";
	if(code.starts_with("busy"))
		return "中转服务器繁忙，请稍后再试";
	if(code.starts_with("timeout"))
		return "主机没有响应";
	if(code.starts_with("badreq"))
		return "中转服务器不认识这个请求，请确认地址填的是联机中转服务器";
	return std::format("中转服务器：{}", code);
}

std::vector<sockaddr_storage> resolve(const std::string &host, uint16_t port, int socktype, std::string &err)
{
	std::vector<sockaddr_storage> list;
	addrinfo hints{};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = socktype;
	addrinfo *res{};
	auto portStr = std::to_string(port);
	int r = getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res);
	if(r != 0 || !res)
	{
		err = std::format("无法解析地址 {}", host);
		return list;
	}
	// IPv4 first: mobile networks often hand out IPv6 addresses that can't be reached
	for(int pass = 0; pass < 2; pass++)
	{
		for(auto ai = res; ai; ai = ai->ai_next)
		{
			if((pass == 0) != (ai->ai_family == AF_INET))
				continue;
			sockaddr_storage ss{};
			std::memcpy(&ss, ai->ai_addr, std::min(size_t(ai->ai_addrlen), sizeof(ss)));
			list.push_back(ss);
		}
	}
	freeaddrinfo(res);
	return list;
}

socklen_t addrLen(const sockaddr_storage &ss)
{
	return ss.ss_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
}

}

uint64_t hashBytes(std::span<const uint8_t> data)
{
	uint64_t h = 0x9E3779B97F4A7C15ull ^ data.size();
	size_t i = 0;
	for(; i + 8 <= data.size(); i += 8)
	{
		uint64_t w;
		std::memcpy(&w, data.data() + i, 8);
		h = (h ^ w) * 0xFF51AFD7ED558CCDull;
		h ^= h >> 32;
	}
	for(; i < data.size(); i++)
	{
		h = (h ^ data[i]) * 0x100000001B3ull;
	}
	h ^= h >> 29;
	h *= 0xC4CEB9FE1A85EC53ull;
	h ^= h >> 32;
	return h;
}

static bool startsWithAny(std::string_view s, std::initializer_list<std::string_view> prefixes)
{
	return std::ranges::any_of(prefixes, [&](auto p){ return s.starts_with(p); });
}

static bool parseV4(std::string_view s, std::array<int, 4> &o)
{
	int part = 0, val = -1;
	for(char c : s)
	{
		if(c == '.')
		{
			if(val < 0 || part > 2)
				return false;
			o[part++] = val;
			val = -1;
		}
		else if(c >= '0' && c <= '9')
		{
			val = (val < 0 ? 0 : val * 10) + (c - '0');
			if(val > 255)
				return false;
		}
		else
		{
			return false;
		}
	}
	if(val < 0 || part != 3)
		return false;
	o[3] = val;
	return true;
}

std::vector<JoinAddress> joinAddressList(std::string_view list, uint16_t port)
{
	std::vector<JoinAddress> out;
	auto add = [&](JoinAddress a)
	{
		if(std::ranges::none_of(out, [&](auto &o){ return o.text == a.text; }))
			out.push_back(std::move(a));
	};
	while(!list.empty())
	{
		auto end = list.find('\n');
		auto line = list.substr(0, end);
		list = end == std::string_view::npos ? std::string_view{} : list.substr(end + 1);
		// interface address broadcast
		std::string_view f[3];
		int n = 0;
		while(n < 3 && !line.empty())
		{
			auto sp = line.find(' ');
			auto tok = line.substr(0, sp);
			line = sp == std::string_view::npos ? std::string_view{} : line.substr(sp + 1);
			if(!tok.empty())
				f[n++] = tok;
		}
		if(n < 2)
			continue;
		std::string iface{f[0]};
		auto addr = f[1];
		bool cellular = startsWithAny(iface, {"rmnet", "ccmni", "ccemni", "seth", "pdp", "wwan", "clat", "v4-",
			"rev_rmnet", "qmi", "sipa", "mhi", "usb_rmnet", "radio"});
		bool vpn = startsWithAny(iface, {"tun", "zt", "wg", "tailscale", "ppp", "ipsec", "utun", "nordlynx"});
		bool hotspot = startsWithAny(iface, {"ap", "swlan", "softap", "wigig"});
		if(addr.find(':') != std::string_view::npos)
		{
			// global unicast only (2000::/3), not link-local or unique-local
			auto c = addr[0];
			if(c != '2' && c != '3')
				continue;
			auto text = port == defaultPort ? std::string{addr} : std::format("[{}]:{}", addr, port);
			add({.kind = vpn ? AddressKind::vpn : AddressKind::internet6, .text = text, .iface = iface,
				.cellular = cellular, .hotspot = false});
			continue;
		}
		std::array<int, 4> o{};
		if(!parseV4(addr, o))
			continue;
		bool loopback = o[0] == 127 || o[0] == 0;
		bool linkLocal = o[0] == 169 && o[1] == 254;
		bool clat = o[0] == 192 && o[1] == 0 && o[2] == 0;
		bool cgnat = o[0] == 100 && o[1] >= 64 && o[1] <= 127;
		bool priv = o[0] == 10 || (o[0] == 172 && o[1] >= 16 && o[1] <= 31) || (o[0] == 192 && o[1] == 168);
		if(loopback || linkLocal || clat)
			continue;
		auto text = port == defaultPort ? std::string{addr} : std::format("{}:{}", addr, port);
		JoinAddress a{.kind = AddressKind::lan, .text = text, .iface = iface, .cellular = cellular, .hotspot = hotspot};
		if(vpn)
			a.kind = AddressKind::vpn;
		else if(priv || cgnat)
		{
			// the carrier's own network or NAT, nobody outside can reach it
			if(cellular || cgnat)
				continue;
			a.kind = AddressKind::lan;
		}
		else
			a.kind = AddressKind::internet4;
		add(std::move(a));
	}
	// LAN, VPN, then internet: Wi-Fi's IPv6 before the phone network's, at most 2 each
	std::ranges::stable_sort(out, [](auto &a, auto &b)
	{
		if(a.kind != b.kind)
			return a.kind < b.kind;
		return !a.cellular && b.cellular;
	});
	std::vector<JoinAddress> capped;
	for(auto &a : out)
	{
		auto same = std::ranges::count_if(capped, [&](auto &c){ return c.kind == a.kind && c.iface == a.iface; });
		if(a.kind == AddressKind::internet6 && same >= 2)
			continue;
		capped.push_back(std::move(a));
	}
	return capped;
}

// invitations

static constexpr std::string_view inviteTail = " 联机邀请】";
static constexpr std::string_view lanLabel = "同一WiFi：";
static constexpr std::string_view netLabel = "不同网络：";
static constexpr std::string_view vpnLabel = "组网VPN：";
static constexpr std::string_view relayLabel = "中转服务器：";
static constexpr std::string_view codeLabel = "房间号：";
static constexpr std::string_view callBackTail = " 请房主连我】";
static constexpr std::string_view callBackLabel = "连我：";

std::string makeCallBack(std::string_view app, std::string_view name, std::span<const JoinAddress> addrs)
{
	std::string s = std::format("【{}{}{} 加入不了你的房间（你的网络不让别人连进来），换你连他\n", app, callBackTail, name);
	s += std::format("房主复制这整条消息，打开 {} → 联机对战 → 点最上面的「发现好友的请求」，就会连过去（没开房会自动开）\n", app);
	std::string list;
	for(auto &a : addrs)
		list += list.empty() ? a.text : " " + a.text;
	s += std::format("{}{}\n", callBackLabel, list);
	return s;
}

std::string makeInvitation(std::string_view app, std::string_view hostName, std::string_view game,
	std::span<const JoinAddress> addrs, std::string_view relay, std::string_view roomCode)
{
	std::string s = std::format("【{}{}{} 邀请你一起玩{}\n", app, inviteTail, hostName,
		game.empty() ? std::string{} : std::format("《{}》", game));
	if(!roomCode.empty())
	{
		s += std::format("复制这整条消息，打开 {} → 联机对战 → 点「加入好友的房间」\n", app);
		s += std::format("{}{}\n{}{}\n", relayLabel, relay, codeLabel, roomCode);
		return s;
	}
	s += std::format("复制这整条消息，打开 {} → 联机对战 → 点「加入好友的房间」\n", app);
	s += "进不来的话，点「请房主连我」把弹出的消息发回给我\n";
	std::string lan, net, vpn;
	for(auto &a : addrs)
	{
		auto &dst = a.kind == AddressKind::lan ? lan : a.kind == AddressKind::vpn ? vpn : net;
		dst += dst.empty() ? a.text : " " + a.text;
	}
	if(!lan.empty())
		s += std::format("{}{}\n", lanLabel, lan);
	if(!net.empty())
		s += std::format("{}{}\n", netLabel, net);
	if(!vpn.empty())
		s += std::format("{}{}\n", vpnLabel, vpn);
	return s;
}

static bool isAddrChar(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F') || c == ':' || c == '.' || c == '[' || c == ']';
}

static bool validV6(const std::string &a)
{
	in6_addr tmp{};
	return inet_pton(AF_INET6, a.c_str(), &tmp) == 1;
}

static std::optional<std::string> addressFromToken(std::string_view t)
{
	while(!t.empty() && (t.back() == '.' || t.back() == ':'))
		t.remove_suffix(1);
	while(!t.empty() && (t.front() == '.' || t.front() == ':') && !t.starts_with("::"))
		t.remove_prefix(1);
	if(t.size() < 7)
		return {};
	auto validPort = [](std::string_view p)
	{
		if(p.empty() || p.size() > 5 || !std::ranges::all_of(p, [](char c){ return c >= '0' && c <= '9'; }))
			return false;
		int v = std::atoi(std::string{p}.c_str());
		return v > 0 && v <= 65535;
	};
	if(t.front() == '[')
	{
		auto end = t.find(']');
		if(end == std::string_view::npos)
			return {};
		std::string host{t.substr(1, end - 1)};
		auto rest = t.substr(end + 1);
		if(!validV6(host) || host.starts_with("fe80") || host == "::1")
			return {};
		if(rest.empty())
			return host;
		if(rest.front() != ':' || !validPort(rest.substr(1)))
			return {};
		return std::format("[{}]:{}", host, rest.substr(1));
	}
	auto colons = std::ranges::count(t, ':');
	if(colons <= 1)
	{
		auto host = t.substr(0, t.find(':'));
		std::array<int, 4> o{};
		if(!parseV4(host, o) || o[0] == 0 || o[0] == 127 || o[0] >= 224)
			return {};
		if(colons == 1 && !validPort(t.substr(t.find(':') + 1)))
			return {};
		return std::string{t};
	}
	// bare IPv6, global unicast only so times and such aren't taken for one
	std::string host{t};
	if(!validV6(host) || (host[0] != '2' && host[0] != '3'))
		return {};
	return host;
}

std::vector<std::string> findAddresses(std::string_view text)
{
	std::vector<std::string> out;
	size_t i = 0;
	while(i < text.size())
	{
		if(!isAddrChar(text[i]))
		{
			i++;
			continue;
		}
		size_t j = i;
		while(j < text.size() && isAddrChar(text[j]))
			j++;
		if(auto a = addressFromToken(text.substr(i, j - i)); a && std::ranges::find(out, *a) == out.end())
			out.push_back(*a);
		i = j;
	}
	return out;
}

// the text after a label, to the end of its line or a space
static std::string_view afterLabel(std::string_view text, std::string_view label)
{
	auto pos = text.find(label);
	if(pos == std::string_view::npos)
	{
		// the label with an ASCII colon
		auto plain = label.substr(0, label.size() - std::string_view{"："}.size());
		auto p2 = text.find(std::string{plain} + ":");
		if(p2 == std::string_view::npos)
			return {};
		pos = p2;
		label = std::string_view{text}.substr(p2, plain.size() + 1);
	}
	auto rest = text.substr(pos + label.size());
	while(!rest.empty() && rest.front() == ' ')
		rest.remove_prefix(1);
	auto end = rest.find_first_of(" \n\r\t");
	return rest.substr(0, end);
}

Invitation parseInvitation(std::string_view text)
{
	Invitation inv;
	if(auto tail = text.find(callBackTail); tail != std::string_view::npos)
	{
		inv.callBack = true;
		auto open = text.rfind("【", tail);
		if(open != std::string_view::npos)
			inv.app = text.substr(open + std::string_view{"【"}.size(), tail - open - std::string_view{"【"}.size());
		auto rest = text.substr(tail + callBackTail.size());
		if(auto sp = rest.find(" 加入不了"); sp != std::string_view::npos)
			inv.host = rest.substr(0, sp); // who's asking
		// the whole line after the label: all of the friend's addresses
		auto at = text.find(callBackLabel);
		auto line = at == std::string_view::npos ? text : text.substr(at + callBackLabel.size());
		inv.addrs = findAddresses(line.substr(0, line.find('\n')));
		return inv;
	}
	if(auto tail = text.find(inviteTail); tail != std::string_view::npos)
	{
		auto open = text.rfind("【", tail);
		if(open != std::string_view::npos)
			inv.app = text.substr(open + std::string_view{"【"}.size(), tail - open - std::string_view{"【"}.size());
		auto rest = text.substr(tail + inviteTail.size());
		auto who = rest.find(" 邀请你一起玩");
		if(who != std::string_view::npos)
		{
			inv.host = rest.substr(0, who);
			auto g = rest.find("《");
			auto ge = rest.find("》");
			if(g != std::string_view::npos && ge != std::string_view::npos && ge > g)
				inv.game = rest.substr(g + std::string_view{"《"}.size(), ge - g - std::string_view{"《"}.size());
		}
	}
	// a relay room: its code, and the server unless the joiner has one set
	auto code = afterLabel(text, codeLabel);
	std::string digits;
	for(char c : code)
	{
		if(c >= '0' && c <= '9')
			digits += c;
		else
			break;
	}
	if(digits.size() >= 4 && digits.size() <= 8)
	{
		inv.roomCode = digits;
		inv.relay = afterLabel(text, relayLabel);
		return inv;
	}
	inv.addrs = findAddresses(text);
	return inv;
}

std::vector<std::string> orderAddresses(std::vector<std::string> addrs, std::string_view myIfaceList)
{
	auto mine = joinAddressList(myIfaceList, defaultPort);
	bool haveV6 = std::ranges::any_of(mine, [](auto &a){ return a.kind == AddressKind::internet6; });
	auto prefix24 = [](std::string_view a)
	{
		auto host = a.substr(0, a.find(':'));
		auto last = host.rfind('.');
		return last == std::string_view::npos ? std::string{} : std::string{host.substr(0, last + 1)};
	};
	auto rank = [&](const std::string &a)
	{
		bool v6 = a.front() == '[' || std::ranges::count(a, ':') >= 2;
		if(v6)
			return haveV6 ? 1 : 3;
		std::array<int, 4> o{};
		if(!parseV4(a.substr(0, a.find(':')), o))
			return 4;
		bool priv = o[0] == 10 || (o[0] == 172 && o[1] >= 16 && o[1] <= 31) || (o[0] == 192 && o[1] == 168) ||
			(o[0] == 100 && o[1] >= 64 && o[1] <= 127);
		if(!priv)
			return 2;
		// on this device's own network
		auto p = prefix24(a);
		if(std::ranges::any_of(mine, [&](auto &m){ return (m.kind == AddressKind::lan || m.kind == AddressKind::vpn) && prefix24(m.text) == p; }))
			return 0;
		return 3;
	};
	std::ranges::stable_sort(addrs, [&](auto &a, auto &b){ return rank(a) < rank(b); });
	return addrs;
}

bool parseHostPort(const std::string &addrIn, uint16_t defaultPort, std::string &host, uint16_t &port)
{
	std::string addr = cleanText(addrIn, 255);
	port = defaultPort;
	if(addr.empty())
		return false;
	auto parsePort = [&](std::string_view s)
	{
		if(s.empty())
			return true;
		int v = 0;
		for(char c : s)
		{
			if(c < '0' || c > '9')
				return false;
			v = v * 10 + (c - '0');
			if(v > 65535)
				return false;
		}
		if(!v)
			return false;
		port = v;
		return true;
	};
	if(addr.front() == '[')
	{
		auto end = addr.find(']');
		if(end == std::string::npos)
			return false;
		host = addr.substr(1, end - 1);
		auto rest = std::string_view{addr}.substr(end + 1);
		if(rest.starts_with(':'))
			return parsePort(rest.substr(1)) && !host.empty();
		return rest.empty() && !host.empty();
	}
	auto colons = std::ranges::count(addr, ':');
	if(colons == 1)
	{
		auto pos = addr.find(':');
		host = addr.substr(0, pos);
		return parsePort(std::string_view{addr}.substr(pos + 1)) && !host.empty();
	}
	host = addr; // plain name, IPv4 or IPv6 without a port
	return true;
}

struct Core::Conn
{
	int handle{};
	int fd{-1};
	int kind{kPeer};
	bool connecting{};
	bool lineMode{};
	std::vector<uint8_t> in;
	std::vector<uint8_t> out;
	size_t outPos{};
	std::vector<sockaddr_storage> addrs;
	size_t addrIdx{};
	bool reverse{};    // host: connected out to a joiner waiting for it, who says hello
	bool knock{};      // client: knocking at the host while waiting for it (quietly retried)
	size_t knockIdx{};
	uint16_t localPort{}; // connecting from this port (the room's, for hole punching)
	bool altPass{};    // trying the addresses through config.altNetwork
	bool waitingAlt{}; // for config.altNetwork to come up, with no socket meanwhile
	Clock::time_point altWaitStart{};
	int peerId{-1};
	bool hello{};
	std::string name;
	int slot{-1};
	bool ready{};
	bool synced{};
	int rttMs{-1};
	Clock::time_point created{}, lastRecv{}, lastVoice{}, attemptStart{};
	// host: the client's UDP address once heard from, with the token that proves it's them
	uint32_t udpToken{};
	sockaddr_storage udpAddr{};
	socklen_t udpAddrLen{};
	Clock::time_point udpHeard{};
	Clock::time_point udpConfirmed{}; // the client says it hears the host's UDP
	bool udpHasLocal{};               // where its datagrams came in, to answer from there
	int udpIfindex{};
	in6_addr udpLocal6{};
	in_addr udpLocal4{};
	// round trips over the last ~20s (for the input delay: phone networks stall every
	// so often, a short window misses it and the delay comes down too far)
	std::array<int, 40> rtts{};
	size_t rttCount{}, rttPos{};
	void addRtt(int ms)
	{
		rttMs = ms;
		rtts[rttPos] = ms;
		rttPos = (rttPos + 1) % rtts.size();
		rttCount = std::min(rttCount + 1, rtts.size());
	}
	std::shared_ptr<const std::vector<uint8_t>> fileData; // host: sending the game file
	size_t fileOff{};
	uint64_t expectedSyncHash{}; // host: the state it was sent, for checking its syncDone
	std::string token;
	bool closing{};
	bool dead{};
	std::string deadReason;
	// the session over hole punched UDP (no socket of its own: fd -1)
	std::unique_ptr<UdpStream> stream;
	uint32_t streamId{};
	int streamFd{-1};
	sockaddr_storage streamPeer{};
	PathLocal streamLocal{};
	Clock::time_point lastSyn{};
	bool rstReceived{};
	bool revKnock{};   // host: one of the connections out to a joiner (quietly retried)
	size_t revIdx{};
	std::string via;   // how it got through
};

Core::Core() = default;

Core::~Core()
{
	stop();
}

// lifecycle

bool Core::startCommon(Role r, std::string &err)
{
	stop();
	if(pipe(wakePipe) != 0)
	{
		err = "无法创建网络线程";
		return false;
	}
	setNonBlocking(wakePipe[0]);
	setNonBlocking(wakePipe[1]);
	{
		std::scoped_lock l{m};
		role_ = r;
		phase_ = Phase::connecting;
		selfId_ = r == Role::host ? 0 : -1;
		localSlot_ = r == Role::host ? 0 : -1;
		hostGame_ = {};
		forceReady_ = false;
		sentReady = false;
		peerList.clear();
		events.clear();
		synced = false;
		pendingSync.reset();
		resyncWanted = false;
		epoch = 0;
		hashChecks = true;
		autoResyncOff = false;
		desyncStreak = 0;
		waiting = false;
		nextPeerId = 1;
		viaAlt_ = false;
		udpInputsIn = udpVoiceIn = 0;
		lastDelayUp = lastDelayDown = lastDelayCheck = {};
	}
	return true;
}

bool Core::startHost(uint16_t port, std::string &err)
{
	if(!startCommon(Role::host, err))
		return false;
	auto fail = [&](std::string msg)
	{
		err = std::move(msg);
		stop();
		return false;
	};
	// dual stack where there's IPv6, so friends can join over IPv6 across the internet too
	int fd6 = socket(AF_INET6, SOCK_STREAM, 0);
	bool bound = false;
	if(fd6 >= 0)
	{
		int zero = 0;
		reusePort(fd6);
		setsockopt(fd6, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
		sockaddr_in6 a{};
		a.sin6_family = AF_INET6;
		a.sin6_addr = in6addr_any;
		a.sin6_port = htons(port);
		if(bind(fd6, (sockaddr*)&a, sizeof(a)) == 0 && listen(fd6, 8) == 0)
		{
			setNonBlocking(fd6);
			listenFds.push_back(fd6);
			bound = true;
		}
		else
		{
			::close(fd6);
		}
	}
	if(!bound)
	{
		int fd4 = socket(AF_INET, SOCK_STREAM, 0);
		if(fd4 < 0)
			return fail("无法创建网络连接");
		reusePort(fd4);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		a.sin_port = htons(port);
		if(bind(fd4, (sockaddr*)&a, sizeof(a)) != 0 || listen(fd4, 8) != 0)
		{
			::close(fd4);
			return fail(std::format("端口 {} 已被占用，请换一个端口", port));
		}
		setNonBlocking(fd4);
		listenFds.push_back(fd4);
	}
	openHostUdp(port);
	// answers LAN room searches
	discoveryFd = socket(AF_INET, SOCK_DGRAM, 0);
	if(discoveryFd >= 0)
	{
		int one = 1;
		setsockopt(discoveryFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#ifdef SO_REUSEPORT
		setsockopt(discoveryFd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
#endif
		setsockopt(discoveryFd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		a.sin_port = htons(discoveryPort);
		if(bind(discoveryFd, (sockaddr*)&a, sizeof(a)) != 0)
		{
			::close(discoveryFd);
			discoveryFd = -1;
		}
		else
		{
			setNonBlocking(discoveryFd);
		}
	}
	{
		std::scoped_lock l{m};
		port_ = port;
		phase_ = Phase::open;
	}
	running = true;
	netThread = std::thread{[this]{ netLoop(); }};
	// friends on other networks: have the home router forward the port
	if(config.portMapping)
	{
		portMapper = std::make_unique<PortMapper>(port, config.portMapSearchAddr, [this]
		{
			{
				std::scoped_lock l{m};
				post(EventType::status);
			}
			wake();
		});
	}
	return true;
}

bool Core::startHostRelay(const std::string &relayAddr, std::string &err)
{
	std::string host;
	uint16_t port;
	if(!parseHostPort(relayAddr, defaultPort, host, port))
	{
		err = "中转服务器地址格式不正确";
		return false;
	}
	if(!startCommon(Role::host, err))
		return false;
	{
		std::scoped_lock l{m};
		relayAddr_ = relayAddr;
		relayHost_ = host;
		relayPort_ = port;
		phase_ = Phase::waitingRoom;
	}
	running = true;
	netThread = std::thread{[this]{ netLoop(); }};
	return true;
}

bool Core::startClient(const std::string &addr, std::string &err)
{
	return startClient(std::vector<std::string>{addr}, err);
}

bool Core::startClient(const std::vector<std::string> &addrs, std::string &err)
{
	reachedHost_ = false;
	std::vector<std::pair<std::string, uint16_t>> targets;
	for(auto &addr : addrs)
	{
		std::string host;
		uint16_t port;
		if(parseHostPort(addr, defaultPort, host, port))
			targets.emplace_back(host, port);
	}
	if(targets.empty())
	{
		err = "地址格式不正确，例如 192.168.1.5 或 2409:8a00::1";
		return false;
	}
	if(!startCommon(Role::client, err))
		return false;
	{
		std::scoped_lock l{m};
		connectTargets_ = std::move(targets);
		port_ = connectTargets_.front().second;
	}
	running = true;
	netThread = std::thread{[this]{ netLoop(); }};
	return true;
}

bool Core::startClientRelay(const std::string &relayAddr, const std::string &code, std::string &err)
{
	std::string host;
	uint16_t port;
	if(!parseHostPort(relayAddr, defaultPort, host, port))
	{
		err = "中转服务器地址格式不正确";
		return false;
	}
	auto cleanCode = cleanText(code, 16);
	if(cleanCode.empty())
	{
		err = "请输入房间码";
		return false;
	}
	if(!startCommon(Role::client, err))
		return false;
	{
		std::scoped_lock l{m};
		relayAddr_ = relayAddr;
		relayHost_ = host;
		relayPort_ = port;
		roomCode_ = cleanCode;
	}
	running = true;
	netThread = std::thread{[this]{ netLoop(); }};
	return true;
}

void Core::stop()
{
	// first, its updates take the lock and use the wake pipe
	portMapper.reset();
	if(netThread.joinable())
	{
		running = false;
		wake();
		netThread.join();
	}
	std::scoped_lock l{m};
	for(auto &[h, c] : conns)
	{
		if(c->stream && !c->connecting && !c->dead)
			sendStreamCtl(*c, ctlRst); // over UDP nothing else says it's gone
		if(c->fd >= 0)
			::close(c->fd);
	}
	conns.clear();
	for(int fd : listenFds)
		::close(fd);
	listenFds.clear();
	for(int *fd : {&discoveryFd, &scanFd, &udpFd, &punchFd, &wakePipe[0], &wakePipe[1]})
	{
		if(*fd >= 0)
			::close(*fd);
		*fd = -1;
	}
	roomList.clear();
	role_ = Role::none;
	phase_ = Phase::idle;
	relayAddr_.clear();
	relayHost_.clear();
	roomCode_.clear();
	connectTargets_.clear();
	port_ = 0;
	gameFile_.reset();
	gameFileName_.clear();
	fileWaiters.clear();
	fileRequested = recvActive = false;
	recvData = {};
	received.reset();
	selfId_ = -1;
	localSlot_ = -1;
	peerList.clear();
	hostGame_ = {};
	synced = false;
	pendingSync.reset();
	resyncWanted = false;
	waiting = false;
	voiceOut.clear();
	for(auto &q : queues)
		q.clear();
	udpToken_ = 0;
	udpHeard_ = {};
	hostUdpPort_ = 0;
	listening_ = false;
	knockTargets.clear();
	knockNext.clear();
	knockLocals.clear();
	knockAlt.clear();
	punchTargets.clear();
	punchLocals.clear();
	punchStart = punchUntil = lastPunch = punchHeardAt = {};
	punchHeard = false;
	punchTcpTries = punchUdpSent = 0;
	revTargets.clear();
	revLocals.clear();
	revAlt.clear();
	revNext.clear();
	via_.clear();
	sentInputs.clear();
}

bool Core::startDiscovery(std::vector<std::string> broadcastAddrs)
{
	std::string err;
	bool needThread = !netThread.joinable();
	if(needThread)
	{
		if(!startCommon(Role::none, err))
			return false;
		std::scoped_lock l{m};
		phase_ = Phase::idle;
	}
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if(fd < 0)
		return false;
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
	setNonBlocking(fd);
	{
		std::scoped_lock l{m};
		if(scanFd >= 0)
			::close(scanFd);
		scanFd = fd;
		scanAddrs = std::move(broadcastAddrs);
		roomList.clear();
		lastScan = {};
	}
	if(needThread)
	{
		running = true;
		netThread = std::thread{[this]{ netLoop(); }};
	}
	wake();
	return true;
}

void Core::stopDiscovery()
{
	bool idle;
	{
		std::scoped_lock l{m};
		if(scanFd >= 0)
			::close(scanFd);
		scanFd = -1;
		roomList.clear();
		idle = role_ == Role::none;
	}
	if(idle)
		stop();
}

bool Core::isDiscovering() const
{
	std::scoped_lock l{m};
	return scanFd >= 0;
}

std::vector<RoomInfo> Core::rooms() const
{
	std::scoped_lock l{m};
	std::vector<RoomInfo> list;
	auto now = Clock::now();
	for(auto &[k, r] : roomList)
	{
		if(now - r.seen < roomLifetime)
			list.push_back(r);
	}
	return list;
}

// queries

Role Core::role() const { std::scoped_lock l{m}; return role_; }
Phase Core::phase() const { std::scoped_lock l{m}; return phase_; }
uint16_t Core::port() const { std::scoped_lock l{m}; return port_; }
std::string Core::roomCode() const { std::scoped_lock l{m}; return roomCode_; }
std::string Core::relayAddress() const { std::scoped_lock l{m}; return relayAddr_; }
int Core::selfId() const { std::scoped_lock l{m}; return selfId_; }
GameInfo Core::hostGame() const { std::scoped_lock l{m}; return role_ == Role::host ? myGame : hostGame_; }
bool Core::inSync() const { std::scoped_lock l{m}; return synced; }
int Core::localSlot() const { std::scoped_lock l{m}; return localSlot_; }
int Core::inputDelay() const { std::scoped_lock l{m}; return delay_; }
bool Core::forceReady() const { std::scoped_lock l{m}; return forceReady_; }
bool Core::autoResyncDisabled() const { std::scoped_lock l{m}; return autoResyncOff || !hashChecks; }

PortMapStatus Core::portMapStatus() const
{
	std::scoped_lock l{m};
	return portMapper ? portMapper->status() : PortMapStatus{};
}

Core::Stats Core::stats() const
{
	std::scoped_lock l{m};
	bool udp{};
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && !c->dead && udpUp(*c))
			udp = true;
	}
	return {.frame = frame, .epoch = epoch, .hashMatches = hashMatches, .hashMismatches = hashMismatches,
		.syncs = syncCount, .delay = delay_, .synced = synced, .udp = udp, .udpInputs = udpInputsIn, .udpVoice = udpVoiceIn,
		.ticksRun = ticksRun, .ticksWaited = ticksWaited, .slotWaits = slotWaits};
}

std::vector<PeerInfo> Core::peers() const
{
	std::scoped_lock l{m};
	std::vector<PeerInfo> list;
	auto now = Clock::now();
	if(role_ == Role::host)
	{
		list.push_back({.id = 0, .slot = localSlot_, .name = config.nickname, .ready = myGame.hasGame,
			.talking = talking_, .isHost = true, .isSelf = true});
		for(auto &[h, c] : conns)
		{
			if(c->kind != kPeer || !c->hello || c->dead)
				continue;
			list.push_back({.id = c->peerId, .slot = c->slot, .name = c->name, .rttMs = c->rttMs,
				.ready = c->ready, .talking = now - c->lastVoice < talkingHold});
		}
	}
	else if(role_ == Role::client)
	{
		auto host = hostConn();
		for(auto p : peerList)
		{
			p.isSelf = p.id == selfId_;
			if(p.isSelf)
				p.talking = talking_;
			if(p.isHost && host)
			{
				p.rttMs = host->rttMs;
				p.talking = now - host->lastVoice < talkingHold;
			}
			list.push_back(std::move(p));
		}
	}
	std::ranges::sort(list, [](auto &a, auto &b)
	{
		auto ka = a.slot < 0 ? 100 + a.id : a.slot;
		auto kb = b.slot < 0 ? 100 + b.id : b.slot;
		return ka < kb;
	});
	return list;
}

std::vector<Event> Core::takeEvents()
{
	std::scoped_lock l{m};
	wakePending = false;
	wakeSent = false;
	return std::exchange(events, {});
}

bool Core::wantsReady() const
{
	std::scoped_lock l{m};
	return sentReady;
}

std::string Core::peerName(int peerId) const
{
	if(peerId == selfId_)
		return config.nickname;
	if(role_ == Role::host)
	{
		if(auto c = peerConn(peerId))
			return c->name;
	}
	else
	{
		for(auto &p : peerList)
		{
			if(p.id == peerId)
				return p.name;
		}
	}
	return "玩家";
}

std::string Core::waitingFor(std::chrono::milliseconds minWait) const
{
	std::scoped_lock l{m};
	if(!synced || !waiting || Clock::now() - waitSince < minWait)
		return {};
	std::string names;
	auto add = [&](const std::string &n)
	{
		if(!names.empty())
			names += "、";
		names += n;
	};
	for(int s = 0; s < maxSlots; s++)
	{
		if(!(waitMask & (1 << s)))
			continue;
		if(role_ == Role::host)
		{
			for(auto &[h, c] : conns)
			{
				if(c->kind == kPeer && c->hello && c->slot == s)
					add(c->name);
			}
		}
		else
		{
			for(auto &p : peerList)
			{
				if(p.slot == s)
					add(p.name);
			}
		}
	}
	if(names.empty())
		names = "其他玩家";
	return names;
}

// actions

void Core::wake()
{
	if(wakePipe[1] >= 0)
	{
		uint8_t b = 1;
		[[maybe_unused]] auto r = ::write(wakePipe[1], &b, 1);
	}
}

void Core::post(EventType type, std::string text, std::string name, int fromId)
{
	events.push_back({type, std::move(text), std::move(name), fromId});
	if(events.size() > 200)
		events.erase(events.begin(), events.begin() + 100);
	wakePending = true;
}

void Core::flushCallbacks(std::unique_lock<std::mutex> &l)
{
	auto voice = std::exchange(voiceOut, {});
	// one wake per batch, until the main thread takes the events
	bool doWake = wakePending && !wakeSent;
	if(doWake)
		wakeSent = true;
	wakePending = false;
	if(voice.empty() && !doWake)
		return;
	auto voiceDel = onVoice;
	auto wakeDel = onWake;
	l.unlock();
	if(voiceDel)
	{
		for(auto &[id, data] : voice)
			voiceDel(id, data);
	}
	if(doWake && wakeDel)
		wakeDel();
	l.lock();
}

void Core::sendChat(const std::string &textIn)
{
	auto text = cleanText(textIn, maxChatBytes);
	if(text.empty())
		return;
	{
		std::scoped_lock l{m};
		Writer w;
		w.u8(selfId_ < 0 ? 0 : selfId_);
		w.str(text);
		if(role_ == Role::host)
			broadcast(mChat, w.b);
		else if(auto c = hostConn())
			queueSend(*c, mChat, w.b);
		else
			return;
		post(EventType::chat, text, config.nickname, selfId_);
	}
	wake();
}

void Core::sendVoice(std::span<const uint8_t> packet)
{
	{
		std::scoped_lock l{m};
		if(phase_ != Phase::open)
			return;
		if(role_ == Role::host)
		{
			broadcastVoice(0, packet, -1);
		}
		else if(auto c = hostConn())
		{
			if(udpUp(*c))
			{
				sendUdp(*c, uVoice, selfId_, packet);
				return;
			}
			Writer w;
			w.u8(selfId_ < 0 ? 0 : selfId_);
			w.bytes(packet);
			queueSend(*c, mVoice, w.b);
		}
	}
	wake();
}

// to everyone but exceptId: by UDP to those it works with, TCP to the rest
void Core::broadcastVoice(int fromId, std::span<const uint8_t> data, int exceptId)
{
	for(auto &[h, c] : conns)
	{
		if(c->kind != kPeer || !c->hello || c->dead || c->peerId == exceptId)
			continue;
		if(udpUp(*c))
		{
			sendUdp(*c, uVoice, fromId, data);
			continue;
		}
		Writer w;
		w.u8(fromId);
		w.bytes(data);
		queueSend(*c, mVoice, w.b);
	}
}

// UDP

void Core::openHostUdp(uint16_t port)
{
	if(!config.useUdp)
		return;
	int fd = socket(AF_INET6, SOCK_DGRAM, 0);
	int one = 1;
	if(fd >= 0)
	{
		int zero = 0;
		setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
		setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &one, sizeof(one));
		udpV6 = true;
		sockaddr_in6 a{};
		a.sin6_family = AF_INET6;
		a.sin6_addr = in6addr_any;
		a.sin6_port = htons(port);
		if(bind(fd, (sockaddr*)&a, sizeof(a)) != 0)
		{
			::close(fd);
			fd = -1;
		}
	}
	if(fd < 0)
	{
		fd = socket(AF_INET, SOCK_DGRAM, 0);
		if(fd < 0)
			return;
		setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &one, sizeof(one));
		udpV6 = false;
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		a.sin_port = htons(port);
		if(bind(fd, (sockaddr*)&a, sizeof(a)) != 0)
		{
			::close(fd);
			return;
		}
	}
	setNonBlocking(fd);
	udpFd = fd;
}

// to the host's address and port, the same way the TCP connection went
void Core::openClientUdp(Conn &c)
{
	if(!config.useUdp || udpFd >= 0 || !roomCode_.empty() || c.fd < 0)
		return;
	sockaddr_storage peer{};
	socklen_t len = sizeof(peer);
	if(getpeername(c.fd, (sockaddr*)&peer, &len) != 0)
		return;
	if(hostUdpPort_ && listening_)
	{
		// the host connected here from some port of its own: its UDP is on the room's port
		// (otherwise the port connected to is right, also when a router forwards another)
		if(peer.ss_family == AF_INET6)
			((sockaddr_in6&)peer).sin6_port = htons(hostUdpPort_);
		else
			((sockaddr_in&)peer).sin_port = htons(hostUdpPort_);
	}
	int fd = socket(peer.ss_family, SOCK_DGRAM, 0);
	if(fd < 0)
		return;
	setNonBlocking(fd);
	if(listening_ && port_)
	{
		// the host connected here: it sends its first UDP to this port too, which opens
		// the way back through its network
		int one = 1;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		sockaddr_storage local{};
		socklen_t localLen = sizeof(local);
		getsockname(c.fd, (sockaddr*)&local, &localLen);
		if(local.ss_family == AF_INET6)
			((sockaddr_in6&)local).sin6_port = htons(port_);
		else
			((sockaddr_in&)local).sin_port = htons(port_);
		bind(fd, (sockaddr*)&local, localLen);
	}
	if((c.altPass && config.altNetwork.bind && !config.altNetwork.bind(fd)) || ::connect(fd, (sockaddr*)&peer, len) != 0)
	{
		::close(fd);
		return;
	}
	udpFd = fd;
	udpHeard_ = {};
	lastUdpPing = {};
	pingUdp(Clock::now());
}

// both ways: the host has heard the client and the client says it hears the host (a
// client hearing the host's answers knows both already); otherwise everything goes by TCP
bool Core::udpUp(const Conn &c) const
{
	auto now = Clock::now();
	if(role_ == Role::host)
		return udpFd >= 0 && c.udpAddrLen && now - c.udpHeard < udpFresh && now - c.udpConfirmed < udpFresh;
	return udpFd >= 0 && now - udpHeard_ < udpFresh;
}

void Core::sendUdp(const Conn &c, uint8_t kind, int from, std::span<const uint8_t> body)
{
	if(udpFd < 0)
		return;
	Writer w;
	w.u8(kind);
	w.u32(role_ == Role::host ? c.udpToken : udpToken_);
	w.u8(from < 0 ? 0 : from);
	w.bytes(body);
	if(w.b.size() > maxDatagram)
		return;
	if(role_ == Role::host)
	{
		if(!c.udpAddrLen)
			return;
		iovec iov{w.b.data(), w.b.size()};
		msghdr msg{};
		msg.msg_name = (void*)&c.udpAddr;
		msg.msg_namelen = c.udpAddrLen;
		msg.msg_iov = &iov;
		msg.msg_iovlen = 1;
		alignas(cmsghdr) uint8_t ctl[CMSG_SPACE(sizeof(Pktinfo6))]{};
		if(c.udpHasLocal)
		{
			// out the way it came in, from the address it was sent to
			msg.msg_control = ctl;
			auto cm = (cmsghdr*)ctl;
			if(udpV6)
			{
				msg.msg_controllen = CMSG_SPACE(sizeof(Pktinfo6));
				cm->cmsg_level = IPPROTO_IPV6;
				cm->cmsg_type = IPV6_PKTINFO;
				cm->cmsg_len = CMSG_LEN(sizeof(Pktinfo6));
				Pktinfo6 pi{c.udpLocal6, unsigned(c.udpIfindex)};
				std::memcpy(CMSG_DATA(cm), &pi, sizeof(pi));
			}
			else
			{
				msg.msg_controllen = CMSG_SPACE(sizeof(Pktinfo4));
				cm->cmsg_level = IPPROTO_IP;
				cm->cmsg_type = IP_PKTINFO;
				cm->cmsg_len = CMSG_LEN(sizeof(Pktinfo4));
				Pktinfo4 pi{c.udpIfindex, c.udpLocal4, {}};
				std::memcpy(CMSG_DATA(cm), &pi, sizeof(pi));
			}
		}
		if(::sendmsg(udpFd, &msg, MSG_DONTWAIT) < 0 && c.udpHasLocal)
		{
			// the way it came in is gone: let the system choose
			msg.msg_control = nullptr;
			msg.msg_controllen = 0;
			::sendmsg(udpFd, &msg, MSG_DONTWAIT);
		}
	}
	else
	{
		::send(udpFd, w.b.data(), w.b.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
	}
}

void Core::pingUdp(Clock::time_point now)
{
	if(udpFd < 0 || now - lastUdpPing < udpPingInterval)
		return;
	lastUdpPing = now;
	Writer w;
	w.u64(nowMicros());
	// a client says whether it's been hearing the host, which the host can't know otherwise
	w.u8(role_ == Role::client && now - udpHeard_ < udpFresh ? 1 : 0);
	if(role_ == Role::host)
	{
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && c->hello && !c->dead && c->udpAddrLen)
				sendUdp(*c, uPing, 0, w.b);
		}
	}
	else if(auto c = hostConn())
	{
		sendUdp(*c, uPing, selfId_, w.b);
	}
}

void Core::handleUdp(int fd)
{
	uint8_t buf[2048];
	while(true)
	{
		sockaddr_storage src{};
		iovec iov{buf, sizeof(buf)};
		alignas(cmsghdr) uint8_t ctl[256];
		msghdr msg{};
		msg.msg_name = &src;
		msg.msg_namelen = sizeof(src);
		msg.msg_iov = &iov;
		msg.msg_iovlen = 1;
		msg.msg_control = ctl;
		msg.msg_controllen = sizeof(ctl);
		auto n = ::recvmsg(fd, &msg, MSG_DONTWAIT);
		if(n <= 0)
			return;
		socklen_t srcLen = msg.msg_namelen;
		bool hasLocal{};
		int ifindex{};
		in6_addr local6{};
		in_addr local4{};
		for(auto cm = CMSG_FIRSTHDR(&msg); cm; cm = nextCmsg(msg, cm))
		{
			if(cm->cmsg_level == IPPROTO_IPV6 && cm->cmsg_type == IPV6_PKTINFO && cm->cmsg_len >= CMSG_LEN(sizeof(Pktinfo6)))
			{
				Pktinfo6 pi;
				std::memcpy(&pi, CMSG_DATA(cm), sizeof(pi));
				local6 = pi.addr;
				ifindex = int(pi.ifindex);
				hasLocal = true;
			}
			else if(cm->cmsg_level == IPPROTO_IP && cm->cmsg_type == IP_PKTINFO && cm->cmsg_len >= CMSG_LEN(sizeof(Pktinfo4)))
			{
				Pktinfo4 pi;
				std::memcpy(&pi, CMSG_DATA(cm), sizeof(pi));
				local4 = pi.addr;
				ifindex = pi.ifindex;
				hasLocal = true;
			}
		}
		if(buf[0] == uPunch || buf[0] == uStream)
		{
			handlePunchPacket(fd, src, {hasLocal, ifindex, local6, local4}, {buf, size_t(n)});
			continue;
		}
		Reader r{{buf, size_t(n)}};
		int kind = r.u8();
		auto token = r.u32();
		int from = r.u8();
		if(!r.ok || !token)
			continue;
		auto body = r.rest();
		auto now = Clock::now();
		Conn *c{};
		if(role_ == Role::host)
		{
			c = peerConn(from);
			if(!c || c->udpToken != token)
				continue;
			c->udpAddr = src;
			c->udpAddrLen = srcLen;
			c->udpHeard = now;
			c->udpHasLocal = hasLocal;
			c->udpIfindex = ifindex;
			c->udpLocal6 = local6;
			c->udpLocal4 = local4;
		}
		else
		{
			if(token != udpToken_ || !(c = hostConn()))
				continue;
			udpHeard_ = now;
		}
		switch(kind)
		{
			case uPing:
				if(role_ == Role::host && body.size() >= 9 && (body[8] & 1))
					c->udpConfirmed = now;
				sendUdp(*c, uPong, role_ == Role::host ? 0 : selfId_, body);
				break;
			case uPong:
			{
				Reader pr{body};
				auto t = pr.u64();
				auto us = nowMicros();
				if(pr.ok && us >= t)
					c->addRtt(int(std::min<uint64_t>((us - t) / 1000, 9999)));
				break;
			}
			case uVoice:
			{
				if(body.empty())
					break;
				udpVoiceIn++;
				if(role_ == Role::host)
				{
					c->lastVoice = now;
					broadcastVoice(c->peerId, body, c->peerId);
					voiceOut.emplace_back(c->peerId, std::vector<uint8_t>(body.begin(), body.end()));
				}
				else
				{
					if(from == 0)
						c->lastVoice = now;
					for(auto &p : peerList)
					{
						if(p.id == from && from)
							p.talking = true;
					}
					voiceOut.emplace_back(from, std::vector<uint8_t>(body.begin(), body.end()));
				}
				break;
			}
			case uInputs:
			{
				if(role_ == Role::host)
				{
					if(!c->synced || !synced || storeInputBatch(body, c->slot) < 0)
						break;
					// on to the others the same way, TCP brings them its copy too
					for(auto &[h, o] : conns)
					{
						if(o.get() != c && o->kind == kPeer && o->hello && o->synced && !o->dead && udpUp(*o))
							sendUdp(*o, uInputs, c->peerId, body);
					}
				}
				else
				{
					storeInputBatch(body, -2);
				}
				break;
			}
		}
	}
}

// keys sent again with every UDP packet: the frames not had yet, in order (a gap waits for
// the next packet or TCP's copy); mustBeSlot is the sender's own slot at the host, -2 at a client
int Core::storeInputBatch(std::span<const uint8_t> body, int mustBeSlot)
{
	Reader r{body};
	auto e = r.u32();
	int slot = r.u8();
	auto first = r.u32();
	int count = r.u8();
	if(!r.ok || e != epoch || slot >= maxSlots || !(activeMask & (1 << slot)))
		return -1;
	if(mustBeSlot == -2 ? (slot == localSlot_ || (!synced && !pendingSync)) : slot != mustBeSlot)
		return -1;
	for(int i = 0; i < count; i++)
	{
		int n = r.u8();
		std::vector<InputEvent> evs;
		evs.reserve(n);
		for(int k = 0; k < n; k++)
			evs.push_back(r.event());
		if(!r.ok)
			break;
		uint32_t f = first + i;
		if(f < queueNext[slot])
			continue;
		if(f > queueNext[slot])
			break;
		queues[slot].push_back({f, std::move(evs)});
		queueNext[slot] = f + 1;
		udpInputsIn++;
	}
	return slot;
}

// this side's last few frames of keys, to whoever the UDP way works with
void Core::sendInputBatch()
{
	if(udpFd < 0 || sentInputs.empty() || localSlot_ < 0)
		return;
	Writer w;
	w.u32(epoch);
	w.u8(localSlot_);
	w.u32(sentInputs.front().frame);
	w.u8(sentInputs.size());
	for(auto &fi : sentInputs)
	{
		auto n = std::min(fi.events.size(), size_t(255));
		w.u8(n);
		for(size_t k = 0; k < n; k++)
			w.event(fi.events[k]);
	}
	if(role_ == Role::host)
	{
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && c->hello && c->synced && !c->dead && udpUp(*c))
				sendUdp(*c, uInputs, 0, w.b);
		}
	}
	else if(auto c = hostConn(); c && udpUp(*c))
	{
		sendUdp(*c, uInputs, selfId_, w.b);
	}
}

void Core::setTalking(bool on)
{
	std::scoped_lock l{m};
	talking_ = on;
}

void Core::setGame(GameInfo g)
{
	{
		std::scoped_lock l{m};
		bool changed = !(g == myGame);
		myGame = std::move(g);
		if(role_ == Role::host)
		{
			if(!changed)
				return;
			// another game: what was being sent is no use now
			gameFile_.reset();
			gameFileName_.clear();
			fileWaiters.clear();
			for(auto &[h, c] : conns)
			{
				c->ready = false;
				c->synced = false;
				c->fileData.reset();
			}
			dropSync();
			sendGameInfo();
			post(EventType::status);
		}
		else if(role_ == Role::client)
		{
			updateReady();
		}
	}
	wake();
}

void Core::setForceReady(bool on)
{
	{
		std::scoped_lock l{m};
		forceReady_ = on;
		if(role_ == Role::client)
			updateReady();
	}
	wake();
}

void Core::requestResync()
{
	{
		std::scoped_lock l{m};
		if(role_ == Role::host)
		{
			resyncWanted = true;
		}
		else if(auto c = hostConn())
		{
			queueSend(*c, mResyncRequest, {});
		}
		desyncStreak = 0;
	}
	wake();
}

void Core::notifyStateChanged()
{
	std::scoped_lock l{m};
	if(role_ == Role::host && synced)
		resyncWanted = true;
}

bool Core::allowsLocalStateChange() const
{
	std::scoped_lock l{m};
	return !(role_ == Role::client && (synced || pendingSync));
}

void Core::notifyInputCleared()
{
	inputCleared = true;
}

void Core::releaseLocalKeys()
{
	bool sendReleases;
	{
		std::scoped_lock l{m};
		sendReleases = synced && localSlot_ >= 0 && (activeMask & (1 << localSlot_));
	}
	std::scoped_lock l{inputMutex};
	if(sendReleases)
	{
		for(auto &k : localHeld)
			localPending.push_back({k.code, k.flags, 0, k.meta});
	}
	localHeld.clear();
}

bool Core::captureInput(InputEvent e)
{
	{
		std::scoped_lock l{inputMutex};
		trackHeld(localHeld, e);
	}
	bool inPlay, hasSlot;
	{
		std::scoped_lock l{m};
		inPlay = synced;
		hasSlot = localSlot_ >= 0 && (activeMask & (1 << localSlot_));
	}
	if(!inPlay)
		return false;
	if(hasSlot)
	{
		std::scoped_lock l{inputMutex};
		localPending.push_back(e);
	}
	return true; // spectators' keys go nowhere
}

// connections

Core::Conn *Core::addConn(int fd, int kind)
{
	auto c = std::make_unique<Conn>();
	c->handle = nextHandle++;
	c->fd = fd;
	c->kind = kind;
	c->created = c->lastRecv = Clock::now();
	auto ptr = c.get();
	conns[c->handle] = std::move(c);
	return ptr;
}

Core::Conn *Core::peerConn(int peerId) const
{
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && c->hello && c->peerId == peerId && !c->dead)
			return c.get();
	}
	return nullptr;
}

Core::Conn *Core::hostConn() const
{
	if(role_ != Role::client)
		return nullptr;
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && !c->dead && !c->connecting && !c->lineMode)
			return c.get();
	}
	return nullptr;
}

void Core::closeConn(Conn &c, const std::string &reason)
{
	if(c.dead)
		return;
	c.dead = true;
	c.deadReason = reason;
}

void Core::queueSend(Conn &c, uint8_t type, std::span<const uint8_t> payload)
{
	if(c.dead)
		return;
	if(c.outPos > 256 * 1024 && c.outPos * 2 > c.out.size())
	{
		c.out.erase(c.out.begin(), c.out.begin() + c.outPos);
		c.outPos = 0;
	}
	uint32_t len = payload.size() + 1;
	uint8_t hdr[5]{uint8_t(len), uint8_t(len >> 8), uint8_t(len >> 16), uint8_t(len >> 24), type};
	c.out.insert(c.out.end(), hdr, hdr + 5);
	c.out.insert(c.out.end(), payload.begin(), payload.end());
}

void Core::broadcast(uint8_t type, std::span<const uint8_t> payload, int exceptId, bool syncedOnly)
{
	for(auto &[h, c] : conns)
	{
		if(c->kind != kPeer || !c->hello || c->dead || c->peerId == exceptId)
			continue;
		if(syncedOnly && !c->synced)
			continue;
		queueSend(*c, type, payload);
	}
}

bool Core::connectTo(const std::string &host, uint16_t port, int kind, std::string &err)
{
	auto addrs = resolve(host, port, SOCK_STREAM, err);
	if(addrs.empty())
		return false;
	return connectToAddrs(std::move(addrs), kind, host, err);
}

bool Core::connectToAddrs(std::vector<sockaddr_storage> addrs, int kind, const std::string &name, std::string &err, bool reverse)
{
	auto c = addConn(-1, kind);
	c->reverse = reverse;
	if(reverse)
		c->localPort = port_;
	c->connecting = true;
	c->addrs = std::move(addrs);
	c->addrIdx = size_t(-1);
	if(tryNextAddress(*c))
		return true;
	conns.erase(c->handle);
	err = std::format("无法连接到 {}", name);
	return false;
}

bool Core::hasAltNetwork() const
{
	return config.altNetwork.ready && config.altNetwork.bind;
}

// a non-blocking connect started, the default way or through config.altNetwork; -1 if it can't
int Core::openSocketTo(const sockaddr_storage &a, bool alt, uint16_t localPort, const sockaddr_storage *localAddr)
{
	int fd = socket(a.ss_family, SOCK_STREAM, 0);
	if(fd < 0)
		return -1;
	setNonBlocking(fd);
	setTcpOptions(fd);
	if(localPort || localAddr)
	{
		// from the room's own port: the other side's knocking is to it (and from one
		// address of this side's: what the other side's network lets back in)
		reusePort(fd);
		sockaddr_storage local{};
		if(localAddr && localAddr->ss_family == a.ss_family)
			local = *localAddr;
		socklen_t len;
		if(a.ss_family == AF_INET6)
		{
			auto &l6 = (sockaddr_in6&)local;
			l6.sin6_family = AF_INET6;
			l6.sin6_port = htons(localPort);
			len = sizeof(sockaddr_in6);
		}
		else
		{
			auto &l4 = (sockaddr_in&)local;
			l4.sin_family = AF_INET;
			l4.sin_port = htons(localPort);
			len = sizeof(sockaddr_in);
		}
		if(bind(fd, (sockaddr*)&local, len) != 0 && localAddr)
		{
			::close(fd); // that address is gone
			return -1;
		}
	}
	auto &bind = alt ? config.altNetwork.bind : config.bindDefault;
	if((bind && !bind(fd)) || (::connect(fd, (sockaddr*)&a, addrLen(a)) != 0 && errno != EINPROGRESS))
	{
		::close(fd);
		return -1;
	}
	return fd;
}

// the connection's next address after one that failed or didn't answer: all of
// them the default way, then all of them again through config.altNetwork
bool Core::tryNextAddress(Conn &c)
{
	while(true)
	{
		while(++c.addrIdx < c.addrs.size())
		{
			int fd = openSocketTo(c.addrs[c.addrIdx], c.altPass, c.localPort);
			if(fd < 0)
				continue;
			if(c.fd >= 0)
				::close(c.fd);
			c.fd = fd;
			c.attemptStart = Clock::now();
			return true;
		}
		if(c.altPass || !hasAltNetwork() || c.addrs.empty())
			return false;
		c.altPass = true;
		c.addrIdx = size_t(-1);
		post(EventType::notice, std::format("连不上，改用{}试试…", config.altNetwork.name));
		if(!config.altNetwork.ready())
		{
			// it takes a moment to come up
			if(c.fd >= 0)
				::close(c.fd);
			c.fd = -1;
			c.waitingAlt = true;
			c.altWaitStart = Clock::now();
			post(EventType::status);
			return true;
		}
	}
}

void Core::checkAltWait(Conn &c, Clock::time_point now)
{
	if(config.altNetwork.ready())
	{
		c.waitingAlt = false;
		c.addrIdx = size_t(-1);
		if(!tryNextAddress(c))
			closeConn(c, std::format("通过{}也连不上，请检查地址", config.altNetwork.name));
	}
	else if(now - c.altWaitStart > std::chrono::seconds{config.altNetwork.waitSecs})
	{
		closeConn(c, std::format("连不上，{}也没有打开（请打开手机的移动数据）", config.altNetwork.name));
	}
}

bool Core::viaAltNetwork() const
{
	std::scoped_lock l{m};
	return viaAlt_;
}

void Core::acceptClient(int listenFd)
{
	while(true)
	{
		int fd = ::accept(listenFd, nullptr, nullptr);
		if(fd < 0)
			return;
		setNonBlocking(fd);
		setTcpOptions(fd);
		auto c = addConn(fd, kPeer);
		if(role_ == Role::host)
			c->via = "直连";
		if(role_ == Role::client)
		{
			// the host connecting to this side: it's the one connection, say hello like
			// a joiner does
			if(hostConn() != c)
			{
				closeConn(*c, "");
				continue;
			}
			c->via = via_ = "房主连过来";
			sendHello(*c);
			knockTargets.clear();
			for(auto &[oh, o] : conns)
			{
				if(o.get() != c && o->knock)
					closeConn(*o, "");
			}
			post(EventType::notice, "房主连过来了");
		}
	}
}

void Core::sendHello(Conn &c)
{
	reachedHost_ = true;
	Writer w;
	w.u16(protocolVersion);
	w.str(config.app);
	w.str(config.nickname);
	queueSend(c, mHello, w.b);
}

// this side's addresses to punch from: the internet IPv6 ones (a phone has several, and
// its network only lets back in what answers what went out from that very address)
static std::vector<sockaddr_storage> punchSources(const std::vector<std::string> &addrs)
{
	std::vector<sockaddr_storage> out;
	for(auto a : addrs)
	{
		if(a.starts_with('['))
			a = a.substr(1, a.find(']') - 1);
		if(auto pct = a.find('%'); pct != std::string::npos)
			a.resize(pct);
		sockaddr_in6 s6{};
		s6.sin6_family = AF_INET6;
		if(inet_pton(AF_INET6, a.c_str(), &s6.sin6_addr) != 1 || (s6.sin6_addr.s6_addr[0] & 0xE0) != 0x20)
			continue;
		sockaddr_storage ss{};
		std::memcpy(&ss, &s6, sizeof(s6));
		if(std::ranges::none_of(out, [&](auto &o){ return std::memcmp(&o, &ss, sizeof(ss)) == 0; }))
			out.push_back(ss);
	}
	return out;
}

// every way to try: each address of the other side from any address of this side's, from
// each of this side's of the same family, and through config.altNetwork
static void punchPairs(const std::vector<sockaddr_storage> &targets, const std::vector<sockaddr_storage> &locals, bool alt,
	std::vector<sockaddr_storage> &outTargets, std::vector<sockaddr_storage> &outLocals, std::vector<uint8_t> &outAlt)
{
	outTargets.clear();
	outLocals.clear();
	outAlt.clear();
	auto add = [&](const sockaddr_storage &t, const sockaddr_storage &l, bool viaAlt)
	{
		outTargets.push_back(t);
		outLocals.push_back(l);
		outAlt.push_back(viaAlt);
	};
	for(auto &t : targets)
	{
		add(t, {}, false);
		for(auto &l : locals)
		{
			if(l.ss_family == t.ss_family)
				add(t, l, false);
		}
		if(alt)
			add(t, {}, true);
	}
}

bool Core::startClientListen(uint16_t port, std::string &err, const std::vector<std::string> &knock,
	const std::vector<std::string> &localAddrs)
{
	reachedHost_ = false;
	std::vector<sockaddr_storage> targets;
	for(auto &addr : knock)
	{
		std::string host;
		uint16_t hostPort;
		if(!parseHostPort(addr, defaultPort, host, hostPort))
			continue;
		std::string resolveErr;
		auto r = resolve(host, hostPort, SOCK_STREAM, resolveErr);
		targets.insert(targets.end(), r.begin(), r.end());
	}
	if(!startCommon(Role::client, err))
		return false;
	int fd = socket(AF_INET6, SOCK_STREAM, 0);
	bool bound = false;
	int zero = 0;
	if(fd >= 0)
	{
		reusePort(fd);
		setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
		sockaddr_in6 a{};
		a.sin6_family = AF_INET6;
		a.sin6_addr = in6addr_any;
		a.sin6_port = htons(port);
		bound = bind(fd, (sockaddr*)&a, sizeof(a)) == 0 && listen(fd, 2) == 0;
		if(!bound)
			::close(fd);
	}
	if(!bound)
	{
		fd = socket(AF_INET, SOCK_STREAM, 0);
		if(fd >= 0)
			reusePort(fd);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		a.sin_port = htons(port);
		if(fd < 0 || bind(fd, (sockaddr*)&a, sizeof(a)) != 0 || listen(fd, 2) != 0)
		{
			if(fd >= 0)
				::close(fd);
			err = std::format("端口 {} 已被占用，请换一个端口", port);
			stop();
			return false;
		}
	}
	setNonBlocking(fd);
	bool v6{};
	int udp = openPunchUdp(port, v6);
	{
		std::scoped_lock l{m};
		listenFds.push_back(fd);
		listening_ = true;
		listenStart = Clock::now();
		port_ = port;
		auto locals = punchSources(localAddrs);
		punchPairs(targets, locals, hasAltNetwork(), knockTargets, knockLocals, knockAlt);
		knockNext.assign(knockTargets.size(), Clock::now());
		punchFd = udp;
		punchV6 = v6;
		punchTargets = std::move(targets);
		punchLocals = std::move(locals);
		punchStart = Clock::now();
		punchUntil = punchStart + 10min;
		lastPunch = {};
		punchHeard = false;
		punchTcpTries = punchUdpSent = 0;
	}
	running = true;
	netThread = std::thread{[this]{ netLoop(); }};
	return true;
}

bool Core::waitingForHost() const
{
	std::scoped_lock l{m};
	return listening_ && !hostConn();
}

bool Core::connectToJoiner(const std::vector<std::string> &addrs, std::string &err, const std::vector<std::string> &localAddrs)
{
	std::vector<sockaddr_storage> list;
	std::string name;
	for(auto &addr : addrs)
	{
		std::string host;
		uint16_t port;
		if(!parseHostPort(addr, defaultPort, host, port))
			continue;
		std::string resolveErr;
		auto r = resolve(host, port, SOCK_STREAM, resolveErr);
		list.insert(list.end(), r.begin(), r.end());
		if(name.empty())
			name = host;
	}
	if(list.empty())
	{
		err = "好友的消息里没有地址";
		return false;
	}
	{
		std::scoped_lock l{m};
		if(role_ != Role::host || phase_ != Phase::open)
		{
			err = "先创建房间";
			return false;
		}
		// its knocking got in already
		for(auto &[h, c] : conns)
		{
			sockaddr_storage peer{};
			socklen_t len = sizeof(peer);
			if(c->kind == kPeer && c->hello && !c->dead && c->fd >= 0 && getpeername(c->fd, (sockaddr*)&peer, &len) == 0 &&
				std::ranges::any_of(list, [&](auto &a){ return sameHost(a, peer); }))
			{
				post(EventType::notice, std::format("{} 已经进来了", c->name));
				return true;
			}
		}
		// every way at once, again and again for a while: see reverseKnock() and punch()
		auto locals = punchSources(localAddrs);
		punchPairs(list, locals, hasAltNetwork(), revTargets, revLocals, revAlt);
		auto now = Clock::now();
		revNext.assign(revTargets.size(), now);
		punchTargets = std::move(list);
		punchLocals = std::move(locals);
		punchStart = now;
		punchUntil = now + 45s;
		lastPunch = {};
		punchHeard = false;
		punchTcpTries = punchUdpSent = 0;
		revRefused = 0;
	}
	wake();
	return true;
}

// the client's address for the host's first UDP: it sends from the port it connected from
// when it connected from the room's (a joiner knocking), else its UDP's own soon replaces it
void Core::prefillUdp(Conn &c)
{
	sockaddr_storage peer{};
	socklen_t len = sizeof(peer);
	if(c.udpAddrLen || c.fd < 0 || getpeername(c.fd, (sockaddr*)&peer, &len) != 0)
		return;
	if(peer.ss_family == AF_INET && udpV6)
	{
		auto &v4 = (sockaddr_in&)peer;
		sockaddr_in6 m6{};
		m6.sin6_family = AF_INET6;
		m6.sin6_port = v4.sin_port;
		m6.sin6_addr.s6_addr[10] = m6.sin6_addr.s6_addr[11] = 0xFF;
		std::memcpy(&m6.sin6_addr.s6_addr[12], &v4.sin_addr, 4);
		std::memcpy(&c.udpAddr, &m6, sizeof(m6));
		c.udpAddrLen = sizeof(m6);
	}
	else
	{
		c.udpAddr = peer;
		c.udpAddrLen = len;
	}
}

// waiting for the host to connect: knock at its addresses from the listening port, each
// again a moment after it fails
void Core::knockHost(Clock::time_point now)
{
	if(role_ != Role::client || !listening_ || knockTargets.empty())
		return;
	if(hostConn())
	{
		knockTargets.clear();
		return;
	}
	for(size_t i = 0; i < knockTargets.size(); i++)
	{
		if(now < knockNext[i] || std::ranges::any_of(conns, [&](auto &e){ return e.second->knock && !e.second->stream && e.second->knockIdx == i && !e.second->dead; }))
			continue;
		knockNext[i] = now + 1s;
		if(!config.tcpPunch)
			continue;
		int fd = openSocketTo(knockTargets[i], knockAlt[i], port_, knockLocals[i].ss_family ? &knockLocals[i] : nullptr);
		if(fd < 0)
			continue;
		punchTcpTries++;
		auto c = addConn(fd, kPeer);
		c->altPass = knockAlt[i];
		c->knock = true;
		c->knockIdx = i;
		c->connecting = true;
		c->addrs = {knockTargets[i]};
		c->addrIdx = 0;
		c->localPort = port_;
		c->attemptStart = now;
	}
}

// UDP on the listening port of a joiner waiting for the host, both IPv6 and IPv4 when it
// can, noting where datagrams came in (to answer from that address)
int Core::openPunchUdp(uint16_t port, bool &v6)
{
	int one = 1, zero = 0;
	int fd = socket(AF_INET6, SOCK_DGRAM, 0);
	if(fd >= 0)
	{
		setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
		setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &one, sizeof(one));
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)); // the UDP next to TCP binds here later
		sockaddr_in6 a{};
		a.sin6_family = AF_INET6;
		a.sin6_port = htons(port);
		if(bind(fd, (sockaddr*)&a, sizeof(a)) == 0)
		{
			setNonBlocking(fd);
			v6 = true;
			return fd;
		}
		::close(fd);
	}
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if(fd < 0)
		return -1;
	setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &one, sizeof(one));
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	if(bind(fd, (sockaddr*)&a, sizeof(a)) != 0)
	{
		::close(fd);
		return -1;
	}
	setNonBlocking(fd);
	v6 = false;
	return fd;
}

// a datagram from one of this side's addresses (or the system's choice), on an IPv6 socket
// IPv4 goes as a mapped address
void Core::sendFrom(int fd, sockaddr_storage dst, const PathLocal &local, std::span<const uint8_t> data)
{
	bool v6 = fd == udpFd ? udpV6 : punchV6;
	if(v6 && dst.ss_family == AF_INET)
	{
		auto v4 = (sockaddr_in&)dst;
		sockaddr_in6 m6{};
		m6.sin6_family = AF_INET6;
		m6.sin6_port = v4.sin_port;
		m6.sin6_addr.s6_addr[10] = m6.sin6_addr.s6_addr[11] = 0xFF;
		std::memcpy(&m6.sin6_addr.s6_addr[12], &v4.sin_addr, 4);
		dst = {};
		std::memcpy(&dst, &m6, sizeof(m6));
	}
	else if(!v6 && dst.ss_family == AF_INET6)
	{
		return; // an IPv4 only socket
	}
	iovec iov{(void*)data.data(), data.size()};
	msghdr msg{};
	msg.msg_name = &dst;
	msg.msg_namelen = dst.ss_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;
	alignas(cmsghdr) uint8_t ctl[CMSG_SPACE(sizeof(Pktinfo6))]{};
	if(local.has)
	{
		msg.msg_control = ctl;
		auto cm = (cmsghdr*)ctl;
		if(v6)
		{
			msg.msg_controllen = CMSG_SPACE(sizeof(Pktinfo6));
			cm->cmsg_level = IPPROTO_IPV6;
			cm->cmsg_type = IPV6_PKTINFO;
			cm->cmsg_len = CMSG_LEN(sizeof(Pktinfo6));
			Pktinfo6 pi{local.a6, unsigned(local.ifindex)};
			std::memcpy(CMSG_DATA(cm), &pi, sizeof(pi));
		}
		else
		{
			msg.msg_controllen = CMSG_SPACE(sizeof(Pktinfo4));
			cm->cmsg_level = IPPROTO_IP;
			cm->cmsg_type = IP_PKTINFO;
			cm->cmsg_len = CMSG_LEN(sizeof(Pktinfo4));
			Pktinfo4 pi{local.ifindex, local.a4, {}};
			std::memcpy(CMSG_DATA(cm), &pi, sizeof(pi));
		}
	}
	if(::sendmsg(fd, &msg, MSG_DONTWAIT) < 0 && local.has && msg.msg_control)
	{
		msg.msg_control = nullptr; // that address is gone: the system's choice
		msg.msg_controllen = 0;
		::sendmsg(fd, &msg, MSG_DONTWAIT);
	}
}

void Core::sendPunch(int fd, const sockaddr_storage &dst, const PathLocal &local, bool heard)
{
	Writer w;
	w.u8(uPunch);
	w.u32(punchMagic);
	w.u8(role_ == Role::host ? 0 : 1);
	w.u8(heard);
	sendFrom(fd, dst, local, w.b);
	punchUdpSent++;
}

static bool punchingNow(Role role, bool listening, bool haveHost, bool revActive)
{
	return role == Role::client ? listening && !haveHost : revActive;
}

// UDP back and forth with the other side: each side's going out opens its own network for
// the other's coming in (the same addresses and ports both ways)
void Core::punch(Clock::time_point now)
{
	int fd = role_ == Role::client ? punchFd : udpFd;
	bool active = punchingNow(role_, listening_, hostConn(), !revTargets.empty() || (role_ == Role::host && now < punchUntil));
	if(role_ == Role::client && !active && punchFd >= 0 && hostConn() && !hostConn()->stream)
	{
		// in over TCP: the UDP next to it has its own socket
		::close(punchFd);
		punchFd = -1;
	}
	if(!active || fd < 0 || punchTargets.empty() || now >= punchUntil)
		return;
	auto elapsed = now - punchStart;
	auto interval = elapsed < 15s ? 200ms : elapsed < 60s ? 500ms : 1500ms;
	if(now - lastPunch < interval)
		return;
	lastPunch = now;
	for(auto &t : punchTargets)
	{
		sendPunch(fd, t, {}, punchHeard);
		for(auto &l : punchLocals)
		{
			if(l.ss_family != AF_INET6 || t.ss_family != AF_INET6)
				continue;
			PathLocal from{.has = true};
			from.a6 = ((const sockaddr_in6&)l).sin6_addr;
			sendPunch(fd, t, from, punchHeard);
		}
	}
	// the way the other side's punch came in, answered from where it arrived
	if(punchHeard && punchPeerLen)
		sendPunch(fd, punchPeer, punchLocal, true);
}

void Core::handlePunchPacket(int fd, const sockaddr_storage &src, const PathLocal &local, std::span<const uint8_t> pkt)
{
	auto now = Clock::now();
	Reader r{pkt};
	auto kind = r.u8();
	if(kind == uPunch)
	{
		auto magic = r.u32();
		int from = r.u8();
		int heard = r.u8();
		if(!r.ok || magic != punchMagic || (role_ == Role::host) != (from == 1))
			return;
		bool wanted = role_ == Role::client ? listening_ : now < punchUntil;
		if(!wanted)
			return;
		if(!punchHeard)
		{
			punchHeardAt = now;
			post(EventType::status);
		}
		punchHeard = true;
		punchPeer = src;
		punchPeerLen = src.ss_family == AF_INET6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
		punchLocal = local;
		if(!heard)
			sendPunch(fd, src, local, true); // at once: it's this side's network opening for them
		return;
	}
	auto id = r.u32();
	auto rest = r.rest();
	if(!r.ok || !id || rest.empty())
		return;
	Conn *c{};
	for(auto &[h, o] : conns)
	{
		if(o->stream && o->streamId == id && !o->dead)
			c = o.get();
	}
	uint8_t t = rest[0];
	if(t == ctlSyn)
	{
		// a joiner whose UDP got through: its session over it (it says hello like over TCP)
		if(role_ != Role::host || phase_ != Phase::open)
			return;
		if(!c)
		{
			c = addConn(-1, kPeer);
			c->stream = std::make_unique<UdpStream>();
			c->streamId = id;
			c->via = "UDP 打洞";
			post(EventType::notice, "好友的 UDP 打洞成功，等他进来…");
		}
		c->streamFd = fd;
		c->streamPeer = src;
		c->streamLocal = local;
		c->lastRecv = now;
		sendStreamCtl(*c, ctlSynAck);
		return;
	}
	if(!c)
		return;
	if(t == ctlSynAck)
	{
		if(role_ != Role::client || !c->connecting)
			return;
		if(auto h = hostConn(); h && h != c)
		{
			closeConn(*c, ""); // in over TCP meanwhile
			return;
		}
		c->connecting = false;
		c->knock = false;
		c->lastRecv = now;
		c->via = via_ = "UDP 打洞";
		knockTargets.clear();
		for(auto &[oh, o] : conns)
		{
			if(o.get() != c && o->knock)
				closeConn(*o, "");
		}
		post(EventType::notice, "打洞成功（UDP），连上房主了");
		sendHello(*c);
		handleWritable(*c);
		return;
	}
	if(t == ctlRst)
	{
		c->rstReceived = true;
		closeConn(*c, role_ == Role::client && !c->connecting ? "主机已关闭房间或断开了连接" : "");
		return;
	}
	if(t != UdpStream::tData && t != UdpStream::tAck)
		return;
	// a phone moving between networks: follow it
	c->streamFd = fd;
	c->streamPeer = src;
	c->streamLocal = local;
	std::vector<uint8_t> got;
	c->stream->receive(rest, now, got);
	c->lastRecv = now;
	if(!got.empty() && !c->connecting)
	{
		c->in.insert(c->in.end(), got.begin(), got.end());
		parseIn(*c);
	}
	if(!c->dead)
		handleWritable(*c); // the answers, and the ack
}

// a joiner hearing the host's UDP: unless TCP got through meanwhile, the session goes over it
void Core::openStream(Clock::time_point now)
{
	if(role_ != Role::client || !listening_ || punchFd < 0 || !punchHeard || hostConn())
		return;
	if(config.tcpPunch && now - punchHeardAt < 2s)
		return; // TCP's a moment more to get through
	Conn *c{};
	for(auto &[h, o] : conns)
	{
		if(o->stream && o->connecting && !o->dead)
			c = o.get();
	}
	if(!c)
	{
		static std::mt19937 rng{std::random_device{}()};
		c = addConn(-1, kPeer);
		c->stream = std::make_unique<UdpStream>();
		c->streamId = rng() | 1;
		c->connecting = true;
		c->knock = true; // quietly tried again
		c->attemptStart = now;
	}
	if(now - c->lastSyn < 250ms)
		return;
	c->lastSyn = now;
	c->streamFd = punchFd;
	c->streamPeer = punchPeer;
	c->streamLocal = punchLocal;
	sendStreamCtl(*c, ctlSyn);
}

void Core::sendStreamCtl(Conn &c, uint8_t ctl)
{
	if(c.streamFd < 0)
		return;
	Writer w;
	w.u8(uStream);
	w.u32(c.streamId);
	w.u8(ctl);
	sendFrom(c.streamFd, c.streamPeer, c.streamLocal, w.b);
}

void Core::pumpStream(Conn &c, Clock::time_point now)
{
	if(!c.stream || c.connecting || c.dead || c.streamFd < 0)
		return;
	c.stream->pump(now, [&](std::span<const uint8_t> p)
	{
		uint8_t buf[UdpStream::headerSize + UdpStream::mss + 8];
		buf[0] = uStream;
		buf[1] = c.streamId;
		buf[2] = c.streamId >> 8;
		buf[3] = c.streamId >> 16;
		buf[4] = c.streamId >> 24;
		std::memcpy(buf + 5, p.data(), p.size());
		sendFrom(c.streamFd, c.streamPeer, c.streamLocal, {buf, p.size() + 5});
	});
	if(c.stream->failed(now))
		closeConn(c, "网络连接中断");
	else if(c.closing && !c.stream->unacked())
		closeConn(c, c.deadReason.empty() ? "连接已关闭" : c.deadReason);
}

// host: connecting out to a joiner that couldn't get in, every way, again every 2s
void Core::reverseKnock(Clock::time_point now)
{
	if(role_ != Role::host || (revTargets.empty() && punchTargets.empty()))
		return;
	// the joiner got in (any way, its own knocking too): done
	if(std::ranges::any_of(conns, [&](auto &e){ auto &c = *e.second; return !c.dead && c.hello && c.created >= punchStart; }))
	{
		stopPunching();
		return;
	}
	if(now >= punchUntil)
	{
		bool inProgress = std::ranges::any_of(conns, [&](auto &e){ auto &c = *e.second; return !c.dead && c.created >= punchStart &&
			c.kind == kPeer && !c.connecting; });
		if(!inProgress)
			post(EventType::notice, std::format("连不上好友：试了 {} 次 TCP、发了 {} 个 UDP 包{}，都没打通", punchTcpTries, punchUdpSent,
				punchHeard ? "（收到过对方的 UDP）" : "（没收到过对方的任何数据）"));
		stopPunching();
		return;
	}
	// its address answers there's nothing on the port, again and again: it isn't waiting
	if(revRefused >= 3 * int(std::max<size_t>(revTargets.size(), 1)) && !punchHeard)
	{
		post(EventType::notice, "连不上好友：对方没有在等（他要先点「请房主连我」）");
		stopPunching();
		return;
	}
	if(!config.tcpPunch)
		return;
	for(size_t i = 0; i < revTargets.size(); i++)
	{
		if(now < revNext[i] || std::ranges::any_of(conns, [&](auto &e){ return e.second->revKnock && e.second->revIdx == i && !e.second->dead; }))
			continue;
		revNext[i] = now + 2s;
		int fd = openSocketTo(revTargets[i], revAlt[i], port_, revLocals[i].ss_family ? &revLocals[i] : nullptr);
		if(fd < 0)
			continue;
		punchTcpTries++;
		auto c = addConn(fd, kPeer);
		c->reverse = true;
		c->revKnock = true;
		c->revIdx = i;
		c->altPass = revAlt[i];
		c->connecting = true;
		c->addrs = {revTargets[i]};
		c->addrIdx = 0;
		c->localPort = port_;
		c->attemptStart = now;
	}
}

void Core::stopPunching()
{
	revTargets.clear();
	revLocals.clear();
	revAlt.clear();
	revNext.clear();
	punchTargets.clear();
	punchUntil = {};
	for(auto &[h, c] : conns)
	{
		if(c->revKnock && c->connecting)
			closeConn(*c, "");
	}
}

Core::PunchStatus Core::punchStatus() const
{
	std::scoped_lock l{m};
	auto now = Clock::now();
	PunchStatus st;
	st.active = role_ == Role::client ? listening_ && !hostConn() : !punchTargets.empty() && now < punchUntil;
	st.tcpTries = punchTcpTries;
	st.udpSent = punchUdpSent;
	st.udpHeard = punchHeard;
	st.secs = punchStart == Clock::time_point{} ? 0 : int(std::chrono::duration_cast<std::chrono::seconds>(now - punchStart).count());
	return st;
}

std::string Core::connectedVia() const
{
	std::scoped_lock l{m};
	if(role_ == Role::client)
		return via_;
	const Conn *last{};
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && c->hello && !c->dead && (!last || c->created > last->created))
			last = c.get();
	}
	return last ? last->via : std::string{};
}

void Core::handleWritable(Conn &c)
{
	if(c.stream)
	{
		if(c.outPos < c.out.size())
			c.stream->write({c.out.data() + c.outPos, c.out.size() - c.outPos});
		c.out.clear();
		c.outPos = 0;
		pumpStream(c, Clock::now());
		return;
	}
	while(c.outPos < c.out.size())
	{
		auto r = ::send(c.fd, c.out.data() + c.outPos, c.out.size() - c.outPos, MSG_NOSIGNAL);
		if(r < 0)
		{
			if(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
				return;
			closeConn(c, "网络连接中断");
			return;
		}
		c.outPos += r;
	}
	c.out.clear();
	c.outPos = 0;
	if(c.closing)
		closeConn(c, c.deadReason.empty() ? "连接已关闭" : c.deadReason);
}

void Core::handleReadable(Conn &c)
{
	uint8_t buf[65536];
	// what arrived before the connection closed is still read (a reject's reason…)
	const char *closedReason{};
	for(int reads = 0; reads < 64; reads++)
	{
		auto r = ::recv(c.fd, buf, sizeof(buf), 0);
		if(r == 0)
		{
			closedReason = c.kind == kPeer && role_ == Role::client ? "主机已关闭房间或断开了连接" : "对方断开了连接";
			break;
		}
		if(r < 0)
		{
			if(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
				break;
			closedReason = "网络连接中断";
			break;
		}
		c.in.insert(c.in.end(), buf, buf + r);
		c.lastRecv = Clock::now();
		if(c.in.size() > maxMessageSize + 16)
			break;
	}
	parseIn(c);
	if(closedReason)
		closeConn(c, closedReason);
}

// the messages that have arrived whole
void Core::parseIn(Conn &c)
{
	size_t pos = 0;
	while(!c.dead && pos < c.in.size())
	{
		if(c.lineMode)
		{
			auto nl = std::find(c.in.begin() + pos, c.in.end(), uint8_t('\n'));
			if(nl == c.in.end())
			{
				if(c.in.size() - pos > 512)
					closeConn(c, "中转服务器返回了无效数据");
				break;
			}
			std::string line{(const char*)c.in.data() + pos, size_t(nl - (c.in.begin() + pos))};
			if(!line.empty() && line.back() == '\r')
				line.pop_back();
			pos = (nl - c.in.begin()) + 1;
			if(!handleRelayLine(c, line))
				break;
			continue;
		}
		if(c.in.size() - pos < 5)
			break;
		uint32_t len = c.in[pos] | uint32_t(c.in[pos + 1]) << 8 | uint32_t(c.in[pos + 2]) << 16 | uint32_t(c.in[pos + 3]) << 24;
		if(len == 0 || len > maxMessageSize)
		{
			closeConn(c, "收到无效数据，可能不是联机房间");
			break;
		}
		if(c.in.size() - pos < 4 + size_t(len))
			break;
		uint8_t type = c.in[pos + 4];
		std::span<const uint8_t> payload{c.in.data() + pos + 5, len - 1};
		pos += 4 + len;
		handleMessage(c, type, payload);
	}
	if(pos)
		c.in.erase(c.in.begin(), c.in.begin() + std::min(pos, c.in.size()));
}

bool Core::handleRelayLine(Conn &c, const std::string &line)
{
	auto rest = [&](std::string_view cmd) { return line.size() > cmd.size() ? line.substr(cmd.size() + 1) : std::string{}; };
	if(line.starts_with("ERR"))
	{
		auto msg = relayErrorText(rest("ERR"));
		if(c.kind != kRelayAccept)
		{
			post(EventType::error, msg);
			phase_ = Phase::failed;
		}
		closeConn(c, msg);
		return false;
	}
	switch(c.kind)
	{
		case kRelayControl:
			if(line.starts_with("ROOM "))
			{
				roomCode_ = rest("ROOM");
				phase_ = Phase::open;
				post(EventType::status);
			}
			else if(line.starts_with("CONN "))
			{
				std::string err;
				if(connectTo(relayHost_, relayPort_, kRelayAccept, err))
				{
					// the newest connection is the one just made
					auto it = std::prev(conns.end());
					it->second->token = rest("CONN");
				}
			}
			return true;
		case kRelayAccept:
		case kRelayJoin:
			if(line == "OK")
			{
				c.lineMode = false;
				int wasKind = c.kind;
				c.kind = kPeer;
				c.lastRecv = Clock::now();
				if(wasKind == kRelayJoin)
				{
					Writer w;
					w.u16(protocolVersion);
					w.str(config.app);
					w.str(config.nickname);
					queueSend(c, mHello, w.b);
				}
				return true;
			}
			return true;
	}
	return true;
}

void Core::handleMessage(Conn &c, uint8_t type, std::span<const uint8_t> payload)
{
	if(type == mPing)
	{
		queueSend(c, mPong, payload);
		return;
	}
	if(type == mPong)
	{
		Reader r{payload};
		auto t = r.u64();
		if(r.ok)
		{
			auto now = nowMicros();
			if(now >= t)
			{
				int ms = std::min<uint64_t>((now - t) / 1000, 9999);
				if(udpUp(c))
					c.rttMs = ms; // UDP's pings measure the way the keys go
				else
					c.addRtt(ms);
			}
		}
		return;
	}
	if(role_ == Role::host)
		hostHandle(c, type, payload);
	else
		clientHandle(c, type, payload);
}

// host side

int Core::assignSlot() const
{
	int players = std::clamp(std::min(config.playerSeats, config.maxPlayers), 1, maxSlots);
	for(int s = 0; s < players; s++)
	{
		if(s == localSlot_)
			continue;
		bool used = false;
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && c->hello && !c->dead && c->slot == s)
				used = true;
		}
		if(!used)
			return s;
	}
	return -1;
}

// one way to a peer: half the slowest of the last few round trips (that already has
// how much it varies in it), and a little on top for how uneven it's been
static double oneWayMs(int rttMs, std::span<const int> recent)
{
	if(recent.empty())
		return std::max(rttMs, 0) / 2.;
	auto [lo, hi] = std::ranges::minmax(recent);
	return hi / 2. + (hi - lo) / 4.;
}

static int framesFor(double ms, double frameMs)
{
	frameMs = frameMs > 1 ? frameMs : 1000. / 60.;
	return std::clamp(1 + int(std::ceil((ms + 8.) / frameMs)), 2, 10);
}

// the delay everyone starts a sync with (the host decides)
int Core::computeDelay() const
{
	if(config.inputDelay > 0)
		return std::clamp(config.inputDelay, 1, 10);
	std::vector<double> ways;
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && c->hello && c->ready && !c->dead)
			ways.push_back(oneWayMs(c->rttMs, std::span{c->rtts.data(), c->rttCount}));
	}
	std::ranges::sort(ways, std::greater{});
	double worst = ways.empty() ? 0 : ways[0];
	if(ways.size() > 1)
		worst += ways[1]; // two clients talk through the host
	return framesFor(worst, config.frameMs);
}

// how far ahead this side's own keys should go out: each side decides for itself (the
// frame number goes with every key, everyone applies it on that frame)
int Core::targetDelay() const
{
	if(config.inputDelay > 0)
		return std::clamp(config.inputDelay, 1, 10);
	double worst = 0;
	if(role_ == Role::host)
	{
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && c->hello && c->synced && !c->dead)
				worst = std::max(worst, oneWayMs(c->rttMs, std::span{c->rtts.data(), c->rttCount}) +
					(udpUp(*c) ? 0. : config.frameMs)); // TCP alone: a lost packet waits to be sent again
		}
	}
	else if(auto c = hostConn())
	{
		worst = oneWayMs(c->rttMs, std::span{c->rtts.data(), c->rttCount}) + (udpUp(*c) ? 0. : config.frameMs);
		// the other players get them through the host
		int other = 0;
		for(auto &p : peerList)
		{
			if(!p.isHost && p.id != selfId_ && p.slot >= 0)
				other = std::max(other, int(p.rttMs));
		}
		worst += other / 2.;
	}
	return framesFor(worst, config.frameMs);
}

// up as soon as the network needs it, down a frame at a time once it's been calm
void Core::updateDelay(Clock::time_point now)
{
	if(!synced || localSlot_ < 0 || now - lastDelayCheck < 1s)
		return;
	lastDelayCheck = now;
	int t = targetDelay();
	if(t > wantDelay_)
	{
		wantDelay_ = t;
		lastDelayUp = now;
	}
	else if(t < wantDelay_ && now - lastDelayUp > 10s && now - lastDelayDown > 5s)
	{
		wantDelay_--;
		lastDelayDown = now;
	}
}

void Core::sendPeerList()
{
	if(role_ != Role::host)
		return;
	Writer w;
	int n = 1;
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && c->hello && !c->dead)
			n++;
	}
	auto now = Clock::now();
	w.u8(n);
	auto entry = [&](int id, int slot, bool ready, bool isHost, bool talking, int rtt, const std::string &name)
	{
		w.u8(id);
		w.u8(uint8_t(int8_t(slot)));
		w.u8((ready ? 1 : 0) | (isHost ? 2 : 0) | (talking ? 4 : 0));
		w.u16(uint16_t(int16_t(rtt)));
		w.str(name);
	};
	entry(0, localSlot_, myGame.hasGame, true, talking_, -1, config.nickname);
	for(auto &[h, c] : conns)
	{
		if(c->kind == kPeer && c->hello && !c->dead)
			entry(c->peerId, c->slot, c->ready, false, now - c->lastVoice < talkingHold, c->rttMs, c->name);
	}
	w.u8(std::clamp(std::min(config.playerSeats, config.maxPlayers), 1, maxSlots));
	broadcast(mPeerList, w.b);
	lastPeerList = now;
}

void Core::sendGameInfo(Conn *only)
{
	Writer w;
	w.u8(myGame.hasGame);
	w.str(myGame.system);
	w.str(myGame.contentName);
	w.str(myGame.fileName);
	if(only)
		queueSend(*only, mGameInfo, w.b);
	else
		broadcast(mGameInfo, w.b);
}

void Core::hostHandle(Conn &c, uint8_t type, std::span<const uint8_t> payload)
{
	Reader r{payload};
	if(!c.hello)
	{
		if(type != mHello)
		{
			closeConn(c, "无效的连接");
			return;
		}
		auto version = r.u16();
		auto app = r.str();
		auto nick = cleanText(r.str(), maxNameBytes);
		if(!r.ok)
		{
			closeConn(c, "无效的连接");
			return;
		}
		auto reject = [&](std::string_view why)
		{
			Writer w;
			w.str(why);
			queueSend(c, mReject, w.b);
			c.closing = true;
			c.deadReason = std::string{why};
		};
		if(version != protocolVersion)
			return reject("双方的模拟器版本不一致，请都更新到最新版本");
		if(app != config.app)
			return reject(std::format("对方用的是 {}，需要双方使用同一个模拟器", config.app));
		int peers = 1;
		for(auto &[h, o] : conns)
		{
			if(o->kind == kPeer && o->hello && !o->dead)
				peers++;
		}
		if(peers >= maxPeers)
			return reject("房间已满");
		if(nick.empty())
			nick = "玩家";
		c.hello = true;
		c.peerId = nextPeerId;
		nextPeerId = nextPeerId >= 250 ? 1 : nextPeerId + 1;
		c.name = nick;
		c.slot = assignSlot();
		{
			static std::mt19937 rng{std::random_device{}()};
			c.udpToken = rng() | 1;
		}
		prefillUdp(c);
		Writer w;
		w.u8(c.peerId);
		w.u8(uint8_t(int8_t(c.slot)));
		w.u32(udpFd >= 0 ? c.udpToken : 0); // 0: no UDP at this host
		w.u16(port_);                        // where its UDP is (a joiner it connected to can't tell)
		queueSend(c, mWelcome, w.b);
		sendPeerList();
		sendGameInfo(&c);
		post(EventType::notice, c.slot >= 0 ?
			std::format("{} 加入了房间（{}P）", c.name, c.slot + 1) :
			std::format("{} 加入了房间（观战）", c.name));
		post(EventType::status);
		return;
	}
	switch(type)
	{
		case mChat:
		{
			r.u8();
			auto text = cleanText(r.str(), maxChatBytes);
			if(!r.ok || text.empty())
				return;
			Writer w;
			w.u8(c.peerId);
			w.str(text);
			broadcast(mChat, w.b, c.peerId);
			post(EventType::chat, text, c.name, c.peerId);
			return;
		}
		case mVoice:
		{
			r.u8();
			auto data = r.rest();
			if(data.empty())
				return;
			c.lastVoice = Clock::now();
			broadcastVoice(c.peerId, data, c.peerId);
			voiceOut.emplace_back(c.peerId, std::vector<uint8_t>(data.begin(), data.end()));
			return;
		}
		case mReady:
		{
			bool ready = r.u8();
			if(!r.ok || ready == c.ready)
				return;
			c.ready = ready;
			if(ready && myGame.hasGame)
			{
				// someone just watching a game already going: only they get the state
				if(c.slot < 0 && synced)
				{
					if(std::ranges::find(spectatorJoins, c.peerId) == spectatorJoins.end())
						spectatorJoins.push_back(c.peerId);
				}
				else
				{
					resyncWanted = true;
				}
			}
			if(!ready && c.synced)
			{
				c.synced = false;
				resyncWanted = true;
			}
			sendPeerList();
			post(EventType::status);
			return;
		}
		case mSyncDone:
		{
			auto e = r.u32();
			auto h = r.u64();
			if(!r.ok || e != epoch)
				return;
			if(h != c.expectedSyncHash && hashChecks)
			{
				// the same state saves differently on each side, checking can't work
				hashChecks = false;
			}
			return;
		}
		case mSyncFailed:
		{
			auto e = r.u32();
			auto why = r.str();
			if(!r.ok || e != epoch)
				return;
			c.ready = false;
			if(c.synced)
			{
				c.synced = false;
				resyncWanted = true;
			}
			post(EventType::notice, std::format("{} 读取主机的游戏进度失败：{}", c.name, why));
			sendPeerList();
			return;
		}
		case mInput:
		{
			auto e = r.u32();
			int slot = r.u8();
			auto f = r.u32();
			int n = r.u8();
			std::vector<InputEvent> evs;
			evs.reserve(n);
			for(int i = 0; i < n; i++)
				evs.push_back(r.event());
			if(!r.ok || e != epoch || !synced || !c.synced || slot != c.slot || slot < 0 || slot >= maxSlots)
				return;
			if(!(activeMask & (1 << slot)))
				return;
			broadcast(mInput, payload, c.peerId, true);
			storeInput(slot, f, std::move(evs));
			return;
		}
		case mHash:
		{
			auto e = r.u32();
			auto f = r.u32();
			auto h = r.u64();
			if(!r.ok || e != epoch || !synced)
				return;
			peerHashes[{c.peerId, f}] = h;
			compareHashes();
			return;
		}
		case mResyncRequest:
			if(synced)
			{
				resyncWanted = true;
				desyncStreak = 0;
				post(EventType::notice, std::format("{} 请求重新同步", c.name));
			}
			return;
		case mSeatRequest:
		{
			int slot = int8_t(r.u8());
			if(!r.ok)
				return;
			int seats = std::clamp(std::min(config.playerSeats, config.maxPlayers), 1, maxSlots);
			if(slot >= seats)
				return;
			if(slot >= 0)
			{
				bool taken = slot == localSlot_ || std::ranges::any_of(conns, [&](auto &e)
					{ auto &o = *e.second; return &o != &c && o.kind == kPeer && o.hello && !o.dead && o.slot == slot; });
				if(taken)
				{
					Writer w;
					w.str(std::format("{}P 已经有人了", slot + 1));
					queueSend(c, mNotice, w.b);
					return;
				}
			}
			moveSeat(c, slot);
			return;
		}
		case mFileRequest:
		{
			if(!myGame.hasGame)
			{
				Writer w;
				w.str("房主还没有打开游戏");
				queueSend(c, mFileFail, w.b);
				return;
			}
			if(c.fileData)
				return; // already on its way
			if(gameFile_)
			{
				c.fileData = gameFile_;
				c.fileOff = 0;
				post(EventType::notice, std::format("正在把游戏发给 {}", c.name));
				return;
			}
			if(std::ranges::find(fileWaiters, c.peerId) == fileWaiters.end())
				fileWaiters.push_back(c.peerId);
			post(EventType::fileRequest);
			return;
		}
	}
}

void Core::provideGameFile(std::string name, std::shared_ptr<const std::vector<uint8_t>> data)
{
	{
		std::scoped_lock l{m};
		if(role_ != Role::host || !data)
			return;
		gameFileName_ = std::move(name);
		gameFile_ = std::move(data);
		for(int id : std::exchange(fileWaiters, {}))
		{
			if(auto c = peerConn(id))
			{
				c->fileData = gameFile_;
				c->fileOff = 0;
				post(EventType::notice, std::format("正在把游戏发给 {}", c->name));
			}
		}
	}
	wake();
}

// host: someone to another seat (or to watching), the game restarts from the
// host's state for everyone when the players change
bool Core::moveSeat(Conn &c, int slot)
{
	if(c.slot == slot)
		return false;
	c.slot = slot;
	auto text = slot >= 0 ? std::format("{} 现在是 {}P", c.name, slot + 1) : std::format("{} 改为观战", c.name);
	post(EventType::notice, text);
	Writer w;
	w.str(text);
	broadcast(mNotice, w.b);
	sendPeerList();
	if(myGame.hasGame && c.ready)
		resyncWanted = true;
	post(EventType::status);
	return true;
}

bool Core::setPeerSeat(int peerId, int slot)
{
	bool changed{};
	{
		std::scoped_lock l{m};
		auto c = peerConn(peerId);
		int seats = std::clamp(std::min(config.playerSeats, config.maxPlayers), 1, maxSlots);
		if(role_ != Role::host || !c || slot >= seats || (slot >= 0 && slot == localSlot_))
			return false;
		// whoever has the seat gets the other one's
		if(slot >= 0)
		{
			for(auto &[h, o] : conns)
			{
				if(o.get() != c && o->kind == kPeer && o->hello && !o->dead && o->slot == slot)
					moveSeat(*o, c->slot);
			}
		}
		changed = moveSeat(*c, slot);
	}
	wake();
	return changed;
}

void Core::kickPeer(int peerId)
{
	{
		std::scoped_lock l{m};
		auto c = peerConn(peerId);
		if(role_ != Role::host || !c)
			return;
		Writer w;
		w.str("你被房主请出了房间");
		queueSend(*c, mReject, w.b);
		c->closing = true;
		c->deadReason = "被房主请出";
	}
	wake();
}

void Core::setPlayerSeats(int seatsIn)
{
	{
		std::scoped_lock l{m};
		config.playerSeats = std::clamp(seatsIn, 1, maxSlots);
		if(role_ != Role::host)
			return;
		int seats = std::clamp(std::min(config.playerSeats, config.maxPlayers), 1, maxSlots);
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && c->hello && !c->dead && c->slot >= seats)
				moveSeat(*c, -1);
		}
		sendPeerList();
		post(EventType::status);
	}
	wake();
}

int Core::playerSeats() const
{
	std::scoped_lock l{m};
	if(role_ == Role::host)
		return std::clamp(std::min(config.playerSeats, config.maxPlayers), 1, maxSlots);
	return seats_;
}

void Core::requestSeat(int slot)
{
	{
		std::scoped_lock l{m};
		auto c = hostConn();
		if(role_ != Role::client || !c)
			return;
		Writer w;
		w.u8(uint8_t(int8_t(slot)));
		queueSend(*c, mSeatRequest, w.b);
	}
	wake();
}

void Core::refuseGameFile(const std::string &reason)
{
	{
		std::scoped_lock l{m};
		Writer w;
		w.str(reason);
		for(int id : std::exchange(fileWaiters, {}))
		{
			if(auto c = peerConn(id))
				queueSend(*c, mFileFail, w.b);
		}
	}
	wake();
}

// host, net thread: the next pieces of the game file, a few at a time so input
// and voice going the same way aren't held up behind them
void Core::pumpFiles()
{
	constexpr size_t chunk = 32 * 1024, maxQueued = 192 * 1024;
	for(auto &[h, c] : conns)
	{
		if(!c->fileData || c->dead)
			continue;
		auto &data = *c->fileData;
		while(c->fileOff < data.size() && c->out.size() - c->outPos < maxQueued)
		{
			auto n = std::min(chunk, data.size() - c->fileOff);
			Writer w;
			w.u32(data.size());
			w.u32(c->fileOff);
			w.str(gameFileName_);
			w.bytes({data.data() + c->fileOff, n});
			queueSend(*c, mFileChunk, w.b);
			c->fileOff += n;
		}
		if(c->fileOff >= data.size())
		{
			c->fileData.reset();
			post(EventType::notice, std::format("游戏已发给 {}", c->name));
		}
	}
}

// client side

void Core::updateReady()
{
	bool want = phase_ == Phase::open && myGame.hasGame && hostGame_.hasGame && selfId_ >= 0;
	if(want && !forceReady_)
	{
		auto lower = [](std::string s)
		{
			for(auto &ch : s)
				ch = (ch >= 'A' && ch <= 'Z') ? ch - 'A' + 'a' : ch;
			return s;
		};
		want = (!myGame.fileName.empty() && lower(myGame.fileName) == lower(hostGame_.fileName)) ||
			(!myGame.contentName.empty() && lower(myGame.contentName) == lower(hostGame_.contentName));
	}
	if(want == sentReady)
		return;
	sentReady = want;
	if(auto c = hostConn())
	{
		Writer w;
		w.u8(want);
		queueSend(*c, mReady, w.b);
	}
	if(!want)
		dropSync();
	post(EventType::status);
}

void Core::clientHandle(Conn &c, uint8_t type, std::span<const uint8_t> payload)
{
	Reader r{payload};
	switch(type)
	{
		case mWelcome:
		{
			selfId_ = r.u8();
			localSlot_ = int8_t(r.u8());
			if(!r.ok)
				return;
			udpToken_ = r.u32();
			if(!r.ok)
				udpToken_ = 0;
			hostUdpPort_ = r.u16();
			if(!r.ok)
				hostUdpPort_ = 0;
			if(udpToken_)
				openClientUdp(c);
			phase_ = Phase::open;
			post(EventType::notice, localSlot_ >= 0 ? std::format("已加入房间，你是 {}P", localSlot_ + 1) :
				std::string{"已加入房间（人数已满，观战中）"});
			post(EventType::status);
			return;
		}
		case mReject:
		{
			auto why = r.str();
			post(EventType::error, why.empty() ? std::string{"主机拒绝了加入"} : why);
			phase_ = Phase::failed;
			closeConn(c, why);
			return;
		}
		case mPeerList:
		{
			int n = r.u8();
			std::vector<PeerInfo> list;
			for(int i = 0; i < n; i++)
			{
				PeerInfo p;
				p.id = r.u8();
				p.slot = int8_t(r.u8());
				auto flags = r.u8();
				p.rttMs = int16_t(r.u16());
				p.name = r.str();
				p.ready = flags & 1;
				p.isHost = flags & 2;
				p.talking = flags & 4;
				list.push_back(std::move(p));
			}
			int seats = r.u8();
			if(!r.ok)
				return;
			seats_ = std::max(seats, 1);
			peerList = std::move(list);
			// while playing, the seat comes with the host's state (its keys go with that epoch)
			for(auto &p : peerList)
			{
				if(p.id == selfId_ && !synced && !pendingSync)
					localSlot_ = p.slot;
			}
			post(EventType::status);
			return;
		}
		case mChat:
		{
			int from = r.u8();
			auto text = cleanText(r.str(), maxChatBytes);
			if(!r.ok || text.empty())
				return;
			post(EventType::chat, text, peerName(from), from);
			return;
		}
		case mVoice:
		{
			int from = r.u8();
			auto data = r.rest();
			if(data.empty())
				return;
			if(from == 0)
				c.lastVoice = Clock::now();
			else
			{
				for(auto &p : peerList)
				{
					if(p.id == from)
						p.talking = true;
				}
			}
			voiceOut.emplace_back(from, std::vector<uint8_t>(data.begin(), data.end()));
			return;
		}
		case mGameInfo:
		{
			GameInfo g;
			g.hasGame = r.u8();
			g.system = r.str();
			g.contentName = r.str();
			g.fileName = r.str();
			if(!r.ok)
				return;
			bool changed = !(g == hostGame_);
			hostGame_ = std::move(g);
			if(changed)
			{
				forceReady_ = false;
				// a download of the previous game stops, the host isn't sending it any more
				fileRequested = recvActive = false;
				recvData = {};
			}
			// the host forgets who was ready whenever it sends this
			dropSync();
			sentReady = false;
			if(auto hc = hostConn())
			{
				Writer w;
				w.u8(0);
				queueSend(*hc, mReady, w.b);
			}
			updateReady();
			post(EventType::gameInfo);
			post(EventType::status);
			return;
		}
		case mSyncState:
		{
			SyncData sd;
			sd.epoch = r.u32();
			sd.delay = r.u8();
			sd.activeMask = r.u8();
			sd.yourSlot = int8_t(r.u8());
			sd.hashInterval = r.u16();
			sd.hashChecks = r.u8();
			sd.startFrame = r.u32();
			for(int s = 0; s < maxSlots; s++)
			{
				if(!(sd.activeMask & (1 << s)))
					continue;
				int n = r.u8();
				for(int i = 0; i < n; i++)
					sd.held[s].push_back(r.event());
			}
			std::array<uint32_t, maxSlots> next{};
			for(int s = 0; s < maxSlots; s++)
			{
				if(!(sd.activeMask & (1 << s)))
					continue;
				next[s] = r.u32();
				int qn = r.u16();
				for(int i = 0; i < qn && r.ok; i++)
				{
					FrameInput fi;
					fi.frame = r.u32();
					int n = r.u8();
					for(int k = 0; k < n; k++)
						fi.events.push_back(r.event());
					sd.queued[s].push_back(std::move(fi));
				}
			}
			sd.rawSize = r.u32();
			auto data = r.rest();
			if(!r.ok || !sd.delay)
				return;
			sd.data.assign(data.begin(), data.end());
			// everything after this message belongs to the new epoch
			epoch = sd.epoch;
			delay_ = wantDelay_ = syncDelay_ = sd.delay;
			sentInputs.clear();
			activeMask = sd.activeMask;
			localSlot_ = sd.yourSlot;
			hashInterval = std::max(sd.hashInterval, 30);
			hashChecks = sd.hashChecks;
			// the keys the host already had, the rest follow as they come
			for(int s = 0; s < maxSlots; s++)
			{
				queues[s].assign(sd.queued[s].begin(), sd.queued[s].end());
				queueNext[s] = (sd.activeMask & (1 << s)) ? next[s] : sd.delay;
			}
			pendingSync = std::move(sd);
			waiting = false;
			return;
		}
		case mInput:
		{
			auto e = r.u32();
			int slot = r.u8();
			auto f = r.u32();
			int n = r.u8();
			std::vector<InputEvent> evs;
			evs.reserve(n);
			for(int i = 0; i < n; i++)
				evs.push_back(r.event());
			if(!r.ok || e != epoch || slot >= maxSlots || !(activeMask & (1 << slot)) || slot == localSlot_)
				return;
			if(!synced && !pendingSync)
				return;
			storeInput(slot, f, std::move(evs));
			return;
		}
		case mNotice:
		{
			auto text = r.str();
			if(r.ok && !text.empty())
				post(EventType::notice, text);
			return;
		}
		case mFileChunk:
		{
			size_t total = r.u32(), off = r.u32();
			auto name = r.str();
			auto data = r.rest();
			if(!r.ok || !total || total > maxGameFileSize || off > total || data.size() > total - off)
				return;
			if(off == 0)
			{
				// just the name, nothing that could point outside the folder it's saved in
				std::string clean;
				for(char ch : name.substr(name.find_last_of("/\\") == std::string::npos ? 0 : name.find_last_of("/\\") + 1))
				{
					if(uint8_t(ch) >= 0x20 && !std::string_view{"\\/:*?\"<>|"}.contains(ch))
						clean += ch;
				}
				if(clean.empty() || clean == "." || clean == "..")
					clean = "game.bin";
				recvName = cleanText(clean, 200);
				recvData.assign(total, 0);
				recvDone = recvReported = 0;
				recvActive = true;
				fileRequested = false;
			}
			if(!recvActive || recvData.size() != total)
				return;
			std::copy(data.begin(), data.end(), recvData.begin() + off);
			recvDone += data.size();
			if(recvDone >= total)
			{
				recvActive = false;
				received.emplace(std::move(recvName), std::move(recvData));
				recvData = {};
				post(EventType::fileReceived);
			}
			else if(recvDone - recvReported > 256 * 1024)
			{
				recvReported = recvDone;
				post(EventType::status); // the progress shown
			}
			return;
		}
		case mFileFail:
		{
			auto reason = r.str();
			fileRequested = false;
			recvActive = false;
			recvData = {};
			post(EventType::error, std::format("房主无法发送游戏：{}", reason.empty() ? std::string{"未知原因"} : reason));
			return;
		}
	}
}

void Core::requestGameFile()
{
	{
		std::scoped_lock l{m};
		auto c = hostConn();
		if(role_ != Role::client || !c || recvActive)
			return;
		fileRequested = true;
		queueSend(*c, mFileRequest, {});
		post(EventType::status);
	}
	wake();
}

Core::FileProgress Core::fileProgress() const
{
	std::scoped_lock l{m};
	if(role_ == Role::client)
		return {.active = recvActive || fileRequested, .waiting = fileRequested && !recvActive, .name = recvName, .peer = {},
			.done = recvDone, .total = recvData.size()};
	for(auto &[h, c] : conns)
	{
		if(c->fileData)
			return {.active = true, .waiting = false, .name = gameFileName_, .peer = c->name, .done = c->fileOff, .total = c->fileData->size()};
	}
	return {};
}

std::optional<std::pair<std::string, std::vector<uint8_t>>> Core::takeReceivedFile()
{
	std::scoped_lock l{m};
	return std::exchange(received, std::nullopt);
}

// LAN search

void Core::handleDiscovery()
{
	uint8_t buf[512];
	sockaddr_storage from{};
	socklen_t fromLen = sizeof(from);
	while(true)
	{
		fromLen = sizeof(from);
		auto n = recvfrom(discoveryFd, buf, sizeof(buf), 0, (sockaddr*)&from, &fromLen);
		if(n <= 0)
			return;
		std::string_view msg{(const char*)buf, size_t(n)};
		if(!msg.starts_with(discoveryMagic) || msg.find("\tQ") == msg.npos)
			continue;
		int players = 1;
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && c->hello && !c->dead)
				players++;
		}
		auto reply = std::format("{}\tR\t{}\t{}\t{}\t{}\t{}\t{}", discoveryMagic, port_, players,
			std::max(config.maxPlayers, 1), config.app, config.nickname,
			myGame.hasGame ? truncateUtf8(myGame.contentName, 120) : std::string{});
		sendto(discoveryFd, reply.data(), reply.size(), 0, (sockaddr*)&from, fromLen);
	}
}

void Core::sendScan()
{
	if(scanFd < 0)
		return;
	auto query = std::format("{}\tQ\t{}", discoveryMagic, config.app);
	auto sendTo = [&](const std::string &ip)
	{
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_port = htons(discoveryPort);
		if(inet_pton(AF_INET, ip.c_str(), &a.sin_addr) != 1)
			return;
		sendto(scanFd, query.data(), query.size(), 0, (sockaddr*)&a, sizeof(a));
	};
	sendTo("255.255.255.255");
	for(auto &ip : scanAddrs)
		sendTo(ip);
	lastScan = Clock::now();
}

void Core::handleScanReply()
{
	uint8_t buf[1024];
	while(true)
	{
		sockaddr_storage from{};
		socklen_t fromLen = sizeof(from);
		auto n = recvfrom(scanFd, buf, sizeof(buf), 0, (sockaddr*)&from, &fromLen);
		if(n <= 0)
			return;
		std::string msg{(const char*)buf, size_t(n)};
		std::vector<std::string> f;
		size_t start = 0;
		while(true)
		{
			auto tab = msg.find('\t', start);
			f.push_back(msg.substr(start, tab == msg.npos ? msg.npos : tab - start));
			if(tab == msg.npos)
				break;
			start = tab + 1;
		}
		if(f.size() < 8 || f[0] != discoveryMagic || f[1] != "R")
			continue;
		char ip[INET6_ADDRSTRLEN]{};
		if(from.ss_family == AF_INET)
			inet_ntop(AF_INET, &((sockaddr_in*)&from)->sin_addr, ip, sizeof(ip));
		else
			continue;
		RoomInfo room;
		room.address = ip;
		room.port = uint16_t(std::atoi(f[2].c_str()));
		room.players = std::atoi(f[3].c_str());
		room.maxPlayers = std::atoi(f[4].c_str());
		room.app = f[5];
		room.hostName = cleanText(f[6], maxNameBytes);
		room.game = cleanText(f[7], 120);
		room.seen = Clock::now();
		if(!room.port)
			continue;
		bool isNew = !roomList.contains(room.address + ":" + f[2]);
		roomList[room.address + ":" + f[2]] = std::move(room);
		if(isNew)
			post(EventType::status);
	}
}

// the network thread

void Core::periodic(Clock::time_point now)
{
	if(scanFd >= 0 && now - lastScan > 1s)
		sendScan();
	if(role_ == Role::none)
		return;
	if(now - lastPing > 1s)
	{
		lastPing = now;
		Writer w;
		w.u64(nowMicros());
		for(auto &[h, c] : conns)
		{
			if(c->kind == kPeer && !c->dead && !c->connecting && !c->lineMode && (role_ == Role::client || c->hello))
				queueSend(*c, mPing, w.b);
		}
	}
	pingUdp(now);
	updateDelay(now);
	knockHost(now);
	reverseKnock(now);
	punch(now);
	openStream(now);
	if(role_ == Role::client && listening_ && !hostConn() && phase_ == Phase::connecting && now - listenStart > 10min)
	{
		phase_ = Phase::failed;
		post(EventType::error, "等了 10 分钟，房主没有连过来");
	}
	if(role_ == Role::host && now - lastPeerList > 2s)
		sendPeerList();
	if(now - lastRelayPing > 20s)
	{
		lastRelayPing = now;
		for(auto &[h, c] : conns)
		{
			if(c->kind == kRelayControl && !c->dead && !c->connecting)
			{
				std::string_view ping = "PING\n";
				c->out.insert(c->out.end(), ping.begin(), ping.end());
			}
		}
	}
	for(auto &[h, c] : conns)
	{
		if(c->dead)
			continue;
		// an address that doesn't answer gets a short wait when there are others to try
		bool moreToTry = c->addrIdx + 1 < c->addrs.size() || (!c->altPass && hasAltNetwork());
		if(c->revKnock && c->connecting)
		{
			if(now - c->attemptStart > 9s)
				closeConn(*c, "");
		}
		else if(c->knock)
		{
			if(c->connecting && now - c->attemptStart > 9s)
				closeConn(*c, "");
		}
		else if(c->connecting && c->waitingAlt)
		{
			checkAltWait(*c, now);
		}
		else if(c->connecting && now - c->attemptStart > (moreToTry ? 4s : connectTimeout))
		{
			if(!tryNextAddress(*c))
				closeConn(*c, "连接超时，请检查地址，或对方的网络是否允许连入");
		}
		else if(c->kind == kRelayJoin && now - c->created > relayJoinTimeout)
		{
			closeConn(*c, "主机没有响应");
		}
		else if(!c->connecting && c->kind != kRelayControl && c->kind != kRelayJoin && now - c->lastRecv > idleTimeout)
		{
			closeConn(*c, "连接超时");
		}
	}
}

void Core::onConnClosed(Conn &c, const std::string &reason)
{
	if(role_ == Role::host)
	{
		if(c.kind == kRelayControl)
		{
			post(EventType::error, std::format("与中转服务器的连接断开：{}", reason));
			phase_ = Phase::failed;
			return;
		}
		if(c.kind == kPeer && c.revKnock && !c.hello)
			return; // one way of many, tried again (reverseKnock() says when they've all failed)
		if(c.kind == kPeer && c.reverse && !c.hello)
		{
			post(EventType::notice, std::format("连不上好友：{}", reason.empty() ? std::string{"对方没有在等"} : reason));
			return;
		}
		if(c.kind != kPeer || !c.hello)
			return;
		post(EventType::notice, std::format("{} 离开了房间", c.name));
		// a player's keys are gone; a spectator leaving changes nothing for the others
		if((c.synced || c.ready) && c.slot >= 0)
			resyncWanted = true;
		std::erase(spectatorJoins, c.peerId);
		std::erase(fileWaiters, c.peerId);
		c.hello = false;
		sendPeerList();
		post(EventType::status);
	}
	else if(role_ == Role::client)
	{
		if(c.knock)
			return; // knocking quietly, again later
		if(phase_ == Phase::failed)
			return;
		phase_ = Phase::failed;
		dropSync();
		post(EventType::error, reason.empty() ? std::string{"与主机的连接已断开"} : reason);
	}
}

void Core::netLoop()
{
	// lookups can take a while, done before anything else and without the lock
	std::string relayHost, err;
	std::vector<std::pair<std::string, uint16_t>> targets;
	uint16_t relayPort{};
	Role r;
	bool relayClient{};
	{
		std::scoped_lock l{m};
		r = role_;
		targets = connectTargets_;
		relayHost = relayHost_;
		relayPort = relayPort_;
		relayClient = !roomCode_.empty();
	}
	bool listening{};
	{
		std::scoped_lock l{m};
		listening = listening_;
	}
	if((r == Role::client && !listening) || (r == Role::host && !relayHost.empty()))
	{
		bool ok;
		// every address of every target, in the order given
		std::vector<sockaddr_storage> addrs;
		std::string name;
		if(relayHost.empty())
		{
			for(auto &[host, port] : targets)
			{
				std::string resolveErr;
				auto list = resolve(host, port, SOCK_STREAM, resolveErr);
				if(list.empty() && err.empty())
					err = resolveErr;
				addrs.insert(addrs.end(), list.begin(), list.end());
				if(name.empty())
					name = host;
			}
		}
		std::unique_lock l{m};
		if(!relayHost.empty())
			ok = connectTo(relayHost, relayPort, r == Role::host ? kRelayControl : (relayClient ? kRelayJoin : kPeer), err);
		else if(addrs.empty())
			ok = false;
		else
			ok = connectToAddrs(std::move(addrs), kPeer, name, err);
		if(!ok)
		{
			phase_ = Phase::failed;
			post(EventType::error, err);
			flushCallbacks(l);
		}
	}
	std::vector<pollfd> pfds;
	std::vector<int> handles;
	while(running)
	{
		{
			std::scoped_lock l{m};
			if(role_ == Role::host)
				pumpFiles();
			pfds.clear();
			handles.clear();
			if(wakePipe[0] >= 0)
			{
				pfds.push_back({wakePipe[0], POLLIN, 0});
				handles.push_back(0);
			}
			for(int fd : listenFds)
			{
				pfds.push_back({fd, POLLIN, 0});
				handles.push_back(-1);
			}
			if(discoveryFd >= 0)
			{
				pfds.push_back({discoveryFd, POLLIN, 0});
				handles.push_back(-2);
			}
			if(scanFd >= 0)
			{
				pfds.push_back({scanFd, POLLIN, 0});
				handles.push_back(-3);
			}
			if(udpFd >= 0)
			{
				pfds.push_back({udpFd, POLLIN, 0});
				handles.push_back(-4);
			}
			if(punchFd >= 0)
			{
				pfds.push_back({punchFd, POLLIN, 0});
				handles.push_back(-5);
			}
			for(auto &[h, c] : conns)
			{
				if(c->fd < 0)
					continue; // over UDP (a stream), or waiting for config.altNetwork
				short ev = POLLIN;
				if(c->connecting || c->outPos < c->out.size())
					ev |= POLLOUT;
				pfds.push_back({c->fd, ev, 0});
				handles.push_back(h);
			}
		}
		int ready = ::poll(pfds.data(), pfds.size(), 50);
		std::unique_lock l{m};
		if(!running)
			break;
		if(ready > 0)
		{
			for(size_t i = 0; i < pfds.size(); i++)
			{
				auto revents = pfds[i].revents;
				if(!revents)
					continue;
				int h = handles[i];
				if(h == 0)
				{
					uint8_t buf[64];
					while(::read(wakePipe[0], buf, sizeof(buf)) > 0) {}
				}
				else if(h == -1)
					acceptClient(pfds[i].fd);
				else if(h == -2)
				{
					if(discoveryFd >= 0)
						handleDiscovery();
				}
				else if(h == -3)
				{
					if(scanFd >= 0)
						handleScanReply();
				}
				else if(h == -4)
				{
					if(udpFd >= 0)
						handleUdp(udpFd);
				}
				else if(h == -5)
				{
					if(punchFd >= 0)
						handleUdp(punchFd);
				}
				else
				{
					auto it = conns.find(h);
					if(it == conns.end())
						continue;
					auto &c = *it->second;
					if(c.dead)
						continue;
					if(c.connecting)
					{
						if(!(revents & (POLLOUT | POLLERR | POLLHUP)))
							continue;
						int soErr = 0;
						socklen_t len = sizeof(soErr);
						getsockopt(c.fd, SOL_SOCKET, SO_ERROR, &soErr, &len);
						if(soErr && c.knock)
						{
							closeConn(c, "");
							continue;
						}
						if(soErr && c.revKnock)
						{
							if(soErr == ECONNREFUSED)
								revRefused++;
							closeConn(c, "");
							continue;
						}
						if(soErr)
						{
							// try the host's other addresses
							if(!tryNextAddress(c))
							{
								closeConn(c, soErr == ECONNREFUSED ? "对方没有开房间，或端口不对" : "无法连接，请检查地址和网络");
							}
							continue;
						}
						c.connecting = false;
						c.lastRecv = Clock::now();
						if(c.altPass)
						{
							viaAlt_ = true;
							post(EventType::notice, std::format("已通过{}连上", config.altNetwork.name));
						}
						switch(c.kind)
						{
							case kPeer:
							{
								if(c.knock)
								{
									if(auto h = hostConn(); h && h != &c)
									{
										closeConn(c, ""); // the host connected here first
										break;
									}
									c.knock = false;
									knockTargets.clear();
									for(auto &[oh, o] : conns)
									{
										if(o.get() != &c && o->knock)
											closeConn(*o, "");
									}
									c.via = via_ = "TCP 打洞";
									post(EventType::notice, "打洞成功（TCP），连上房主了");
								}
								if(!c.reverse)
								{
									if(c.via.empty())
										c.via = via_ = "直连";
									sendHello(c);
									break;
								}
								if(c.revKnock)
								{
									// one way got through: the rest can stop
									revTargets.clear();
									for(auto &[oh, o] : conns)
									{
										if(o.get() != &c && o->revKnock && o->connecting)
											closeConn(*o, "");
									}
									c.via = "连过去（TCP 打洞）";
								}
								// connected out to a joiner: it says hello; the host's UDP goes to it
								// first (same port), opening the way back through the host's network
								prefillUdp(c);
								post(EventType::notice, "已连上好友，等他进来…");
								break;
							}
							case kRelayControl:
							{
								auto line = std::format("{} HOST {}\n", relayMagic, config.app);
								c.out.insert(c.out.end(), line.begin(), line.end());
								c.lineMode = true;
								break;
							}
							case kRelayAccept:
							{
								auto line = std::format("{} ACCEPT {}\n", relayMagic, c.token);
								c.out.insert(c.out.end(), line.begin(), line.end());
								c.lineMode = true;
								break;
							}
							case kRelayJoin:
							{
								auto line = std::format("{} JOIN {}\n", relayMagic, roomCode_);
								c.out.insert(c.out.end(), line.begin(), line.end());
								c.lineMode = true;
								break;
							}
						}
					}
					if(revents & (POLLIN | POLLHUP | POLLERR))
						handleReadable(c);
					if(!c.dead && (revents & POLLOUT))
						handleWritable(c);
				}
			}
		}
		auto now = Clock::now();
		periodic(now);
		for(auto &[h, c] : conns)
		{
			if(!c->dead && !c->connecting && c->outPos < c->out.size())
				handleWritable(*c);
			else if(!c->dead && c->stream)
				pumpStream(*c, now); // resends and acks
		}
		for(auto it = conns.begin(); it != conns.end();)
		{
			if(it->second->dead)
			{
				auto c = std::move(it->second);
				it = conns.erase(it);
				if(c->stream && !c->rstReceived)
					sendStreamCtl(*c, ctlRst);
				onConnClosed(*c, c->deadReason);
				if(c->fd >= 0)
					::close(c->fd);
			}
			else
			{
				++it;
			}
		}
		flushCallbacks(l);
	}
}

// lockstep

void Core::dropSync()
{
	synced = false;
	pendingSync.reset();
	waiting = false;
	for(auto &q : queues)
		q.clear();
}

void Core::storeInput(int slot, uint32_t frameNum, std::vector<InputEvent> evs)
{
	if(frameNum < queueNext[slot])
		return; // already have it
	if(frameNum != queueNext[slot])
	{
		// a frame went missing: start over from the host's state
		if(role_ == Role::host)
			resyncWanted = true;
		else if(auto c = hostConn())
			queueSend(*c, mResyncRequest, {});
		return;
	}
	queues[slot].push_back({frameNum, std::move(evs)});
	queueNext[slot] = frameNum + 1;
}

void Core::compareHashes()
{
	for(auto it = peerHashes.begin(); it != peerHashes.end();)
	{
		auto f = it->first.second;
		auto mine = myHashes.find(f);
		if(mine != myHashes.end())
		{
			if(mine->second != it->second)
			{
				hashMismatches++;
				onDesync();
			}
			else
			{
				hashMatches++;
			}
			it = peerHashes.erase(it);
		}
		else if(!myHashes.empty() && f + uint32_t(hashInterval) * 8 < myHashes.rbegin()->first)
		{
			it = peerHashes.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void Core::onDesync()
{
	if(!config.autoResync || !hashChecks || autoResyncOff || resyncWanted)
		return;
	auto now = Clock::now();
	desyncStreak = (now - lastAutoResync < 30s) ? desyncStreak + 1 : 1;
	lastAutoResync = now;
	if(desyncStreak >= 3)
	{
		autoResyncOff = true;
		post(EventType::notice, "这个游戏在不同设备上的存档数据略有差别，已关闭自动纠错。"
			"如果双方画面不一致，请在联机菜单点「重新同步」");
		return;
	}
	resyncWanted = true;
	post(EventType::notice, "检测到双方画面不同步，正在重新同步…");
}

uint64_t Core::stateHash(EmuHooks &hooks)
{
	// emulation thread only (no thread_local: Android before 6.0 can't destroy one)
	auto &buf = hashBuf;
	auto size = hooks.stateSize();
	if(!size)
		return 0;
	if(buf.size() < size)
		buf.resize(size);
	auto n = hooks.saveState({buf.data(), size});
	hashLen = n;
	return hashBytes({buf.data(), n});
}

void Core::applyHeld(EmuHooks &hooks)
{
	for(int s = 0; s < maxSlots; s++)
	{
		for(auto &e : held[s])
			hooks.applyInput(s, e);
	}
}

void Core::setLocalCorrections(int slot)
{
	std::scoped_lock l{inputMutex};
	localPending.clear();
	if(slot < 0 || slot >= maxSlots)
		return;
	for(auto &k : localHeld)
	{
		if(std::ranges::none_of(held[slot], [&](auto &h){ return sameKey(h, k); }))
			localPending.push_back({k.code, k.flags, 1, k.meta});
	}
	for(auto &h : held[slot])
	{
		if(std::ranges::none_of(localHeld, [&](auto &k){ return sameKey(h, k); }))
			localPending.push_back({h.code, h.flags, 0, h.meta});
	}
}

// host, emulation thread, between frames: spectators joining a game already going
// get the state as it is now and the keys already sent for the frames after it,
// the players carry on without a resync
void Core::sendJoinSync(EmuHooks &hooks)
{
	std::vector<uint8_t> raw(hooks.stateSize());
	raw.resize(hooks.saveState(raw));
	if(raw.empty())
		return;
	auto h = stateHash(hooks); // as the joiner works it out after loading
	uLongf zSize = compressBound(raw.size());
	std::vector<uint8_t> z(zSize);
	if(compress2(z.data(), &zSize, raw.data(), raw.size(), 1) != Z_OK)
		return;
	z.resize(zSize);
	{
		std::scoped_lock l{m};
		if(!synced || epoch != emuEpoch)
			return; // a full resync takes them in
		auto joins = std::exchange(spectatorJoins, {});
		Writer w;
		w.u32(epoch);
		w.u8(syncDelay_); // the frames before it have no keys
		w.u8(activeMask);
		w.u8(0xFF); // watching
		w.u16(hashInterval);
		w.u8(hashChecks && config.autoResync && !autoResyncOff);
		w.u32(frame);
		for(int s = 0; s < maxSlots; s++)
		{
			if(!(activeMask & (1 << s)))
				continue;
			auto n = std::min(held[s].size(), size_t(255));
			w.u8(n);
			for(size_t i = 0; i < n; i++)
				w.event(held[s][i]);
		}
		for(int s = 0; s < maxSlots; s++)
		{
			if(!(activeMask & (1 << s)))
				continue;
			std::vector<const FrameInput*> keys;
			for(auto &fi : queues[s])
			{
				if(fi.frame >= frame)
					keys.push_back(&fi);
			}
			w.u32(queueNext[s]);
			w.u16(keys.size());
			for(auto *fi : keys)
			{
				w.u32(fi->frame);
				auto n = std::min(fi->events.size(), size_t(255));
				w.u8(n);
				for(size_t i = 0; i < n; i++)
					w.event(fi->events[i]);
			}
		}
		w.u32(raw.size());
		w.bytes(z);
		for(int id : joins)
		{
			auto c = peerConn(id);
			if(!c || c->dead || !c->ready || c->slot >= 0)
				continue;
			// from here on the keys going out reach them too, in order after this
			c->synced = true;
			c->expectedSyncHash = h;
			queueSend(*c, mSyncState, w.b);
		}
		post(EventType::status);
	}
	wake();
}

void Core::broadcastState(EmuHooks &hooks)
{
	auto size = hooks.stateSize();
	if(!size)
	{
		std::scoped_lock l{m};
		post(EventType::error, "这个模拟器不支持即时存档，无法联机同步");
		dropSync();
		return;
	}
	std::vector<uint8_t> raw(size);
	raw.resize(hooks.saveState(raw));
	bool wasSynced;
	uint8_t mask;
	int delayFrames;
	uint32_t newEpoch;
	int interval;
	bool checks;
	{
		std::scoped_lock l{m};
		mask = localSlot_ >= 0 ? uint8_t(1 << localSlot_) : 0;
		bool anyReady = false;
		for(auto &[h, c] : conns)
		{
			if(c->kind != kPeer || !c->hello || c->dead)
				continue;
			c->synced = false;
			if(!c->ready)
				continue;
			anyReady = true;
			if(c->slot >= 0)
				mask |= 1 << c->slot;
		}
		if(!anyReady)
		{
			if(synced)
				post(EventType::status);
			dropSync();
			return;
		}
		spectatorJoins.clear(); // this brings everyone in
		wasSynced = synced;
		epoch++;
		syncCount++;
		newEpoch = epoch;
		delay_ = wantDelay_ = syncDelay_ = computeDelay();
		delayFrames = delay_;
		sentInputs.clear();
		activeMask = mask;
		hashInterval = raw.size() > 2 * 1024 * 1024 ? 900 : 180;
		interval = hashInterval;
		checks = hashChecks && config.autoResync && !autoResyncOff;
		for(auto &q : queues)
			q.clear();
		queueNext.fill(delay_);
		myHashes.clear();
		peerHashes.clear();
		waiting = false;
	}
	frame = 0;
	nextCommit = delayFrames;
	emuEpoch = newEpoch;
	for(int s = 0; s < maxSlots; s++)
	{
		if(!wasSynced || !(mask & (1 << s)))
			held[s].clear();
	}
	hooks.clearInput();
	applyHeld(hooks);
	auto h0 = stateHash(hooks);
	uLongf zSize = compressBound(raw.size());
	std::vector<uint8_t> z(zSize);
	if(compress2(z.data(), &zSize, raw.data(), raw.size(), 1) != Z_OK)
	{
		std::scoped_lock l{m};
		post(EventType::error, "压缩游戏进度失败");
		dropSync();
		return;
	}
	z.resize(zSize);
	Writer w;
	w.u32(newEpoch);
	w.u8(delayFrames);
	w.u8(mask);
	size_t slotPos = w.b.size();
	w.u8(0xFF);
	w.u16(interval);
	w.u8(checks);
	w.u32(0); // from the epoch's start
	for(int s = 0; s < maxSlots; s++)
	{
		if(!(mask & (1 << s)))
			continue;
		auto n = std::min(held[s].size(), size_t(255));
		w.u8(n);
		for(size_t i = 0; i < n; i++)
			w.event(held[s][i]);
	}
	for(int s = 0; s < maxSlots; s++)
	{
		if(!(mask & (1 << s)))
			continue;
		w.u32(delayFrames); // the first frame keys come for
		w.u16(0); // none yet
	}
	w.u32(raw.size());
	w.bytes(z);
	{
		std::scoped_lock l{m};
		if(epoch != newEpoch)
			return; // overtaken
		syncHash = h0;
		synced = true;
		for(auto &[h, c] : conns)
		{
			if(c->kind != kPeer || !c->hello || c->dead || !c->ready)
				continue;
			c->synced = true;
			c->expectedSyncHash = h0;
			w.b[slotPos] = uint8_t(int8_t(c->slot));
			queueSend(*c, mSyncState, w.b);
		}
		post(EventType::status);
	}
	wake();
	setLocalCorrections(localSlot_);
}

void Core::applySync(EmuHooks &hooks, SyncData &sd)
{
	auto fail = [&](const std::string &why)
	{
		std::scoped_lock l{m};
		if(auto c = hostConn())
		{
			Writer w;
			w.u32(sd.epoch);
			w.str(why);
			queueSend(*c, mSyncFailed, w.b);
		}
		sentReady = false;
		dropSync();
		post(EventType::error, std::format("无法读取主机的游戏进度：{}", why));
		wake();
	};
	std::vector<uint8_t> raw(sd.rawSize);
	uLongf rawSize = sd.rawSize;
	if(!sd.rawSize || uncompress(raw.data(), &rawSize, sd.data.data(), sd.data.size()) != Z_OK || rawSize != sd.rawSize)
		return fail("数据损坏");
	std::string err;
	if(!hooks.loadState(raw, err))
		return fail(err.empty() ? std::string{"游戏不一致？"} : err);
	hooks.clearInput();
	held = sd.held;
	applyHeld(hooks);
	frame = sd.startFrame;
	nextCommit = sd.startFrame + sd.delay;
	emuEpoch = sd.epoch;
	auto h = stateHash(hooks);
	int slot;
	{
		std::scoped_lock l{m};
		if(epoch != sd.epoch)
			return; // a newer one is on its way
		synced = true;
		syncCount++;
		slot = localSlot_;
		if(auto c = hostConn())
		{
			Writer w;
			w.u32(sd.epoch);
			w.u64(h);
			queueSend(*c, mSyncDone, w.b);
		}
		post(EventType::status);
	}
	wake();
	setLocalCorrections(slot);
}

int Core::prepareFrames(EmuHooks &hooks, int wanted)
{
	std::unique_lock l{m};
	if(role_ == Role::none)
		return -1;
	if(role_ == Role::client && pendingSync)
	{
		auto sd = std::move(*pendingSync);
		pendingSync.reset();
		l.unlock();
		applySync(hooks, sd);
		l.lock();
	}
	else if(role_ == Role::host && resyncWanted)
	{
		resyncWanted = false;
		if(myGame.hasGame)
		{
			l.unlock();
			broadcastState(hooks);
			l.lock();
		}
	}
	else if(role_ == Role::host && synced && !spectatorJoins.empty() && epoch == emuEpoch)
	{
		l.unlock();
		sendJoinSync(hooks);
		l.lock();
	}
	if(!synced)
	{
		inputCleared = false;
		return -1;
	}
	if(epoch != emuEpoch)
		return 0;
	if(inputCleared.exchange(false))
	{
		l.unlock();
		applyHeld(hooks);
		l.lock();
	}
	uint8_t missing = 0;
	int ready = 0;
	for(; ready < wanted; ready++)
	{
		uint32_t f = frame + ready;
		for(int s = 0; s < maxSlots; s++)
		{
			if(!(activeMask & (1 << s)) || s == localSlot_)
				continue;
			if(queueNext[s] <= f)
				missing |= 1 << s;
		}
		if(missing)
			break;
	}
	if(!ready)
	{
		if(!waiting)
		{
			waiting = true;
			waitSince = Clock::now();
		}
		waitMask = missing;
		ticksWaited++;
		for(int sl = 0; sl < maxSlots; sl++)
		{
			if(missing & (1 << sl))
				slotWaits[sl]++;
		}
	}
	else
	{
		waiting = false;
		ticksRun++;
	}
	return ready;
}

void Core::runFrames(EmuHooks &hooks, int frames)
{
	for(int i = 0; i < frames; i++)
	{
		std::array<std::vector<InputEvent>, maxSlots> frameEvents;
		bool hashDue;
		{
			std::scoped_lock l{m};
			if(!synced || epoch != emuEpoch)
				return;
			if(localSlot_ >= 0 && (activeMask & (1 << localSlot_)))
			{
				// how far ahead this side's keys go out follows the network (see updateDelay()):
				// more at once, less a frame at a time when no key is waiting (it would land
				// in the same frame as the next one)
				if(wantDelay_ > delay_)
				{
					delay_ = wantDelay_;
				}
				else if(wantDelay_ < delay_)
				{
					std::scoped_lock il{inputMutex};
					if(localPending.empty())
						delay_--;
				}
				bool committed{};
				while(nextCommit <= frame + uint32_t(delay_))
				{
					std::vector<InputEvent> local;
					{
						std::scoped_lock il{inputMutex};
						local.swap(localPending);
					}
					auto payload = encodeInput(epoch, localSlot_, nextCommit, local);
					sentInputs.push_back({nextCommit, local});
					if(sentInputs.size() > udpResend)
						sentInputs.pop_front();
					queues[localSlot_].push_back({nextCommit, std::move(local)});
					queueNext[localSlot_] = nextCommit + 1;
					if(role_ == Role::host)
						broadcast(mInput, payload, -1, true);
					else if(auto c = hostConn())
						queueSend(*c, mInput, payload);
					nextCommit++;
					committed = true;
				}
				if(committed)
					sendInputBatch();
			}
			for(int s = 0; s < maxSlots; s++)
			{
				if(!(activeMask & (1 << s)))
					continue;
				auto &q = queues[s];
				while(!q.empty() && q.front().frame < frame)
					q.pop_front();
				if(!q.empty() && q.front().frame == frame)
				{
					frameEvents[s] = std::move(q.front().events);
					q.pop_front();
				}
				else if(frame >= uint32_t(syncDelay_))
				{
					// prepareFrames() said it was here, the epoch must have changed
					return;
				}
			}
			hashDue = hashInterval > 0 && hashChecks && (role_ == Role::client || (config.autoResync && !autoResyncOff));
		}
		wake();
		for(int s = 0; s < maxSlots; s++)
		{
			for(auto &e : frameEvents[s])
			{
				trackHeld(held[s], e);
				hooks.applyInput(s, e);
			}
		}
		hooks.runFrame(i == frames - 1);
		frame++;
		if(hashDue && frame % uint32_t(hashInterval) == 0)
		{
			auto h = stateHash(hooks);
			// debugging desyncs: EMUEX_NETPLAY_DUMP=<dir> keeps every compared state
			if(static const char *dumpDir = std::getenv("EMUEX_NETPLAY_DUMP"); dumpDir)
			{
				auto path = std::format("{}/{}-{}-{}.state", dumpDir, role_ == Role::host ? "host" : "client", emuEpoch, frame);
				if(auto f = std::fopen(path.c_str(), "wb"))
				{
					std::fwrite(hashBuf.data(), 1, hashLen, f);
					std::fclose(f);
				}
			}
			std::scoped_lock l{m};
			if(epoch != emuEpoch)
				return;
			if(role_ == Role::host)
			{
				myHashes[frame] = h;
				while(myHashes.size() > 16)
					myHashes.erase(myHashes.begin());
				compareHashes();
			}
			else if(auto c = hostConn())
			{
				Writer w;
				w.u32(epoch);
				w.u32(frame);
				w.u64(h);
				queueSend(*c, mHash, w.b);
			}
		}
	}
}

}
