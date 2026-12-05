#!/usr/bin/env python3
"""omaseed dev: a small HTTPS reverse proxy in front of a local HTTP server (#252).

    scripts/dev/tls-proxy.py --listen PORT --to http://127.0.0.1:PORT --cert FILE --key FILE

Listens on 127.0.0.1:PORT with TLS (the certificate and key given, a self-signed pair the
engines walk makes in RAM) and hands every request on as it came: method, path, query, body
and headers, minus the hop-by-hop ones, plus X-Forwarded-Proto/-For/-Host as a reverse proxy
in front of a seedbox adds them. The answer comes back as the server gave it (409s, 401s and
their headers included). Nothing is written to disk; each request is one line on stderr.

A stand-in for the nginx or Caddy people put in front of Transmission, so a walk can check
that omaseed finds the RPC behind HTTPS and through a custom `rpc-url`. Loopback only.
"""
import argparse
import http.client
import http.server
import ssl
import sys
import urllib.parse

HOP = {
    "connection", "keep-alive", "proxy-authenticate", "proxy-authorization", "te",
    "trailers", "transfer-encoding", "upgrade", "host", "content-length",
}


def make_handler(backend):
    target = urllib.parse.urlsplit(backend)

    class Proxy(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            sys.stderr.write("tls-proxy: " + (fmt % args) + "\n")

        def relay(self):
            length = int(self.headers.get("Content-Length") or 0)
            body = self.rfile.read(length) if length else None
            headers = {k: v for k, v in self.headers.items() if k.lower() not in HOP}
            headers["X-Forwarded-Proto"] = "https"
            headers["X-Forwarded-For"] = self.client_address[0]
            headers["X-Forwarded-Host"] = self.headers.get("Host", "")
            conn = http.client.HTTPConnection(target.hostname, target.port, timeout=30)
            try:
                conn.request(self.command, self.path, body=body, headers=headers)
                answer = conn.getresponse()
                data = answer.read()
            except OSError as error:
                self.send_error(502, "backend: %s" % error)
                return
            finally:
                conn.close()
            self.send_response(answer.status, answer.reason)
            for key, value in answer.getheaders():
                if key.lower() not in HOP:
                    self.send_header(key, value)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(data)

        do_GET = do_POST = do_PUT = do_DELETE = do_HEAD = do_OPTIONS = relay

    return Proxy


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--listen", type=int, required=True)
    parser.add_argument("--to", required=True, help="the HTTP server behind, http://127.0.0.1:PORT")
    parser.add_argument("--cert", required=True)
    parser.add_argument("--key", required=True)
    args = parser.parse_args()
    if urllib.parse.urlsplit(args.to).hostname not in ("127.0.0.1", "localhost", "::1"):
        sys.exit("tls-proxy: loopback backends only")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", args.listen), make_handler(args.to))
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(args.cert, args.key)
    server.socket = context.wrap_socket(server.socket, server_side=True)
    sys.stderr.write("tls-proxy: https://127.0.0.1:%d -> %s\n" % (args.listen, args.to))
    sys.stderr.flush()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
