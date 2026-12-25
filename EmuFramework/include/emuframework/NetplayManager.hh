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

// 「联机对战」: playing together on the LAN or over the internet, with chat
// and voice. The engine is src/netplay/NetplayCore, this ties it to the app.

#include <emuframework/EmuSystemTaskContext.hh>
#include <emuframework/inputDefs.hh>
#ifndef IG_USE_MODULE_STD
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#endif

namespace EmuEx
{

class EmuApp;
class EmuVideo;
class EmuAudio;

namespace Netplay
{
class Core;
struct Invitation;
struct JoinAddress;
}

struct NetplaySettings
{
	std::string nickname;
	std::string relayAddr;
	std::string lastAddr;
	std::string lastRoomCode;
	uint16_t port{55435};
	int8_t inputDelay{}; // frames, 0 = from the ping
	bool voice{true};
	bool pushToTalk{}; // off: talk whenever there's a voice
	uint8_t voiceVolume{100}, micVolume{100}; // percent
	bool autoResync{true};
	bool portMapping{true}; // ask the home router to open the room's port (UPnP)
	uint8_t duckVolume{30}; // the game's sound while someone talks, percent (100 = unchanged)
	bool chatOverlay{true}; // chat messages over the game
	uint8_t playerSeats{2}; // host: how many play, everyone after them watches
	bool mobileFallback{true}; // on Wi-Fi with mobile data on: use it when the Wi-Fi can't get through
	bool callMode{true}; // talking over the phone's speaker: its call mode, whose echo cancelling takes out the game too
	bool statusOverlay{true}; // the connection's state (round trip, UDP or TCP, delay, waiting) over the game
	// a join that can't reach the host waits for it to connect here and shares the message
	// asking it to; a host with such a message copied connects to it when the app comes back
	bool autoCallBack{true};

	std::string serialize() const;
	void parse(std::string_view);
	bool isDefault() const { return serialize() == NetplaySettings{}.serialize(); }
};

struct NetplayChatLine
{
	std::string name{}, text{};
	bool self{}, system{};
};

class NetplayManager
{
public:
	NetplayManager(EmuApp &);
	~NetplayManager();
	NetplaySettings settings;
	std::vector<NetplayChatLine> chat;
	int unreadChat{};

	Netplay::Core &core();
	bool isActive() const;
	bool inSync() const;
	bool isHost() const;
	bool hostRoom(std::string &err);
	bool hostRelayRoom(std::string &err);
	bool joinRoom(const std::string &addr, std::string &err);
	// several addresses tried in turn, the best for this device's network first
	bool joinRoom(std::vector<std::string> addrs, std::string &err);
	// what a host sends to invite people, and joining from one that got copied
	std::string invitationText() const;
	void shareInvitation();
	bool joinInvitation(const Netplay::Invitation &, std::string &err);
	bool joinRelayRoom(const std::string &code, std::string &err);
	// the host's room can't be got into (its network lets nobody in, some phone networks):
	// wait here for the host to connect, sending it the message to do so
	// shareLater: the message asking the host to connect goes out after a few seconds, if
	// knocking at the host hasn't got in by then
	bool waitForHost(std::string &err, bool shareLater = false);
	std::string callBackText() const;
	bool lastJoinFailed{}; // a join that never got in: offer the above
	// the app coming back to the front (a friend's message copied meanwhile): counts up
	unsigned resumeCount{};
	void watchResume();
	void onResumed();
	// a friend without the host's game gets it sent over
	void requestGameFile();
	void leave();
	bool startSearch();
	void stopSearch();
	std::string statusText() const;
	// getting through to the other side (hole punching) while at it, else how it got through
	std::string linkText() const;
	std::string nickname() const;
	// where others can reach this device ("interface address broadcast" lines,
	// see Netplay::joinAddressList()) and the room's port
	std::string networkAddresses() const;
	uint16_t roomPort() const;
	// the room's addresses by kind, the router's forward included
	std::vector<Netplay::JoinAddress> roomAddresses() const;
	void sendChat(std::string_view);
	void addSystemLine(std::string text);
	// voice
	void applyVoiceSettings();
	bool voiceActive() const;
	bool micActive() const;
	void setTalkKey(bool down);
	bool talking() const;
	// the in-game bar's 麦克风: mutes the open mic, or latches push-to-talk
	void toggleMic();
	bool micLive() const;
	// open views refresh themselves on changes
	void addListener(const void *owner, std::function<void()>);
	void removeListener(const void *owner);

	// framework hooks
	// a key from this side's player: true when netplay took it
	bool captureInput(const InputAction &);
	// emulation thread: frames that can run, 0 to wait, -1 when not playing together
	int prepareFrames(int wanted);
	// true when the last frame went to the video
	bool runFrames(EmuSystemTaskContext, EmuVideo *, EmuAudio *, int frames);
	// main thread: a game was loaded or closed
	void onContentChanged();
	// a load/reset this side wants to do: false (with a message unless quiet) for a client in play
	bool allowLocalStateChange(bool quiet = false);
	void onLocalStateChanged();
	// the system's keys were all released locally (on resume and such)
	void onInputCleared();

	struct Impl;

private:
	EmuApp &app;
	std::unique_ptr<Impl> impl;

	void processEvents();
	void sendGameFile();
	void openReceivedFile();
	void notify();
	void setActive(bool);
	void tick();
	void updateMulticastLock();
	void useMobileNetwork(bool on);
	void shareWhenReady(bool callBack);
	void shareNow(const std::string &text);
};

}
