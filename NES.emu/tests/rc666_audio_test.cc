// RC666 (mapper 666) expansion audio, each unit alone: a note set through its registers
// comes out at the pitch the registers ask for, as a clean tone (its energy in the
// note's harmonics, not spread as noise), within range, and silent when keyed off; a
// saved state carries on exactly like the original
//
// g++ -std=c++23 -O2 -I../src/fceu/boards rc666_audio_test.cc ../src/fceu/boards/rc666opll.cpp -o rc666_audio_test
#include "rc666audio.h"
#include <chrono>
#include <complex>
#include <memory>
#include <cstdio>
#include <functional>
#include <vector>

using namespace RC666Audio;

static int failures;
#define CHECK(cond, ...) do { if(!(cond)) { std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while(0)

constexpr int rate = 48000;
constexpr double cpuRate = RC666Audio::cpuHz;

// render seconds of one channel at 48 kHz: the unit clocked per CPU cycle like the board,
// its output in Mesen2's mixer weights, as a share of the 2A03's full scale there (about 5000)
static std::vector<double> render(Unit &u, Channel ch, double seconds)
{
	std::vector<double> out;
	double t = 0;
	long done = 0;
	for(int i = 0; i < seconds * rate; i++)
	{
		t += cpuRate / rate;
		long target = (long)t;
		for(; done < target; done++)
			u.clock();
		out.push_back(u.st.out[ch] * mixWeight[ch] / 5000.0);
	}
	return out;
}

// strongest frequency (Hz, refined between bins) and how much of the energy (above
// 30 Hz) lies within 1.5% of its harmonics
static void analyse(const std::vector<double> &x, double &freq, double &harmonicShare, double &peak)
{
	size_t n = 1;
	while(n * 2 <= x.size())
		n *= 2;
	std::vector<std::complex<double>> a(n);
	double mean = 0;
	for(size_t i = 0; i < n; i++)
		mean += x[i];
	mean /= n;
	peak = 0;
	for(size_t i = 0; i < n; i++)
	{
		double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1));
		a[i] = (x[i] - mean) * w;
		peak = std::max(peak, std::fabs(x[i]));
	}
	// iterative FFT
	for(size_t i = 1, j = 0; i < n; i++)
	{
		size_t bit = n >> 1;
		for(; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if(i < j)
			std::swap(a[i], a[j]);
	}
	for(size_t len = 2; len <= n; len <<= 1)
	{
		auto w = std::polar(1.0, -2 * M_PI / len);
		for(size_t i = 0; i < n; i += len)
		{
			std::complex<double> wn = 1;
			for(size_t k = 0; k < len / 2; k++, wn *= w)
			{
				auto u = a[i + k], v = a[i + k + len / 2] * wn;
				a[i + k] = u + v;
				a[i + k + len / 2] = u - v;
			}
		}
	}
	std::vector<double> p(n / 2);
	for(size_t i = 0; i < n / 2; i++)
		p[i] = std::norm(a[i]);
	double binHz = (double)rate / n;
	size_t lo = (size_t)(30 / binHz), best = lo;
	for(size_t i = lo; i < n / 2; i++)
		if(p[i] > p[best])
			best = i;
	// parabolic refinement on log power
	double refined = best;
	if(best > 0 && best + 1 < n / 2)
	{
		double l = std::log(p[best - 1] + 1e-30), c = std::log(p[best] + 1e-30), r = std::log(p[best + 1] + 1e-30);
		refined += 0.5 * (l - r) / (l - 2 * c + r);
	}
	freq = refined * binHz;
	// the fundamental may be weaker than a harmonic: try submultiples that explain it
	double total = 0, harm = 0;
	for(size_t i = lo; i < n / 2; i++)
		total += p[i];
	auto shareFor = [&](double f0)
	{
		double h = 0;
		for(size_t i = lo; i < n / 2; i++)
		{
			double f = i * binHz, k = std::round(f / f0);
			if(k >= 1 && std::fabs(f - k * f0) <= std::max(1.5 * binHz, f * 0.015))
				h += p[i];
		}
		return h;
	};
	harm = shareFor(freq);
	for(int d = 2; d <= 4; d++)
	{
		double h = shareFor(freq / d);
		if(h > harm * 1.02 && freq / d > 30)
		{
			harm = h;
			freq /= d;
		}
	}
	harmonicShare = total > 0 ? harm / total : 0;
}

static void expectTone(const char *name, const std::vector<double> &x, double wantHz, double minShare = 0.9)
{
	double f, share, peak;
	analyse(x, f, share, peak);
	std::printf("%-34s want %8.2f Hz  got %8.2f Hz  clean %5.1f%%  peak %.3f\n", name, wantHz, f, share * 100, peak);
	CHECK(std::fabs(f - wantHz) / wantHz < 0.01, "%s: %.2f Hz, wanted %.2f", name, f, wantHz);
	CHECK(share >= minShare, "%s: only %.1f%% of the energy in the note's harmonics", name, share * 100);
	CHECK(peak > 0.005 && peak < 1.0, "%s: peak %.3f", name, peak);
}

static void expectSilent(const char *name, const std::vector<double> &x)
{
	double lo = 1e9, hi = -1e9;
	for(size_t i = x.size() / 4; i < x.size(); i++)
	{
		lo = std::min(lo, x[i]);
		hi = std::max(hi, x[i]);
	}
	std::printf("%-34s swing %.5f\n", name, hi - lo);
	CHECK(hi - lo < 1e-3, "%s: still sounding (swing %.5f)", name, hi - lo);
}

int main(int argc, char **argv)
{
	auto unit = std::make_unique<Unit>();
	Unit &u = *unit;
	// VRC6: pulse 1 at period 0x1FC, duty 8/16, volume 15
	{
		u.reset();
		u.writeMapperAudioRegister(0x41A9, 0x03); // outputs on
		u.writeVrc6Mirror(0x9000, 0x7F);
		u.writeVrc6Mirror(0x9001, 0xFC);
		u.writeVrc6Mirror(0x9002, 0x81);
		expectTone("VRC6 pulse", render(u, chVrc6, 1), cpuRate / (16 * (0x1FC + 1)));
		u.writeVrc6Mirror(0x9002, 0x01);
		expectSilent("VRC6 pulse keyed off", render(u, chVrc6, 0.3));
		// saw at period 0x150, rate 42 (through $41A6-$41A8)
		u.reset();
		u.writeMapperAudioRegister(0x41A9, 0x03);
		u.writeMapperAudioRegister(0x41A6, 42);
		u.writeMapperAudioRegister(0x41A7, 0x50);
		u.writeMapperAudioRegister(0x41A8, 0x81);
		expectTone("VRC6 saw ($41A6)", render(u, chVrc6, 1), cpuRate / (14 * (0x150 + 1)));
		u.writeMapperAudioRegister(0x41A9, 0x00);
		expectSilent("VRC6 outputs off ($41A9)", render(u, chVrc6, 0.3));
	}
	// FDS: a sine-ish wave, frequency 0x200, volume 32, no modulation
	{
		u.reset();
		u.writeFdsRegister(0x4089, 0x80);
		for(int i = 0; i < 64; i++)
			u.writeFdsRegister(0x4040 + i, (uint8)std::lround(31.5 + 31.5 * std::sin(2 * M_PI * i / 64)));
		u.writeFdsRegister(0x4089, 0x00);
		u.writeFdsRegister(0x4080, 0x80 | 32);
		u.writeFdsRegister(0x4087, 0x80);
		u.writeFdsRegister(0x4082, 0x00);
		u.writeFdsRegister(0x4083, 0x02);
		expectTone("FDS wave", render(u, chFds, 1), cpuRate * 0x200 / (65536.0 * 64));
		u.writeFdsRegister(0x4083, 0x82);
		expectSilent("FDS halted", render(u, chFds, 0.3));
	}
	// VRC7 (emu2413): patch 1, fnum 0x16B block 4, volume 0 (loudest)
	{
		u.reset();
		auto reg = [&](uint8 r, uint8 v){ u.writeVrc7RegSelect(r); u.writeVrc7RegData(v); };
		reg(0x30, 0x10);
		reg(0x10, 0x6B);
		reg(0x20, 0x10 | (4 << 1) | 1);
		// the carrier's multiplier for patch 1 is 1
		expectTone("VRC7 patch 1", render(u, chVrc7, 1), 49716.0 * (0x16B * 16.0 / 524288), 0.8);
		reg(0x20, (4 << 1) | 1);
		expectSilent("VRC7 key off (after release)", render(u, chVrc7, 2));
		// and through $41AC/$41AD, muted by $41AE
		reg(0x20, 0x10 | (4 << 1) | 1);
		u.writeMapperAudioRegister(0x41AE, 0x00);
		expectSilent("VRC7 muted ($41AE)", render(u, chVrc7, 0.3));
	}
	// N163: one channel, wave of 32 samples (a square in the nibbles), frequency 0x2000
	{
		u.reset();
		u.writeMapperAudioRegister(0x41B0, 0x80); // auto increment from 0
		for(int i = 0; i < 16; i++)
			u.writeMapperAudioRegister(0x41B1, i < 8 ? 0xFF : 0x00);
		auto ram = [&](uint8 a, uint8 v){ u.writeMapperAudioRegister(0xF800, a); u.writeMapperAudioRegister(0x41B1, v); };
		uint32 freq = 0x2000;
		ram(0x78, freq & 255);
		ram(0x7A, (freq >> 8) & 255);
		ram(0x7C, ((256 - 32) & 0xFC) | ((freq >> 16) & 3));
		ram(0x7E, 0);      // wave at 0
		ram(0x7F, 0x0F);   // one channel, volume 15
		double want = cpuRate / 15 * freq / (65536.0 * 32);
		expectTone("N163 one channel", render(u, chN163, 1), want);
		ram(0x7F, 0x00);
		expectSilent("N163 volume 0", render(u, chN163, 0.3));
	}
	// Sunsoft 5B: channel A tone, period 0x100, volume 15
	{
		u.reset();
		auto reg = [&](uint8 r, uint8 v){ u.writeMapperAudioRegister(0xC000, r); u.writeMapperAudioRegister(0xE000, v); };
		reg(0, 0x00);
		reg(1, 0x01);
		reg(7, 0x3E); // tone A on, noise off
		reg(8, 0x0F);
		expectTone("5B tone A", render(u, chS5b, 1), cpuRate / (32 * 0x100));
		reg(8, 0x00);
		expectSilent("5B volume 0", render(u, chS5b, 0.3));
	}
	// MMC5 style unit: pulse 1, period 0x100, constant volume 15, halted length
	{
		u.reset();
		u.writeMapperAudioRegister(0x41C2, 0x8F); // on, volume 15, no PCM
		u.writeMapperAudioRegister(0x41C1, 0x01);
		u.writeMapperAudioRegister(0x41B8, 0x80 | 0x30 | 15); // duty 50%, halt, constant volume
		u.writeMapperAudioRegister(0x41BA, 0x00);
		u.writeMapperAudioRegister(0x41BB, 0x01);
		expectTone("MMC5 pulse", render(u, chMmc5, 1), cpuRate / (16 * (0x100 + 1)));
		u.writeMapperAudioRegister(0x41C1, 0x00);
		expectSilent("MMC5 pulse disabled", render(u, chMmc5, 0.3));
		// a wavetable voice: a sine in its 256 samples, step 0x0300
		u.reset();
		u.writeMapperAudioRegister(0x41C2, 0xCF); // on, PCM (the V3 unit runs with it), volume 15
		u.writeMapperAudioRegister(0x41CF, 1);    // V3 on
		u.writeMapperAudioRegister(0x41D5, 0);
		for(int i = 0; i < 256; i++)
			u.writeMapperAudioRegister(0x41D6, (uint8)(int8)std::lround(100 * std::sin(2 * M_PI * i / 256)));
		u.writeMapperAudioRegister(0x41D3, 0xF0); // fast attack
		u.writeMapperAudioRegister(0x41D4, 0xF0); // full sustain
		u.writeMapperAudioRegister(0x41D0, 0x00);
		u.writeMapperAudioRegister(0x41D1, 0x03);
		u.writeMapperAudioRegister(0x41D2, 0x80 | 0x0F); // key on, volume 15
		expectTone("V3 wavetable voice", render(u, chMmc5, 1), cpuRate / 56 * 0x0300 / 65536.0, 0.95);
		u.writeMapperAudioRegister(0x41D2, 0x0F); // key off: releases
		u.writeMapperAudioRegister(0x41D4, 0xFF); // fast release
		expectSilent("V3 voice released", render(u, chMmc5, 1.5));
	}
	// V3 1-bit sample channel (effects): bits 1100 repeated make a triangle-like wave, one
	// bit per 54 cycles (rate 15)
	{
		u.reset();
		u.writeMapperAudioRegister(0x41C2, 0xCF);
		u.writeMapperAudioRegister(0x41C5, 15);
		u.writeMapperAudioRegister(0x41C3, 0); // write from 0
		for(int i = 0; i < 4096; i++)
			u.writeMapperAudioRegister(0x41C4, 0x33); // bits 1,1,0,0,1,1,0,0
		u.writeMapperAudioRegister(0x41C6, 0);
		u.writeMapperAudioRegister(0x41C7, 255); // 255 * 128 + 8 bits
		// (it drives the 8-bit DAC, shifted down by 2: a 3 step staircase, so less clean)
		expectTone("V3 1-bit samples", render(u, chMmc5, 0.5), cpuRate / (54 * 4), 0.75);
	}
	// save states: everything playing, saved, then the copy and the original run on alike
	{
		u.reset();
		auto reg7 = [&](uint8 r, uint8 v){ u.writeVrc7RegSelect(r); u.writeVrc7RegData(v); };
		reg7(0x30, 0x10); reg7(0x10, 0x6B); reg7(0x20, 0x10 | (4 << 1) | 1);
		reg7(0x31, 0x52); reg7(0x11, 0x20); reg7(0x21, 0x10 | (3 << 1) | 1);
		u.writeMapperAudioRegister(0x41A9, 0x03);
		u.writeVrc6Mirror(0xB000, 30); u.writeVrc6Mirror(0xB001, 0x80); u.writeVrc6Mirror(0xB002, 0x81);
		u.writeFdsRegister(0x4089, 0x80);
		for(int i = 0; i < 64; i++)
			u.writeFdsRegister(0x4040 + i, i);
		u.writeFdsRegister(0x4089, 0x00); u.writeFdsRegister(0x4080, 0x20); u.writeFdsRegister(0x4082, 0x40); u.writeFdsRegister(0x4083, 0x01);
		u.writeFdsRegister(0x4084, 0x84); u.writeFdsRegister(0x4086, 0x10); u.writeFdsRegister(0x4087, 0x00);
		for(int i = 0; i < 32; i++)
			u.writeFdsRegister(0x4088, i & 7);
		auto reg5b = [&](uint8 r, uint8 v){ u.writeMapperAudioRegister(0xC000, r); u.writeMapperAudioRegister(0xE000, v); };
		reg5b(2, 0x80); reg5b(6, 0x07); reg5b(7, 0x35); reg5b(9, 0x10); reg5b(11, 0x40); reg5b(13, 0x0E);
		for(int i = 0; i < 300000; i++)
			u.clock();
		auto copy = std::make_unique<Unit>();
		static uint8 opll[OpllSave::size];
		OpllSave::pack(u.opll, opll);
		std::memcpy(&copy->st, &u.st, sizeof(State));
		OpllSave::unpack(copy->opll, opll);
		long diffs = 0;
		int32 swing = 0;
		for(int i = 0; i < 1000000; i++)
		{
			u.clock();
			copy->clock();
			if(u.mixed() != copy->mixed())
				diffs++;
			swing = std::max(swing, std::abs(u.mixed()));
		}
		std::printf("save state round trip: %ld differing cycles of 1000000, swing %d\n", diffs, swing);
		CHECK(diffs == 0, "the restored copy differs at %ld cycles", diffs);
		CHECK(swing > 500, "too quiet to tell (%d)", swing);
	}
	// how long a second of all units takes (the board clocks them every CPU cycle)
	{
		auto t0 = std::chrono::steady_clock::now();
		for(int i = 0; i < (int)cpuRate; i++)
			u.clock();
		double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		std::printf("one emulated second of every unit: %.1f ms\n", secs * 1000);
	}
	// speech from the misc ROM's pack (the ROM's path as the argument): each entry decodes
	// to a bounded, voice band signal of a sensible length
	if(argc > 1)
	{
		std::vector<uint8> file;
		if(FILE *f = std::fopen(argv[1], "rb"))
		{
			uint8 buf[65536];
			size_t n;
			while((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
				file.insert(file.end(), buf, buf + n);
			std::fclose(f);
		}
		bool havePack = file.size() > 16777216 + 8 && !std::memcmp(file.data() + 16777216, "RC12IMA1", 8);
		CHECK(havePack, "no speech pack at 16 MiB in %s", argv[1]);
		if(havePack)
		{
			u.reset();
			const uint8 *pack = file.data() + 16777216;
			u.loadSpeech(pack, file.size() - 16777216);
			int entries = 0, checked = 0;
			for(int t = 1; t < 256; t++)
			{
				const uint8 *e = pack + t * 8;
				if(e[6] != 0x66 || e[7] != 0x12)
					continue;
				entries++;
				if(entries > 12)
					continue;
				u.writeMapperAudioRegister(0x41FE, t);
				if(u.readRegister(0x41FE, 0) != 0xD5)
					continue;
				std::vector<double> x;
				int samples = 0;
				while(u.readRegister(0x41FE, 0) == 0xD5 && samples < rate * 10)
				{
					for(int c = 0; c < (int)(cpuRate / rate); c++)
						u.clock();
					x.push_back(u.st.out[chMmc5] * mixWeight[chMmc5] / 5000.0);
					samples++;
				}
				double lo = 0, hi = 0, energy = 0;
				for(double v : x)
				{
					lo = std::min(lo, v);
					hi = std::max(hi, v);
					energy += v * v;
				}
				double secs = (double)samples / rate, rms = std::sqrt(energy / std::max(1, samples));
				std::printf("speech %3d: %.2fs, rms %.3f, %.3f..%.3f\n", t, secs, rms, lo, hi);
				CHECK(secs > 0.1 && secs < 10, "speech %d lasts %.2fs", t, secs);
				CHECK(rms > 0.003 && hi < 0.5 && lo > -0.5, "speech %d level rms %.3f range %.3f..%.3f", t, rms, lo, hi);
				checked++;
			}
			std::printf("speech pack: %d entries, %d checked\n", entries, checked);
			CHECK(checked > 0, "no speech entry played");
		}
	}
	if(failures)
	{
		std::printf("%d FAILED\n", failures);
		return 1;
	}
	std::printf("ALL PASSED\n");
	return 0;
}
