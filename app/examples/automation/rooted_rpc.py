#!/usr/bin/env python3
"""Dependency-free ROOTED WebSocket + JSON-RPC client (Python 3.10+)."""
from __future__ import annotations

import base64
import hashlib
import json
import os
import secrets
import socket
import struct
from typing import Any

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_MESSAGE = 8 * 1024 * 1024


class RootedRpc:
    """Small synchronous client suitable for scripts and smoke tests."""

    def __init__(self, host: str, port: int, token: str, timeout: float = 10):
        if host not in {"127.0.0.1", "localhost"}:
            raise ValueError("ROOTED Automation is loopback-only")
        if not token:
            raise ValueError("Automation token is required")
        self.host, self.port, self.token = host, int(port), token
        self.timeout = timeout
        self.socket: socket.socket | None = None
        self.next_id = 1

    @staticmethod
    def _recv_exact(sock: socket.socket, size: int) -> bytes:
        output = bytearray()
        while len(output) < size:
            part = sock.recv(size - len(output))
            if not part:
                raise ConnectionError("ROOTED closed the connection")
            output.extend(part)
        return bytes(output)

    @staticmethod
    def _send_frame(sock: socket.socket, opcode: int, payload: bytes = b"") -> None:
        if len(payload) > MAX_MESSAGE:
            raise ValueError("WebSocket payload exceeds 8 MiB")
        mask = secrets.token_bytes(4)
        frame = bytearray([0x80 | opcode])
        if len(payload) < 126:
            frame.append(0x80 | len(payload))
        elif len(payload) <= 0xFFFF:
            frame.append(0x80 | 126)
            frame.extend(struct.pack("!H", len(payload)))
        else:
            frame.append(0x80 | 127)
            frame.extend(struct.pack("!Q", len(payload)))
        frame.extend(mask)
        frame.extend(byte ^ mask[index % 4] for index, byte in enumerate(payload))
        sock.sendall(frame)

    def connect(self) -> "RootedRpc":
        if self.socket is not None:
            return self
        sock = socket.create_connection((self.host, self.port), self.timeout)
        sock.settimeout(self.timeout)
        key = base64.b64encode(secrets.token_bytes(16)).decode("ascii")
        request = (
            f"GET / HTTP/1.1\r\nHost: {self.host}:{self.port}\r\n"
            "Upgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
        )
        sock.sendall(request.encode("ascii"))
        response = bytearray()
        while b"\r\n\r\n" not in response:
            if len(response) >= 16384:
                sock.close()
                raise ConnectionError("Oversized WebSocket handshake")
            response.extend(sock.recv(1024))
        head = response.split(b"\r\n\r\n", 1)[0].decode("latin-1")
        lines = head.split("\r\n")
        headers = {
            name.strip().lower(): value.strip()
            for line in lines[1:]
            if ":" in line
            for name, value in [line.split(":", 1)]
        }
        expected = base64.b64encode(hashlib.sha1((key + GUID).encode("ascii")).digest()).decode("ascii")
        if (
            not lines[0].startswith("HTTP/1.1 101 ")
            or headers.get("upgrade", "").lower() != "websocket"
            or expected != headers.get("sec-websocket-accept")
        ):
            sock.close()
            raise ConnectionError("Invalid WebSocket upgrade response")
        self.socket = sock
        authenticated = self.call("auth", {"token": self.token})
        if not authenticated.get("authenticated"):
            self.close()
            raise PermissionError("ROOTED did not authenticate the client")
        return self

    def _receive_text(self) -> str:
        if self.socket is None:
            raise ConnectionError("Client is not connected")
        while True:
            first, second = self._recv_exact(self.socket, 2)
            if not first & 0x80 or first & 0x70:
                raise ConnectionError("Unsupported fragmented/RSV WebSocket frame")
            opcode, length = first & 0x0F, second & 0x7F
            if second & 0x80:
                raise ConnectionError("Server frames must not be masked")
            if length == 126:
                length = struct.unpack("!H", self._recv_exact(self.socket, 2))[0]
            elif length == 127:
                length = struct.unpack("!Q", self._recv_exact(self.socket, 8))[0]
            if length > MAX_MESSAGE or (opcode >= 8 and length > 125):
                raise ConnectionError("Invalid WebSocket frame length")
            payload = self._recv_exact(self.socket, length)
            if opcode == 0x9:
                self._send_frame(self.socket, 0xA, payload)
                continue
            if opcode == 0xA:
                continue
            if opcode == 0x8:
                raise ConnectionError("ROOTED sent a close frame")
            if opcode != 0x1:
                raise ConnectionError("ROOTED Automation v1 expects text frames")
            return payload.decode("utf-8")

    def call(self, method: str, params: dict[str, Any] | None = None) -> Any:
        if self.socket is None:
            if method == "auth":
                raise ConnectionError("Client is not connected")
            self.connect()
        assert self.socket is not None
        request_id, self.next_id = self.next_id, self.next_id + 1
        request = {"jsonrpc": "2.0", "id": request_id, "method": method, "params": params or {}}
        encoded = json.dumps(request, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self._send_frame(self.socket, 0x1, encoded)
        while True:
            message = json.loads(self._receive_text())
            if message.get("method") == "event":
                print("event:", json.dumps(message["params"], ensure_ascii=False))
                continue
            if message.get("id") != request_id:
                continue
            if "error" in message:
                error = message["error"]
                raise RuntimeError(f"RPC {error.get('code')}: {error.get('message')}")
            return message.get("result")

    def close(self) -> None:
        sock, self.socket = self.socket, None
        if sock is None:
            return
        try:
            self._send_frame(sock, 0x8, struct.pack("!H", 1000) + b"example complete")
            sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        finally:
            sock.close()

    def __enter__(self) -> "RootedRpc":
        return self.connect()

    def __exit__(self, _type, _value, _traceback) -> None:
        self.close()


def main() -> None:
    token = os.getenv("ROOTED_TOKEN")
    if not token:
        raise SystemExit("Set ROOTED_TOKEN from rooted://automation")
    port = int(os.getenv("ROOTED_PORT", "19377"))
    with RootedRpc("127.0.0.1", port, token) as rooted:
        print(json.dumps(rooted.call("app.info"), indent=2, ensure_ascii=False))
        print(json.dumps(rooted.call("tabs.list"), indent=2, ensure_ascii=False))


if __name__ == "__main__":
    main()
