# SPDX-License-Identifier: GPL-2.0-or-later

"""Disposable TLS reverse proxy for the stock qBittorrent integration test."""

import argparse
import http.client
import http.server
import ssl
from pathlib import Path
from typing import cast


class LoopbackServer(http.server.ThreadingHTTPServer):
    upstream_port: int
    upload_calls: Path
    drop_upload_reply: Path


class Proxy(http.server.BaseHTTPRequestHandler):
    def log_message(self, format: str, *args: object) -> None:
        # Requests and responses can contain authentication data.
        return

    def forward(self) -> None:
        prefix = "/relay/qbt/"
        if not self.path.startswith(prefix + "api/v2/"):
            self.send_error(404)
            return

        length = self.headers.get("Content-Length", "0")
        if not length.isdecimal() or int(length) > 20 * 1024 * 1024:
            self.send_error(413)
            return
        server = cast(LoopbackServer, self.server)
        upstream = http.client.HTTPConnection("127.0.0.1", server.upstream_port, timeout=5)
        try:
            headers: dict[str, str] = {}
            for name in ("Accept", "Cookie", "Content-Type", "Origin", "Referer"):
                if (value := self.headers.get(name)) is not None:
                    headers[name] = value
            headers["X-Forwarded-Host"] = self.headers.get("Host", "")
            headers["X-Forwarded-Proto"] = "https"
            headers["X-Forwarded-For"] = self.client_address[0]
            body = self.rfile.read(int(length)) if int(length) else None
            upstream.request(self.command, "/" + self.path[len(prefix):], body, headers)
            reply = upstream.getresponse()
            payload = reply.read()
            if self.command == "POST" and self.path == prefix + "api/v2/torrents/add":
                with server.upload_calls.open("ab") as calls:
                    calls.write(b"add\n")
                if server.drop_upload_reply.exists():
                    server.drop_upload_reply.unlink()
                    self.close_connection = True
                    return
            self.send_response(reply.status)
            for name, value in reply.getheaders():
                if name.lower() in {"content-type", "content-encoding", "set-cookie", "retry-after", "location"}:
                    self.send_header(name, value)
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()
            self.wfile.write(payload)
        except (OSError, http.client.HTTPException):
            self.close_connection = True
        finally:
            upstream.close()

    do_GET = forward
    do_POST = forward


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("upstream_port", type=int)
    parser.add_argument("listen_port", type=int)
    parser.add_argument("certificate")
    parser.add_argument("key")
    options = parser.parse_args()
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(options.certificate, options.key)
    with LoopbackServer(("127.0.0.1", options.listen_port), Proxy) as server:
        server.upstream_port = options.upstream_port
        fixture = Path(options.certificate).parent
        server.upload_calls = fixture / "upload-calls"
        server.drop_upload_reply = fixture / "drop-upload-reply"
        server.socket = context.wrap_socket(server.socket, server_side=True)
        print(server.server_port, flush=True)
        server.serve_forever()


if __name__ == "__main__":
    main()
