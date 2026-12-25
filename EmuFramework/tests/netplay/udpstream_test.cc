// UdpStream over a simulated lossy, reordering, delaying path: everything arrives, in
// order, in reasonable time
#include "UdpStream.hh"
#include <cstdio>
#include <random>
#include <vector>

using namespace EmuEx::Netplay;
using Clock = UdpStream::Clock;
using namespace std::chrono_literals;

static int failures;
#define CHECK(cond, ...) do { if(!(cond)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while(0)

struct InFlight
{
	Clock::time_point at;
	int to;
	std::vector<uint8_t> data;
};

static void run(const char *name, double loss, int delayMs, int jitterMs, size_t bigSize)
{
	std::mt19937 rng{1234};
	std::uniform_real_distribution<double> u{0, 1};
	UdpStream s[2];
	std::vector<uint8_t> want[2], got[2];
	// 0 sends a big block (a game file), 1 small messages (keys) all along
	for(size_t i = 0; i < bigSize; i++)
		want[1].push_back(uint8_t(i * 7 + i / 300));
	s[0].write(want[1]);
	std::vector<InFlight> net;
	auto t = Clock::now();
	auto start = t;
	size_t packets = 0, dropped = 0;
	int smallSent = 0;
	for(int ms = 0; ms < 120000; ms++)
	{
		t += 1ms;
		if(ms % 16 == 0 && smallSent < 600)
		{
			uint8_t msg[24];
			for(auto &b : msg)
				b = uint8_t(smallSent + (&b - msg));
			s[1].write(msg);
			want[0].insert(want[0].end(), msg, msg + sizeof(msg));
			smallSent++;
		}
		for(int side = 0; side < 2; side++)
		{
			s[side].pump(t, [&](std::span<const uint8_t> p)
			{
				packets++;
				if(u(rng) < loss)
				{
					dropped++;
					return;
				}
				int d = delayMs + int(u(rng) * jitterMs);
				net.push_back({t + std::chrono::milliseconds{d}, 1 - side, {p.begin(), p.end()}});
			});
		}
		for(auto it = net.begin(); it != net.end();)
		{
			if(it->at <= t)
			{
				s[it->to].receive(it->data, t, got[it->to]);
				it = net.erase(it);
			}
			else
				++it;
		}
		if(got[1].size() == want[1].size() && got[0].size() == want[0].size() && smallSent >= 600)
			break;
		CHECK(!s[0].failed(t) && !s[1].failed(t), "%s: gave up at %dms", name, ms);
		if(s[0].failed(t) || s[1].failed(t))
			return;
	}
	auto took = std::chrono::duration_cast<std::chrono::milliseconds>(t - start).count();
	CHECK(got[1] == want[1], "%s: big block %zu of %zu bytes, intact:%d", name, got[1].size(), want[1].size(),
		got[1].size() == want[1].size() && got[1] == want[1]);
	CHECK(got[0] == want[0], "%s: small messages %zu of %zu bytes", name, got[0].size(), want[0].size());
	std::printf("%s: %zu bytes one way, %zu the other in %lldms, %zu packets (%zu lost), round trip %lldms, unacked %zu/%zu\n",
		name, got[1].size(), got[0].size(), (long long)took, packets, dropped, (long long)s[0].roundTrip().count(),
		s[0].unacked(), s[1].unacked());
}

// how long a small message takes when the network loses packets: what the game's keys see
static void latency(double loss)
{
	std::mt19937 rng{99};
	std::uniform_real_distribution<double> u{0, 1};
	UdpStream s[2];
	std::vector<InFlight> net;
	std::vector<uint8_t> got;
	auto t = Clock::now();
	std::vector<Clock::time_point> sentAt;
	std::vector<long long> lat;
	size_t delivered = 0;
	for(int ms = 0; ms < 30000; ms++)
	{
		t += 1ms;
		if(ms % 16 == 0)
		{
			uint8_t b = uint8_t(sentAt.size());
			s[0].write({&b, 1});
			sentAt.push_back(t);
		}
		for(int side = 0; side < 2; side++)
		{
			s[side].pump(t, [&](std::span<const uint8_t> p)
			{
				if(u(rng) < loss)
					return;
				net.push_back({t + 40ms, 1 - side, {p.begin(), p.end()}});
			});
		}
		for(auto it = net.begin(); it != net.end();)
		{
			if(it->at <= t)
			{
				s[it->to].receive(it->data, t, got);
				it = net.erase(it);
			}
			else
				++it;
		}
		while(delivered < got.size())
			lat.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(t - sentAt[delivered++]).count());
	}
	std::ranges::sort(lat);
	CHECK(!lat.empty(), "no messages");
	if(lat.empty())
		return;
	auto p50 = lat[lat.size() / 2], p99 = lat[lat.size() * 99 / 100];
	std::printf("latency with %.0f%% loss, 40ms each way: median %lldms, 99%% within %lldms\n", loss * 100, p50, p99);
	CHECK(p50 <= 50, "median %lld", p50);
	CHECK(p99 <= (loss > .1 ? 400 : loss > 0 ? 200 : 50), "99%% %lld", p99);
}

int main()
{
	run("clean", 0, 30, 0, 2 << 20);
	run("10% loss, jitter", .1, 30, 40, 2 << 20);
	run("30% loss, reordering", .3, 20, 80, 512 << 10);
	latency(0);
	latency(.05);
	latency(.2);
	if(failures)
	{
		std::printf("%d FAILED\n", failures);
		return 1;
	}
	std::printf("ALL PASSED\n");
	return 0;
}
