// Voice chat signal path checks (Opus + SpeexDSP):
//   g++ -std=c++23 -O2 -I../../src/netplay -I<sdk>/include -I<sdk>/include/opus voice_test.cc -L<sdk>/lib -lopus -lspeexdsp
// Optional argument: a mono 16-bit WAV with speech (any rate).
#include "VoiceDsp.hh"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace EmuEx::Netplay::Dsp;

static int failures;
#define CHECK(cond, ...) do { if(!(cond)) { failures++; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while(0)

static double db(double x) { return 20 * std::log10(std::max(x, 1e-12)); }

static std::vector<int16_t> resampled(const std::vector<int16_t> &in, int from, int to)
{
	Resampler r;
	r.init(from, to, 8);
	std::vector<int16_t> out;
	r.process(in, out);
	return out;
}

static std::vector<int16_t> loadWav(const char *path)
{
	std::ifstream f(path, std::ios::binary);
	std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
	if(b.size() < 44)
		return {};
	auto u32 = [&](size_t o){ uint32_t v; std::memcpy(&v, &b[o], 4); return v; };
	auto u16 = [&](size_t o){ uint16_t v; std::memcpy(&v, &b[o], 2); return v; };
	size_t p = 12;
	int rate = 0, ch = 1;
	std::vector<int16_t> s;
	while(p + 8 <= b.size())
	{
		auto id = std::string(&b[p], 4);
		auto len = u32(p + 4);
		if(id == "fmt ")
		{
			ch = u16(p + 10);
			rate = int(u32(p + 12));
		}
		else if(id == "data")
		{
			for(size_t i = p + 8; i + 2 * ch <= p + 8 + len && i + 2 <= b.size(); i += 2 * ch)
			{
				int16_t v;
				std::memcpy(&v, &b[i], 2);
				s.push_back(v);
			}
		}
		p += 8 + len + (len & 1);
	}
	if(!rate)
		return {};
	return resampled(s, rate, voiceRate);
}

// syllables: a voice whose pitch glides, through a moving formant-like filter, with breath
static std::vector<int16_t> syntheticSpeech(uint32_t voice = 3)
{
	std::vector<int16_t> s;
	std::mt19937 rng{voice};
	std::normal_distribution<double> breath{0, 1};
	for(int w = 0; w < 30; w++)
	{
		int len = 150 + rng() % 400, gap = 60 + rng() % 500;
		double f0a = 100 + rng() % 120, f0b = f0a * (.8 + (rng() % 40) / 100.0);
		double fa = 400 + rng() % 600, fb = 900 + rng() % 1500;
		double phase = 0, y1 = 0, y2 = 0;
		int n = len * 16;
		for(int i = 0; i < n; i++)
		{
			double x = double(i) / n, env = std::sin(M_PI * x);
			double f0 = f0a + (f0b - f0a) * x;
			phase += f0 / 16000.0;
			if(phase >= 1)
				phase -= 1;
			double src = (phase < .1 ? 1 - phase * 10 : 0) * 3 + breath(rng) * .15; // glottal pulse train + breath
			// a resonance sliding from fa to fb
			double fc = fa + (fb - fa) * x, r = .97, th = 2 * M_PI * fc / 16000;
			double y = src + 2 * r * std::cos(th) * y1 - r * r * y2;
			y2 = y1;
			y1 = y;
			s.push_back(int16_t(std::clamp(env * 900 * y, -30000.0, 30000.0)));
		}
		s.insert(s.end(), gap * 16, 0);
	}
	return s;
}

static std::vector<float> envelope(const std::vector<int16_t> &v, int rate)
{
	std::vector<float> e;
	size_t blk = rate / 100;
	for(size_t i = 0; i + blk <= v.size(); i += blk)
		e.push_back(rms({v.data() + i, blk}));
	return e;
}

// best correlation of two loudness envelopes over a range of delays (10ms steps)
static double envCorrelation(const std::vector<float> &a, const std::vector<float> &b, int &bestLag)
{
	double best = -1;
	for(int lag = 0; lag < 40; lag++)
	{
		double sa = 0, sb = 0, sab = 0, saa = 0, sbb = 0;
		size_t n = 0;
		for(size_t i = 0; i < a.size() && i + lag < b.size(); i++, n++)
		{
			double x = a[i] > 1 ? std::log(a[i]) : 0, y = b[i + lag] > 1 ? std::log(b[i + lag]) : 0;
			sa += x; sb += y; sab += x * y; saa += x * x; sbb += y * y;
		}
		double cov = sab - sa * sb / n, va = saa - sa * sa / n, vb = sbb - sb * sb / n;
		double c = cov / std::sqrt(std::max(va * vb, 1e-9));
		if(c > best)
		{
			best = c;
			bestLag = lag;
		}
	}
	return best;
}

// this side's talker in the echo tests: someone else than the other side (with a
// recording, the same voice later in it)
static std::vector<int16_t> nearVoice;

struct Run
{
	std::vector<std::vector<uint8_t>> packets;
	std::vector<int> perFrame;     // packets out after each 20ms of microphone
	std::vector<float> processed;  // level after echo cancelling and noise suppression, per frame
	std::vector<float> micLevel;
};

// mic at 16kHz through the send chain; far (optional, 16kHz) played at 48kHz meanwhile
static Run sendThrough(const std::vector<int16_t> &mic, const std::vector<int16_t> *far = nullptr)
{
	VoiceSendChain chain;
	std::string err;
	chain.init(voiceRate, err);
	std::vector<int16_t> far48;
	if(far)
		far48 = resampled(*far, voiceRate, 48000);
	Run r;
	size_t frames = mic.size() / frameSamples;
	for(size_t f = 0; f < frames; f++)
	{
		// what the speaker plays for this 20ms goes to the canceller before the microphone hears it
		if(far)
		{
			size_t at = f * 960;
			std::vector<int16_t> blk(960, 0);
			for(size_t i = 0; i < 960 && at + i < far48.size(); i++)
				blk[i] = far48[at + i];
			chain.pushReference(blk, 48000);
		}
		size_t before = r.packets.size();
		chain.pushMic({mic.data() + f * frameSamples, size_t(frameSamples)}, {},
			[&](std::span<const uint8_t> p){ r.packets.emplace_back(p.begin(), p.end()); });
		r.perFrame.push_back(int(r.packets.size() - before));
		r.processed.push_back(rms(chain.lastProcessed()));
		r.micLevel.push_back(rms({mic.data() + f * frameSamples, size_t(frameSamples)}));
	}
	return r;
}

static std::vector<bool> sentFrames(const Run &r)
{
	std::vector<bool> sent(r.perFrame.size());
	for(size_t f = 0; f < r.perFrame.size(); f++)
		for(int k = 0; k < r.perFrame[f]; k++)
			if(f + 1 >= size_t(r.perFrame[f] - k))
				sent[f + 1 - r.perFrame[f] + k] = true;
	return sent;
}

static void testCodecAndGate(const std::vector<int16_t> &speech)
{
	std::printf("== speech through Opus (encode, decode)\n");
	std::mt19937 rng{7};
	std::normal_distribution<float> noise{0, 40};
	auto mic = speech;
	for(auto &v : mic)
		v = int16_t(std::clamp(v + noise(rng), -32768.f, 32767.f));
	auto r = sendThrough(mic);
	size_t bytes = 0;
	for(auto &p : r.packets)
		bytes += p.size();
	std::printf("   %zu packets, average %.0f bytes (%.1f kbit/s while talking)\n", r.packets.size(),
		double(bytes) / std::max<size_t>(r.packets.size(), 1), r.packets.empty() ? 0 : bytes * 8.0 / (r.packets.size() * .02) / 1000);
	CHECK(!r.packets.empty(), "nothing sent");
	// decode at 48kHz like a phone plays it
	VoicePlayer pl;
	pl.setOutputRate(48000);
	std::vector<int16_t> out;
	int16_t buf[960];
	double t = 0;
	size_t pi = 0;
	auto sent = sentFrames(r);
	for(size_t f = 0; f < sent.size() + 20; f++, t += .02)
	{
		// the packets for this frame arrive now
		if(f < r.perFrame.size())
			for(int k = 0; k < r.perFrame[f] && pi < r.packets.size(); k++, pi++)
				pl.receive(1, r.packets[pi], t);
		pl.fill(buf, 960, 1, t);
		out.insert(out.end(), buf, buf + 960);
	}
	// only the sent parts can come out: compare loudness over time
	std::vector<int16_t> sentSpeech;
	for(size_t f = 0; f < sent.size(); f++)
		for(int i = 0; i < frameSamples; i++)
			sentSpeech.push_back(sent[f] ? speech[f * frameSamples + i] : 0);
	int lag{};
	double c = envCorrelation(envelope(sentSpeech, voiceRate), envelope(out, 48000), lag);
	std::printf("   loudness over time matches the input: correlation %.2f, delay %dms\n", c, lag * 10);
	CHECK(c > .85, "envelope correlation %.2f", c);

	std::printf("== which microphone frames go out\n");
	int speechFrames = 0, sentSpeechFrames = 0, bursts = 0, clipped = 0, pieces = 0;
	bool inBurst = false, prev = false;
	for(size_t f = 0; f < sent.size(); f++)
	{
		bool sp = rms({speech.data() + f * frameSamples, size_t(frameSamples)}) > 300;
		if(sp)
		{
			speechFrames++;
			sentSpeechFrames += sent[f];
			if(!inBurst)
			{
				bursts++;
				clipped += !sent[f];
			}
		}
		inBurst = sp;
		if(sent[f] && !prev)
			pieces++;
		prev = sent[f];
	}
	std::printf("   %d speech frames in %d bursts: sent %.0f%%, word starts cut %d, pieces %d\n", speechFrames, bursts,
		100.0 * sentSpeechFrames / std::max(speechFrames, 1), clipped, pieces);
	CHECK(sentSpeechFrames >= speechFrames * 97 / 100, "speech sent %d/%d", sentSpeechFrames, speechFrames);
	CHECK(clipped == 0, "%d word starts cut", clipped);
}

// a phone: its speaker's sound back in its microphone 60ms later (the audio paths'
// delay), mostly directly, with the room's reflections dying away over about 150ms
static std::vector<int16_t> echoOf(const std::vector<int16_t> &far, float gain, float reverb = .03f, size_t delay = 960)
{
	std::vector<float> h(delay + 16000 * 9 / 100, 0.f);
	std::mt19937 rng{5};
	std::normal_distribution<float> n{0, 1};
	h[delay] = 1;
	for(size_t i = delay + 1; i < h.size(); i++)
		h[i] = n(rng) * reverb * std::exp(-(i - float(delay)) / 400.f);
	std::vector<int16_t> out(far.size());
	for(size_t i = 0; i < far.size(); i++)
	{
		double acc = 0;
		for(size_t k = delay; k < h.size() && k <= i; k++)
			acc += h[k] * far[i - k];
		out[i] = int16_t(std::clamp(acc * gain, -32768.0, 32767.0));
	}
	return out;
}

// harsh: a loud speaker in a room with hard walls, the echo louder than what's played;
// late: the phone's sound comes back 500ms later, more than the canceller covers
static void testEcho(const std::vector<int16_t> &speech, bool harsh = false, bool late = false)
{
	std::printf(late ? "== echo too late for the canceller (500ms)\n" :
		harsh ? "== echo cancelling, loud speaker in an echoing room\n" : "== echo cancelling\n");
	std::mt19937 rng{9};
	std::normal_distribution<float> noise{0, 30};
	// the other side's voice, looped for a while so the canceller can learn the room
	std::vector<int16_t> far;
	while(far.size() < size_t(voiceRate * 24))
		far.insert(far.end(), speech.begin(), speech.end());
	far.resize(voiceRate * 24);
	auto echo = late ? echoOf(far, .5f, .03f, 8000) : harsh ? echoOf(far, .5f, .25f) : echoOf(far, .5f);
	std::vector<int16_t> mic(far.size());
	for(size_t i = 0; i < far.size(); i++)
		mic[i] = int16_t(std::clamp(echo[i] + noise(rng), -32768.f, 32767.f));
	auto r = sendThrough(mic, &far);
	// after 8s: how much quieter the processed signal is than the echo was
	double eMic = 0, eOut = 0;
	int farFrames = 0, sentEcho = 0;
	for(size_t f = 400; f < r.perFrame.size(); f++)
	{
		if(rms({far.data() + f * frameSamples, size_t(frameSamples)}) < 300)
			continue;
		farFrames++;
		eMic += double(r.micLevel[f]) * r.micLevel[f];
		eOut += double(r.processed[f]) * r.processed[f];
		sentEcho += r.perFrame[f] > 0;
	}
	double erle = db(std::sqrt(eMic / std::max(eOut, 1.0)));
	std::printf("   echo removed: %.1fdB; frames of only echo sent: %d of %d\n", erle, sentEcho, farFrames);
	CHECK(harsh || late || erle > 15, "echo only %.1fdB down", erle);
	CHECK(sentEcho <= farFrames / (harsh || late ? 20 : 50), "echo sent %d/%d", sentEcho, farFrames);

	// both talking: this side's voice (shifted) over the echo
	std::vector<int16_t> near(far.size(), 0);
	size_t shift = voiceRate * 13 / 10;
	for(size_t i = shift; i < far.size(); i++)
		near[i] = nearVoice[(i - shift) % nearVoice.size()];
	std::vector<int16_t> both(far.size());
	for(size_t i = 0; i < far.size(); i++)
		both[i] = int16_t(std::clamp(int(mic[i]) + near[i], -32768, 32767));
	auto rb = sendThrough(both, &far);
	auto sent = sentFrames(rb);
	int nearFrames = 0, nearSent = 0;
	for(size_t f = 400; f < sent.size(); f++)
	{
		if(rms({near.data() + f * frameSamples, size_t(frameSamples)}) < 300)
			continue;
		nearFrames++;
		nearSent += sent[f];
	}
	std::printf("   both talking at once: %.0f%% of this side's speech sent\n", 100.0 * nearSent / std::max(nearFrames, 1));
	// there, keeping the echo out comes first
	CHECK(harsh || late || nearSent >= nearFrames * 85 / 100, "double talk %d/%d", nearSent, nearFrames);
}

// earphones: the other side talks on and on, none of it reaches the microphone
static void testEarphones(const std::vector<int16_t> &speech)
{
	std::printf("== earphones, the other side talking all the time\n");
	std::mt19937 rng{13};
	std::normal_distribution<float> noise{0, 30};
	std::vector<int16_t> far;
	while(far.size() < size_t(voiceRate * 20))
		far.insert(far.end(), speech.begin(), speech.end());
	far.resize(voiceRate * 20);
	std::vector<int16_t> mic(far.size());
	size_t shift = voiceRate * 7 / 10;
	for(size_t i = 0; i < far.size(); i++)
		mic[i] = int16_t(std::clamp((i >= shift ? nearVoice[(i - shift) % nearVoice.size()] : 0) + noise(rng), -32768.f, 32767.f));
	auto sent = sentFrames(sendThrough(mic, &far));
	int nearFrames = 0, nearSent = 0;
	for(size_t f = 150; f < sent.size(); f++) // after 3s
	{
		size_t at = f * frameSamples;
		if(at < shift || rms({nearVoice.data() + (at - shift) % nearVoice.size(), std::min<size_t>(frameSamples, nearVoice.size() - (at - shift) % nearVoice.size())}) < 300)
			continue;
		nearFrames++;
		nearSent += sent[f];
	}
	std::printf("   this side's speech sent: %.0f%%\n", 100.0 * nearSent / std::max(nearFrames, 1));
	CHECK(nearSent >= nearFrames * 95 / 100, "earphones %d/%d", nearSent, nearFrames);
}

// TCP: late but in order; UDP: 5% lost, the rest in any order
static void testNetwork(const std::vector<int16_t> &speech, bool udp = false)
{
	std::printf(udp ? "== playing through UDP (5%% lost, out of order)\n" : "== playing through an uneven network\n");
	// a steady tone so silences show
	std::vector<int16_t> tone(voiceRate * 20);
	for(size_t i = 0; i < tone.size(); i++)
		tone[i] = int16_t(6000 * std::sin(2 * M_PI * 440 * i / voiceRate));
	(void)speech;
	OpusEncoder *enc = opus_encoder_create(voiceRate, 1, OPUS_APPLICATION_VOIP, nullptr);
	opus_encoder_ctl(enc, OPUS_SET_BITRATE(bitrate));
	opus_encoder_ctl(enc, OPUS_SET_INBAND_FEC(1));
	opus_encoder_ctl(enc, OPUS_SET_PACKET_LOSS_PERC(10));
	std::mt19937 rng{11};
	struct Pkt { double at; std::vector<uint8_t> data; };
	std::vector<Pkt> pkts;
	uint16_t seq = 0;
	int dropped = 0;
	for(size_t f = 0; f + frameSamples <= tone.size(); f += frameSamples)
	{
		uint8_t b[maxPacketBytes];
		seq++;
		b[0] = seq;
		b[1] = seq >> 8;
		int n = opus_encode(enc, tone.data() + f, frameSamples, b + 2, maxPacketBytes - 2);
		double sentAt = f / double(voiceRate);
		double delay = .02 + (rng() % 100) / 1000.0 * ((rng() % 4) == 0 ? 1 : .3);
		if(udp && rng() % 100 < 5)
		{
			dropped++;
			continue;
		}
		pkts.push_back({sentAt + delay, std::vector<uint8_t>(b, b + n + 2)});
	}
	opus_encoder_destroy(enc);
	if(udp)
	{
		std::ranges::stable_sort(pkts, {}, &Pkt::at); // arrive when they arrive
	}
	else
	{
		for(size_t i = 1; i < pkts.size(); i++) // TCP keeps them in order
			pkts[i].at = std::max(pkts[i].at, pkts[i - 1].at);
	}
	VoicePlayer pl;
	pl.setOutputRate(44100);
	size_t next = 0;
	int16_t out[441];
	long silent = 0, blocks = 0;
	for(double t = 0; t < 20.2; t += .01)
	{
		while(next < pkts.size() && pkts[next].at <= t)
			pl.receive(1, pkts[next++].data, t);
		float lvl = pl.fill(out, 441, 1, t);
		if(t > 8 && t < 19.5)
		{
			blocks++;
			silent += lvl < 100;
		}
	}
	std::printf("   44.1kHz output: underruns %d, buffer %dms, after settling %.1f%% of the time silent", pl.underrunCount(), pl.primeMs(),
		100.0 * silent / blocks);
	if(udp)
		std::printf("; %d lost, %d made up for", dropped, pl.lostCount());
	std::printf("\n");
	if(udp)
		CHECK(pl.lostCount() >= dropped * 8 / 10, "lost packets not made up for: %d of %d", pl.lostCount(), dropped);
	CHECK(silent * 100 < blocks, "silent %ld/%ld", silent, blocks);
}

int main(int argc, char **argv)
{
	std::vector<int16_t> speech;
	if(argc > 1)
		speech = loadWav(argv[1]);
	if(speech.empty())
	{
		speech = syntheticSpeech();
		nearVoice = syntheticSpeech(4);
	}
	else
	{
		nearVoice = speech;
	}
	std::printf("speech: %.1fs%s\n", speech.size() / double(voiceRate), argc > 1 ? " from the recording" : " (synthetic)");
	testCodecAndGate(speech);
	testEcho(speech);
	testEcho(speech, true);
	testEcho(speech, false, true);
	testEarphones(speech);
	testNetwork(speech);
	testNetwork(speech, true);
	std::printf(failures ? "\n%d FAILED\n" : "\nALL PASSED\n", failures);
	return failures ? 1 : 0;
}
