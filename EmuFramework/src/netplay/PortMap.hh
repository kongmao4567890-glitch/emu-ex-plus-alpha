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

// 「联机对战」: asks the home router (UPnP Internet Gateway Device) to forward the
// room's port, so friends on other networks can reach a host that only has
// IPv4 behind the router. Standard C++ and POSIX sockets only.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace EmuEx::Netplay
{

struct PortMapStatus
{
	enum class State : uint8_t
	{
		off,
		working,    // looking for the router / asking it
		mapped,     // forwarded, reachable at externalIp:externalPort
		noRouter,   // no router answered (UPnP off, or not on a home network)
		noPublicIp, // forwarded, but the router itself is behind the provider's NAT
		failed,     // the router refused
	};
	State state{};
	std::string externalIp{};
	uint16_t externalPort{};
	std::string detail{}; // for the log
};

class PortMapper
{
public:
	// searchAddr: where routers are looked for, "239.255.255.250:1900" (tests use their own)
	PortMapper(uint16_t port, std::string searchAddr, std::function<void()> onChange);
	~PortMapper(); // takes the forward off the router
	PortMapper(const PortMapper &) = delete;
	PortMapper &operator=(const PortMapper &) = delete;
	PortMapStatus status() const;

	static constexpr const char *defaultSearchAddr = "239.255.255.250:1900";

private:
	uint16_t port;
	std::string searchAddr;
	std::function<void()> onChange;
	mutable std::mutex m;
	std::condition_variable cv;
	bool cancel{};
	PortMapStatus st;
	std::thread thread;

	void run();
	void set(PortMapStatus);
	bool waitFor(int ms); // false when cancelled
};

}
