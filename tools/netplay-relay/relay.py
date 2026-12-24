#!/usr/bin/env python3
# EmuEx 联机中转服务器
#
# 两台手机不在同一个局域网、又都没有公网地址时，由这台服务器转发它们的数据：
# 主机在服务器上开一个房间、拿到 6 位房间码，朋友输入房间码加入，之后
# 服务器只是原样转发双方的数据（游戏同步、聊天和语音都走这条连接）。
#
# 用法：python3 relay.py [--port 55435] [--bind 0.0.0.0]
# 只需要 Python 3.8 以上，没有其他依赖。服务器需要放行 TCP 端口（默认 55435）。
#
# 协议（文本行，之后是原始数据）：
#   主机：  EMUEXRELAY1 HOST <app>      -> ROOM <code>
#           之后服务器会发 CONN <token>，主机另开一条连接发
#           EMUEXRELAY1 ACCEPT <token>  -> OK，然后这条连接就和加入者接通
#           PING -> PONG（保活）
#   加入者：EMUEXRELAY1 JOIN <code>     -> OK（接通） 或 ERR <原因>

import argparse
import asyncio
import logging
import secrets
import time

MAGIC = "EMUEXRELAY1"
MAX_ROOMS = 2000
MAX_JOINERS_PER_ROOM = 15  # 16 with the host: players and spectators
LINE_TIMEOUT = 15
ACCEPT_TIMEOUT = 20

log = logging.getLogger("relay")


class Room:
    def __init__(self, code, app, writer):
        self.code = code
        self.app = app
        self.writer = writer
        self.joiners = 0
        self.created = time.time()


class Pending:
    def __init__(self, room, reader, writer):
        loop = asyncio.get_running_loop()
        self.room = room
        self.reader = reader
        self.writer = writer
        self.accepted = loop.create_future()  # True once the host picked it up
        self.done = loop.create_future()      # set when the connection ends


rooms = {}
pending = {}  # token -> Pending


def new_code():
    for _ in range(100):
        code = "%06d" % secrets.randbelow(1000000)
        if code not in rooms:
            return code
    return None


async def read_line(reader, timeout=LINE_TIMEOUT):
    line = await asyncio.wait_for(reader.readline(), timeout)
    if not line or len(line) > 512:
        return None
    return line.decode("utf-8", "replace").strip()


async def send_line(writer, text):
    writer.write((text + "\n").encode())
    await writer.drain()


def close(writer):
    try:
        writer.close()
    except Exception:
        pass


async def pipe(reader, writer):
    try:
        while True:
            data = await reader.read(65536)
            if not data:
                break
            writer.write(data)
            await writer.drain()
    except Exception:
        pass
    finally:
        close(writer)


async def handle_host(reader, writer, app):
    if len(rooms) >= MAX_ROOMS:
        await send_line(writer, "ERR busy")
        close(writer)
        return
    code = new_code()
    if not code:
        await send_line(writer, "ERR busy")
        close(writer)
        return
    room = Room(code, app, writer)
    rooms[code] = room
    log.info("room %s opened (%s), %d rooms", code, app, len(rooms))
    try:
        await send_line(writer, "ROOM " + code)
        while True:
            line = await read_line(reader, timeout=90)
            if line is None:
                break
            if line == "PING":
                await send_line(writer, "PONG")
    except Exception:
        pass
    finally:
        rooms.pop(code, None)
        for token, entry in list(pending.items()):
            if entry.room is room:
                pending.pop(token, None)
                if not entry.accepted.done():
                    entry.accepted.set_result(False)
        close(writer)
        log.info("room %s closed, %d rooms", code, len(rooms))


async def handle_join(reader, writer, code):
    room = rooms.get(code)
    if room is None:
        await send_line(writer, "ERR noroom")
        close(writer)
        return
    if room.joiners >= MAX_JOINERS_PER_ROOM:
        await send_line(writer, "ERR full")
        close(writer)
        return
    token = secrets.token_hex(8)
    entry = Pending(room, reader, writer)
    pending[token] = entry
    room.joiners += 1
    try:
        await send_line(room.writer, "CONN " + token)
        ok = await asyncio.wait_for(asyncio.shield(entry.accepted), ACCEPT_TIMEOUT)
        if not ok:
            await send_line(writer, "ERR noroom")
            close(writer)
            return
        # the ACCEPT side does the piping, wait for it to end
        await entry.done
    except asyncio.TimeoutError:
        try:
            await send_line(writer, "ERR timeout")
        except Exception:
            pass
        close(writer)
    except Exception:
        close(writer)
    finally:
        pending.pop(token, None)
        room.joiners -= 1


async def handle_accept(reader, writer, token):
    entry = pending.pop(token, None)
    if entry is None:
        await send_line(writer, "ERR badreq")
        close(writer)
        return
    room, jreader, jwriter = entry.room, entry.reader, entry.writer
    try:
        await send_line(writer, "OK")
        await send_line(jwriter, "OK")
    except Exception:
        close(writer)
        close(jwriter)
        if not entry.accepted.done():
            entry.accepted.set_result(False)
        return
    if entry.accepted.done():
        # the joiner gave up waiting
        close(writer)
        return
    entry.accepted.set_result(True)
    log.info("room %s: player connected", room.code)
    try:
        await asyncio.gather(pipe(reader, jwriter), pipe(jreader, writer))
    finally:
        if not entry.done.done():
            entry.done.set_result(True)
    log.info("room %s: player disconnected", room.code)


async def handle(reader, writer):
    try:
        line = await read_line(reader)
    except Exception:
        close(writer)
        return
    if not line:
        close(writer)
        return
    parts = line.split(" ", 2)
    if len(parts) < 3 or parts[0] != MAGIC:
        try:
            await send_line(writer, "ERR badreq")
        except Exception:
            pass
        close(writer)
        return
    cmd, arg = parts[1], parts[2].strip()
    try:
        if cmd == "HOST":
            await handle_host(reader, writer, arg[:64])
        elif cmd == "JOIN":
            await handle_join(reader, writer, arg[:16])
        elif cmd == "ACCEPT":
            await handle_accept(reader, writer, arg[:32])
        else:
            await send_line(writer, "ERR badreq")
            close(writer)
    except Exception as e:
        log.debug("connection error: %s", e)
        close(writer)


async def main():
    parser = argparse.ArgumentParser(description="EmuEx 联机中转服务器")
    parser.add_argument("--port", type=int, default=55435, help="监听的 TCP 端口（默认 55435）")
    parser.add_argument("--bind", default=None, help="监听地址（默认所有地址，IPv4 和 IPv6）")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s %(message)s")
    server = await asyncio.start_server(handle, host=args.bind, port=args.port, reuse_address=True)
    addrs = ", ".join(str(s.getsockname()[:2]) for s in server.sockets)
    log.info("EmuEx 联机中转服务器已启动：%s", addrs)
    async with server:
        await server.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
