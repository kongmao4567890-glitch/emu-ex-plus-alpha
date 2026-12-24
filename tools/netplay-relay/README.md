# 联机中转服务器（relay.py）

模拟器「联机对战」的互联网中转。双方的设备都在路由器后面、互相连不上时，由这台服务器转发数据：
房主向它申请一个 6 位房间号，其他人输入房间号加入，之后的游戏按键、聊天文字和语音都经它转发。

服务器只转发数据，不保存任何内容，也不需要账号。

## 要求

- 一台有公网 IP 的电脑或云服务器（Linux / Windows / macOS 都可以）
- Python 3.8 或更新版本，不需要安装其他库
- 放行 TCP 端口（默认 55435）

## 运行

```sh
python3 relay.py                 # 监听 0.0.0.0:55435
python3 relay.py --port 6000     # 换一个端口
python3 relay.py --verbose       # 打印房间的创建、加入和断开
```

Linux 上长期运行可以用 systemd，例如 `/etc/systemd/system/emuex-relay.service`：

```ini
[Unit]
Description=EmuEx netplay relay
After=network-online.target

[Service]
ExecStart=/usr/bin/python3 /opt/emuex/relay.py --port 55435
Restart=always
DynamicUser=yes

[Install]
WantedBy=multi-user.target
```

然后 `systemctl enable --now emuex-relay`。云服务器还要在安全组里放行这个 TCP 端口。

## 在模拟器里使用

1. 双方：游戏菜单 → 联机对战 → 中转服务器地址，填写服务器的 IP 或域名（不是默认端口时写成 `地址:端口`）。
2. 房主：打开游戏，点「通过中转服务器创建房间」，页面上会显示房间号（点击可复制）。
3. 其他人：用同一个模拟器打开同一个游戏，点「通过中转服务器加入」，输入房间号。

## 说明

- 一个房间最多 16 人（房主 + 15 人，含观战），服务器最多同时 2000 个房间。
- 房主退出或与服务器断开后房间即关闭，房间号作废。
- 延迟取决于双方到服务器的距离，尽量选离双方都近的服务器。
- 数据没有加密，请不要在聊天里发送密码等敏感信息。
