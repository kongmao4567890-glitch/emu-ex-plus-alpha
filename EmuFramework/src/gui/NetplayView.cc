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
#include "ChatOverlay.hh"
#include <emuframework/EmuInputView.hh>
#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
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
	"【最简单的玩法】\n"
	"房主：打开游戏 → 联机对战 → 「邀请好友一起玩」→ 「邀请好友（发到微信 / QQ）」，选好友发送。\n"
	"好友：在微信 / QQ 里长按邀请消息 → 复制，打开同一个模拟器的同一个游戏 → 联机对战，点最上面的「发现好友的邀请」或「加入好友的房间」。\n"
	"在同一个 WiFi（或连着对方的热点）时，好友不用复制邀请，直接点「加入好友的房间」，在列表里点房间就行。\n"
	"好友没有这个游戏时，在联机页面点「接收房主的游戏」，房主的游戏文件会直接传过去并自动打开（光盘游戏和超过 64 MB 的除外），"
	"收到的游戏保存在应用目录的「联机收到的游戏」里。房主随时可以换游戏，好友打开同一个游戏（或再接收一次）就会自动同步。\n"
	"邀请里同时带着局域网地址和互联网地址，加入时会自动选能连上的那个。\n"
	"\n"
	"【不同网络、手机流量】\n"
	"手机流量一般有公网 IPv6，邀请里的「不同网络」地址就是它，双方都要有 IPv6。房主页面没有「互联网地址 IPv6」一栏时，说明当前网络没有 IPv6，"
	"把手机流量也打开就行（WiFi 不用关）。\n"
	"房主在家里 WiFi 下时，模拟器会自动请求路由器打开端口（UPnP，大多数路由器默认支持），成功后房主页面会出现「互联网地址 IPv4」，"
	"邀请里也会带上，不同网络的好友直接就能连。宽带没有公网 IPv4（运营商内网）时这招无效，页面会提示。\n"
	"WiFi 和手机流量都开着时（Android 6 以上），联机会同时备好手机流量：加入时 WiFi 连不上，就自动改走手机流量再试一遍，"
	"连上后状态栏会显示「走手机流量」；开房时邀请里也会带上手机流量的地址，WiFi 不让外面连进来时，好友可以从这个地址连。"
	"只有这条联机连接走流量，其他应用照常用 WiFi，流量用得很少（语音每分钟约 0.2 MB）。不需要时在「高级」里关掉「WiFi 连不上时自动用手机流量」。\n"
	"进不了对方的房间时，是对方的网络不让别人连进去（移动、联通的手机流量常常这样，电信一般可以）。"
	"加入时会先自己打洞（对方的网络放行的话 1 秒内就进去了）；3 秒没通，说明要两边一起打：会自动弹出「请房主连我」的消息"
	"（里面是你的地址，也可以自己点这个按钮），把它发给房主；房主在微信 / QQ 里复制整条消息，回到模拟器就会一起打洞"
	"（没连的话点「发现好友的请求」或房间里的「连好友」，房主没开房会自动开）。也可以直接换网络能连进来的一方（比如电信）开房间。"
	"等房主的时候两边会同时用各种方式「打洞」，不需要任何服务器：TCP 从手机的每个地址去连对方（也走手机流量连一遍），每一两秒重来一次；"
	"同时两边互相发 UDP 包，运营商对 UDP 一般更宽松，双方都收到后，TCP 还没通就整个联机改走 UDP（自动重发丢掉的包，按键发两份）。"
	"打洞时联机页面最上面会显示进度（TCP 试了几次、UDP 发了几个包、收到对方的 UDP 没有、几秒），连上后显示连接方式"
	"（直连 / 房主连过来 / TCP 打洞 / UDP 打洞），游戏画面右上角的状态里也有。房主那边打洞 45 秒，打不通会说试了多少次。\n"
	"双方都用 WiFi：同一个 WiFi 直接就能连；不同的 WiFi 要有 IPv6（路由器设置里可以打开），"
	"没有 IPv6 时把手机流量也打开（WiFi 不用关），只有联机走流量，用得很少。\n"
	"地址在重新联网后会变，每次开房请重新发邀请。\n""\n"
	"【对战】房主是 1P，加入的人依次是 2P、3P…，超过游戏支持的人数时为观战。"
	"双方的游戏画面完全同步：任何一方按键都会在同一帧生效，网络慢时会稍微等一下对方。"
	"联机时只有房主可以读档、重启、切换游戏，房主读档后所有人自动同步。"
	"一方打开菜单时，游戏会为所有人暂停。"
	"掌机（GBA、GBC、NGP、WonderSwan、Lynx 等）只有一个玩家，联机时大家一起操作同一个游戏，适合轮流玩或观战。\n"
	"\n"
	"【观战】房主在「对战人数」里设几个人上场（默认 2 人），坐满后再进来的人自动观战，最多 16 人一起。"
	"观战的人加入时不会打断正在玩的人，卡了也不会让别人等。观战的人点自己的名字可以「我要上场」，玩家点自己的名字可以「改为观战」；"
	"房主点任何人的名字可以调整位置或请出房间。观战的人同样可以发文字、语音聊天。\n"
	"\n"
	"【文字聊天】在联机页面点「聊天」，或在按键设置里给「联机：聊天」设置一个按键，游戏中按下直接发消息。收到的消息在游戏画面上方显示。\n"
	"\n"
	"【语音通话】默认自由说话（检测到声音就发送），也可改成按住说话，在按键设置里给「联机：按住说话」设置按键或屏幕按键。"
	"第一次使用会请求麦克风权限。有人说话时游戏声音会自动调低（可在「说话时游戏音量」里改）；对方声音从喇叭放出时不会被麦克风再发回去，避免啸叫。"
	"外放（没插耳机）时，和其他手游的语音一样会切到手机的通话模式，用手机自带的回声消除把喇叭里的声音（包括游戏声）从麦克风里去掉，"
	"这时手机音量键调的是通话音量；不想要可以关掉「外放时用通话模式」。"
	"网络允许时，语音和按键走 UDP（丢一两个包不影响，也不会卡住画面），不行时自动走 TCP。"
	"按键延迟会跟着网络自动调整：网络抖动时稍微加大，稳定后慢慢减小。用耳机效果最好。\n"
	"游戏画面右上角会显示联机状态：来回时间（毫秒）、走 UDP 还是 TCP、输入延迟几帧、最近 10 秒等对方的时间占比"
	"（等待高就是网络慢或不稳，或者对方的手机慢），不想看可以关掉「游戏画面上显示联机状态」。\n"
	"\n"
	"【不同步】画面不一致时会自动以房主为准重新同步；有的游戏在不同设备上存档略有差别，会自动关闭这项检查，必要时可手动点「重新同步」。";

// a page only rebuilds its rows while it's the one on screen: one left behind the
// game (or under another page) would otherwise remake them on every update, and
// making the rows' text waits on the renderer, holding up the main thread
static bool onScreen(View &v)
{
	auto &vc = v.appContext().applicationAs<EmuApp>().viewController();
	return !vc.isShowingEmulation() && &vc.top() == &v;
}

// the host's address, typed or pasted (a whole invitation works too), the clipboard's filled in
static void askAddress(View &v, const Input::Event &e)
{
	auto &app = v.appContext().applicationAs<EmuApp>();
	auto clip = Netplay::findAddresses(v.appContext().clipboardText());
	std::string initial;
	for(auto &a : clip)
		initial += initial.empty() ? a : " " + a;
	if(initial.empty())
		initial = app.netplay.settings.lastAddr;
	askText(v, "房主的地址", "例如 192.168.1.5 或 2409:8a00::1，可直接粘贴整条邀请", initial,
		[&app](std::string text)
		{
			auto addrs = Netplay::findAddresses(text);
			if(addrs.empty())
			{
				// maybe a name, like example.com:55435
				std::erase_if(text, [](char c){ return c == ' ' || c == '\n' || c == '\r'; });
				if(text.empty())
					return;
				std::string host;
				uint16_t port;
				if(!Netplay::parseHostPort(text, Netplay::defaultPort, host, port) || host.find('.') == std::string::npos)
				{
					app.postErrorMessage(5, "没看懂这个地址，例如 192.168.1.5 或 2409:8a00::1");
					return;
				}
				addrs.push_back(text);
			}
			// like a pasted invitation: a room on a phone network letting nobody in gets asked to connect here
			Netplay::Invitation inv;
			inv.addrs = std::move(addrs);
			std::string err;
			if(!app.netplay.joinInvitation(inv, err))
				app.postErrorMessage(5, err);
		}, e);
}

class NetplayRoomsView : public TableView, public EmuAppHelper
{
public:
	NetplayRoomsView(ViewAttachParams attach):
		TableView{"局域网房间", attach, items},
		searching{"正在搜索同一网络里的房间…", attach},
		hint1{"搜不到？让好友点「邀请好友」发邀请给你，", attach},
		hint2{"复制整条消息后回来点「加入好友的房间」", attach},
		manual
		{
			"手动输入地址", attach,
			[this](const Input::Event &e)
			{
				askAddress(*this, e);
			}
		},
		refreshTimer{{.debugLabel = "NetplayRoomsView::refreshTimer"}, [this]
		{
			if(onScreen(*this))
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
	TextHeadingMenuItem searching, hint1, hint2;
	TextMenuItem manual;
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
		items.push_back(&hint1);
		items.push_back(&hint2);
		items.push_back(&manual);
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
		app().netplay.addListener(this, [this]
		{
			if(onScreen(*this))
				refresh();
			else
				stale = true;
		});
		refresh();
	}

	~NetplayChatView() override
	{
		app().netplay.removeListener(this);
	}

	void onShow() override
	{
		TableView::onShow();
		if(std::exchange(stale, false))
		{
			app().netplay.unreadChat = 0;
			refresh();
		}
	}

private:
	TextMenuItem send;
	TextHeadingMenuItem quickHeading;
	std::vector<TextMenuItem> quick;
	TextHeadingMenuItem historyHeading;
	std::vector<TextMenuItem> lines;
	std::vector<MenuItem*> items;
	size_t shownLines{SIZE_MAX};
	bool stale{};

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
		linkInfo{"", attach},
		foundInvite
		{
			"", attach,
			[this]
			{
				if(!clipInvite)
					return;
				auto inv = *clipInvite;
				clipInvite.reset();
				join(inv);
			}
		},
		joinFriend
		{
			"加入好友的房间", attach,
			[this](const Input::Event &e)
			{
				// a copied invitation joins right away, otherwise look on this network
				auto inv = Netplay::parseInvitation(appContext().clipboardText());
				if(!inv.empty())
				{
					join(inv);
					return;
				}
				pushAndShow(makeView<NetplayRoomsView>(), e);
			}
		},
		callMe
		{
			"请房主连我（进不了对方的房间时）", attach,
			[this]
			{
				std::string err;
				if(!app().netplay.waitForHost(err))
					app().postErrorMessage(5, err);
				refresh();
			}
		},
		invite
		{
			"邀请好友（发到微信 / QQ）", attach,
			[this]
			{
				app().netplay.shareInvitation();
			}
		},
		connectFriend
		{
			"连好友（好友进不来时：复制他发来的消息后点这里）", attach,
			[this]
			{
				auto inv = Netplay::parseInvitation(appContext().clipboardText());
				if(!inv.callBack)
				{
					app().postMessage(5, false, "剪贴板里没有好友的请求：先在微信 / QQ 里复制好友发来的整条「请房主连我」消息");
					return;
				}
				clipInvite.reset();
				join(inv);
			}
		},
		moreHeading{"更多联机方式", attach},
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
			"邀请好友一起玩（创建房间）", attach,
			[this]
			{
				std::string err;
				if(!app().netplay.hostRoom(err))
					app().postErrorMessage(5, err);
				else if(!system().hasContent())
					app().postMessage(5, false, "房间已创建，请打开要玩的游戏，再点「邀请好友」");
				else
					app().postMessage(5, false, "房间已创建：点「邀请好友」发给好友，同一 WiFi 的好友直接点「加入好友的房间」");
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
				askAddress(*this, e);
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
				// no server yet: ask for it, then straight on to the room code
				if(app().netplay.settings.relayAddr.empty())
				{
					askRelay(e, [this, e]{ askRoomCode(e); });
					return;
				}
				askRoomCode(e);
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
		receiveGame
		{
			"", attach,
			[this]
			{
				app().netplay.requestGameFile();
				refresh();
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
		duckVolume
		{
			"说话时游戏音量", "", attach,
			[this]
			{
				static constexpr uint8_t steps[]{0, 15, 30, 50, 70, 100};
				auto &v = app().netplay.settings.duckVolume;
				auto it = std::ranges::upper_bound(steps, v);
				v = it == std::end(steps) ? steps[0] : *it;
				refresh();
			}
		},
		callMode
		{
			"外放时用通话模式（手机自带回声消除）", attach, app().netplay.settings.callMode,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.callMode = item.flipBoolValue(*this);
				app().netplay.applyVoiceSettings();
			}
		},
		chatOverlay
		{
			"聊天消息显示在游戏画面上", attach, app().netplay.settings.chatOverlay,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.chatOverlay = item.flipBoolValue(*this);
				if(!app().netplay.settings.chatOverlay)
					app().viewController().inputView.chatOverlay().clear();
			}
		},
		statusOverlay
		{
			"游戏画面上显示联机状态（网速、延迟、等待）", attach, app().netplay.settings.statusOverlay,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.statusOverlay = item.flipBoolValue(*this);
				if(!app().netplay.settings.statusOverlay)
					app().viewController().inputView.chatOverlay().setStatus({});
			}
		},
		advancedHeading{"高级", attach},
		playerSeats
		{
			"对战人数", "", attach,
			[this]
			{
				auto &np = app().netplay;
				int maxSeats = std::clamp(AppMeta::maxPlayers, 2, Netplay::maxSlots);
				int seats = np.settings.playerSeats % maxSeats + 1;
				np.settings.playerSeats = seats;
				if(np.isActive() && np.core().isHost())
					np.core().setPlayerSeats(seats);
				refresh();
			}
		},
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
		portMapping
		{
			"自动打开路由器端口（UPnP）", attach, app().netplay.settings.portMapping,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.portMapping = item.flipBoolValue(*this);
				if(app().netplay.isActive())
					app().postMessage(3, false, "下次创建房间时生效");
			}
		},
		mobileFallback
		{
			"WiFi 连不上时自动用手机流量", attach, app().netplay.settings.mobileFallback,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.mobileFallback = item.flipBoolValue(*this);
				if(app().netplay.isActive())
					app().postMessage(3, false, "下次创建或加入房间时生效");
			}
		},
		autoCallBack
		{
			"进不了房间时自动「请房主连我」", attach, app().netplay.settings.autoCallBack,
			[this](BoolMenuItem &item)
			{
				app().netplay.settings.autoCallBack = item.flipBoolValue(*this);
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
		app().netplay.watchResume();
		checkClipboard();
		app().netplay.addListener(this, [this]
		{
			// back from the chat app: a friend's message may have been copied meanwhile
			if(app().netplay.resumeCount != seenResume && onScreen(*this))
			{
				checkClipboard();
				refresh(true);
				return;
			}
			if(onScreen(*this))
				refresh(false);
			else
				stale = true;
		});
		refresh();
	}

	~NetplayView() override
	{
		app().netplay.removeListener(this);
	}

	// someone sent an invitation and it's been copied: offer it at the top (a friend's
	// call back also while hosting)
	void checkClipboard()
	{
		auto &np = app().netplay;
		seenResume = np.resumeCount;
		if(np.isActive() && !np.isHost())
			return;
		auto inv = Netplay::parseInvitation(appContext().clipboardText());
		if(!inv.empty() && (inv.app.empty() || inv.app == std::string_view{ApplicationMeta::name}) && (!np.isActive() || inv.callBack))
			clipInvite = std::move(inv);
	}

	void onShow() override
	{
		TableView::onShow();
		if(std::exchange(stale, false))
			refresh(true);
	}

private:
	bool stale{};
	std::string shownState; // what the rows were last made from
	TextHeadingMenuItem status;
	TextMenuItem linkInfo; // hole punching's progress, or how the connection got through
	TextMenuItem foundInvite, joinFriend, callMe, invite, connectFriend;
	TextHeadingMenuItem moreHeading;
	std::optional<Netplay::Invitation> clipInvite;
	unsigned seenResume{};
	DualTextMenuItem nickname;
	TextMenuItem host, search, joinAddr, relayHost, relayJoin;
	DualTextMenuItem relayAddr, port;
	TextHeadingMenuItem roomHeading;
	std::vector<TextMenuItem> addrItems;
	std::vector<TextHeadingMenuItem> addrHeadings;
	std::vector<MenuItem*> addrOrder;
	std::vector<Netplay::JoinAddress> joinAddrs;
	std::vector<DualTextMenuItem> peerItems;
	DualTextMenuItem chat;
	TextMenuItem receiveGame, forceSync, resync, leave;
	TextHeadingMenuItem voiceHeading;
	BoolMenuItem voice;
	DualTextMenuItem talkMode, voiceVolume, micVolume, duckVolume;
	BoolMenuItem callMode, chatOverlay, statusOverlay;
	TextHeadingMenuItem advancedHeading;
	DualTextMenuItem playerSeats, inputDelay;
	std::vector<Netplay::PeerInfo> peerInfo;
	BoolMenuItem portMapping, mobileFallback, autoCallBack, autoResync;
	TextMenuItem help;
	std::vector<MenuItem*> items;

	void peerMenu(size_t idx, const Input::Event &e)
	{
		if(idx >= peerInfo.size())
			return;
		auto p = peerInfo[idx];
		auto &c = app().netplay.core();
		int seats = c.playerSeats();
		auto taken = [&](int slot)
		{
			return std::ranges::any_of(peerInfo, [&](auto &o){ return o.slot == slot && o.id != p.id; });
		};
		auto menu = makeViewWithName<TextTableView>(p.name, seats + 3);
		if(c.isHost())
		{
			for(int s = 0; s < seats; s++)
			{
				if(s == p.slot || s == c.localSlot())
					continue;
				auto label = taken(s) ? std::format("设为 {}P（与现在的 {}P 交换）", s + 1, s + 1) : std::format("设为 {}P", s + 1);
				// one int with the view pointer: the delegate holds two pointers' worth (8 bytes on 32-bit ARM)
				int idSeat = p.id * 16 + s;
				menu->appendItem(label, [this, idSeat](TextMenuItem &, View &v, const Input::Event &)
					{ app().netplay.core().setPeerSeat(idSeat / 16, idSeat % 16); v.dismiss(); });
			}
			if(p.slot >= 0)
				menu->appendItem("设为观战", [this, id = p.id](TextMenuItem &, View &v, const Input::Event &)
					{ app().netplay.core().setPeerSeat(id, -1); v.dismiss(); });
			menu->appendItem("请出房间", [this, id = p.id](TextMenuItem &, View &v, const Input::Event &e)
			{
				v.pushAndShowModal(makeView<YesNoAlertView>("确定把他请出房间吗？", YesNoAlertView::Delegates
				{
					.onYes = [this, id]{ app().netplay.core().kickPeer(id); refresh(); }
				}), e);
			});
		}
		else
		{
			int options = 0;
			for(int s = 0; s < seats; s++)
			{
				if(s == p.slot || taken(s))
					continue;
				options++;
				menu->appendItem(std::format("我要上场（{}P）", s + 1), [this, s](TextMenuItem &, View &v, const Input::Event &)
					{ app().netplay.core().requestSeat(s); v.dismiss(); });
			}
			if(p.slot >= 0)
			{
				options++;
				menu->appendItem("改为观战", [this](TextMenuItem &, View &v, const Input::Event &)
					{ app().netplay.core().requestSeat(-1); v.dismiss(); });
			}
			if(!options)
			{
				app().postMessage(3, false, "位置都满了，请房主调整「对战人数」或让出位置");
				return;
			}
		}
		pushAndShow(std::move(menu), e);
	}

	void join(const Netplay::Invitation &inv)
	{
		std::string err;
		if(!app().netplay.joinInvitation(inv, err))
			app().postErrorMessage(5, err);
		else
			app().postMessage(3, false, inv.host.empty() ? std::string{"正在加入…"} : std::format("正在加入 {} 的房间…", inv.host));
		refresh();
	}

	void askRoomCode(const Input::Event &e)
	{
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

	// what the page shows, to skip remaking the rows when none of it changed
	std::string stateKey()
	{
		auto &np = app().netplay;
		auto &c = np.core();
		std::string k = np.statusText();
		k += '\x1f';
		k += np.linkText();
		k += '\x1f';
		k += np.settings.serialize();
		if(np.isActive())
		{
			auto fp = c.fileProgress();
			auto pm = c.portMapStatus();
			k += std::format("|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|", int(c.phase()), c.isHost(), c.roomCode(), np.unreadChat,
				fp.active, fp.total ? fp.done * 20 / fp.total : 0, int(pm.state), pm.externalIp, c.playerSeats(),
				c.hostGame().contentName, c.wantsReady(), c.forceReady(), c.inputDelay());
			if(c.isHost())
				k += np.networkAddresses();
			for(auto &p : c.peers())
				k += std::format("{}:{}:{}:{}:{}:{}:{};", p.id, p.slot, p.name, p.rttMs, p.ready, p.talking, p.isSelf);
		}
		k += std::format("|{}|{}|{}|{}", np.voiceActive(), np.micActive(), clipInvite.has_value(), system().hasContent());
		return k;
	}

	// after something done on the page always, on updates only when the shown state changed
	void refresh(bool force = true)
	{
		auto key = stateKey();
		if(!force && key == shownState)
			return;
		shownState = std::move(key);
		auto &np = app().netplay;
		auto &c = np.core();
		auto &s = np.settings;
		bool active = np.isActive();
		status.compile(np.statusText());
		auto link = np.linkText();
		linkInfo.compile(link);
		linkInfo.setSelectable(false);
		nickname.set2ndName(np.nickname());
		relayAddr.set2ndName(s.relayAddr.empty() ? std::string{"未设置"} : s.relayAddr);
		port.set2ndName(std::to_string(s.port));
		chat.set2ndName(np.unreadChat ? std::format("{} 条新消息", np.unreadChat) : std::string{});
		talkMode.set2ndName(s.pushToTalk ? "按住说话" : "自由说话");
		voiceVolume.set2ndName(std::format("{}%", s.voiceVolume));
		micVolume.set2ndName(!np.voiceActive() || np.micActive() ? std::format("{}%", s.micVolume) : std::string{"未开启"});
		duckVolume.set2ndName(s.duckVolume >= 100 ? std::string{"不变"} : s.duckVolume == 0 ? std::string{"静音"} : std::format("降到 {}%", s.duckVolume));
		playerSeats.set2ndName(std::format("{} 人，其余观战", active && c.isHost() ? c.playerSeats() :
			std::min<int>(s.playerSeats, std::clamp(AppMeta::maxPlayers, 2, Netplay::maxSlots))));
		inputDelay.set2ndName(s.inputDelay ? std::format("{} 帧", s.inputDelay) :
			(np.inSync() ? std::format("自动（{} 帧）", c.inputDelay()) : std::string{"自动"}));
		// the room: where to join, by kind of network, then who's in it
		joinAddrs.clear();
		addrHeadings.clear();
		std::vector<std::pair<std::string, int>> addrRows; // text, index in joinAddrs (-1: room code, -2: a note)
		if(active && c.isHost() && c.phase() == Netplay::Phase::open)
		{
			if(!c.roomCode().empty())
			{
				addrRows.push_back({std::format("房间号：{}（点击复制）", c.roomCode()), -1});
			}
			else
			{
				joinAddrs = np.roomAddresses();
				bool hasInternet = false, onlyChinaMobile = true;
				std::optional<Netplay::AddressKind> lastKind;
				for(size_t i = 0; i < joinAddrs.size(); i++)
				{
					auto &a = joinAddrs[i];
					if(a.kind != lastKind)
					{
						lastKind = a.kind;
						switch(a.kind)
						{
							case Netplay::AddressKind::lan:
								addrHeadings.emplace_back("局域网地址（同一 WiFi / 热点）", attachParams()); break;
							case Netplay::AddressKind::vpn:
								addrHeadings.emplace_back("VPN 地址（需双方同一组网软件）", attachParams()); break;
							case Netplay::AddressKind::internet6:
								addrHeadings.emplace_back("互联网地址 IPv6（不同网络）", attachParams()); break;
							case Netplay::AddressKind::internet4:
								addrHeadings.emplace_back("互联网地址 IPv4（不同网络）", attachParams()); break;
						}
						addrRows.push_back({"", -3 - int(addrHeadings.size() - 1)});
					}
					if(a.kind == Netplay::AddressKind::internet6 || a.kind == Netplay::AddressKind::internet4)
					{
						hasInternet = true;
						// China Mobile's and Unicom's phone networks (2409:8…, 2408:8…) let no connection in from outside
						if(a.kind == Netplay::AddressKind::internet4 || !(a.text.starts_with("2409:8") || a.text.starts_with("2408:8")))
							onlyChinaMobile = false;
					}
					auto where = a.hotspot ? "  热点" : a.cellular ? "  流量" : a.iface == "upnp" ? "  路由器已开端口" : "";
					addrRows.push_back({std::format("{}{}", a.text, where), int(i)});
				}
				// the router's port forward, and what's left when nothing reaches this device from outside
				using PM = Netplay::PortMapStatus::State;
				auto pm = c.portMapStatus().state;
				std::string_view note;
				if(!hasInternet && pm == PM::working)
					note = "正在请求路由器打开端口…";
				else if(!hasInternet)
					note = "现在只有同一 WiFi 的人能进。不同网络的好友：请打开手机流量（WiFi 不用关，只有联机走流量），"
						"或者在路由器设置里打开 IPv6";
				else if(onlyChinaMobile)
					note = "你用的是移动或联通的流量，一般不让别人连进来。好友进不来时会把「请房主连我」的消息发给你，"
						"在微信 / QQ 里复制整条消息后回到这里，就会自动连过去；或者让好友开房间";
				for(auto &line : wrapText(note, 34))
				{
					if(!line.empty())
						addrRows.push_back({line, -2});
				}
			}
		}
		auto peers = active ? c.peers() : std::vector<Netplay::PeerInfo>{};
		std::ranges::sort(peers, [](auto &a, auto &b)
		{
			auto key = [](auto &p){ return p.slot < 0 ? 100 + p.id : p.slot; };
			return key(a) < key(b);
		});
		addrItems.clear();
		addrItems.reserve(addrRows.size());
		for(auto &[text, idx] : addrRows)
		{
			if(idx <= -3)
				continue; // a heading
			addrItems.emplace_back(text, attachParams(), [this, idx]
			{
				auto &np = app().netplay;
				std::string copy;
				if(idx == -1)
					copy = np.core().roomCode();
				else if(idx >= 0 && size_t(idx) < joinAddrs.size())
					copy = joinAddrs[idx].text;
				if(copy.empty())
					return;
				appContext().setClipboardText(copy);
				app().postMessage(std::format("已复制：{}", copy));
			});
			if(idx == -2)
				addrItems.back().setActive(false);
		}
		addrOrder.clear();
		{
			size_t item = 0;
			for(auto &[text, idx] : addrRows)
				addrOrder.push_back(idx <= -3 ? static_cast<MenuItem*>(&addrHeadings[-3 - idx]) : &addrItems[item++]);
		}
		peerItems.clear();
		peerInfo = peers;
		for(size_t i = 0; i < peers.size(); i++)
		{
			auto &p = peers[i];
			auto who = std::format("{} {}{}{}{}", p.slot >= 0 ? std::format("{}P", p.slot + 1) : std::string{"观战"},
				p.name, p.isHost ? "（房主）" : "", p.isSelf ? "（我）" : "", p.talking ? " · 说话中" : "");
			std::string info;
			if(!p.isSelf && p.rttMs >= 0)
				info = std::format("{} ms", p.rttMs);
			if(!p.ready && !p.isHost)
				info += info.empty() ? "没打开同一个游戏" : " · 没打开同一个游戏";
			// the host manages everyone, the others their own seat
			bool canAct = c.isHost() ? !p.isSelf : p.isSelf;
			peerItems.emplace_back(who, info, attachParams(), [this, i](const Input::Event &e){ peerMenu(i, e); });
			peerItems.back().setSelectable(canAct);
		}
		items.clear();
		items.push_back(&status);
		if(!link.empty())
			items.push_back(&linkInfo);
		if(!active)
		{
			if(clipInvite)
			{
				auto &inv = *clipInvite;
				foundInvite.compile(inv.callBack ?
					std::format("发现好友的请求：{} 进不了你的房间，点这里开房连过去", inv.host.empty() ? std::string{"好友"} : inv.host) :
					std::format("发现好友的邀请：{}{}，点这里加入", inv.host.empty() ? std::string{"好友"} : inv.host,
						inv.game.empty() ? std::string{} : std::format("的《{}》", inv.game)));
				items.push_back(&foundInvite);
			}
			items.push_back(&joinFriend);
			if(app().netplay.lastJoinFailed)
				items.push_back(&callMe);
			items.push_back(&host);
			items.push_back(&moreHeading);
			items.push_back(&search);
			items.push_back(&joinAddr);
			if(!app().netplay.lastJoinFailed)
				items.push_back(&callMe);
			// the relay server ones aren't offered: 「请房主连我」 and its knocking do without a server
			items.push_back(&nickname);
			items.push_back(&port);
		}
		else
		{
			if(c.isHost() && clipInvite && clipInvite->callBack)
			{
				foundInvite.compile(std::format("发现好友的请求：{} 进不了你的房间，点这里连过去",
					clipInvite->host.empty() ? std::string{"好友"} : clipInvite->host));
				items.push_back(&foundInvite);
			}
			if(c.isHost() && c.phase() == Netplay::Phase::open)
			{
				items.push_back(&invite);
				if(c.roomCode().empty())
					items.push_back(&connectFriend);
			}
			for(auto *a : addrOrder)
				items.push_back(a);
			items.push_back(&roomHeading);
			for(auto &p : peerItems)
				items.push_back(&p);
			items.push_back(&chat);
			if(!c.isHost() && c.hostGame().hasGame && !c.wantsReady() && !c.forceReady())
			{
				// no copy of the host's game here: have it sent, or play this one if it's the same
				if(!c.fileProgress().active)
				{
					receiveGame.compile(std::format("接收房主的游戏《{}》", c.hostGame().contentName));
					items.push_back(&receiveGame);
				}
				if(system().hasContent())
					items.push_back(&forceSync);
			}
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
			items.push_back(&duckVolume);
			items.push_back(&callMode);
		}
		items.push_back(&chatOverlay);
		items.push_back(&statusOverlay);
		if(!active || c.isHost())
			items.push_back(&playerSeats);
		items.push_back(&advancedHeading);
		items.push_back(&inputDelay);
		items.push_back(&portMapping);
		items.push_back(&mobileFallback);
		items.push_back(&autoCallBack);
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
