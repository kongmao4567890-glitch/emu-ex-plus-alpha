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

// 「联机对战」's voice chat signal path, laid out like other game voice chat (Mumble):
// microphone -> SpeexDSP resampling -> SpeexDSP echo cancelling against what's playing
// -> SpeexDSP noise suppression and gain -> voice detection -> Opus; and Opus ->
// jitter buffer -> mix. Standard C++, Opus and SpeexDSP only, so tests build it alone.

#include <opus.h>
#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>
#include <speex/speex_resampler.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
#ifdef VOICE_DSP_DEBUG // a line per microphone frame, for tuning
#include <cstdio>
#endif

namespace EmuEx::Netplay::Dsp
{

inline constexpr int voiceRate = 16000;  // what's processed and encoded
inline constexpr int frameSamples = 320; // 20ms
inline constexpr int bitrate = 24000;
inline constexpr size_t maxPacketBytes = 400;

// SpeexDSP's resampler, for a stream of 16-bit samples
class Resampler
{
public:
	Resampler() = default;
	Resampler(const Resampler &) = delete;
	Resampler &operator=(const Resampler &) = delete;
	Resampler(Resampler &&o) noexcept { *this = std::move(o); }
	Resampler &operator=(Resampler &&o) noexcept
	{
		std::swap(st, o.st);
		std::swap(inRate, o.inRate);
		std::swap(outRate, o.outRate);
		return *this;
	}
	~Resampler() { if(st) speex_resampler_destroy(st); }

	void init(int in, int out, int quality = 6)
	{
		if(st)
			speex_resampler_destroy(st);
		st = nullptr;
		inRate = in;
		outRate = out;
		if(in != out)
		{
			int err{};
			st = speex_resampler_init(1, in, out, quality, &err);
			if(st)
				speex_resampler_skip_zeros(st);
		}
	}

	// appends the input, resampled, to out
	void process(std::span<const int16_t> in, std::vector<int16_t> &out)
	{
		if(!st)
		{
			out.insert(out.end(), in.begin(), in.end());
			return;
		}
		while(!in.empty())
		{
			size_t base = out.size();
			spx_uint32_t inLen = in.size();
			spx_uint32_t outLen = spx_uint32_t(uint64_t(in.size()) * outRate / inRate + 32);
			out.resize(base + outLen);
			speex_resampler_process_int(st, 0, in.data(), &inLen, out.data() + base, &outLen);
			out.resize(base + outLen);
			if(!inLen && !outLen)
				break;
			in = in.subspan(inLen);
		}
	}

	int input() const { return inRate; }
	int output() const { return outRate; }

private:
	SpeexResamplerState *st{};
	int inRate{}, outRate{};
};

static inline float rms(std::span<const int16_t> s)
{
	double e = 0;
	for(auto v : s)
		e += double(v) * v;
	return s.empty() ? 0.f : float(std::sqrt(e / s.size()));
}

// soft knee instead of hard clipping: loud voices stay clear instead of crackling
static inline float limit(float v)
{
	constexpr float knee = 22000.f;
	float a = std::abs(v);
	if(a <= knee)
		return v;
	float over = (a - knee) / (32767.f - knee);
	float o = knee + (32767.f - knee) * over / (1.f + over);
	return v < 0 ? -o : o;
}

// Which processed microphone frames go out. A voice is a frame clearly above the
// room's own noise; a little of what came just before goes out with it (so the
// start of a word isn't lost), and it keeps going through the short pauses between
// words. While the other side's voice plays, whatever echo the canceller left must
// not count as a voice. The canceller says how much of each frame was echo: it takes
// most of an echo out but leaves a voice alone, so a frame it cut down a lot isn't
// this side talking. Until it has learned the room (and should it slip), a frame also
// has to be well above the echo left over, learned from the frames that aren't a voice.
class VoiceGate
{
public:
	using Frame = std::array<int16_t, frameSamples>;

	struct Input
	{
		bool pushToTalk{}, talkKeyDown{}, muted{};
		float farLevel{}; // what's playing now (RMS)
		float micLevel{}, cancelledLevel{}; // before and after echo cancelling (RMS)
	};

	static constexpr int prerollFrames = 8;  // 160ms
	static constexpr int holdFrames = 40;    // 800ms

	// frames to send for this 20ms, oldest first
	std::span<const Frame> process(const Frame &f, const Input &io)
	{
		out.clear();
		float level = rms(f);
		lastRms = level;
		// what's playing reaches the microphone up to 600ms later
		farHistory[farPos] = io.farLevel;
		farPos = (farPos + 1) % farHistory.size();
		float farRef = *std::max_element(farHistory.begin(), farHistory.end());
		envHistory[envPos] = {io.farLevel, level};
		envPos = (envPos + 1) % envHistory.size();
		envCount = std::min(envCount + 1, envHistory.size());
		bool farActive = farRef > 150;
		// the room's noise: followed down quickly, up slowly, never from the speaker's sound
		if(!farActive)
		{
			if(level < noiseFloor)
				noiseFloor = std::max(level, noiseFloor * .9f);
			else if(level < noiseFloor * 2.5f)
				noiseFloor = noiseFloor * .995f + level * .005f;
		}
		noiseFloor = std::clamp(noiseFloor, 10.f, 3000.f);
		float threshold = std::max(noiseFloor * 3.f, 200.f);
		bool voice = level > threshold;
		if(farActive)
		{
			float echo = echoRatio * farRef;
			float kept = io.micLevel > 1 ? io.cancelledLevel / io.micLevel : 1.f;
			bool own = kept > .35f && level > std::max(threshold, (hold > 0 ? 1.4f : 2.2f) * echo);
			// should the canceller miss the echo altogether (the phone's sound delayed
			// beyond what it covers): the microphone rising and falling with what played
			// a moment before is that sound, not this side talking over it
			float followed = echoFollowing();
			bool echoByShape = followed > 0 && level < (hold > 0 ? 1.8f : 2.5f) * followed;
			#ifdef VOICE_DSP_DEBUG
			std::printf("GATE level %6.0f far %6.0f farRef %6.0f ratio %.3f thr %5.0f kept %.2f followed %6.0f r %.2f lag %zu own %d shape %d\n", level, io.farLevel, farRef, echoRatio, threshold, kept, followed, dbgR, dbgLag, int(own), int(echoByShape));
			#endif
			own = own && !echoByShape;
			// learned only from frames surely not this side talking: ones the canceller
			// found were echo, or with nothing above the room's noise (with earphones
			// there's no echo at all, and this lets the bar come down)
			if(!own && (kept < .35f || level <= threshold) && hold <= 10 && farRef > 300 && io.farLevel > 300)
			{
				// up quickly, down slower: frames before the echo arrives (it comes late)
				// pull it down, so it follows the echo's loud end
				float r = level / farRef;
				echoRatio = r > echoRatio ? echoRatio * .7f + r * .3f : echoRatio * .98f + r * .02f;
				echoRatio = std::clamp(echoRatio, .01f, .8f);
			}
			if(!own)
				hold = std::min(hold, 10); // what was said is over, the echo isn't more of it
			// a lone loud frame is more likely the canceller slipping than a word starting
			// (the frames before it go out with it anyway)
			ownRun = own && voice ? ownRun + 1 : 0;
			voice = voice && own && (hold > 0 || ownRun >= 2);
		}
		else
		{
			ownRun = 0;
		}
		bool send;
		if(io.pushToTalk)
		{
			send = io.talkKeyDown;
		}
		else
		{
			if(voice)
				hold = holdFrames;
			send = hold > 0;
			if(hold > 0)
				hold--;
		}
		if(io.muted)
			send = false;
		if(send)
		{
			if(!sending)
			{
				for(auto &p : preroll)
					out.push_back(p);
			}
			preroll.clear();
			out.push_back(f);
		}
		else
		{
			preroll.push_back(f);
			if(preroll.size() > size_t(prerollFrames))
				preroll.pop_front();
		}
		sending = send;
		return out;
	}

	bool talking() const { return sending; }
	float level() const { return lastRms; }
	float noise() const { return noiseFloor; }
	float echo() const { return echoRatio; }

private:
	std::vector<Frame> out;
	std::deque<Frame> preroll;
	std::array<float, 32> farHistory{}; // 640ms of the speaker's level (a phone's sound can come back that late)
	size_t farPos{};
	#ifdef VOICE_DSP_DEBUG
	float dbgR{};
	size_t dbgLag{};
	#endif
	static constexpr size_t maxLag = 30; // 600ms
	std::array<uint8_t, 50> lagHistory{}; // the delays the microphone followed the speaker at
	size_t lagPos{}, lagCount{};
	int echoKnown{};       // frames to keep using the echo found last
	size_t knownLag{};
	float knownRatio{};
	struct Env { float far, mic; };
	std::array<Env, 112> envHistory{}; // ~2.2s of the speaker's and the microphone's levels
	size_t envPos{}, envCount{};

	// When the microphone's loudness over the last 1.5s follows the speaker's (at
	// some delay up to 600ms), the level that much echo would have now; 0 when it
	// doesn't follow. An echo comes back with the same delay every time (the phone's
	// own), two people talking only line up now and then, at a different delay each
	// time: the delay has to have been the usual one most of the recent times.
	float echoFollowing()
	{
		constexpr size_t window = 75;
		if(envCount < window + maxLag)
			return 0;
		auto at = [&](size_t back) -> const Env& { return envHistory[(envPos + envHistory.size() - 1 - back) % envHistory.size()]; };
		float bestR = 0, bestRatio = 0;
		size_t bestLag = 0;
		for(size_t lag = 0; lag <= maxLag; lag++)
		{
			double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
			int n = 0;
			std::array<float, window> ratios;
			for(size_t i = 0; i < window; i++)
			{
				float far = at(i + lag).far;
				if(far < 150)
					continue;
				double x = std::log(far), y = std::log(at(i).mic + 1.f);
				sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y;
				ratios[n++] = at(i).mic / far;
			}
			if(n < 30)
				continue;
			double cov = sxy - sx * sy / n, vx = sxx - sx * sx / n, vy = syy - sy * sy / n;
			if(vx < 1e-3 || vy < 1e-3)
				continue;
			float r = float(cov / std::sqrt(vx * vy));
			if(r > bestR)
			{
				std::nth_element(ratios.begin(), ratios.begin() + n / 2, ratios.begin() + n);
				bestR = r;
				bestRatio = ratios[n / 2];
				bestLag = lag;
			}
		}
		#ifdef VOICE_DSP_DEBUG
		dbgR = bestR; dbgLag = bestLag;
		#endif
		// once found, the echo's delay and strength are kept a while: after a pause the
		// window is mostly silence and doesn't show it, but it comes back the same way
		auto remembered = [&]() -> float
		{
			if(!echoKnown)
				return 0;
			echoKnown--;
			return knownRatio * at(knownLag).far;
		};
		if(bestR < .85f)
			return remembered();
		lagHistory[lagPos] = uint8_t(bestLag);
		lagPos = (lagPos + 1) % lagHistory.size();
		lagCount = std::min(lagCount + 1, lagHistory.size());
		if(lagCount < 20)
			return remembered();
		std::array<int, maxLag + 1> votes{};
		for(size_t i = 0; i < lagCount; i++)
			votes[lagHistory[i]]++;
		auto usual = size_t(std::ranges::max_element(votes) - votes.begin());
		int near = votes[usual] + (usual > 0 ? votes[usual - 1] : 0) + (usual < maxLag ? votes[usual + 1] : 0);
		if(near * 10 < int(lagCount) * 6 || (bestLag + 1 < usual || bestLag > usual + 1))
			return remembered();
		echoKnown = 750; // 15s: it stays the same while the phone does (earphones going in change it)
		knownLag = bestLag;
		knownRatio = bestRatio;
		return bestRatio * at(bestLag).far;
	}
	float noiseFloor{150.f};
	float echoRatio{.5f};
	float lastRms{};
	int hold{};
	int ownRun{};
	bool sending{};
};

// Microphone in, Opus packets out. Packets: [sequence u16][opus frame].
class VoiceSendChain
{
public:
	struct Settings
	{
		bool pushToTalk{}, talkKeyDown{}, muted{};
		float gain{1};
	};

	VoiceSendChain() = default;
	VoiceSendChain(const VoiceSendChain &) = delete;
	VoiceSendChain &operator=(const VoiceSendChain &) = delete;
	~VoiceSendChain() { destroy(); }

	bool init(int micRate, std::string &err)
	{
		destroy();
		micResampler.init(micRate, voiceRate);
		int e{};
		enc = opus_encoder_create(voiceRate, 1, OPUS_APPLICATION_VOIP, &e);
		if(!enc)
		{
			err = "无法初始化语音编码";
			return false;
		}
		opus_encoder_ctl(enc, OPUS_SET_BITRATE(bitrate));
		opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(5));
		// over UDP some packets get lost: each one carries a rough copy of the one before
		opus_encoder_ctl(enc, OPUS_SET_INBAND_FEC(1));
		opus_encoder_ctl(enc, OPUS_SET_PACKET_LOSS_PERC(10));
		opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
		opus_encoder_ctl(enc, OPUS_SET_BANDWIDTH(OPUS_BANDWIDTH_WIDEBAND));
		echo = speex_echo_state_init(frameSamples, voiceRate * 3 / 10); // a 300ms tail
		int rate = voiceRate;
		speex_echo_ctl(echo, SPEEX_ECHO_SET_SAMPLING_RATE, &rate);
		pre = speex_preprocess_state_init(frameSamples, voiceRate);
		int on = 1, off = 0;
		int noiseSuppress = -30, echoSuppress = -40, echoSuppressActive = -15;
		// quiet microphones (a phone's call mode, held away) brought up to a clear level
		float agcLevel = 12000;
		int agcMaxGain = 30, agcIncrement = 12, agcDecrement = -40;
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_DENOISE, &on);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &noiseSuppress);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_AGC, &on);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_AGC_LEVEL, &agcLevel);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_AGC_MAX_GAIN, &agcMaxGain);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_AGC_INCREMENT, &agcIncrement);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_AGC_DECREMENT, &agcDecrement);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_DEREVERB, &off);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_ECHO_STATE, echo);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_ECHO_SUPPRESS, &echoSuppress);
		speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_ECHO_SUPPRESS_ACTIVE, &echoSuppressActive);
		mic16k.clear();
		{
			std::scoped_lock l{refMtx};
			ref.clear();
		}
		return true;
	}

	// what's being played (any rate), for the echo canceller: audio thread
	void pushReference(std::span<const int16_t> out, int outRate)
	{
		std::scoped_lock l{refMtx};
		if(refResampler.input() != outRate)
			refResampler.init(outRate, voiceRate, 3);
		size_t before = ref.size();
		refResampler.process(out, ref);
		// the reference has to come before its echo: never let it lag behind more than
		// the output's own bursts need
		size_t maxQueued = std::max<size_t>(frameSamples * 3, ref.size() - before + frameSamples * 2);
		if(ref.size() > maxQueued)
			ref.erase(ref.begin(), ref.end() - maxQueued);
	}

	// microphone samples at the rate given to init(): microphone thread
	template<class F>
	void pushMic(std::span<const int16_t> in, const Settings &s, F &&onPacket)
	{
		micResampler.process(in, mic16k);
		size_t used = 0;
		while(mic16k.size() - used >= size_t(frameSamples))
		{
			processFrame({mic16k.data() + used, size_t(frameSamples)}, s, onPacket);
			used += frameSamples;
		}
		mic16k.erase(mic16k.begin(), mic16k.begin() + used);
	}

	bool talking() const { return gate.talking(); }
	const VoiceGate &voiceGate() const { return gate; }
	// the last frame after echo cancelling and noise suppression (tests)
	std::span<const int16_t> lastProcessed() const { return processed; }

private:
	Resampler micResampler, refResampler;
	std::vector<int16_t> mic16k;
	std::mutex refMtx;
	std::vector<int16_t> ref;
	OpusEncoder *enc{};
	SpeexEchoState *echo{};
	SpeexPreprocessState *pre{};
	VoiceGate gate;
	VoiceGate::Frame processed{};
	uint16_t seq{};

	void destroy()
	{
		if(pre)
			speex_preprocess_state_destroy(pre);
		if(echo)
			speex_echo_state_destroy(echo);
		if(enc)
			opus_encoder_destroy(enc);
		pre = nullptr;
		echo = nullptr;
		enc = nullptr;
	}

	template<class F>
	void processFrame(std::span<const int16_t> in, const Settings &s, F &onPacket)
	{
		std::array<int16_t, frameSamples> mic, played{};
		for(int i = 0; i < frameSamples; i++)
			mic[i] = int16_t(limit(in[i] * s.gain));
		{
			std::scoped_lock l{refMtx};
			if(ref.size() >= size_t(frameSamples))
			{
				std::copy_n(ref.begin(), frameSamples, played.begin());
				ref.erase(ref.begin(), ref.begin() + frameSamples);
			}
		}
		speex_echo_cancellation(echo, mic.data(), played.data(), processed.data());
		float micLevel = rms(mic), cancelledLevel = rms(processed);
		speex_preprocess_run(pre, processed.data());
		auto frames = gate.process(processed, {.pushToTalk = s.pushToTalk, .talkKeyDown = s.talkKeyDown, .muted = s.muted,
			.farLevel = rms(played), .micLevel = micLevel, .cancelledLevel = cancelledLevel});
		#ifdef VOICE_DSP_DEBUG
		std::printf("DBG far %6.0f mic %6.0f aec %6.0f out %6.0f ratio %.3f noise %5.0f sent %zu\n", rms(played), micLevel, cancelledLevel,
			gate.level(), gate.echo(), gate.noise(), frames.size());
		#endif
		for(auto &f : frames)
		{
			uint8_t pkt[maxPacketBytes];
			seq++;
			pkt[0] = seq;
			pkt[1] = seq >> 8;
			auto n = opus_encode(enc, f.data(), frameSamples, pkt + 2, int(maxPacketBytes - 2));
			if(n > 0)
				onPacket(std::span<const uint8_t>{pkt, size_t(n) + 2});
		}
	}
};

// Everyone's voice decoded, buffered against the network's unevenness and mixed.
// The buffer starts at 100ms, grows when it runs dry and shrinks when it calms down.
class VoicePlayer
{
public:
	VoicePlayer() = default;
	VoicePlayer(const VoicePlayer &) = delete;
	VoicePlayer &operator=(const VoicePlayer &) = delete;
	~VoicePlayer() { clear(); }

	void setOutputRate(int rate)
	{
		clear();
		outRate = rate;
		// decoded at the output rate where Opus can, otherwise at 48k and resampled
		decodeRate = (rate == 8000 || rate == 12000 || rate == 16000 || rate == 24000 || rate == 48000) ? rate : 48000;
		minPrime = outRate / 10;
		maxPrime = outRate * 3 / 10;
		maxBuffered = outRate * 6 / 10;
		primeSamples = minPrime;
	}

	void clear()
	{
		for(auto &[id, s] : speakers)
		{
			if(s.dec)
				opus_decoder_destroy(s.dec);
		}
		speakers.clear();
	}

	// a packet from someone: net thread
	void receive(int id, std::span<const uint8_t> pkt, double nowSec)
	{
		if(pkt.size() < 3)
			return;
		auto [it, isNew] = speakers.try_emplace(id);
		auto &s = it->second;
		if(isNew)
		{
			int e{};
			s.dec = opus_decoder_create(decodeRate, 1, &e);
			s.rs.init(decodeRate, outRate);
		}
		if(!s.dec)
			return;
		uint16_t seq = pkt[0] | (pkt[1] << 8);
		int16_t ahead = int16_t(seq - s.nextSeq);
		if(!s.haveSeq || ahead > 50 || ahead < -50)
		{
			// the first, or someone starting over
			s.pending.clear();
			s.nextSeq = seq;
			s.haveSeq = true;
			ahead = 0;
		}
		if(ahead < 0 || std::ranges::any_of(s.pending, [&](auto &p){ return p.first == seq; }))
			return; // late or repeated: its moment has passed
		s.pending.emplace_back(seq, std::vector<uint8_t>(pkt.begin() + 2, pkt.end()));
		decodeInOrder(s);
		s.lastHeard = nowSec;
		// ran dry and more came right after: the network was late, not the end of talking
		if(s.dryAt > 0)
		{
			if(nowSec - s.dryAt < .15)
			{
				underruns++;
				if(nowSec - lastUnderrun < 5)
					primeSamples = std::min(maxPrime, primeSamples + outRate / 25);
				lastUnderrun = nowSec;
			}
			s.dryAt = 0;
		}
		// fallen far behind (a stall): catch up to a short buffer
		if(s.samples.size() > size_t(maxBuffered))
		{
			s.samples.erase(s.samples.begin(), s.samples.end() - minPrime);
			s.fade = 0;
		}
		std::erase_if(speakers, [&](auto &e)
		{
			if(nowSec - e.second.lastHeard < 30)
				return false;
			if(e.second.dec)
				opus_decoder_destroy(e.second.dec);
			return true;
		});
	}

	// mixes into out: audio thread; returns the output's level (RMS)
	float fill(int16_t *outBuf, size_t frames, float volume, double nowSec)
	{
		mix.assign(frames, 0.f);
		bool any = false;
		const float fadeStep = 1.f / (outRate * .006f);
		for(auto &[id, s] : speakers)
		{
			if(!s.primed)
			{
				if(s.samples.size() < size_t(primeSamples))
					continue;
				s.primed = true;
				s.fade = 0;
			}
			size_t got = std::min(frames, s.samples.size());
			any = any || got;
			// fade in when starting, out when running dry: no clicks
			for(size_t i = 0; i < got; i++)
			{
				s.fade = std::min(1.f, s.fade + fadeStep);
				float g = s.fade;
				if(got < frames)
					g *= std::min(1.f, (got - i) * fadeStep);
				mix[i] += s.samples[i] * g;
			}
			s.samples.erase(s.samples.begin(), s.samples.begin() + got);
			if(got < frames)
			{
				s.primed = false;
				s.dryAt = nowSec;
			}
		}
		if(primeSamples > minPrime && nowSec - lastUnderrun > 20 && nowSec - lastShrink > 20)
		{
			primeSamples -= outRate / 50;
			lastShrink = nowSec;
		}
		double energy = 0;
		for(size_t i = 0; i < frames; i++)
		{
			float v = any ? limit(mix[i] * volume * playbackGain) : 0.f;
			outBuf[i] = int16_t(v);
			energy += double(v) * v;
		}
		return frames ? float(std::sqrt(energy / frames)) : 0.f;
	}

	// UDP may bring them out of order or not at all: each in its turn, a missing one
	// given up on once four after it are here, 80ms (the buffer before playing is longer),
	// and made up for by the decoder, from the rough copy the next one carries if it's here
	void decodeInOrder(auto &s)
	{
		const int frameLen = decodeRate / 50;
		pcm.resize(size_t(frameLen) * 3);
		auto take = [&](uint16_t seq) -> std::optional<std::vector<uint8_t>>
		{
			auto it = std::ranges::find_if(s.pending, [&](auto &p){ return p.first == seq; });
			if(it == s.pending.end())
				return {};
			auto d = std::move(it->second);
			s.pending.erase(it);
			return d;
		};
		while(!s.pending.empty())
		{
			if(auto d = take(s.nextSeq))
			{
				int n = opus_decode(s.dec, d->data(), opus_int32(d->size()), pcm.data(), int(pcm.size()), 0);
				if(n > 0)
					s.rs.process({pcm.data(), size_t(n)}, s.samples);
				s.nextSeq++;
				continue;
			}
			int newest = 0;
			for(auto &p : s.pending)
				newest = std::max(newest, int(int16_t(p.first - s.nextSeq)));
			if(newest < 4)
				break;
			lost++;
			auto next = std::ranges::find_if(s.pending, [&](auto &p){ return p.first == uint16_t(s.nextSeq + 1); });
			int n = next != s.pending.end() ?
				opus_decode(s.dec, next->second.data(), opus_int32(next->second.size()), pcm.data(), frameLen, 1) :
				opus_decode(s.dec, nullptr, 0, pcm.data(), frameLen, 0);
			if(n > 0)
				s.rs.process({pcm.data(), size_t(n)}, s.samples);
			s.nextSeq++;
		}
	}

	int primeMs() const { return primeSamples * 1000 / outRate; }
	int underrunCount() const { return underruns; }
	int lostCount() const { return lost; } // packets made up for

	// voices come out this much louder than sent (at 100%), the limiter keeps it clean
	static constexpr float playbackGain = 2.f;

private:
	struct Speaker
	{
		OpusDecoder *dec{};
		Resampler rs;
		std::vector<int16_t> samples;
		double lastHeard{}, dryAt{};
		float fade{};
		bool primed{};
		uint16_t nextSeq{};
		bool haveSeq{};
		std::vector<std::pair<uint16_t, std::vector<uint8_t>>> pending; // come before their turn
	};
	std::map<int, Speaker> speakers;
	std::vector<opus_int16> pcm;
	std::vector<float> mix;
	int outRate{48000}, decodeRate{48000};
	int minPrime{4800}, maxPrime{14400}, maxBuffered{28800};
	int primeSamples{4800};
	double lastUnderrun{-100}, lastShrink{};
	int underruns{}, lost{};
};

}
