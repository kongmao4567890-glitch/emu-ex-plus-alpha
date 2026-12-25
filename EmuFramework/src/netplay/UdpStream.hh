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

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <span>
#include <vector>

namespace EmuEx::Netplay
{

// A reliable, ordered byte stream over datagrams: the session over hole punched UDP when
// TCP can't get through two phone networks that let nothing in (they keep UDP open both
// ways once each side has sent). Numbered segments, every packet carrying the cumulative
// ack and which of the next 32 arrived, resent on a timeout from the measured round trip
// or as soon as later ones are acked. No sockets here: receive() takes what arrived for
// it, pump() hands out what to send.
//
// A packet: type u8, seq u32, ack u32 (next expected), sack u32 (bit i: ack + 1 + i
// arrived), then the data.
class UdpStream
{
public:
	using Clock = std::chrono::steady_clock;
	static constexpr size_t mss = 1100;      // data per packet, well under any path's MTU
	static constexpr size_t headerSize = 13;
	static constexpr uint32_t window = 256;  // segments in flight
	enum : uint8_t { tData = 0, tAck = 1 };

	void write(std::span<const uint8_t> data)
	{
		pending.insert(pending.end(), data.begin(), data.end());
	}

	// bytes written and not yet acked
	size_t unacked() const
	{
		size_t n = pending.size();
		for(auto &[s, seg] : inflight)
			n += seg.data.size();
		return n;
	}

	// a packet for this stream; what's now in order goes to deliver
	void receive(std::span<const uint8_t> p, Clock::time_point now, std::vector<uint8_t> &deliver)
	{
		if(p.size() < headerSize)
			return;
		uint8_t type = p[0];
		uint32_t seq = get32(p.data() + 1), ack = get32(p.data() + 5), sack = get32(p.data() + 9);
		lastHeard = now;
		onAck(ack, sack, now);
		if(type != tData || p.size() == headerSize)
			return;
		needAck = true;
		auto data = p.subspan(headerSize);
		if(seq < rcvNext || seq >= rcvNext + 2048)
			return; // seen already (its ack was lost), or nonsense
		if(seq != rcvNext)
		{
			ooo.try_emplace(seq, data.begin(), data.end());
			return;
		}
		deliver.insert(deliver.end(), data.begin(), data.end());
		rcvNext++;
		for(auto it = ooo.begin(); it != ooo.end() && it->first == rcvNext; it = ooo.erase(it))
		{
			deliver.insert(deliver.end(), it->second.begin(), it->second.end());
			rcvNext++;
		}
	}

	// what to send now: resends that are due, new data the window allows, an ack if owed
	template<class F>
	void pump(Clock::time_point now, F &&send)
	{
		int sent = 0;
		uint32_t highestSacked = 0;
		bool anySacked = false;
		for(auto &[s, seg] : inflight)
		{
			if(seg.sacked)
			{
				highestSacked = s;
				anySacked = true;
			}
		}
		for(auto &[s, seg] : inflight)
		{
			if(seg.sacked)
				continue;
			// a small one (keys, a ping) goes twice, a moment apart: one lost on a lossy phone
			// network then costs nothing, where a resend costs a round trip and holds up
			// everything after it
			if(seg.tries == 1 && !seg.copied && seg.data.size() <= 256 && inflight.size() < 32 &&
				now - seg.sent >= std::chrono::milliseconds{8})
			{
				seg.copied = true;
				emit(tData, s, seg.data, send);
				if(++sent >= 64)
					return;
				continue;
			}
			auto backoff = rto() * (1 << std::min(seg.tries - 1, 4));
			// later ones made it: this one's lost, don't wait out the whole timeout
			bool overtaken = anySacked && s < highestSacked && now - seg.sent > srtt() + srtt() / 4 + std::chrono::milliseconds{10};
			if(now - seg.sent < std::min(backoff, Clock::duration{std::chrono::seconds{3}}) && !overtaken)
				continue;
			seg.sent = now;
			seg.tries++;
			emit(tData, s, seg.data, send);
			if(++sent >= 64)
				return;
		}
		while(!pending.empty() && nextSeq - sndUna < window && sent < 64)
		{
			size_t n = std::min(mss, pending.size());
			Segment seg{.data = {pending.begin(), pending.begin() + n}, .sent = now, .tries = 1};
			pending.erase(pending.begin(), pending.begin() + n);
			auto s = nextSeq++;
			emit(tData, s, seg.data, send);
			inflight.emplace(s, std::move(seg));
			sent++;
		}
		if(needAck)
			emit(tAck, 0, {}, send);
	}

	// nothing acked for a long while with data out, or a segment resent too often: the way's gone
	bool failed(Clock::time_point now) const
	{
		if(inflight.empty())
			return false;
		if(now - lastProgress > std::chrono::seconds{20})
			return true;
		return std::ranges::any_of(inflight, [](auto &e){ return e.second.tries > 30; });
	}

	std::chrono::milliseconds roundTrip() const { return std::chrono::duration_cast<std::chrono::milliseconds>(srtt()); }
	Clock::time_point heard() const { return lastHeard; }

private:
	struct Segment
	{
		std::vector<uint8_t> data;
		Clock::time_point sent{};
		int tries{};
		bool sacked{};
		bool copied{};
	};
	std::deque<uint8_t> pending;
	std::map<uint32_t, Segment> inflight;
	std::map<uint32_t, std::vector<uint8_t>> ooo;
	uint32_t nextSeq{}, sndUna{}, rcvNext{};
	bool needAck{};
	bool haveRtt{};
	Clock::duration srtt_{std::chrono::milliseconds{200}}, rttvar_{std::chrono::milliseconds{100}};
	Clock::time_point lastHeard{}, lastProgress{Clock::now()};

	static uint32_t get32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
	static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

	Clock::duration srtt() const { return srtt_; }
	Clock::duration rto() const
	{
		return std::clamp(srtt_ + 4 * rttvar_, Clock::duration{std::chrono::milliseconds{60}},
			Clock::duration{std::chrono::milliseconds{1500}});
	}

	uint32_t sackBits() const
	{
		uint32_t bits{};
		for(auto &[s, d] : ooo)
		{
			if(s > rcvNext && s <= rcvNext + 32)
				bits |= 1u << (s - rcvNext - 1);
		}
		return bits;
	}

	template<class F>
	void emit(uint8_t type, uint32_t seq, std::span<const uint8_t> data, F &&send)
	{
		uint8_t buf[headerSize + mss];
		buf[0] = type;
		put32(buf + 1, seq);
		put32(buf + 5, rcvNext);
		put32(buf + 9, sackBits());
		if(!data.empty())
			std::memcpy(buf + headerSize, data.data(), data.size());
		needAck = false;
		send(std::span<const uint8_t>{buf, headerSize + data.size()});
	}

	void sample(Clock::duration r)
	{
		if(!haveRtt)
		{
			srtt_ = r;
			rttvar_ = r / 2;
			haveRtt = true;
			return;
		}
		auto diff = r > srtt_ ? r - srtt_ : srtt_ - r;
		rttvar_ = (rttvar_ * 3 + diff) / 4;
		srtt_ = (srtt_ * 7 + r) / 8;
	}

	void onAck(uint32_t ack, uint32_t sack, Clock::time_point now)
	{
		if(ack > nextSeq)
			return; // nonsense
		bool progressed{};
		for(auto it = inflight.begin(); it != inflight.end() && it->first < ack;)
		{
			if(it->second.tries == 1 && !it->second.sacked)
				sample(now - it->second.sent); // only sent once: the round trip is clear
			it = inflight.erase(it);
			progressed = true;
		}
		if(ack > sndUna)
			sndUna = ack;
		for(int i = 0; i < 32; i++)
		{
			if(!(sack & (1u << i)))
				continue;
			if(auto it = inflight.find(ack + 1 + i); it != inflight.end() && !it->second.sacked)
			{
				if(it->second.tries == 1)
					sample(now - it->second.sent);
				it->second.sacked = true;
				it->second.data.clear();
				it->second.data.shrink_to_fit();
				progressed = true;
			}
		}
		if(progressed || inflight.empty())
			lastProgress = now;
	}
};

}
