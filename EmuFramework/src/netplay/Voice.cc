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
#include "VoiceDsp.hh"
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

#ifdef __ANDROID__
// Hands on the microphone's samples with the rate it records at
class MicFramer
{
public:
	using Delegate = std::function<void(std::span<const int16_t>, int rate)>;
	Delegate del;

	void reset(int inRate) { rate = inRate; }

	void add(std::span<const int16_t> in)
	{
		if(!in.empty() && del)
			del(in, rate);
	}

private:
	int rate{Dsp::voiceRate};
};

// AAudio (Android 8.1+), loaded at runtime like the game's sound: works
// alongside an OpenSL ES engine, which a process can only have one of
class AAudioMic
{
public:
	~AAudioMic() { stop(); }

	// opens the microphone on its own thread: while the phone changes its sound over (its
	// call mode) opening can wait seconds, the app's main thread mustn't
	bool start(MicFramer &framer)
	{
		stop();
		if(!load())
			return false;
		running = true;
		thread = std::thread{[this, &framer]
		{
			for(int tries = 0; tries < 10 && running.load(std::memory_order_relaxed) && !stream.load(); tries++)
			{
				if(tries)
					std::this_thread::sleep_for(std::chrono::milliseconds(300));
				if(auto s = openInput())
				{
					framer.reset(getSampleRate(s));
					stream = s;
					log.info("recording with AAudio at {}Hz", getSampleRate(s));
				}
			}
			if(!stream.load())
			{
				log.error("can't open the microphone with AAudio");
				running = false;
				return;
			}
			std::vector<int16_t> buf(4096);
			while(running.load(std::memory_order_relaxed))
			{
				auto s = stream.load();
				int rate = std::max(8000, getSampleRate(s));
				auto chunk = std::min<int32_t>(buf.size(), rate / 50);
				auto n = streamRead(s, buf.data(), chunk, 100'000'000);
				if(n >= 0)
				{
					framer.add({buf.data(), size_t(n)});
					continue;
				}
				// cut off: the sound's way changed (the phone's call mode, earphones in or
				// out): open it again here, not on the app's main thread
				log.warn("AAudio read error:{}, opening the microphone again", n);
				requestStop(s);
				streamClose(s);
				stream = nullptr;
				for(int tries = 0; tries < 5 && running.load(std::memory_order_relaxed) && !stream.load(); tries++)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(200));
					if(auto again = openInput())
					{
						stream = again;
						framer.reset(getSampleRate(again));
					}
				}
				if(!stream.load())
				{
					log.error("can't open the microphone again");
					running = false;
					break;
				}
			}
		}};
		return true;
	}

	void stop()
	{
		running = false;
		if(thread.joinable())
			thread.join();
		if(auto s = stream.exchange(nullptr))
		{
			requestStop(s);
			streamClose(s);
		}
	}

	bool isRunning() const { return stream.load(); }
	bool isStarted() const { return running.load(); } // opening or open

private:
	std::atomic<AAudioStream*> stream{};

	// started, 16-bit mono, for talking (the phone's own voice processing where it has it)
	static AAudioStream *openInput()
	{
		AAudioStreamBuilder *builder{};
		if(createStreamBuilder(&builder) != AAUDIO_OK || !builder)
			return {};
		setDirection(builder, AAUDIO_DIRECTION_INPUT);
		setChannelCount(builder, 1);
		setFormat(builder, AAUDIO_FORMAT_PCM_I16);
		setSampleRate(builder, Dsp::voiceRate);
		if(setInputPreset) // Android 9+
			setInputPreset(builder, AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION);
		AAudioStream *s{};
		auto res = openStream(builder, &s);
		builderDelete(builder);
		if(res != AAUDIO_OK || !s)
			return {};
		if(getChannelCount(s) != 1 || getFormat(s) != AAUDIO_FORMAT_PCM_I16 || requestStart(s) != AAUDIO_OK)
		{
			streamClose(s);
			return {};
		}
		return s;
	}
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
	using Delegate = MicFramer::Delegate;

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
	bool started() const { return aaudio.isStarted() || sl.isRunning(); } // opening (on its thread) or open

private:
	MicFramer framer;
	AAudioMic aaudio;
	SLMic sl;
};
#else
class MicCapture
{
public:
	using Delegate = std::function<void(std::span<const int16_t>, int rate)>;
	bool start(Delegate, std::string &err) { err = "这个平台还不支持录音"; return false; }
	void stop() {}
	bool running() const { return false; }
	bool started() const { return false; }
};
#endif

struct VoiceEngine::Impl
{
	using Clock = std::chrono::steady_clock;

	Audio::OutputStream out;
	int outRate{48000};
	mutable std::mutex mtx; // the player: network thread and audio thread
	Dsp::VoicePlayer player;
	Dsp::VoiceSendChain sender; // the microphone thread, its echo reference from the audio thread
	int micRate{}; // what the sender was set up for, microphone thread only
	std::atomic<float> playVolume{1.f}, micVolume{1.f};
	std::atomic_bool muted{};
	MicCapture mic;
	PacketDelegate onPacket;
	std::function<void(bool)> onActivity;
	std::atomic_bool pushToTalk{true}, talkKeyDown{}, talking{};
	bool running{};
	bool outVoiceCall{};
	std::atomic<int64_t> lastPlayMs{-100000}, lastTalkMs{-100000};
	std::atomic_bool activity{};

	static int64_t nowMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
	}

	static double nowSec()
	{
		return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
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
		float level;
		{
			std::scoped_lock l{mtx};
			level = player.fill(buff, frames, playVolume.load(std::memory_order_relaxed), nowSec());
		}
		// what's about to come out of the speaker, so the microphone's copy of it can be taken out
		sender.pushReference({buff, frames}, outRate);
		if(level > 150.f)
			lastPlayMs.store(nowMs(), std::memory_order_relaxed);
		updateActivity();
		return true;
	}

	void onMic(std::span<const int16_t> in, int rate)
	{
		if(rate != micRate)
		{
			std::string err;
			if(!sender.init(rate, err))
			{
				log.error("{}", err);
				return;
			}
			micRate = rate;
			log.info("voice processing for a {}Hz microphone", rate);
		}
		Dsp::VoiceSendChain::Settings st{.pushToTalk = pushToTalk.load(std::memory_order_relaxed),
			.talkKeyDown = talkKeyDown.load(std::memory_order_relaxed), .muted = muted.load(std::memory_order_relaxed),
			.gain = micVolume.load(std::memory_order_relaxed)};
		sender.pushMic(in, st, [&](std::span<const uint8_t> pkt)
		{
			if(onPacket)
				onPacket(pkt);
		});
		talking = sender.talking();
		updateActivity();
	}
};

VoiceEngine::VoiceEngine(): impl{std::make_unique<Impl>()} {}

VoiceEngine::~VoiceEngine()
{
	stop();
}

bool VoiceEngine::start(Audio::Manager &manager, PacketDelegate onPacket, bool withMic, bool voiceCall, std::string &err)
{
	auto &d = *impl;
	if(d.running && d.outVoiceCall != voiceCall)
	{
		// the call mode changed: the output again, as a call or not
		d.out.close();
		d.out.reset();
		d.running = false;
	}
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
		{
			std::scoped_lock l{d.mtx};
			d.player.setOutputRate(d.outRate);
		}
		Audio::OutputStreamConfig conf
		{
			Audio::Format{d.outRate, Audio::SampleFormats::i16, 1},
			[&d](void *buff, size_t frames) { return d.fill(static_cast<int16_t*>(buff), frames); }
		};
		conf.voiceCall = voiceCall;
		d.outVoiceCall = voiceCall;
		if(d.out.open(conf) != Audio::StreamError::Ok)
		{
			err = "无法打开声音输出";
			return false;
		}
		d.running = true;
		log.info("voice output at {}Hz{}", d.outRate, voiceCall ? " as a call" : "");
	}
	// the microphone's thread calls it: only set while that isn't going
	if(!d.mic.started())
		d.onPacket = std::move(onPacket);
	if(withMic && !d.mic.started())
	{
		d.micRate = 0; // fresh echo canceller and noise estimate
		if(!d.mic.start([&d](std::span<const int16_t> s, int rate){ d.onMic(s, rate); }, err))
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
		d.player.clear();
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
	if(!d.running || pkt.size() > Dsp::maxPacketBytes)
		return;
	std::scoped_lock l{d.mtx};
	d.player.receive(fromId, pkt, Impl::nowSec());
}

}
