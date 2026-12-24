"""Local HTTP fixture that does not depend on reverse DNS."""

import http.server
import socketserver


class LocalHTTPServer(http.server.ThreadingHTTPServer):
    def server_bind(self):
        # HTTPServer.server_bind performs a reverse DNS lookup, which can hang
        # even when the server is bound to loopback. No fixture needs that name.
        socketserver.TCPServer.server_bind(self)
        self.server_name = self.server_address[0]
        self.server_port = self.server_address[1]
