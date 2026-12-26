"""Loopback board and JSON match API."""

from __future__ import annotations

import ipaddress
import json
import os
import re
import threading
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, Callable, Iterator, Mapping, Sequence
from urllib.parse import parse_qs, urlparse

from splendor_game import Catalog
from splendor_play._native import catalog_view
from splendor_play.agents import AgentFactory, MatchSetup
from splendor_play.archive import Archive
from splendor_play.match import Match, games_json

_CONTENT_TYPES = {
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".svg": "image/svg+xml",
    ".png": "image/png",
    ".glb": "model/gltf-binary",
    ".map": "application/json",
}
_ASSET_NAME = re.compile(r"[A-Za-z0-9._-]+")
# Restored logs include search reports.
_MAX_BODY = 32 * 1024 * 1024

# A composer's POST handler: a JSON value, or an iterator of bytes to stream. ValueError refuses.
Route = Callable[[Mapping[str, Any]], Any]


def _open_asset(path: str, flags: int) -> int:
    # Recheck at open; allowlisted paths can change.
    return os.open(path, flags | os.O_NOFOLLOW | os.O_NONBLOCK)



def _assets(static: Sequence[Path]) -> dict[str, tuple[Path, str]]:
    """Top-level files of every board directory; index.html maps to /."""
    assets: dict[str, tuple[Path, str]] = {}
    for directory in static:
        for path in directory.iterdir():
            if path.is_file() and path.suffix in _CONTENT_TYPES and _ASSET_NAME.fullmatch(path.name):
                if f"/{path.name}" in assets:
                    raise ValueError(f"board file {path.name} is in more than one directory")
                assets[f"/{path.name}"] = (path, _CONTENT_TYPES[path.suffix])
    if "/index.html" not in assets:
        raise ValueError("the board directories have no index.html")
    assets["/"] = assets["/index.html"]
    return assets


class _Host:
    """Owns the server's sole live match."""

    def __init__(
        self, setup: MatchSetup, agents: AgentFactory, catalog_path: Path, archive: Archive
    ) -> None:
        self.setup = setup
        self.agents = agents
        self.catalog = Catalog(catalog_path)
        self.archive = archive
        actors = [{**actor.summary(), "player_counts": list(actor.player_counts)} for actor in setup.actors]
        self.config = (
            '{"actors":' + json.dumps(actors)
            + ',"games":' + json.dumps(games_json(setup))
            + ',"catalog":' + catalog_view(self.catalog) + "}"
        ).encode()
        self.lock = threading.Lock()
        # Serialize replacement with model initialization and commands.
        self._commands = threading.Lock()
        self._closed = False
        self.match: Match | None = None
        self.match_id = 0

    def command(self, path: str, body: Mapping[str, Any]) -> bool:
        """Serialize mutations, not HTTP responses."""
        with self._commands:
            if self._closed:
                raise ValueError("the match host is closed")
            if path == "/api/match":
                self._new_match(body)
            elif path == "/api/restore":
                self._restore(body)
            else:
                match_id, match = self.current()
                if body.get("match_id") != match_id:
                    raise ValueError("this match has been replaced")
                if path == "/api/start":
                    match.start()
                elif path == "/api/pause":
                    match.pause()
                elif path == "/api/resume":
                    match.resume()
                elif path == "/api/play":
                    if type(body["revision"]) is not int:
                        raise ValueError("revision must be an integer")
                    match.play(body["key"], body["revision"])
                elif path == "/api/analyze":
                    match.analyze(body["history_index"])
                elif path == "/api/grade":
                    match.grade(body["actor"])
                else:
                    return False
            return True

    def _new_match(self, request: Mapping[str, Any]) -> None:
        self._install(lambda: Match.create(
            self.setup, request, catalog=self.catalog, agents=self.agents, archive=self.archive,
        ))

    def _restore(self, request: Mapping[str, Any]) -> None:
        """Restore an uploaded or archived log."""
        if set(request) not in ({"log"}, {"game_id"}):
            raise ValueError("restore needs exactly one of log or game_id")

        def create() -> Match:
            # Closing may still update the requested archived log.
            log = (
                json.dumps(request["log"]) if "log" in request
                else self.archive.load(request["game_id"])
            )
            return Match.restore(
                self.setup, log, catalog=self.catalog, agents=self.agents, archive=self.archive,
            )

        self._install(create)

    def _install(self, create: Any) -> None:
        """Close and flush the old match before installing its successor under the command lock."""
        self._close_match()
        match = create()
        with self.lock:
            self.match = match
            self.match_id += 1

    def current(self) -> tuple[int, Match]:
        with self.lock:
            if self.match is None:
                raise ValueError("no match has been set up")
            return self.match_id, self.match

    def close(self) -> None:
        with self._commands:
            self._closed = True
            self._close_match()

    def _close_match(self) -> None:
        with self.lock:
            match, self.match = self.match, None
        if match is not None:
            match.close()


def _seat(query: Mapping[str, list[str]], match: Match) -> int:
    """Requested or default seat."""
    raw = (query.get("seat") or [None])[0]
    if raw is None:
        return match.default_perspective
    if not raw.isascii() or not raw.isdecimal():
        raise ValueError("seat must be a seat index")
    return int(raw)


def _handler(
    versus: _Host, assets: Mapping[str, tuple[Path, str]], allowed_hosts: frozenset[str],
    routes: Mapping[str, Route],
) -> type[BaseHTTPRequestHandler]:
    class Handler(BaseHTTPRequestHandler):
        server_version = "splendor-play"

        def log_message(self, format: str, *args: Any) -> None:
            pass

        def _send(
            self, status: int, body: bytes, content_type: str, **headers: str
        ) -> None:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            for name, value in headers.items():
                self.send_header(name.replace("_", "-"), value)
            self.end_headers()
            self.wfile.write(body)

        def _json(self, value: Any, status: int = HTTPStatus.OK) -> None:
            self._send(status, json.dumps(value).encode(), "application/json")

        def _error(self, status: int, message: str) -> None:
            self._json({"error": message}, status)

        def _trusted(self) -> bool:
            # Pin Host and supplied Origin to prevent cross-origin commands.
            host = self.headers.get("Host", "")
            origin = self.headers.get("Origin")
            if host not in allowed_hosts or (
                origin is not None and origin != f"http://{host}"
            ):
                self._error(HTTPStatus.FORBIDDEN, "untrusted host or origin")
                return False
            return True

        def do_GET(self) -> None:
            if not self._trusted():
                return
            url = urlparse(self.path)
            if url.path in assets:
                path, content_type = assets[url.path]
                try:
                    with open(path, "rb", opener=_open_asset) as asset:
                        body = asset.read()
                except OSError:
                    self._error(HTTPStatus.NOT_FOUND, "not found")
                    return
                self._send(HTTPStatus.OK, body, content_type)
            elif url.path == "/api/config":
                self._send(HTTPStatus.OK, versus.config, "application/json")
            elif url.path == "/api/state":
                self._state(parse_qs(url.query))
            elif url.path == "/api/grades":
                self._grades(parse_qs(url.query))
            elif url.path in {"/api/export.json", "/api/export.txt"}:
                self._export(url.path.endswith(".json"), parse_qs(url.query))
            elif url.path == "/api/archive":
                self._send(HTTPStatus.OK, versus.archive.listing().encode(), "application/json")
            else:
                self._error(HTTPStatus.NOT_FOUND, "not found")

        def _state(self, query: Mapping[str, list[str]]) -> None:
            try:
                match_id, match = versus.current()
            except ValueError:
                self._json({"match_id": None})
                return
            since = None
            if (query.get("match") or [None])[0] == str(match_id):
                known = (query.get("since") or [""])[0]
                since = int(known) if known.isascii() and known.isdecimal() else None
            # Native overflow raises OverflowError.
            try:
                body = match.state(_seat(query, match), since)
            except (OverflowError, ValueError) as error:
                self._error(HTTPStatus.CONFLICT, str(error))
                return
            self._send(
                HTTPStatus.OK, b'{"match_id":' + str(match_id).encode() + b"," + body[1:],
                "application/json",
            )

        def _grades(self, query: Mapping[str, list[str]]) -> None:
            try:
                match_id, match = versus.current()
                if (query.get("match") or [None])[0] != str(match_id):
                    raise ValueError("this match has been replaced")
                body = match.grades(_seat(query, match), int((query.get("since") or ["0"])[0]))
            except (OverflowError, ValueError) as error:
                self._error(HTTPStatus.CONFLICT, str(error))
                return
            self._send(HTTPStatus.OK, body, "application/json")

        def _route(self, route: Route, body: Mapping[str, Any]) -> None:
            reply = route(body)
            if not isinstance(reply, Iterator):
                self._json(reply)
                return
            # The connection's close delimits a stream.
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                for chunk in reply:
                    self.wfile.write(chunk)
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass  # The reader left.
            finally:
                self.close_connection = True
                close = getattr(reply, "close", None)
                if close is not None:
                    close()

        def _export(self, as_json: bool, query: Mapping[str, list[str]]) -> None:
            try:
                _, match = versus.current()
                seat = _seat(query, match)
                body = match.export(seat) if as_json else match.export_text(seat)
            except (OverflowError, ValueError) as error:
                self._error(HTTPStatus.CONFLICT, str(error))
                return
            name = f"splendor-{match.game_id}"
            if as_json:
                self._send(
                    HTTPStatus.OK, body.encode(), "application/json",
                    Content_Disposition=f'attachment; filename="{name}.json"',
                )
            else:
                self._send(
                    HTTPStatus.OK, body.encode(), "text/plain; charset=utf-8",
                    Content_Disposition=f'attachment; filename="{name}.txt"',
                )

        def do_POST(self) -> None:
            if not self._trusted():
                return
            if self.headers.get("Content-Type", "").split(";")[0] != "application/json":
                self._error(HTTPStatus.UNSUPPORTED_MEDIA_TYPE, "JSON body required")
                return
            length_header = self.headers.get("Content-Length") or "0"
            if not length_header.isascii() or not length_header.isdecimal():
                self._error(HTTPStatus.BAD_REQUEST, "invalid Content-Length")
                return
            length = int(length_header)
            if length > _MAX_BODY:
                self._error(HTTPStatus.REQUEST_ENTITY_TOO_LARGE, "body too large")
                return
            try:
                body = json.loads(self.rfile.read(length) or b"{}")
                if not isinstance(body, dict):
                    raise ValueError("the body must be a JSON object")
                path = urlparse(self.path).path
                if path in routes:
                    self._route(routes[path], body)
                    return
                if not versus.command(path, body):
                    self._error(HTTPStatus.NOT_FOUND, "not found")
                    return
            except (KeyError, OverflowError, TypeError, ValueError) as error:
                self._error(HTTPStatus.CONFLICT, str(error))
                return
            self._json({"ok": True})

    return Handler


class BoardServer(ThreadingHTTPServer):
    """Close also joins live search."""

    versus: _Host

    def server_close(self) -> None:
        super().server_close()
        self.versus.close()


def make_server(
    setup: MatchSetup,
    agents: AgentFactory,
    *,
    static: Sequence[str | Path],
    catalog_path: str | Path,
    archive: Archive,
    host: str,
    port: int,
    routes: Mapping[str, Route] | None = None,
) -> BoardServer:
    """
    Bind IPv4 loopback; port 0 auto-selects. Build agents per seat. Board files must be unique across
    static directories. `routes` adds a composer's own POST paths behind the same request checks.
    """
    address = ipaddress.ip_address(host)
    if address.version != 4 or not address.is_loopback:
        raise ValueError("the board server binds only to an IPv4 loopback address")
    assets = _assets([Path(directory) for directory in static])
    versus = _Host(setup, agents, Path(catalog_path), archive)
    routes = routes or {}
    server = BoardServer((host, port), _handler(versus, assets, frozenset(), routes))
    server.versus = versus
    bound = server.server_address[1]
    names = {host, "localhost"} if host == "127.0.0.1" else {host}
    server.RequestHandlerClass = _handler(
        versus, assets, frozenset(f"{name}:{bound}" for name in names), routes
    )
    return server


def serve(server: BoardServer) -> None:
    """Serve until interrupted, then stop search."""
    host, port = server.server_address[:2]
    print(
        f"Splendor board: http://{host}:{port}/ "
        f"(games archived in {server.versus.archive.root.absolute()})",
        flush=True,
    )
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


__all__ = ["BoardServer", "make_server", "serve"]
