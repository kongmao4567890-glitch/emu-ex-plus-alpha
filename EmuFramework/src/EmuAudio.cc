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

#include <emuframework/EmuAudio.hh>
#include <emuframework/EmuSystem.hh>
#include <emuframework/Option.hh>
import imagine;

namespace EmuEx
{

using namespace IG;

constexpr SystemLogger log{"EmuAudio"};

#ifdef CONFIG_EMUFRAMEWORK_AUDIO_STATS
static AudioStats audioStats{};
static Timer audioStatsTimer{"audioStatsTimer"};
#endif

static void startAudioStats([[maybe_unused]] Audio::Format format)
{
	#ifdef CONFIG_EMUFRAMEWORK_AUDIO_STATS
	audioStats.reset();
	audioStatsTimer.run(Seconds(1), Seconds(1), {},
		[format]()
		{
			auto frames = format.bytesToFrames(audioStats.callbackBytes);
			emuViewController.updateEmuAudioStats(audioStats.underruns, audioStats.overruns,
				audioStats.callbacks, frames / (double)audioStats.callbacks, frames);
			audioStats.callbacks = 0;
			audioStats.callbackBytes = 0;
		});
	#endif
}

static void stopAudioStats()
{
	#ifdef CONFIG_EMUFRAMEWORK_AUDIO_STATS
	audioStatsTimer.deinit();
	clearEmuAudioStats();
	#endif
}

EmuAudio::EmuAudio(ApplicationContext ctx):
	manager{ctx},
	defaultRate{AppMeta::forcedSoundRate ? AppMeta::forcedSoundRate : manager.nativeRate()},
	rate_{defaultRate} {}

size_t EmuAudio::framesFree() const
{
	return format().bytesToFrames(rBuff.freeSpace());
}

size_t EmuAudio::framesWritten() const
{
	return format().bytesToFrames(rBuff.size());
}

size_t EmuAudio::framesCapacity() const
{
	return format().bytesToFrames(rBuff.capacity());
}

bool EmuAudio::shouldStartAudioWrites(size_t bytesToWrite) const
{
	// audio starts when the buffer reaches target size
	return rBuff.size() + bytesToWrite >= targetBufferFillBytes;
}

template<typename T>
static void simpleResample(T * __restrict__ dest, size_t destFrames, const T * __restrict__ src, size_t srcFrames)
{
	if(!destFrames)
		return;
	float ratio = (float)srcFrames/(float)destFrames;
	for(auto i: iotaCount(destFrames))
	{
		size_t srcPos = std::floor((float)i * ratio);
		if(srcPos >= srcFrames) [[unlikely]]
		{
			log.info("resample pos {} too high", srcPos);
			srcPos = srcFrames-1;
		}
		dest[i] = src[srcPos];
	}
}

static void simpleResample(void *dest, size_t destFrames, const void *src, size_t srcFrames, Audio::Format format)
{
	if(format.channels == 1)
	{
		if(format.sample.isFloat())
			simpleResample((uint32_t*)dest, destFrames, (uint32_t*)src, srcFrames);
		else
			simpleResample((uint16_t*)dest, destFrames, (uint16_t*)src, srcFrames);
	}
	else
	{
		assume(format.channels == 2);
		if(format.sample.isFloat())
			simpleResample((uint64_t*)dest, destFrames, (uint64_t*)src, srcFrames);
		else
			simpleResample((uint32_t*)dest, destFrames, (uint32_t*)src, srcFrames);
	}
}

void EmuAudio::resizeAudioBuffer(size_t targetBufferFillBytes)
{
	auto oldCapacity = rBuff.capacity();
	rBuff.setMinCapacity(targetBufferFillBytes + bufferIncrementBytes);
	if(Config::DEBUG_BUILD && rBuff.capacity() != oldCapacity)
	{
		log.info("created audio buffer:{} frames ({}), fill target:{} frames ({})",
			format().bytesToFrames(rBuff.capacity()), format().bytesToTime(rBuff.capacity()),
			format().bytesToFrames(targetBufferFillBytes), format().bytesToTime(targetBufferFillBytes));
	}
}

void EmuAudio::open()
{
	close();
	if(isEnabled())
		audioStream.setApi(manager, outputAPI());
}

void EmuAudio::start(FloatSeconds bufferDuration)
{
	FloatSeconds targetBufferFillDuration = soundBuffers * bufferDuration;
	if(!audioStream)
	{
		log.info("sound is disabled");
		return;
	}
	lastUnderrunTime = {};
	auto inputFormat = format();
	targetBufferFillBytes = inputFormat.timeToBytes(targetBufferFillDuration);
	bufferIncrementBytes = inputFormat.timeToBytes(bufferDuration);
	if(!audioStream.isOpen())
	{
		resizeAudioBuffer(targetBufferFillBytes);
		audioWriteState = AudioWriteState::BUFFER;
		Audio::Format outputFormat{inputFormat.rate, manager.nativeSampleFormat(), inputFormat.channels};
		Audio::OutputStreamConfig outputConf
		{
			outputFormat,
			[this, outputSampleFormat = outputFormat.sample, inputSampleFormat = inputFormat.sample, channels = outputFormat.channels](void *samples, size_t frames)
			{
				Audio::Format outputFormat{{}, outputSampleFormat, channels};
				#ifdef CONFIG_EMUFRAMEWORK_AUDIO_STATS
				audioStats.callbacks++;
				audioStats.callbackBytes += bytes;
				#endif
				if(audioWriteState == AudioWriteState::ACTIVE)
				{
					Audio::Format inputFormat = {{}, inputSampleFormat, channels};
					auto span = rBuff.beginRead(inputFormat.framesToBytes(frames));
					auto const framesToRead = inputFormat.bytesToFrames(span.size());
					// eased: down quickly when a voice starts, back up gently
					float duckTo = duckTarget.load(std::memory_order_relaxed);
					duckLevel += (duckTo - duckLevel) * (duckTo < duckLevel ? .5f : .1f);
					if(std::abs(duckTo - duckLevel) < .01f)
						duckLevel = duckTo;
					auto frameEndAddr = (char*)outputFormat.copyFrames(samples, span.data(), framesToRead, inputFormat, currentVolume * duckLevel);
					rBuff.endRead(span);
					if(framesToRead < frames) [[unlikely]]
					{
						auto padFrames = frames - framesToRead;
						std::fill_n(frameEndAddr, outputFormat.framesToBytes(padFrames), 0);
						//log.warn("underrun, {} bytes ready out of {}", span.size(), inputFormat.framesToBytes(frames));
						auto now = SteadyClock::now();
						if(now - lastUnderrunTime < Seconds(1))
						{
							//log.warn("multiple underruns within a short time");
							audioWriteState = AudioWriteState::MULTI_UNDERRUN;
						}
						else
						{
							audioWriteState = AudioWriteState::UNDERRUN;
						}
						lastUnderrunTime = now;
						#ifdef CONFIG_EMUFRAMEWORK_AUDIO_STATS
						audioStats.underruns++;
						#endif
					}
					return true;
				}
				else
				{
					std::fill_n((char*)samples, outputFormat.framesToBytes(frames), 0);
					return false;
				}
			}
		};
		outputConf.wantedLatencyHint = {};
		startAudioStats(inputFormat);
		audioStream.open(outputConf);
	}
	else
	{
		startAudioStats(inputFormat);
		if(shouldStartAudioWrites())
		{
			if(Config::DEBUG_BUILD)
				log.info("resuming audio writes with buffer fill {}/{} bytes", rBuff.size(), rBuff.capacity());
			audioWriteState = AudioWriteState::ACTIVE;
		}
		else
		{
			audioWriteState = AudioWriteState::BUFFER;
		}
		audioStream.play();
	}
}

void EmuAudio::stop()
{
	stopAudioStats();
	audioWriteState = AudioWriteState::BUFFER;
	if(audioStream)
		audioStream.close();
	rBuff.clear();
}

void EmuAudio::close()
{
	stop();
	audioStream.reset();
	rBuff.reset();
}

void EmuAudio::flush()
{
	if(!audioStream) [[unlikely]]
		return;
	stopAudioStats();
	audioWriteState = AudioWriteState::BUFFER;
	if(audioStream)
		audioStream.flush();
	rBuff.clear();
}

void EmuAudio::writeFrames(const void *samples, size_t framesToWrite)
{
	if(!framesToWrite) [[unlikely]]
		return;
	assume(rBuff.capacity());
	auto inputFormat = format();
	switch(audioWriteState)
	{
		case AudioWriteState::MULTI_UNDERRUN:
			if(speedMultiplier == 1. && addSoundBuffersOnUnderrun &&
				inputFormat.bytesToTime(rBuff.capacity()).count() <= 1.) // hard cap buffer increase to 1 sec
			{
				log.warn("increasing buffer size due to multiple underruns within a short time");
				targetBufferFillBytes += bufferIncrementBytes;
				resizeAudioBuffer(targetBufferFillBytes);
			}
			[[fallthrough]];
		case AudioWriteState::UNDERRUN:
			audioWriteState = AudioWriteState::BUFFER;
		break;
		default:
		break;
	}
	if(speedMultiplier > 1.05 && ffSegments) [[unlikely]]
	{
		writeSegments(samples, framesToWrite, inputFormat);
		return;
	}
	if(speedMultiplier != 1. && keepPitch) [[unlikely]]
	{
		writeStretched(samples, framesToWrite, inputFormat);
		return;
	}
	const size_t sampleFrames = framesToWrite;
	if(speedMultiplier != 1.) [[unlikely]]
	{
		framesToWrite = std::ceil((double)framesToWrite / speedMultiplier);
		framesToWrite = std::max(framesToWrite, 1zu);
	}
	auto bytes = inputFormat.framesToBytes(framesToWrite);
	{
		auto span = rBuff.beginWrite(bytes);
		if(bytes <= span.size())
		{
			if(sampleFrames != framesToWrite)
			{
				simpleResample(span.data(), framesToWrite, samples, sampleFrames, inputFormat);
			}
			else
			{
				copy_n(static_cast<const uint8_t*>(samples), bytes, span.data());
			}
		}
		else // not enough space for write
		{
			log.info("overrun, only {} out of {} bytes free", span.size(), bytes);
			#ifdef CONFIG_EMUFRAMEWORK_AUDIO_STATS
			audioStats.overruns++;
			#endif
			auto freeFrames = inputFormat.bytesToFrames(span.size());
			simpleResample(span.data(), freeFrames, samples, sampleFrames, inputFormat);
		}
		rBuff.endWrite(span);
	}
	if(audioWriteState == AudioWriteState::BUFFER && shouldStartAudioWrites(bytes))
	{
		if(Config::DEBUG_BUILD)
		{
			auto bytes = rBuff.size();
			auto capacity = rBuff.capacity();
			log.info("starting audio writes with buffer fill {}/{} bytes {}/{} secs",
				bytes, capacity, inputFormat.bytesToTime(bytes), inputFormat.bytesToTime(capacity));
		}
		audioWriteState = AudioWriteState::ACTIVE;
	}
}

// Out of whole frames, in the stream's own format, into the ring buffer,
// what doesn't fit dropped, and audio started once it's filled enough
void EmuAudio::writeToBuffer(const void *data, size_t frames, Audio::Format inputFormat)
{
	if(!frames)
		return;
	auto bytes = inputFormat.framesToBytes(frames);
	auto span = rBuff.beginWrite(bytes);
	auto toCopy = std::min(bytes, inputFormat.framesToBytes(inputFormat.bytesToFrames(span.size())));
	if(toCopy < bytes)
		log.info("overrun, only {} out of {} bytes free", span.size(), bytes);
	copy_n(static_cast<const uint8_t*>(data), toCopy, span.data());
	rBuff.endWrite(decltype(span){span.subspan(0, toCopy), span.idxs});
	if(audioWriteState == AudioWriteState::BUFFER && shouldStartAudioWrites())
		audioWriteState = AudioWriteState::ACTIVE;
}

void EmuAudio::resetStretch()
{
	stretchIn.clear();
	stretchTail.clear();
	stretchPos = 0;
	stretchPrev = -1;
	segRecent.clear();
	segCur.clear();
	segPlayedEnv.clear();
	segCurPos = 0;
	segNeed = 0;
	segOwed = 0;
	segEnvAcc = 0;
	segEnvCount = 0;
}

void EmuAudio::setKeepPitch(bool on)
{
	keepPitch = on;
	resetStretch();
}

void EmuAudio::setFastSegments(bool on)
{
	ffSegments = on;
	resetStretch();
}

void EmuAudio::setFastSegmentLength(uint16_t ms)
{
	ffSegmentMs = std::clamp(ms, minFastSegmentMs, maxFastSegmentMs);
	resetStretch();
}

void EmuAudio::writeFloatFrames(std::span<const float> data, Audio::Format fmt)
{
	auto frames = data.size() / fmt.channels;
	if(!frames)
		return;
	if(fmt.sample.isFloat())
	{
		writeToBuffer(data.data(), frames, fmt);
	}
	else
	{
		stretchBytes.resize(data.size() * sizeof(int16_t));
		auto dst = reinterpret_cast<int16_t*>(stretchBytes.data());
		for(size_t i = 0; i < data.size(); i++)
			dst[i] = int16_t(std::clamp(data[i] * 32768.f, -32768.f, 32767.f));
		writeToBuffer(stretchBytes.data(), frames, fmt);
	}
}

// Segment playback while sped up: the music is played at its normal speed and
// pitch, a piece (default 2s) at a time. When a piece ends, the next one starts
// near the newest sound, at the spot whose last second of rhythm (loudness in
// 10ms steps) best matches the second just heard, so the beat carries on, and
// is cross-faded in where the waveforms line up
void EmuAudio::startSegment(int ch, int rate)
{
	const long recentFrames = segRecent.size() / ch;
	const long ovl = std::max(32, rate / 50);
	const long search = std::max(16, rate / 100);
	const long hop = std::max(1, rate / 100);
	const long matchHops = 100, searchHops = 150;
	// what the last piece ends with, to fade from
	std::vector<float> tail(segCur.begin() + std::min(segCur.size(), segCurPos * ch), segCur.end());
	long start = std::max(0l, recentFrames - ovl - search - rate / 20);
	// keep the beat
	if(long latestHop = start / hop;
		segPlayedEnv.size() >= size_t(matchHops) && latestHop > matchHops + 1)
	{
		const float *ref = segPlayedEnv.data() + segPlayedEnv.size() - matchHops;
		float refMean = 0, refVar = 0;
		for(long i = 0; i < matchHops; i++)
			refMean += ref[i];
		refMean /= matchHops;
		for(long i = 0; i < matchHops; i++)
			refVar += (ref[i] - refMean) * (ref[i] - refMean);
		if(refVar > 1e-9f * matchHops)
		{
			std::vector<float> env(latestHop);
			for(long k = 0; k < latestHop; k++)
			{
				float sum = 0;
				const float *p = segRecent.data() + k * hop * ch;
				for(long i = 0; i < hop * ch; i++)
					sum += std::abs(p[i]);
				env[k] = sum / (hop * ch);
			}
			float bestScore = -1;
			long bestHop = latestHop;
			for(long k = latestHop; k >= std::max(matchHops, latestHop - searchHops); k--)
			{
				const float *cand = env.data() + (k - matchHops);
				float mean = 0, cov = 0, var = 0;
				for(long i = 0; i < matchHops; i++)
					mean += cand[i];
				mean /= matchHops;
				for(long i = 0; i < matchHops; i++)
				{
					cov += (cand[i] - mean) * (ref[i] - refMean);
					var += (cand[i] - mean) * (cand[i] - mean);
				}
				if(var <= 1e-12f)
					continue;
				// a little preference for newer sound (less delay)
				float score = cov / std::sqrt(var * refVar) - .05f * float(latestHop - k) / searchHops;
				if(score > bestScore)
				{
					bestScore = score;
					bestHop = k;
				}
			}
			if(bestScore >= .5f)
				start = std::min(bestHop * hop, start);
		}
	}
	// line up the waveforms with the end of the last piece
	const long tailFrames = std::min<long>(tail.size() / ch, ovl);
	if(tailFrames >= 16 && start + search + tailFrames <= recentFrames)
	{
		long from = std::max(0l, start - search), to = start + search;
		float best = -1e30f;
		long bestStart = start;
		for(long cand = from; cand <= to; cand += 2)
		{
			float dot = 0, energy = 1e-9f;
			for(long j = 0; j < tailFrames; j += 2)
			{
				float a = 0, b = 0;
				for(int c = 0; c < ch; c++)
				{
					a += segRecent[(cand + j) * ch + c];
					b += tail[j * ch + c];
				}
				dot += a * b;
				energy += a * a;
			}
			float score = dot / std::sqrt(energy);
			if(score > best)
			{
				best = score;
				bestStart = cand;
			}
		}
		start = bestStart;
	}
	const long pieceFrames = long(ffSegmentMs) * rate / 1000 + ovl;
	const long have = std::min(recentFrames - start, pieceFrames);
	segCur.assign(segRecent.begin() + start * ch, segRecent.begin() + (start + have) * ch);
	segCurPos = 0;
	segNeed = pieceFrames - have;
	// cross-fade
	const long fade = std::min<long>(tailFrames, segCur.size() / ch);
	for(long i = 0; i < fade; i++)
	{
		float w = .5f - .5f * std::cos(3.14159265f * (i + .5f) / fade);
		for(int c = 0; c < ch; c++)
			segCur[i * ch + c] = tail[i * ch + c] * (1.f - w) + segCur[i * ch + c] * w;
	}
}

void EmuAudio::writeSegments(const void *samples, size_t frames, Audio::Format fmt)
{
	const int ch = fmt.channels;
	const int rate = fmt.rate;
	const long ovl = std::max(32, rate / 50);
	const long hop = std::max(1, rate / 100);
	auto old = segRecent.size();
	segRecent.resize(old + frames * ch);
	if(fmt.sample.isFloat())
	{
		std::copy_n(static_cast<const float*>(samples), frames * ch, segRecent.data() + old);
	}
	else
	{
		auto src = static_cast<const int16_t*>(samples);
		for(size_t i = 0; i < frames * ch; i++)
			segRecent[old + i] = src[i] * (1.f / 32768.f);
	}
	// the piece playing still being filled in
	if(segNeed > 0 && !segCur.empty())
	{
		long take = std::min<long>(segNeed, frames);
		segCur.insert(segCur.end(), segRecent.begin() + old, segRecent.begin() + old + take * ch);
		segNeed -= take;
	}
	if(size_t cap = size_t(rate) * 3 * ch; segRecent.size() > cap)
		segRecent.erase(segRecent.begin(), segRecent.end() - cap);
	// play as much real time as the frames cover at this speed
	segOwed = std::min(segOwed + frames / speedMultiplier, rate * .2);
	stretchOut.clear();
	while(segOwed >= 1.)
	{
		long remain = long(segCur.size() / ch) - long(segCurPos);
		if(segCur.empty() || (remain <= ovl && segNeed <= 0))
		{
			startSegment(ch, rate);
			remain = long(segCur.size() / ch) - long(segCurPos);
			if(remain <= ovl && segNeed <= 0)
				break; // not enough sound yet
		}
		long n = std::min<long>(long(segOwed), remain - ovl);
		if(n <= 0)
			break; // waiting for the piece to come in
		auto first = segCur.begin() + segCurPos * ch;
		stretchOut.insert(stretchOut.end(), first, first + n * ch);
		for(long i = 0; i < n * ch; i++)
		{
			segEnvAcc += std::abs(first[i]);
			if(++segEnvCount == hop * ch)
			{
				segPlayedEnv.push_back(segEnvAcc / (hop * ch));
				segEnvAcc = 0;
				segEnvCount = 0;
			}
		}
		if(segPlayedEnv.size() > 400)
			segPlayedEnv.erase(segPlayedEnv.begin(), segPlayedEnv.end() - 200);
		segCurPos += n;
		segOwed -= n;
	}
	if(segCurPos > size_t(rate))
	{
		segCur.erase(segCur.begin(), segCur.begin() + segCurPos * ch);
		segCurPos = 0;
	}
	writeFloatFrames(stretchOut, fmt);
}

// WSOLA time-stretch: grains of 40ms, half overlapped with a Hann window, read
// from the input every half grain times the speed. Each grain's start is moved
// within ±5ms to where it best continues the last one, so the waves line up and
// the sound keeps its pitch instead of rising (sped up) or falling (slowed)
void EmuAudio::writeStretched(const void *samples, size_t frames, Audio::Format fmt)
{
	const int ch = fmt.channels;
	const long grain = std::max(256, int(fmt.rate / 25)) & ~1;
	const long half = grain / 2;
	const long search = std::max(16, int(fmt.rate / 200));
	auto old = stretchIn.size();
	stretchIn.resize(old + frames * ch);
	if(fmt.sample.isFloat())
	{
		auto src = static_cast<const float*>(samples);
		std::copy_n(src, frames * ch, stretchIn.data() + old);
	}
	else
	{
		auto src = static_cast<const int16_t*>(samples);
		for(size_t i = 0; i < frames * ch; i++)
			stretchIn[old + i] = src[i] * (1.f / 32768.f);
	}
	if(stretchTail.size() != size_t(half * ch))
	{
		stretchTail.assign(half * ch, 0.f);
		stretchPos = 0;
		stretchPrev = -1;
	}
	const long inFrames = stretchIn.size() / ch;
	auto in = [&](long frame, int c) { return stretchIn[frame * ch + c]; };
	auto window = [&](long n) { return .5f - .5f * std::cos(6.2831853f * n / grain); };
	stretchOut.clear();
	while(true)
	{
		long nominal = long(stretchPos);
		long start = nominal;
		if(stretchPrev >= 0)
		{
			long natural = stretchPrev + half; // where the last grain would carry on
			if(nominal + search + grain > inFrames || natural + half > inFrames)
				break;
			float best = -1e30f;
			for(long cand = std::max(0l, nominal - search); cand <= nominal + search; cand++)
			{
				float dot = 0, energy = 1e-9f;
				for(long j = 0; j < half; j += 4)
				{
					float a = 0, b = 0;
					for(int c = 0; c < ch; c++)
					{
						a += in(cand + j, c);
						b += in(natural + j, c);
					}
					dot += a * b;
					energy += a * a;
				}
				float score = dot / std::sqrt(energy);
				if(score > best)
				{
					best = score;
					start = cand;
				}
			}
		}
		else if(nominal + grain > inFrames)
		{
			break;
		}
		for(long i = 0; i < half; i++)
		{
			float w = window(i), w2 = window(half + i);
			for(int c = 0; c < ch; c++)
			{
				stretchOut.push_back(stretchTail[i * ch + c] + in(start + i, c) * w);
				stretchTail[i * ch + c] = in(start + half + i, c) * w2;
			}
		}
		stretchPrev = start;
		stretchPos += half * speedMultiplier;
	}
	// drop what no later grain can reach
	long keep = long(stretchPos) - search;
	if(stretchPrev >= 0)
		keep = std::min(keep, stretchPrev + half);
	if(keep > 0)
	{
		stretchIn.erase(stretchIn.begin(), stretchIn.begin() + std::min<long>(keep, inFrames) * ch);
		stretchPos -= keep;
		stretchPrev -= keep;
	}
	if(stretchIn.size() > size_t(fmt.rate * 2 * ch)) // fell far behind somehow: start over
		resetStretch();
	auto outFrames = stretchOut.size() / ch;
	if(!outFrames)
		return;
	if(fmt.sample.isFloat())
	{
		writeToBuffer(stretchOut.data(), outFrames, fmt);
	}
	else
	{
		stretchBytes.resize(stretchOut.size() * sizeof(int16_t));
		auto dst = reinterpret_cast<int16_t*>(stretchBytes.data());
		for(size_t i = 0; i < stretchOut.size(); i++)
			dst[i] = int16_t(std::clamp(stretchOut[i] * 32768.f, -32768.f, 32767.f));
		writeToBuffer(stretchBytes.data(), outFrames, fmt);
	}
}

void EmuAudio::setRate(int newRate)
{
	assume(newRate <= defaultRate);
	if(!newRate)
		newRate = defaultRate;
	if(rate_ == newRate)
		return;
	if(rate_)
		log.info("set rate:{} -> {}", rate_, newRate);
	else
		log.info("set rate:{}", newRate);
	rate_ = newRate;
	stop();
}

void EmuAudio::setStereo(bool on)
{
	auto newChannels = on ? 2 : 1;
	if(newChannels == channels)
		return;
	channels = newChannels;
	stop();
}

void EmuAudio::setSpeedMultiplier(double speed)
{
	if(speedMultiplier == speed)
		return;
	speedMultiplier = speed;
	resetStretch();
	log.info("set speed multiplier:{}", speed);
	updateVolume();
	updateAddBuffersOnUnderrun();

}

void EmuAudio::updateVolume()
{
	assume(maxVolume_ >= 0.f && maxVolume_ <= 1.25f);
	if(speedMultiplier != 1.)
	{
		if(isEnabledDuringAltSpeed())
			currentVolume = maxVolume_ * .5f;
		else
			currentVolume = 0;
	}
	else
	{
		currentVolume = maxVolume_;
	}
}

void EmuAudio::updateAddBuffersOnUnderrun() { addSoundBuffersOnUnderrun = speedMultiplier == 1. ? addSoundBuffersOnUnderrunSetting : false; }

constexpr bool isValidVolumeSetting(int8_t vol) { return vol >= 0 && vol <= 125; }

bool EmuAudio::setMaxVolume(int8_t vol)
{
	if(!isValidVolumeSetting(vol))
		return false;
	maxVolume_ = vol / 100.f;
	updateVolume();
	return true;
}

void EmuAudio::setOutputAPI(Audio::Api api)
{
	audioAPI = api;
	open();
}

bool EmuAudio::isEnabled() const
{
	return flags.enabled;
}

void EmuAudio::setEnabled(bool on)
{
	flags.enabled = on;
	if(on)
		open();
	else
		close();
}

bool EmuAudio::isEnabledDuringAltSpeed() const
{
	return flags.enabledDuringAltSpeed;
}

void EmuAudio::setEnabledDuringAltSpeed(bool on)
{
	flags.enabledDuringAltSpeed = on;
	updateAddBuffersOnUnderrun();
}

Audio::Format EmuAudio::format() const
{
	assume(rate_ > 0);
	return {rate_, AppMeta::audioSampleFormat, channels};
}

constexpr bool isValidSoundRate(int rate)
{
	switch(rate)
	{
		case 22050:
		case 32000:
		case 44100:
		case 48000: return true;
	}
	return false;
}

void EmuAudio::writeConfig(FileIO &io) const
{
	writeOptionValueIfNotDefault(io, CFGKEY_SOUND, flags, defaultAudioFlags);
	if(!AppMeta::forcedSoundRate)
		writeOptionValueIfNotDefault(io, CFGKEY_SOUND_RATE, rate_, defaultRate);
	writeOptionValueIfNotDefault(io, soundBuffers);
	writeOptionValueIfNotDefault(io, CFGKEY_SOUND_VOLUME, maxVolume(), 100);
	writeOptionValueIfNotDefault(io, CFGKEY_ADD_SOUND_BUFFERS_ON_UNDERRUN, addSoundBuffersOnUnderrunSetting, false);
	writeOptionValueIfNotDefault(io, CFGKEY_AUDIO_API, audioAPI, Audio::Api::DEFAULT);
	writeOptionValueIfNotDefault(io, CFGKEY_SOUND_KEEP_PITCH, keepPitch, false);
	writeOptionValueIfNotDefault(io, CFGKEY_SOUND_FF_SEGMENTS, ffSegments, false);
	writeOptionValueIfNotDefault(io, CFGKEY_SOUND_FF_SEGMENT_LEN, ffSegmentMs, uint16_t(2000));
}

bool EmuAudio::readConfig(MapIO &io, unsigned key)
{
	switch(key)
	{
		case CFGKEY_SOUND: return readOptionValue(io, flags);
		case CFGKEY_SOUND_RATE: return AppMeta::forcedSoundRate ? false : readOptionValue(io, rate_, isValidSoundRate);
		case CFGKEY_SOUND_BUFFERS: return readOptionValue(io, soundBuffers);
		case CFGKEY_SOUND_VOLUME: return readOptionValue<int8_t>(io, [&](auto v){ setMaxVolume(v); }, isValidVolumeSetting);
		case CFGKEY_ADD_SOUND_BUFFERS_ON_UNDERRUN: return readOptionValue(io, addSoundBuffersOnUnderrunSetting);
		case CFGKEY_AUDIO_API: return readOptionValue(io, audioAPI);
		case CFGKEY_SOUND_KEEP_PITCH: return readOptionValue(io, keepPitch);
		case CFGKEY_SOUND_FF_SEGMENTS: return readOptionValue(io, ffSegments);
		case CFGKEY_SOUND_FF_SEGMENT_LEN: return readOptionValue<uint16_t>(io, [&](auto v){ ffSegmentMs = std::clamp(v, minFastSegmentMs, maxFastSegmentMs); });
	}
	return false;
}

}
