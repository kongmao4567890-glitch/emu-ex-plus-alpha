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

// 「联机对战」's pages: the room, the LAN room search and the chat

#include <emuframework/EmuApp.hh>
#include <emuframework/EmuAppHelper.hh>
#include <emuframework/EmuViewController.hh>
#include <emuframework/NetplayManager.hh>
#include <emuframework/viewUtils.hh>
#include "../netplay/NetplayCore.hh"
#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <vector>
import imagine;

namespace EmuEx
{

using namespace IG;

// the system's edit box (any input method), or the app's own one line box where there's none
static void askText(View &v, std::string_view title, std::string_view hint, std::string_view initial,
	std::function<void(std::string)> onText, const Input::Event &e)
{
	bool started = v.appContext().inputText(title, hint, initial, false,
		[onText](ApplicationContext, std::optional<std::string> text)
		{
			if(text && onText)
				onText(std::move(*text));
		});
	if(started)
		return;
	pushAndShowNewCollectTextInputView(v.attachParams(), e, std::string{title}.c_str(), std::string{initial}.c_str(),
		[cb = std::make_shared<std::function<void(std::string)>>(std::move(onText))](CollectTextInputView &view, const char *str)
		{
			if(str && *cb)
				(*cb)(str);
			view.dismiss();
			return false;
		});
}

// splits text to lines of about maxUnits (a CJK character counts 2, others 1)
static std::vector<std::string> wrapText(std::string_view s, int maxUnits)
{
	std::vector<std::string> lines;
	std::string line;
	int units = 0;
	for(size_t i = 0; i < s.size();)
	{
		auto c = uint8_t(s[i]);
		size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
		len = std::min(len, s.size() - i);
		int w = len == 1 ? 1 : 2;
		if(s[i] == '\n' || units + w > maxUnits)
		{
			lines.push_back(std::move(line));
			line.clear();
			units = 0;
			if(s[i] == '\n')
			{
				i++;
				continue;
			}
		}
		line.append(s.substr(i, len));
		units += w;
		i += len;
	}
	if(!line.empty() || lines.empty())
		lines.push_back(std::move(line));
	return lines;
}

// a page of text, one line per row
class NetplayTextView : public TableView, public EmuAppHelper
{
public:
	NetplayTextView(ViewAttachParams attach, UTF16Convertible auto &&title, std::string_view text):
		TableView{IG_forward(title), attach, items}
	{
		int maxUnits = 40;
		for(auto &para : wrapText(text, 100000))
		{
			for(auto &l : wrapText(para, maxUnits))
				lines.emplace_back(l, attach);
		}
		for(auto &l : lines)
			items.push_back(&l);
	}

private:
	std::vector<TextMenuItem> lines;
	std::vector<MenuItem*> items;
};

static constexpr std::string_view helpText =
	"【局域网联机】两台设备连同一个 Wi-Fi（或一台开热点、另一台连上）。\n"
	"房主：打开游戏 → 联机对战 → 创建房间。\n"
	"加入：同一个模拟器打开同一个游戏 → 联机对战 → 搜索局域网房间，点房间加入；搜不到时用「输入地址加入」，填房主页面上显示的本机地址。\n"
	"\n"
	"【互联网联机】\n"
	"方法一：中转服务器。在一台有公网地址的电脑或服务器上运行本项目 tools/netplay-relay/relay.py（只需 Python 3），"
	"双方在「中转服务器地址」填写它的地址。房主点「通过中转服务器创建房间」得到 6 位房间号，对方点「通过中转服务器加入」输入房间号。\n"
	"方法二：IPv6 直连。手机流量一般有公网 IPv6，房主页面会列出 [IPv6]:端口 地址，对方用「输入地址加入」填写即可（双方都要有 IPv6）。\n"
	"方法三：房主的路由器做端口转发（TCP 55435），对方填房主的公网 IP。\n"
	"\n"
	"【对战】房主是 1P，加入的人依次是 2P、3P…，超过游戏支持的人数时为观战。"
	"双方的游戏画面完全同步：任何一方按键都会在同一帧生效，网络慢时会稍微等一下对方。"
	"联机时只有房主可以读档、重启、切换游戏，房主读档后所有人自动同步。"
	"一方打开菜单时，游戏会为所有人暂停。"
	"掌机（GBA、GBC、NGP、WonderSwan、Lynx 等）只有一个玩家，联机时大家一起操作同一个游戏，适合轮流玩或观战。\n"
	"\n"
	"【文字聊天】在联机页面点「聊天」，或在按键设置里给「联机：聊天」设置一个按键，游戏中按下直接发消息。收到的消息在游戏画面上方显示。\n"
	"\n"
	"【语音通话】默认自由说话（检测到声音就发送），也可改成按住说话，在按键设置里给「联机：按住说话」设置按键或屏幕按键。"
	"第一次使用会请求麦克风权限。建议戴耳机，以免游戏声音被麦克风收进去。\n"
	"\n"
	"【不同步】画面不一致时会自动以房主为准重新同步；有的游戏在不同设备上存档略有差别，会自动关闭这项检查，必要时可手动点「重新同步」。";

class NetplayRoomsView : public TableView, public EmuAppHelper
{
public:
	NetplayRoomsView(ViewAttachParams attach):
		TableView{"局域网房间", attach, items},
		searching{"正在搜索同一网络里的房间…", attach},
		refreshTimer{{.debugLabel = "NetplayRoomsView::refreshTimer"}, [this]
		{
			refresh();
			return true;
		}}
	{
		app().netplay.startSearch();
		refresh();
		refreshTimer.runIn(Milliseconds{500}, Milliseconds{700});
	}

	~NetplayRoomsView() override
	{
		refreshTimer.cancel();
		app().netplay.stopSearch();
	}

private:
	TextHeadingMenuItem searching;
	std::vector<DualTextMenuItem> roomItems;
	std::vector<Netplay::RoomInfo> rooms;
	std::vector<MenuItem*> items;
	Timer refreshTimer;

	void refresh()
	{
		auto found = app().netplay.core().rooms();
		std::ranges::sort(found, [](auto &a, auto &b){ return a.address < b.address; });
		bool same = found.size() == rooms.size() && std::ranges::equal(found, rooms, [](auto &a, auto &b)
			{ return a.address == b.address && a.port == b.port && a.players == b.players && a.game == b.game && a.hostName == b.hostName; });
		if(same && !items.empty())
			return;
		rooms = std::move(found);
		roomItems.clear();
		roomItems.reserve(rooms.size());
		auto myApp = std::string_view{ApplicationMeta::name};
		for(size_t i = 0; i < rooms.size(); i++)
		{
			auto &r = rooms[i];
			auto name = std::format("{}：{}", r.hostName, r.game.empty() ? std::string{"（未打开游戏）"} : r.game);
			auto info = std::format("{}/{} 人", r.players, r.maxPlayers);
			roomItems.emplace_back(name, info, attachParams(), [this, i]()
			{
				if(i >= rooms.size())
					return;
				auto &r = rooms[i];
				auto addr = r.address.find(':') != std::string::npos ? std::format("[{}]:{}", r.address, r.port) :
					std::format("{}:{}", r.address, r.port);
				std::string err;
				if(!app().netplay.joinRoom(addr, err))
				{
					app().postErrorMessage(4, err);
					return;
				}
				dismiss();
			});
			roomItems.back().setActive(r.app == myApp && r.players < r.maxPlayers);
		}
		items.clear();
		items.push_back(&searching);
		for(auto &i : roomItems)
			items.push_back(&i);
		searching.compile(rooms.empty() ? "正在搜索同一网络里的房间…" : "点房间加入（灰色的是别的模拟器或已满）");
		place();
		postDraw();
	}
};

static constexpr std::string_view quickPhrases[]{"准备好了", "开始吧", "等我一下", "再来一局", "厉害！", "GG"};

class NetplayChatView : public TableView, public EmuAppHelper
{
public:
	NetplayChatView(ViewAttachParams attach):
		TableView{"联机聊天", attach, items},
		send
		{
			"发送消息…", attach,
			[this](const Input::Event &e)
			{
				askText(*this, "发送消息", "说点什么", "", [this](std::string text)
				{
					app().netplay.sendChat(text);
				}, e);
			}
		},
		quickHeading{"快捷消息", attach},
		historyHeading{"聊天记录", attach}
	{
		for(size_t i = 0; i < std::size(quickPhrases); i++)
		{
			quick.emplace_back(quickPhrases[i], attach, [this, i]()
			{
				app().netplay.sendChat(quickPhrases[i]);
			});
		}
		app().netplay.unreadChat = 0;
		app().netplay.addListener(this, [this]{ refresh(); });
		refresh();
	}

	~NetplayChatView() override
	{
		app().netplay.removeListener(this);
	}

private:
	TextMenuItem send;
	TextHeadingMenuItem quickHeading;
	std::vector<TextMenuItem> quick;
	TextHeadingMenuItem historyHeading;
	std::vector<TextMenuItem> lines;
	std::vector<MenuItem*> items;
	size_t shownLines{SIZE_MAX};

	void refresh()
	{
		auto &np = app().netplay;
		np.unreadChat = 0;
		if(shownLines == np.chat.size() && !items.empty())
			return;
		shownLines = np.chat.size();
		lines.clear();
		// newest first, right under the send button
		size_t count = 0;
		for(auto it = np.chat.rbegin(); it != np.chat.rend() && count < 60; ++it, ++count)
		{
			auto &c = *it;
			auto text = c.system ? std::format("· {}", c.text) : std::format("{}{}：{}", c.name, c.self ? "（我）" : "", c.text);
			for(auto &l : wrapText(text, 40))
			{
				lines.emplace_back(l, attachParams());
				if(c.system)
					lines.back().setActive(false);
			}
		}
		items.clear();
		items.push_back(&send);
		items.push_back(&quickHeading);
		for(auto &q : quick)
			items.push_back(&q);
		items.push_back(&historyHeading);
		for(auto &l : lines)
			items.push_back(&l);
		place();
		postDraw();
	}
};

class NetplayView : public TableView, public EmuAppHelper
{
public:
	NetplayView(ViewAttachParams attach):
		TableView{"联机对战", attach, items},
		status{"", attach},
		nickname
		{
			"我的昵称", "", attach,
			[this](const Input::Event &e)
			{
				askText(*this, "我的昵称", "别人看到的名字", app().netplay.nickname(), [this](std::string name)
				{
					std::erase_if(name, [](char c){ return c == '\n' || c == '\r' || c == '\t'; });
					if(name.size() > 48)
						name.resize(48);
					if(name.empty())
						return;
					app().netplay.settings.nickname = name;
					refresh();
				}, e);
			}
		},
		host
		{
			"创建房间（局域网 / IPv6）", attach,
			[this]
			{
				std::string err;
				if(!app().netplay.hostRoom(err))
					app().postErrorMessage(5, err);
				else if(!system().hasContent())
					app().postMessage(4, false, "房间已创建，请打开要玩的游戏");
				refresh();
			}
		},
		search
		{
			"搜索局域网房间", attach,
			[this](const Input::Event &e)
			{
				pushAndShow(makeView<NetplayRoomsView>(), e);
			}
		},
		joinAddr
		{
			"输入地址加入", attach,
			[this](const Input::Event &e)
			{
				askText(*this, "房主的地址", "例如 192.168.1.5 或 [IPv6]:55435", app().netplay.settings.lastAddr,
					[this](std::string addr)
					{
						std::erase_if(addr, [](char c){ return c == ' ' || c == '\n'; });
						if(addr.empty())
							return;
						std::string err;
						if(!app().netplay.joinRoom(addr, err))
							app().postErrorMessage(5, err);
						refresh();
					}, e);
			}
		},
		relayHost
		{
			"通过中转服务器创建房间", attach,
			[this](const Input::Event &e)
			{
				if(app().netplay.settings.relayAddr.empty())
				{
					askRelay(e, [this]{ startRelayHost(); });
					return;
				}
				startRelayHost();
			}
		},
		relayJoin
		{
			"通过中转服务器加入（输入房间号）", attach,
			[this](const Input::Event &e)
			{
				if(app().netplay.settings.relayAddr.empty())
				{
					askRelay(e, {});
					return;
				}
				askText(*this, "房间号", "房主那边显示的 6 位数字", app().netplay.settings.lastRoomCode,
					[this](std::string code)
					{
						std::erase_if(code, [](char c){ return c < '0' || c > '9'; });
						if(code.empty())
							return;
						std::string err;
						if(!app().netplay.joinRelayRoom(code, err))
							app().postErrorMessage(5, err);
						refresh();
					}, e);
			}
		},
		relayAddr
		{
			"中转服务器地址", "", attach,
			[this](const Input::Event &e)
			{
				askRelay(e, {});
			}
		},
		port
		{
			"房间端口", "", attach,
			[this](const Input::Event &e)
			{
				askText(*this, "房间端口（1024-65535）", "默认 55435", std::to_string(app().netplay.settings.port),
					[this](std::string s)
					{
						int p = std::atoi(s.c_str());
						if(p < 1024 || p > 65535)
						{
							app().postErrorMessage("端口需在 1024 到 65535 之间");
							return;
						}
						app().netplay.settings.port = p;
						refresh();
					}, e);
			}
		},
		roomHeading{"房间", attach},
		chat
		{
			"聊天", "", attach,
			[this](const Input::Event &e)
			{
				pushAndShow(makeView<NetplayChatView>(), e);
			}
		},
		forceSync
		{
			"用我现在的游戏加入对战", attach,
			[this](const Input::Event &e)
			{
				pushAndShowModal(makeView<YesNoAlertView>(
					"游戏文件名和房主的不一样，确定是同一个游戏吗？不是同一个游戏会无法正常对战。",
					YesNoAlertView::Delegates{.onYes = [this]{ app().netplay.core().setForceReady(true); refresh(); }}), e);
			}
		},
		resync
		{
			"重新同步", attach,
			[this]
			{
				app().netplay.core().requestResync();
				app().postMessage("已请求重新同步");
			}
		},
		leave
		{
			"退出联机", attach,
			[this](const Input::Event &e)
			{
				pushAndShowModal(makeView<YesNoAlertView>("确定退出联机吗？",
					YesNoAlertView::Delegates{.onYes = [this]{ app().netplay.leave(); refresh(); }}), e);
			}
		},
		voiceHeading{"语音通话", attach},
		voice
		{
			"语音通话", attach, app().netplay.settings.voice,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.voice = item.flipBoolValue(*this);
				app().netplay.applyVoiceSettings();
				refresh();
			}
		},
		talkMode
		{
			"说话方式", "", attach,
			[this]
			{
				auto &s = app().netplay.settings;
				s.pushToTalk = !s.pushToTalk;
				app().netplay.applyVoiceSettings();
				if(s.pushToTalk)
					app().postMessage(5, false, "按住说话：请在 按键设置 里给「联机：按住说话」设置按键或屏幕按键");
				refresh();
			}
		},
		voiceVolume
		{
			"对方音量", "", attach,
			[this]
			{
				static constexpr uint8_t steps[]{25, 50, 75, 100, 150, 200, 250};
				auto &v = app().netplay.settings.voiceVolume;
				auto it = std::ranges::upper_bound(steps, v);
				v = it == std::end(steps) ? steps[0] : *it;
				app().netplay.applyVoiceSettings();
				refresh();
			}
		},
		micVolume
		{
			"麦克风音量", "", attach,
			[this]
			{
				static constexpr uint8_t steps[]{50, 75, 100, 150, 200, 250};
				auto &v = app().netplay.settings.micVolume;
				auto it = std::ranges::upper_bound(steps, v);
				v = it == std::end(steps) ? steps[0] : *it;
				app().netplay.applyVoiceSettings();
				refresh();
			}
		},
		advancedHeading{"高级", attach},
		inputDelay
		{
			"输入延迟", "", attach,
			[this]
			{
				auto &d = app().netplay.settings.inputDelay;
				d = d >= 8 ? 0 : d + 1;
				app().netplay.core().config.inputDelay = d;
				if(app().netplay.isActive())
					app().postMessage(3, false, "下次同步（或重新同步）时生效");
				refresh();
			}
		},
		autoResync
		{
			"不同步时自动纠正", attach, app().netplay.settings.autoResync,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.autoResync = item.flipBoolValue(*this);
				app().netplay.core().config.autoResync = app().netplay.settings.autoResync;
			}
		},
		help
		{
			"使用说明", attach,
			[this](const Input::Event &e)
			{
				pushAndShow(makeView<NetplayTextView>("联机对战说明", helpText), e);
			}
		}
	{
		app().netplay.addListener(this, [this]{ refresh(); });
		refresh();
	}

	~NetplayView() override
	{
		app().netplay.removeListener(this);
	}

private:
	TextHeadingMenuItem status;
	DualTextMenuItem nickname;
	TextMenuItem host, search, joinAddr, relayHost, relayJoin;
	DualTextMenuItem relayAddr, port;
	TextHeadingMenuItem roomHeading;
	std::vector<TextMenuItem> addrItems;
	std::vector<DualTextMenuItem> peerItems;
	DualTextMenuItem chat;
	TextMenuItem forceSync, resync, leave;
	TextHeadingMenuItem voiceHeading;
	BoolMenuItem voice;
	DualTextMenuItem talkMode, voiceVolume, micVolume;
	TextHeadingMenuItem advancedHeading;
	DualTextMenuItem inputDelay;
	BoolMenuItem autoResync;
	TextMenuItem help;
	std::vector<MenuItem*> items;

	void startRelayHost()
	{
		std::string err;
		if(!app().netplay.hostRelayRoom(err))
			app().postErrorMessage(5, err);
		refresh();
	}

	void askRelay(const Input::Event &e, std::function<void()> then)
	{
		askText(*this, "中转服务器地址", "运行 relay.py 的电脑，例如 1.2.3.4 或 example.com:55435",
			app().netplay.settings.relayAddr, [this, then](std::string addr)
			{
				std::erase_if(addr, [](char c){ return c == ' ' || c == '\n'; });
				app().netplay.settings.relayAddr = addr;
				refresh();
				if(!addr.empty() && then)
					then();
			}, e);
	}

	void refresh()
	{
		auto &np = app().netplay;
		auto &c = np.core();
		auto &s = np.settings;
		bool active = np.isActive();
		status.compile(np.statusText());
		nickname.set2ndName(np.nickname());
		relayAddr.set2ndName(s.relayAddr.empty() ? std::string{"未设置"} : s.relayAddr);
		port.set2ndName(std::to_string(s.port));
		chat.set2ndName(np.unreadChat ? std::format("{} 条新消息", np.unreadChat) : std::string{});
		talkMode.set2ndName(s.pushToTalk ? "按住说话" : "自由说话");
		voiceVolume.set2ndName(std::format("{}%", s.voiceVolume));
		micVolume.set2ndName(!np.voiceActive() || np.micActive() ? std::format("{}%", s.micVolume) : std::string{"未开启"});
		inputDelay.set2ndName(s.inputDelay ? std::format("{} 帧", s.inputDelay) :
			(np.inSync() ? std::format("自动（{} 帧）", c.inputDelay()) : std::string{"自动"}));
		// the room: where to join, who's in it
		std::vector<std::string> addrs;
		if(active && c.isHost() && c.phase() == Netplay::Phase::open)
		{
			if(!c.roomCode().empty())
				addrs.push_back(std::format("房间号：{}（点击复制）", c.roomCode()));
			else
				for(auto &a : np.joinAddresses())
					addrs.push_back(std::format("本机地址：{}（点击复制）", a));
		}
		auto peers = active ? c.peers() : std::vector<Netplay::PeerInfo>{};
		std::ranges::sort(peers, [](auto &a, auto &b)
		{
			auto key = [](auto &p){ return p.slot < 0 ? 100 + p.id : p.slot; };
			return key(a) < key(b);
		});
		addrItems.clear();
		for(size_t i = 0; i < addrs.size(); i++)
		{
			addrItems.emplace_back(addrs[i], attachParams(), [this, i]
			{
				auto &np = app().netplay;
				std::string text;
				if(!np.core().roomCode().empty())
					text = np.core().roomCode();
				else if(auto list = np.joinAddresses(); i < list.size())
					text = list[i];
				if(text.empty())
					return;
				appContext().setClipboardText(text);
				app().postMessage(std::format("已复制：{}", text));
			});
		}
		peerItems.clear();
		for(auto &p : peers)
		{
			auto who = std::format("{} {}{}{}{}", p.slot >= 0 ? std::format("{}P", p.slot + 1) : std::string{"观战"},
				p.name, p.isHost ? "（房主）" : "", p.isSelf ? "（我）" : "", p.talking ? " · 说话中" : "");
			std::string info;
			if(!p.isSelf && p.rttMs >= 0)
				info = std::format("{} ms", p.rttMs);
			if(!p.ready && !p.isHost)
				info += info.empty() ? "未同步" : " · 未同步";
			peerItems.emplace_back(who, info, attachParams(), DualTextMenuItem::SelectDelegate{});
			peerItems.back().setSelectable(false);
		}
		items.clear();
		items.push_back(&status);
		if(!active)
		{
			items.push_back(&host);
			items.push_back(&search);
			items.push_back(&joinAddr);
			items.push_back(&relayHost);
			items.push_back(&relayJoin);
			items.push_back(&nickname);
			items.push_back(&relayAddr);
			items.push_back(&port);
		}
		else
		{
			for(auto &a : addrItems)
				items.push_back(&a);
			items.push_back(&roomHeading);
			for(auto &p : peerItems)
				items.push_back(&p);
			items.push_back(&chat);
			if(!c.isHost() && c.hostGame().hasGame && !c.wantsReady() && !c.forceReady())
				items.push_back(&forceSync);
			if(np.inSync())
				items.push_back(&resync);
			items.push_back(&leave);
		}
		items.push_back(&voiceHeading);
		items.push_back(&voice);
		if(s.voice)
		{
			items.push_back(&talkMode);
			items.push_back(&voiceVolume);
			items.push_back(&micVolume);
		}
		items.push_back(&advancedHeading);
		items.push_back(&inputDelay);
		items.push_back(&autoResync);
		items.push_back(&help);
		if(active)
			items.push_back(&nickname);
		place();
		postDraw();
	}
};

void EmuApp::showNetplay(const Input::Event &e)
{
	viewController().pushAndShow(std::make_unique<NetplayView>(attachParams()), e);
}

void EmuApp::showNetplayChat(const Input::Event &e)
{
	if(!netplay.isActive())
	{
		postMessage("还没有联机");
		return;
	}
	// straight from the game: the system's edit box over it
	if(viewController().isShowingEmulation())
	{
		bool started = appContext().inputText("发送消息", "说点什么", "", false,
			[this](ApplicationContext, std::optional<std::string> text)
			{
				if(text)
					netplay.sendChat(*text);
			});
		if(started)
			return;
		viewController().showGameMenu({}, e);
	}
	viewController().pushAndShow(std::make_unique<NetplayChatView>(attachParams()), e);
}

}
