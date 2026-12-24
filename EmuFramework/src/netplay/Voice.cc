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

#include "Voice.hh"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <map>
#include <mutex>
#include <vector>
#include <thread>
#include <type_traits>
#ifdef __ANDROID__
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <aaudio/AAudio.h>
#include <android/api-level.h>
#include <dlfcn.h>
#endif
import imagine;

namespace EmuEx::Netplay
{

using namespace IG;

constexpr SystemLogger log{"NetplayVoice"};

namespace Adpcm
{

constexpr int indexTable[16]{-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

constexpr int stepTable[89]
{
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
	50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
	253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
	1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
	3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
	12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static int step(int code, State &s)
{
	int stepSize = stepTable[s.index];
	int diff = stepSize >> 3;
	if(code & 4) diff += stepSize;
	if(code & 2) diff += stepSize >> 1;
	if(code & 1) diff += stepSize >> 2;
	s.predictor = std::clamp(code & 8 ? s.predictor - diff : s.predictor + diff, -32768, 32767);
	s.index = std::clamp(s.index + indexTable[code], 0, 88);
	return s.predictor;
}

static int encodeSample(int sample, State &s)
{
	int stepSize = stepTable[s.index];
	int diff = sample - s.predictor;
	int code = 0;
	if(diff < 0)
	{
		code = 8;
		diff = -diff;
	}
	if(diff >= stepSize) { code |= 4; diff -= stepSize; }
	stepSize >>= 1;
	if(diff >= stepSize) { code |= 2; diff -= stepSize; }
	stepSize >>= 1;
	if(diff >= stepSize) { code |= 1; }
	step(code, s);
	return code;
}

void encode(std::span<const int16_t> in, uint8_t *out, State &s)
{
	for(size_t i = 0; i + 1 < in.size(); i += 2)
	{
		int lo = encodeSample(in[i], s);
		int hi = encodeSample(in[i + 1], s);
		*out++ = uint8_t(lo | (hi << 4));
	}
}

void decode(const uint8_t *in, std::span<int16_t> out, State &s)
{
	for(size_t i = 0; i + 1 < out.size(); i += 2)
	{
		auto b = *in++;
		out[i] = step(b & 0xF, s);
		out[i + 1] = step(b >> 4, s);
	}
}

}

#ifdef __ANDROID__
// Turns the microphone's samples, at whatever rate it records, into 20ms frames at 16kHz
class MicFramer
{
public:
	using Delegate = std::function<void(std::span<const int16_t>)>;
	Delegate del;

	void reset(int inRate)
	{
		rate = inRate;
		resamplePos = 0;
		lastSample = 0;
		out16k.clear();
	}

	void add(std::span<const int16_t> in)
	{
		if(in.empty())
			return;
		if(rate == Adpcm::sampleRate)
		{
			out16k.insert(out16k.end(), in.begin(), in.end());
		}
		else
		{
			// linear resample, carrying the position across buffers
			double stepSize = double(rate) / Adpcm::sampleRate;
			while(resamplePos < double(in.size()))
			{
				auto idx = size_t(resamplePos);
				double frac = resamplePos - idx;
				int16_t a = idx ? in[idx - 1] : lastSample;
				int16_t b = in[idx];
				out16k.push_back(int16_t(a + (b - a) * frac));
				resamplePos += stepSize;
			}
			resamplePos -= double(in.size());
			lastSample = in.back();
		}
		size_t used = 0;
		while(out16k.size() - used >= size_t(Adpcm::frameSamples))
		{
			if(del)
				del({out16k.data() + used, size_t(Adpcm::frameSamples)});
			used += Adpcm::frameSamples;
		}
		out16k.erase(out16k.begin(), out16k.begin() + used);
	}

private:
	int rate{Adpcm::sampleRate};
	double resamplePos{};
	int16_t lastSample{};
	std::vector<int16_t> out16k;
};

// AAudio (Android 8.1+), loaded at runtime like the game's sound: works
// alongside an OpenSL ES engine, which a process can only have one of
class AAudioMic
{
public:
	~AAudioMic() { stop(); }

	bool start(MicFramer &framer)
	{
		stop();
		if(!load())
			return false;
		AAudioStreamBuilder *builder{};
		if(createStreamBuilder(&builder) != AAUDIO_OK || !builder)
			return false;
		setDirection(builder, AAUDIO_DIRECTION_INPUT);
		setChannelCount(builder, 1);
		setFormat(builder, AAUDIO_FORMAT_PCM_I16);
		setSampleRate(builder, Adpcm::sampleRate);
		if(setInputPreset) // Android 9+
			setInputPreset(builder, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
		AAudioStream *s{};
		auto res = openStream(builder, &s);
		builderDelete(builder);
		if(res != AAUDIO_OK || !s)
			return false;
		if(getChannelCount(s) != 1 || getFormat(s) != AAUDIO_FORMAT_PCM_I16 || requestStart(s) != AAUDIO_OK)
		{
			streamClose(s);
			return false;
		}
		stream = s;
		framer.reset(getSampleRate(s));
		log.info("recording with AAudio at {}Hz", getSampleRate(s));
		running = true;
		thread = std::thread{[this, &framer]
		{
			std::vector<int16_t> buf(4096);
			int rate = std::max(8000, getSampleRate(stream));
			auto chunk = std::min<int32_t>(buf.size(), rate / 50);
			while(running.load(std::memory_order_relaxed))
			{
				auto n = streamRead(stream, buf.data(), chunk, 100'000'000);
				if(n < 0)
				{
					log.error("AAudio read error:{}", n);
					break;
				}
				framer.add({buf.data(), size_t(n)});
			}
		}};
		return true;
	}

	void stop()
	{
		running = false;
		if(thread.joinable())
			thread.join();
		if(stream)
		{
			requestStop(stream);
			streamClose(stream);
			stream = {};
		}
	}

	bool isRunning() const { return stream; }

private:
	AAudioStream *stream{};
	std::thread thread;
	std::atomic_bool running{};

	static inline aaudio_result_t (*createStreamBuilder)(AAudioStreamBuilder**){};
	static inline void (*setDirection)(AAudioStreamBuilder*, aaudio_direction_t){};
	static inline void (*setChannelCount)(AAudioStreamBuilder*, int32_t){};
	static inline void (*setFormat)(AAudioStreamBuilder*, aaudio_format_t){};
	static inline void (*setSampleRate)(AAudioStreamBuilder*, int32_t){};
	static inline void (*setInputPreset)(AAudioStreamBuilder*, aaudio_input_preset_t){};
	static inline aaudio_result_t (*openStream)(AAudioStreamBuilder*, AAudioStream**){};
	static inline aaudio_result_t (*builderDelete)(AAudioStreamBuilder*){};
	static inline aaudio_result_t (*requestStart)(AAudioStream*){};
	static inline aaudio_result_t (*requestStop)(AAudioStream*){};
	static inline aaudio_result_t (*streamClose)(AAudioStream*){};
	static inline aaudio_result_t (*streamRead)(AAudioStream*, void*, int32_t, int64_t){};
	static inline int32_t (*getSampleRate)(AAudioStream*){};
	static inline int32_t (*getChannelCount)(AAudioStream*){};
	static inline aaudio_format_t (*getFormat)(AAudioStream*){};

	static bool load()
	{
		if(createStreamBuilder)
			return true;
		if(android_get_device_api_level() < 27)
			return false;
		auto lib = dlopen("libaaudio.so", RTLD_NOW);
		if(!lib)
			return false;
		auto sym = [&](auto &fn, const char *name)
		{
			fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
			return fn != nullptr;
		};
		bool ok = sym(setDirection, "AAudioStreamBuilder_setDirection") &&
			sym(setChannelCount, "AAudioStreamBuilder_setChannelCount") &&
			sym(setFormat, "AAudioStreamBuilder_setFormat") &&
			sym(setSampleRate, "AAudioStreamBuilder_setSampleRate") &&
			sym(openStream, "AAudioStreamBuilder_openStream") &&
			sym(builderDelete, "AAudioStreamBuilder_delete") &&
			sym(requestStart, "AAudioStream_requestStart") &&
			sym(requestStop, "AAudioStream_requestStop") &&
			sym(streamClose, "AAudioStream_close") &&
			sym(streamRead, "AAudioStream_read") &&
			sym(getSampleRate, "AAudioStream_getSampleRate") &&
			sym(getChannelCount, "AAudioStream_getChannelCount") &&
			sym(getFormat, "AAudioStream_getFormat");
		sym(setInputPreset, "AAudioStreamBuilder_setInputPreset");
		if(!ok)
			return false;
		// last: it's what marks the library as loaded
		return sym(createStreamBuilder, "AAudio_createStream" "Builder");
	}
};

// OpenSL ES, for older systems, with the voice call preset where the device
// has it: echo cancelling and noise suppression tuned for talking
class SLMic
{
public:
	~SLMic() { stop(); }

	bool start(MicFramer &framer)
	{
		stop();
		framerPtr = &framer;
		if(slCreateEngine(&engineObj, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS ||
			(*engineObj)->Realize(engineObj, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
		{
			log.error("can't make an OpenSL ES engine for recording");
			stop();
			return false;
		}
		SLEngineItf engine{};
		(*engineObj)->GetInterface(engineObj, SL_IID_ENGINE, &engine);
		for(SLuint32 tryRate : {16000u, 48000u, 44100u})
		{
			if(makeRecorder(engine, tryRate))
			{
				rate = tryRate;
				break;
			}
		}
		if(!recorder)
		{
			stop();
			return false;
		}
		framer.reset(rate);
		bufFrames = rate / 50;
		for(auto &b : bufs)
			b.assign(bufFrames, 0);
		(*recorder)->GetInterface(recorder, SL_IID_RECORD, &recItf);
		(*recorder)->GetInterface(recorder, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &bq);
		(*bq)->RegisterCallback(bq, callback, this);
		for(auto &b : bufs)
			(*bq)->Enqueue(bq, b.data(), b.size() * 2);
		bufIdx = 0;
		if((*recItf)->SetRecordState(recItf, SL_RECORDSTATE_RECORDING) != SL_RESULT_SUCCESS)
		{
			stop();
			return false;
		}
		log.info("recording with OpenSL ES at {}Hz", rate);
		return true;
	}

	void stop()
	{
		if(recItf)
			(*recItf)->SetRecordState(recItf, SL_RECORDSTATE_STOPPED);
		if(recorder)
			(*recorder)->Destroy(recorder);
		if(engineObj)
			(*engineObj)->Destroy(engineObj);
		recorder = {};
		engineObj = {};
		recItf = {};
		bq = {};
	}

	bool isRunning() const { return recorder; }

private:
	SLObjectItf engineObj{}, recorder{};
	SLRecordItf recItf{};
	SLAndroidSimpleBufferQueueItf bq{};
	MicFramer *framerPtr{};
	SLuint32 rate{};
	size_t bufFrames{};
	std::vector<int16_t> bufs[2];
	int bufIdx{};

	bool makeRecorder(SLEngineItf engine, SLuint32 sampleRate)
	{
		SLDataLocator_IODevice dev{SL_DATALOCATOR_IODEVICE, SL_IODEVICE_AUDIOINPUT, SL_DEFAULTDEVICEID_AUDIOINPUT, nullptr};
		SLDataSource src{&dev, nullptr};
		SLDataLocator_AndroidSimpleBufferQueue loc{SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, 2};
		SLDataFormat_PCM fmt{SL_DATAFORMAT_PCM, 1, sampleRate * 1000, SL_PCMSAMPLEFORMAT_FIXED_16,
			SL_PCMSAMPLEFORMAT_FIXED_16, SL_SPEAKER_FRONT_CENTER, SL_BYTEORDER_LITTLEENDIAN};
		SLDataSink sink{&loc, &fmt};
		const SLInterfaceID ids[]{SL_IID_ANDROIDSIMPLEBUFFERQUEUE, SL_IID_ANDROIDCONFIGURATION};
		const SLboolean req[]{SL_BOOLEAN_TRUE, SL_BOOLEAN_FALSE};
		SLObjectItf obj{};
		if((*engine)->CreateAudioRecorder(engine, &obj, &src, &sink, 2, ids, req) != SL_RESULT_SUCCESS)
			return false;
		SLAndroidConfigurationItf config{};
		if((*obj)->GetInterface(obj, SL_IID_ANDROIDCONFIGURATION, &config) == SL_RESULT_SUCCESS && config)
		{
			SLuint32 preset = SL_ANDROID_RECORDING_PRESET_VOICE_COMMUNICATION;
			if((*config)->SetConfiguration(config, SL_ANDROID_KEY_RECORDING_PRESET, &preset, sizeof(preset)) != SL_RESULT_SUCCESS)
			{
				preset = SL_ANDROID_RECORDING_PRESET_VOICE_RECOGNITION;
				(*config)->SetConfiguration(config, SL_ANDROID_KEY_RECORDING_PRESET, &preset, sizeof(preset));
			}
		}
		if((*obj)->Realize(obj, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS)
		{
			(*obj)->Destroy(obj);
			return false;
		}
		recorder = obj;
		return true;
	}

	static void callback(SLAndroidSimpleBufferQueueItf queue, void *ctx)
	{
		auto &self = *static_cast<SLMic*>(ctx);
		auto &buf = self.bufs[self.bufIdx];
		self.framerPtr->add(buf);
		(*queue)->Enqueue(queue, buf.data(), buf.size() * 2);
		self.bufIdx ^= 1;
	}
};

class MicCapture
{
public:
	using Delegate = MicFramer::Delegate; // 16kHz, 20ms at a time

	bool start(Delegate d, std::string &err)
	{
		stop();
		framer.del = std::move(d);
		if(aaudio.start(framer) || sl.start(framer))
			return true;
		err = "无法打开麦克风，请在系统设置里允许本应用使用麦克风";
		return false;
	}

	void stop()
	{
		aaudio.stop();
		sl.stop();
	}

	bool running() const { return aaudio.isRunning() || sl.isRunning(); }

private:
	MicFramer framer;
	AAudioMic aaudio;
	SLMic sl;
};
#else
class MicCapture
{
public:
	using Delegate = std::function<void(std::span<const int16_t>)>;
	bool start(Delegate, std::string &err) { err = "这个平台还不支持录音"; return false; }
	void stop() {}
	bool running() const { return false; }
};
#endif

struct VoiceEngine::Impl
{
	using Clock = std::chrono::steady_clock;

	struct Speaker
	{
		std::deque<int16_t> samples;
		double pos{};
		bool primed{};
		Clock::time_point lastHeard{};
	};

	Audio::OutputStream out;
	int outRate{48000};
	mutable std::mutex mtx;
	std::map<int, Speaker> speakers;
	std::vector<float> mix;
	std::atomic<float> playVolume{1.f}, micVolume{1.f};
	std::atomic_bool muted{};
	MicCapture mic;
	PacketDelegate onPacket;
	std::function<void(bool)> onActivity;
	std::atomic_bool pushToTalk{true}, talkKeyDown{}, talking{};
	Adpcm::State encState;
	uint16_t seq{};
	int vadHold{};
	float noiseFloor{200.f};
	bool running{};
	// jitter buffer: how much to gather before playing, more after running dry
	size_t primeSamples{Adpcm::sampleRate * 80 / 1000};
	Clock::time_point lastUnderrun{};
	// what the speaker is playing, for telling the other side's voice in the mic from this side's
	std::atomic<float> playLevel{};
	std::atomic<int64_t> lastPlayMs{-100000}, lastTalkMs{-100000};
	float echoRatio{1.f}; // mic level / speaker level when only the other side talks, learned
	float hpPrevIn{}, hpPrevOut{};
	std::atomic_bool activity{};

	static constexpr size_t minPrime = Adpcm::sampleRate * 80 / 1000;
	static constexpr size_t maxPrime = Adpcm::sampleRate * 200 / 1000;
	static constexpr size_t maxBuffered = Adpcm::sampleRate * 450 / 1000;
	static constexpr size_t keepOnOverflow = Adpcm::sampleRate * 120 / 1000;

	static int64_t nowMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
	}

	// soft knee instead of hard clipping: loud voices stay clear instead of crackling
	static float limit(float v)
	{
		constexpr float knee = 22000.f;
		float a = std::abs(v);
		if(a <= knee)
			return v;
		float over = (a - knee) / (32767.f - knee);
		float out = knee + (32767.f - knee) * over / (1.f + over);
		return v < 0 ? -out : out;
	}

	void updateActivity()
	{
		// held through the gaps between words, so the game's sound doesn't keep jumping
		auto now = nowMs();
		if(talking.load(std::memory_order_relaxed))
			lastTalkMs.store(now, std::memory_order_relaxed);
		bool active = now - lastTalkMs.load(std::memory_order_relaxed) < 1200 ||
			now - lastPlayMs.load(std::memory_order_relaxed) < 1000;
		if(activity.exchange(active) != active && onActivity)
			onActivity(active);
	}

	bool fill(int16_t *buff, size_t frames)
	{
		{
			std::scoped_lock l{mtx};
			if(mix.size() < frames)
				mix.resize(frames);
			std::fill_n(mix.data(), frames, 0.f);
			const double stepSize = double(Adpcm::sampleRate) / outRate;
			bool any = false;
			for(auto &[id, s] : speakers)
			{
				if(!s.primed)
				{
					if(s.samples.size() < primeSamples)
						continue;
					s.primed = true;
				}
				any = true;
				for(size_t i = 0; i < frames; i++)
				{
					if(s.samples.size() < 2)
					{
						// ran dry: wait for more next time, a little longer if it keeps happening
						s.primed = false;
						auto now = Clock::now();
						if(now - lastUnderrun < std::chrono::seconds{5})
							primeSamples = std::min(maxPrime, primeSamples + Adpcm::sampleRate * 20 / 1000);
						lastUnderrun = now;
						break;
					}
					auto idx = size_t(s.pos);
					float frac = s.pos - idx;
					mix[i] += s.samples[idx] + (s.samples[idx + 1] - s.samples[idx]) * frac;
					s.pos += stepSize;
					while(s.pos >= 1.)
					{
						s.samples.pop_front();
						s.pos -= 1.;
					}
				}
			}
			if(primeSamples > minPrime && Clock::now() - lastUnderrun > std::chrono::seconds{20})
			{
				primeSamples -= Adpcm::sampleRate * 20 / 1000;
				lastUnderrun = Clock::now();
			}
			float vol = playVolume.load();
			double energy = 0;
			for(size_t i = 0; i < frames; i++)
			{
				float v = any ? limit(mix[i] * vol) : 0.f;
				buff[i] = int16_t(v);
				energy += double(v) * v;
			}
			float rms = frames ? std::sqrt(energy / frames) : 0.f;
			playLevel.store(rms, std::memory_order_relaxed);
			if(rms > 150.f)
				lastPlayMs.store(nowMs(), std::memory_order_relaxed);
		}
		updateActivity();
		return true;
	}

	void onMic(std::span<const int16_t> in)
	{
		int16_t frame[Adpcm::frameSamples];
		float gain = micVolume;
		double energy = 0;
		for(size_t i = 0; i < in.size(); i++)
		{
			// high-pass at about 100Hz: handling noise and rumble out, the voice stays
			float x = in[i];
			float y = .96f * (hpPrevOut + x - hpPrevIn);
			hpPrevIn = x;
			hpPrevOut = y;
			float v = limit(y * gain);
			frame[i] = int16_t(v);
			energy += double(v) * v;
		}
		float rms = std::sqrt(energy / in.size());
		// the speaker playing the other side: its sound comes back in the mic a moment later
		bool hearingOther = nowMs() - lastPlayMs.load(std::memory_order_relaxed) < 300;
		float echoLevel = hearingOther ? echoRatio * playLevel.load(std::memory_order_relaxed) : 0.f;
		bool send;
		if(pushToTalk)
		{
			send = talkKeyDown;
		}
		else
		{
			// a voice: well above the room's own noise, held a little after it stops
			if(!hearingOther && rms < noiseFloor * 2.f)
				noiseFloor = std::clamp(noiseFloor * .995f + rms * .005f, 60.f, 2000.f);
			if(rms > std::max(noiseFloor * 3.f, 450.f))
				vadHold = 15;
			send = vadHold > 0;
			if(vadHold > 0)
				vadHold--;
		}
		if(hearingOther)
		{
			// only this side's own voice goes out, never the other side's coming back (that's
			// what howls): it has to be clearly louder than the speaker's echo
			bool ownVoice = rms > std::max(3.f * echoLevel, std::max(noiseFloor * 3.f, 450.f));
			if(!ownVoice)
			{
				// learn how much of the speaker reaches the mic on this device
				float play = playLevel.load(std::memory_order_relaxed);
				if(play > 300.f)
					echoRatio = std::clamp(echoRatio * .97f + (rms / play) * .03f, .02f, 2.f);
				send = false;
				vadHold = 0;
			}
		}
		if(muted)
			send = false;
		talking = send;
		updateActivity();
		if(!send || !onPacket)
			return;
		uint8_t pkt[Adpcm::packetBytes];
		seq++;
		pkt[0] = seq;
		pkt[1] = seq >> 8;
		pkt[2] = uint16_t(int16_t(encState.predictor));
		pkt[3] = uint16_t(int16_t(encState.predictor)) >> 8;
		pkt[4] = encState.index;
		pkt[5] = 0;
		Adpcm::encode({frame, size_t(Adpcm::frameSamples)}, pkt + Adpcm::headerBytes, encState);
		onPacket({pkt, sizeof(pkt)});
	}
};

VoiceEngine::VoiceEngine(): impl{std::make_unique<Impl>()} {}

VoiceEngine::~VoiceEngine()
{
	stop();
}

bool VoiceEngine::start(Audio::Manager &manager, PacketDelegate onPacket, bool withMic, std::string &err)
{
	auto &d = *impl;
	if(!d.running)
	{
		// AAudio where it's reliable (see Manager::makeValidAPI()), it doesn't take
		// the one OpenSL ES engine the game's sound may be using
		#ifdef __ANDROID__
		d.out.setApi(manager, Audio::Api::AAUDIO);
		#else
		d.out.setApi(manager);
		#endif
		d.outRate = manager.nativeRate() > 0 ? manager.nativeRate() : 48000;
		Audio::OutputStreamConfig conf
		{
			Audio::Format{d.outRate, Audio::SampleFormats::i16, 1},
			[&d](void *buff, size_t frames) { return d.fill(static_cast<int16_t*>(buff), frames); }
		};
		if(d.out.open(conf) != Audio::StreamError::Ok)
		{
			err = "无法打开声音输出";
			return false;
		}
		d.running = true;
		log.info("voice output at {}Hz", d.outRate);
	}
	d.onPacket = std::move(onPacket);
	if(withMic && !d.mic.running())
	{
		if(!d.mic.start([&d](std::span<const int16_t> s){ d.onMic(s); }, err))
			return false;
	}
	else if(!withMic)
	{
		d.mic.stop();
		d.talking = false;
	}
	return true;
}

void VoiceEngine::stop()
{
	auto &d = *impl;
	d.mic.stop();
	d.talking = false;
	if(d.running)
	{
		d.out.close();
		d.out.reset();
		d.running = false;
	}
	{
		std::scoped_lock l{d.mtx};
		d.speakers.clear();
	}
	d.lastPlayMs = -100000;
	d.lastTalkMs = -100000;
	if(d.activity.exchange(false) && d.onActivity)
		d.onActivity(false);
}

bool VoiceEngine::isRunning() const { return impl->running; }
bool VoiceEngine::micRunning() const { return impl->mic.running(); }
void VoiceEngine::setPushToTalk(bool on) { impl->pushToTalk = on; }
void VoiceEngine::setTalkKey(bool down) { impl->talkKeyDown = down; }
bool VoiceEngine::talkKey() const { return impl->talkKeyDown; }
bool VoiceEngine::isTalking() const { return impl->talking; }
void VoiceEngine::setMuted(bool on) { impl->muted = on; }
void VoiceEngine::setActivityDelegate(std::function<void(bool)> f) { impl->onActivity = std::move(f); }

void VoiceEngine::setVolumes(float playback, float mic)
{
	impl->playVolume = std::clamp(playback, 0.f, 4.f);
	impl->micVolume = std::clamp(mic, 0.f, 8.f);
}

void VoiceEngine::receive(int fromId, std::span<const uint8_t> pkt)
{
	auto &d = *impl;
	if(!d.running || pkt.size() != Adpcm::packetBytes)
		return;
	Adpcm::State st;
	st.predictor = int16_t(pkt[2] | (pkt[3] << 8));
	st.index = std::min<int>(pkt[4], 88);
	int16_t samples[Adpcm::frameSamples];
	Adpcm::decode(pkt.data() + Adpcm::headerBytes, {samples, size_t(Adpcm::frameSamples)}, st);
	std::scoped_lock l{d.mtx};
	auto now = Impl::Clock::now();
	auto &s = d.speakers[fromId];
	s.samples.insert(s.samples.end(), samples, samples + Adpcm::frameSamples);
	if(s.samples.size() > Impl::maxBuffered)
		s.samples.erase(s.samples.begin(), s.samples.end() - Impl::keepOnOverflow);
	s.lastHeard = now;
	std::erase_if(d.speakers, [&](auto &e){ return now - e.second.lastHeard > std::chrono::seconds{30}; });
}

}
