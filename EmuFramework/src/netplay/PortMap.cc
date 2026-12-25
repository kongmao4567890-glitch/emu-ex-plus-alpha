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

#include "PortMap.hh"
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>
#include <string_view>
#include <vector>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace EmuEx::Netplay
{

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace
{

struct Url
{
	std::string host;
	uint16_t port{80};
	std::string path{"/"};
};

std::optional<Url> parseUrl(std::string_view s)
{
	if(!s.starts_with("http://"))
		return {};
	s.remove_prefix(7);
	Url u;
	auto slash = s.find('/');
	auto hostPort = s.substr(0, slash);
	if(slash != std::string_view::npos)
		u.path = std::string{s.substr(slash)};
	auto colon = hostPort.rfind(':');
	if(colon != std::string_view::npos && hostPort.find(']') == std::string_view::npos)
	{
		u.host = std::string{hostPort.substr(0, colon)};
		u.port = uint16_t(std::atoi(std::string{hostPort.substr(colon + 1)}.c_str()));
	}
	else
	{
		u.host = std::string{hostPort};
	}
	if(u.host.empty() || !u.port)
		return {};
	return u;
}

std::string lower(std::string_view s)
{
	std::string r{s};
	for(auto &c : r)
		c = std::tolower(uint8_t(c));
	return r;
}

// the text between <tag> and </tag>, namespace prefixes on the tag allowed
std::string tagText(std::string_view xml, std::string_view tag, size_t from = 0)
{
	auto lx = lower(xml);
	auto lt = lower(tag);
	for(size_t pos = from; (pos = lx.find(lt, pos)) != std::string::npos; pos += lt.size())
	{
		// <tag> or <prefix:tag>
		if(pos == 0 || (lx[pos - 1] != '<' && lx[pos - 1] != ':'))
			continue;
		auto open = lx.rfind('<', pos);
		auto close = lx.find('>', pos);
		if(open == std::string::npos || close == std::string::npos || (lx[pos + lt.size()] != '>' && lx[pos + lt.size()] != ' '))
			continue;
		auto end = lx.find("</", close);
		if(end == std::string::npos)
			return {};
		std::string text{xml.substr(close + 1, end - close - 1)};
		// trim
		auto b = text.find_first_not_of(" \t\r\n");
		auto e = text.find_last_not_of(" \t\r\n");
		return b == std::string::npos ? std::string{} : text.substr(b, e - b + 1);
	}
	return {};
}

bool waitFd(int fd, short events, int ms)
{
	pollfd p{fd, events, 0};
	return ::poll(&p, 1, ms) > 0 && (p.revents & (events | POLLHUP | POLLERR));
}

// a plain HTTP/1.1 request with Connection: close, the body back (chunked handled)
std::optional<std::pair<int, std::string>> httpRequest(const Url &u, const std::string &request, int timeoutMs)
{
	addrinfo hints{};
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	addrinfo *res{};
	if(getaddrinfo(u.host.c_str(), std::to_string(u.port).c_str(), &hints, &res) != 0 || !res)
		return {};
	int fd = socket(res->ai_family, SOCK_STREAM, 0);
	if(fd < 0)
	{
		freeaddrinfo(res);
		return {};
	}
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	int r = ::connect(fd, res->ai_addr, res->ai_addrlen);
	freeaddrinfo(res);
	auto deadline = Clock::now() + std::chrono::milliseconds{timeoutMs};
	auto left = [&]{ return int(std::max<int64_t>(0, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count())); };
	if(r != 0 && errno != EINPROGRESS)
	{
		::close(fd);
		return {};
	}
	if(r != 0)
	{
		int soErr = 0;
		socklen_t len = sizeof(soErr);
		if(!waitFd(fd, POLLOUT, left()) || getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len) != 0 || soErr)
		{
			::close(fd);
			return {};
		}
	}
	size_t sent = 0;
	while(sent < request.size())
	{
		if(!waitFd(fd, POLLOUT, left()))
		{
			::close(fd);
			return {};
		}
		auto n = ::send(fd, request.data() + sent, request.size() - sent, MSG_NOSIGNAL);
		if(n <= 0)
		{
			::close(fd);
			return {};
		}
		sent += n;
	}
	std::string resp;
	char buf[4096];
	while(left() > 0 && resp.size() < 256 * 1024)
	{
		if(!waitFd(fd, POLLIN, left()))
			break;
		auto n = ::recv(fd, buf, sizeof(buf), 0);
		if(n <= 0)
			break;
		resp.append(buf, n);
	}
	::close(fd);
	auto headerEnd = resp.find("\r\n\r\n");
	if(!resp.starts_with("HTTP/") || headerEnd == std::string::npos)
		return {};
	int code = std::atoi(resp.c_str() + resp.find(' ') + 1);
	auto headers = lower(std::string_view{resp}.substr(0, headerEnd));
	auto body = resp.substr(headerEnd + 4);
	if(headers.find("transfer-encoding: chunked") != std::string::npos)
	{
		std::string out;
		size_t pos = 0;
		while(pos < body.size())
		{
			auto eol = body.find("\r\n", pos);
			if(eol == std::string::npos)
				break;
			size_t size = std::strtoul(body.substr(pos, eol - pos).c_str(), nullptr, 16);
			if(!size)
				break;
			out += body.substr(eol + 2, size);
			pos = eol + 2 + size + 2;
		}
		body = std::move(out);
	}
	return std::pair{code, std::move(body)};
}

struct Gateway
{
	Url control;
	std::string serviceType;
	std::string localIp; // this device's address as the router sees it
};

// SSDP: every router that answers, by its description's URL
std::vector<std::string> discover(const std::string &searchAddr, const std::function<bool(int)> &wait)
{
	std::vector<std::string> locations;
	auto colon = searchAddr.rfind(':');
	if(colon == std::string::npos)
		return locations;
	sockaddr_in to{};
	to.sin_family = AF_INET;
	to.sin_port = htons(uint16_t(std::atoi(searchAddr.c_str() + colon + 1)));
	if(inet_pton(AF_INET, searchAddr.substr(0, colon).c_str(), &to.sin_addr) != 1)
		return locations;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if(fd < 0)
		return locations;
	uint8_t ttl = 2;
	setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
	static constexpr std::array targets
	{
		"urn:schemas-upnp-org:device:InternetGatewayDevice:1",
		"urn:schemas-upnp-org:device:InternetGatewayDevice:2",
		"urn:schemas-upnp-org:service:WANIPConnection:1",
		"urn:schemas-upnp-org:service:WANPPPConnection:1",
	};
	auto search = [&]
	{
		for(auto st : targets)
		{
			auto msg = std::format("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: {}\r\n\r\n", st);
			sendto(fd, msg.data(), msg.size(), 0, (sockaddr*)&to, sizeof(to));
		}
	};
	search();
	auto start = Clock::now();
	bool resent = false;
	while(Clock::now() - start < 2500ms)
	{
		if(!resent && Clock::now() - start > 800ms)
		{
			search(); // UDP gets lost, routers are slow
			resent = true;
		}
		if(!wait(0))
			break;
		if(!waitFd(fd, POLLIN, 200))
			continue;
		char buf[2048];
		auto n = recv(fd, buf, sizeof(buf) - 1, 0);
		if(n <= 0)
			continue;
		std::string_view resp{buf, size_t(n)};
		auto l = lower(resp);
		auto pos = l.find("\nlocation:");
		if(pos == std::string::npos)
			continue;
		auto valStart = pos + 10;
		auto valEnd = l.find("\r", valStart);
		std::string loc{resp.substr(valStart, valEnd - valStart)};
		loc.erase(0, loc.find_first_not_of(' '));
		if(!loc.empty() && std::ranges::find(locations, loc) == locations.end())
			locations.push_back(loc);
	}
	::close(fd);
	return locations;
}

std::optional<Gateway> describe(const std::string &location)
{
	auto url = parseUrl(location);
	if(!url)
		return {};
	auto req = std::format("GET {} HTTP/1.1\r\nHost: {}:{}\r\nConnection: close\r\n\r\n", url->path, url->host, url->port);
	auto resp = httpRequest(*url, req, 3000);
	if(!resp || resp->first != 200)
		return {};
	auto &xml = resp->second;
	auto lx = lower(xml);
	// the WAN connection service: IP (most) or PPP (dial-up modems)
	for(size_t pos = 0; (pos = lx.find("<service>", pos)) != std::string::npos; pos++)
	{
		auto end = lx.find("</service>", pos);
		if(end == std::string::npos)
			break;
		auto block = std::string_view{xml}.substr(pos, end - pos);
		auto type = tagText(block, "serviceType");
		if(type.find("WANIPConnection") == std::string::npos && type.find("WANPPPConnection") == std::string::npos)
			continue;
		auto control = tagText(block, "controlURL");
		if(control.empty())
			continue;
		Gateway gw;
		gw.serviceType = type;
		if(control.starts_with("http://"))
		{
			auto u = parseUrl(control);
			if(!u)
				continue;
			gw.control = *u;
		}
		else
		{
			auto base = parseUrl(tagText(xml, "URLBase")).value_or(*url);
			gw.control = base;
			gw.control.path = control.starts_with('/') ? control : "/" + control;
		}
		// the address this device has toward the router
		addrinfo hints{};
		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_DGRAM;
		addrinfo *res{};
		if(getaddrinfo(gw.control.host.c_str(), std::to_string(gw.control.port).c_str(), &hints, &res) == 0 && res)
		{
			int fd = socket(AF_INET, SOCK_DGRAM, 0);
			if(fd >= 0 && ::connect(fd, res->ai_addr, res->ai_addrlen) == 0)
			{
				sockaddr_in me{};
				socklen_t len = sizeof(me);
				char ip[INET_ADDRSTRLEN]{};
				if(getsockname(fd, (sockaddr*)&me, &len) == 0 && inet_ntop(AF_INET, &me.sin_addr, ip, sizeof(ip)))
					gw.localIp = ip;
			}
			if(fd >= 0)
				::close(fd);
			freeaddrinfo(res);
		}
		if(gw.localIp.empty())
			continue;
		return gw;
	}
	return {};
}

struct SoapResult
{
	bool ok{};
	int errorCode{};
	std::string body;
};

SoapResult soap(const Gateway &gw, std::string_view action, std::string_view args, int timeoutMs = 3000)
{
	auto body = std::format("<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
		"s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:{} xmlns:u=\"{}\">{}</u:{}></s:Body></s:Envelope>\r\n",
		action, gw.serviceType, args, action);
	auto req = std::format("POST {} HTTP/1.1\r\nHost: {}:{}\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
		"SOAPAction: \"{}#{}\"\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
		gw.control.path, gw.control.host, gw.control.port, gw.serviceType, action, body.size(), body);
	auto resp = httpRequest(gw.control, req, timeoutMs);
	if(!resp)
		return {};
	SoapResult r;
	r.ok = resp->first == 200;
	r.body = resp->second;
	if(!r.ok)
		r.errorCode = std::atoi(tagText(r.body, "errorCode").c_str());
	return r;
}

bool isPublicV4(const std::string &ip)
{
	in_addr a{};
	if(inet_pton(AF_INET, ip.c_str(), &a) != 1)
		return false;
	uint32_t v = ntohl(a.s_addr);
	auto in = [&](uint32_t net, int bits){ return (v >> (32 - bits)) == (net >> (32 - bits)); };
	return !(in(0x0A000000, 8) || in(0xAC100000, 12) || in(0xC0A80000, 16) || in(0x64400000, 10) ||
		in(0x7F000000, 8) || in(0xA9FE0000, 16) || in(0x00000000, 8) || v >= 0xE0000000);
}

}

PortMapper::PortMapper(uint16_t port, std::string searchAddr, std::function<void()> onChange):
	port{port}, searchAddr{std::move(searchAddr)}, onChange{std::move(onChange)}
{
	st.state = PortMapStatus::State::working;
	thread = std::thread{[this]{ run(); }};
}

PortMapper::~PortMapper()
{
	{
		std::scoped_lock l{m};
		cancel = true;
	}
	cv.notify_all();
	if(thread.joinable())
		thread.join();
}

PortMapStatus PortMapper::status() const
{
	std::scoped_lock l{m};
	return st;
}

void PortMapper::set(PortMapStatus s)
{
	{
		std::scoped_lock l{m};
		st = std::move(s);
	}
	if(onChange)
		onChange();
}

bool PortMapper::waitFor(int ms)
{
	std::unique_lock l{m};
	return !cv.wait_for(l, std::chrono::milliseconds{ms}, [&]{ return cancel; });
}

void PortMapper::run()
{
	using State = PortMapStatus::State;
	auto locations = discover(searchAddr, [this](int ms){ return waitFor(ms); });
	if(!waitFor(0))
		return;
	std::optional<Gateway> gw;
	for(auto &loc : locations)
	{
		if((gw = describe(loc)))
			break;
	}
	if(!gw)
	{
		set({.state = State::noRouter, .detail = locations.empty() ? "no answer to the search" : "no WAN connection service"});
		return;
	}
	uint16_t extPort = port;
	auto add = [&](uint16_t ext, int lease, std::string_view proto = "TCP")
	{
		return soap(*gw, "AddPortMapping", std::format(
			"<NewRemoteHost></NewRemoteHost><NewExternalPort>{}</NewExternalPort><NewProtocol>{}</NewProtocol>"
			"<NewInternalPort>{}</NewInternalPort><NewInternalClient>{}</NewInternalClient><NewEnabled>1</NewEnabled>"
			"<NewPortMappingDescription>EmuEx netplay</NewPortMappingDescription><NewLeaseDuration>{}</NewLeaseDuration>",
			ext, proto, port, gw->localIp, lease));
	};
	int lease = 7200;
	SoapResult r;
	for(int attempt = 0; attempt < 10; attempt++)
	{
		r = add(extPort, lease);
		if(r.ok)
			break;
		if(r.errorCode == 725 && lease) // only permanent forwards
		{
			lease = 0;
			attempt--;
			continue;
		}
		if(r.errorCode == 718) // the port is taken by another device's forward
		{
			extPort = uint16_t(port + attempt + 1);
			continue;
		}
		break;
	}
	if(!r.ok)
	{
		set({.state = State::failed, .detail = std::format("AddPortMapping error {}", r.errorCode)});
		return;
	}
	auto ipResult = soap(*gw, "GetExternalIPAddress", "");
	auto extIp = tagText(ipResult.body, "NewExternalIPAddress");
	bool udpMapped{};
	auto remove = [&]
	{
		// quickly: the room closing waits on it
		soap(*gw, "DeletePortMapping", std::format(
			"<NewRemoteHost></NewRemoteHost><NewExternalPort>{}</NewExternalPort><NewProtocol>TCP</NewProtocol>", extPort), 1500);
		if(udpMapped)
			soap(*gw, "DeletePortMapping", std::format(
				"<NewRemoteHost></NewRemoteHost><NewExternalPort>{}</NewExternalPort><NewProtocol>UDP</NewProtocol>", extPort), 1500);
	};
	if(!isPublicV4(extIp))
	{
		// the provider's NAT is in front of the router: the forward can't help
		remove();
		set({.state = State::noPublicIp, .externalIp = extIp, .externalPort = extPort, .detail = "router's address isn't public"});
		return;
	}
	// the same port for UDP (voice, and keys sent ahead), without it they go over TCP
	udpMapped = add(extPort, lease, "UDP").ok;
	set({.state = State::mapped, .externalIp = extIp, .externalPort = extPort});
	// renew before the lease runs out, until the room closes
	while(waitFor(lease ? lease * 1000 / 2 : 3600 * 1000))
	{
		add(extPort, lease);
		if(udpMapped)
			add(extPort, lease, "UDP");
	}
	remove();
}

}
