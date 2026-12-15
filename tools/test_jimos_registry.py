#!/usr/bin/env python3
"""tools/jimos_registry.py against a fake registry on this computer (no network): login by code (pending, slow down,
approved, denied, expired) and by token, the saved file (0600, other registries' tokens kept), logout, whoami,
publish (published, already, refused, a folder without its file or screen, --official), yank and unyank, and the
refusal of plain http to another computer.

usage: test_jimos_registry.py      (jimos check, when tools/jimos_registry.py or this changes; under a second)
"""
from __future__ import annotations

import base64
import contextlib
import importlib.util
import io
import json
import os
import stat
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location("jimos_registry", ROOT / "tools" / "jimos_registry.py")
reg = importlib.util.module_from_spec(spec)
spec.loader.exec_module(reg)

TOKEN = "jimos_" + "A" * 43
NEW = "jimos_" + "B" * 43
failures: list[str] = []


def check(ok: bool, what: str) -> None:
    if not ok:
        failures.append(what)
        print(f"test_jimos_registry: FAILED: {what}")


class Fake:
    """What the fake registry answers, and what it was sent."""
    polls: list[tuple[int, dict]] = []
    seen: list[tuple[str, str, dict, str]] = []  # method, path, body, Authorization
    published: set[str] = set()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):  # quiet
        pass

    def answer(self, status: int, body: dict) -> None:
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def handle_one(self, method: str) -> None:
        length = int(self.headers.get("Content-Length") or 0)
        body = json.loads(self.rfile.read(length) or b"{}") if length else {}
        auth = self.headers.get("Authorization", "")
        Fake.seen.append((method, self.path, body, auth))
        signed = auth in (f"Bearer {TOKEN}", f"Bearer {NEW}")
        if self.path == "/api/v1/cli/start" and method == "POST":
            return self.answer(201, {"device_code": "d" * 43, "user_code": "ABCD-EFGH",
                                     "verify_url": f"http://{self.headers['Host']}/account/cli?code=ABCD-EFGH",
                                     "interval": 2, "expires_in": 600})
        if self.path == "/api/v1/cli/poll" and method == "POST":
            status, out = Fake.polls.pop(0) if Fake.polls else (410, {"error": "expired"})
            return self.answer(status, out)
        if not signed:
            return self.answer(401, {"error": "no such token"})
        if self.path == "/api/v1/whoami":
            return self.answer(200, {"login": "alice", "scopes": ["publish", "yank"], "namespaces": ["biz.jimos.alice"]})
        if self.path == "/api/v1/publish":
            m = body["manifest"]
            key = f"{m['id']}@{m['version']}"
            if not m["id"].startswith("biz.jimos.alice."):
                return self.answer(403, {"error": f"{m['id']}: not in your namespaces"})
            if key in Fake.published:
                return self.answer(409, {"error": "already published"})
            Fake.published.add(key)
            return self.answer(201, {"id": m["id"], "version": m["version"], "bytes": len(base64.b64decode(body["jmod"])),
                                     "crc": "0x12345678"})
        if self.path == "/api/v1/yank":
            return self.answer(200, {"id": body["id"], "version": body["version"], "yanked": body["yanked"]})
        return self.answer(404, {"error": "no such thing"})

    def do_GET(self):
        self.handle_one("GET")

    def do_POST(self):
        self.handle_one("POST")


def run(args: list[str], stdin: str = "", root: Path | None = None) -> tuple[int, str]:
    out, err = io.StringIO(), io.StringIO()
    old = sys.stdin
    sys.stdin = io.StringIO(stdin)
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = reg.main(args, root)
    finally:
        sys.stdin = old
    return status, out.getvalue() + err.getvalue()


def module(folder: Path, mid: str, version: str = "0.1.0", screen: bool = True, built: bool = True) -> Path:
    folder.mkdir(parents=True)
    manifest = {"schema": 1, "id": mid, "version": version, "kind": "synth", "abi": 1, "name": folder.name}
    if screen:
        manifest["screen"] = "screen.png"
        (folder / "screen.png").write_bytes(b"\x89PNG fake")
    (folder / "module.json").write_text(json.dumps(manifest))
    if built:
        (folder / "build").mkdir()
        (folder / "build" / f"{mid}-{version}.jmod").write_bytes(b"JMOD" * 8)
    return folder


def main() -> int:
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_address[1]}"
    with tempfile.TemporaryDirectory(prefix="jimos-registry-test-") as tmp:
        work = Path(tmp)
        os.environ["JIMOS_CONFIG_HOME"] = str(work / "config")
        os.environ.pop("JIMOS_REGISTRY_TOKEN", None)
        os.environ.pop("JIMOS_REGISTRY", None)
        saved = work / "config" / "registry.json"
        r = ["--registry", url]

        # plain http to another computer, and an address that isn't one
        status, text = run(["whoami", "--registry", "http://example.com"])
        check(status == 1 and "plain http only" in text, f"plain http to another computer: {status} {text!r}")
        status, text = run(["whoami", "--registry", "ftp://example.com"])
        check(status == 1 and "not a registry address" in text, f"an ftp address: {text!r}")
        status, text = run(["whoami", *r])
        check(status == 1 and "not signed in" in text and "jimos login" in text, f"whoami signed out: {text!r}")

        # login --token: checked, then saved 0600 beside another registry's token
        saved.parent.mkdir(parents=True)
        saved.write_text(json.dumps({"https://other.example": NEW}))
        status, text = run(["login", "--token", *r], stdin="not-a-token\n")
        check(status == 1 and "isn't a registry token" in text, f"a bad token: {text!r}")
        status, text = run(["login", "--token", *r], stdin=TOKEN + "\n")
        check(status == 0 and "alice" in text and "biz.jimos.alice" in text, f"login --token: {status} {text!r}")
        on_disk = json.loads(saved.read_text())
        check(on_disk == {"https://other.example": NEW, url: TOKEN}, f"saved file: {on_disk}")
        check(stat.S_IMODE(saved.stat().st_mode) == 0o600, f"saved file mode {oct(saved.stat().st_mode)}")
        status, text = run(["login", "--token", "jimos_x", *r])
        check(status == 1 and "never on the command line" in text, f"a token on the command line: {text!r}")

        # whoami
        status, text = run(["whoami", *r])
        check(status == 0 and "alice, may publish, yank under biz.jimos.alice" in text, f"whoami: {text!r}")

        # login by code: pending, slow down (the interval grows), approved
        Fake.polls = [(202, {"status": "pending"}), (429, {"error": "slow down"}), (202, {"status": "pending"}),
                      (200, {"token": NEW, "login": "alice", "namespaces": ["biz.jimos.alice"],
                             "expires_at": "2027-03-15T00:00:00Z"})]
        waits: list[float] = []
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = reg.login_device(reg.Registry(url), browser=False, sleep=waits.append, clock=lambda: 0.0)
        check(status == 0 and "ABCD-EFGH" in out.getvalue() and "/account/cli?code=ABCD-EFGH" in out.getvalue(),
              f"login by code: {status} {out.getvalue()!r}")
        check(waits == [2, 2, 4, 4], f"polling intervals {waits} (2, then 4 after a slow down)")
        check(json.loads(saved.read_text())[url] == NEW, "login by code didn't save the token")
        start = next(b for m, p, b, a in Fake.seen if p == "/api/v1/cli/start")
        check(isinstance(start.get("name"), str) and start["name"], f"start without a computer name: {start}")
        check(all(a == "" for m, p, b, a in Fake.seen if p.startswith("/api/v1/cli/")),
              "a token was sent with the sign-in's own requests")
        polled = [b for m, p, b, a in Fake.seen if p == "/api/v1/cli/poll"]
        check(all(b == {"device_code": "d" * 43} for b in polled), f"poll bodies {polled}")

        for answer, said in (((403, {"error": "denied"}), "denied"), ((410, {"error": "expired"}), "expired")):
            Fake.polls = [answer]
            with contextlib.redirect_stdout(io.StringIO()):
                try:
                    reg.login_device(reg.Registry(url), browser=False, sleep=lambda s: None, clock=lambda: 0.0)
                    check(False, f"a {answer[0]} poll didn't fail")
                except reg.Failed as e:
                    check(said in str(e), f"a {answer[0]} poll said {e}")
        ticks = iter(range(0, 10000, 300))  # the code runs out by the clock alone
        Fake.polls = [(202, {"status": "pending"})] * 5
        with contextlib.redirect_stdout(io.StringIO()):
            try:
                reg.login_device(reg.Registry(url), browser=False, sleep=lambda s: None, clock=lambda: float(next(ticks)))
                check(False, "a code past its expires_in didn't fail")
            except reg.Failed as e:
                check("expired" in str(e), f"past expires_in: {e}")

        # publish: published, already, refused (another's namespace), no module file, no screen
        mine = module(work / "hum", "biz.jimos.alice.hum")
        theirs = module(work / "other", "com.example.other")
        unbuilt = module(work / "unbuilt", "biz.jimos.alice.unbuilt", built=False)
        blank = module(work / "blank", "biz.jimos.alice.blank", screen=False)
        status, text = run(["publish", str(mine), "--source", "https://example.com/hum", *r])
        check(status == 0 and "published biz.jimos.alice.hum 0.1.0: 32 bytes" in text, f"publish: {text!r}")
        sent = [b for m, p, b, a in Fake.seen if p == "/api/v1/publish"][-1]
        check(sent["source"] == "https://example.com/hum" and base64.b64decode(sent["screen"]) == b"\x89PNG fake"
              and sent["manifest"]["id"] == "biz.jimos.alice.hum", f"publish body: {list(sent)}")
        status, text = run(["publish", str(mine), *r])
        check(status == 0 and "already   biz.jimos.alice.hum 0.1.0" in text, f"publish again: {text!r}")
        status, text = run(["publish", str(theirs), str(unbuilt), str(blank), *r])
        check(status == 1 and "not in your namespaces" in text and "no module file" in text and "names no screen" in text
              and "0 published, 0 already there, 3 refused" in text, f"publish refused: {text!r}")

        # --official: a checkout's web/registry/official.json, folders under modules/
        root = work / "checkout"
        (root / "web" / "registry").mkdir(parents=True)
        (root / "web" / "registry" / "official.json").write_text(json.dumps({"modules": ["one", "two"]}))
        module(root / "modules" / "one", "biz.jimos.alice.one")
        module(root / "modules" / "two", "biz.jimos.alice.two", built=False)
        (root / "build" / "modules").mkdir(parents=True)
        (root / "build" / "modules" / "biz.jimos.alice.two-0.1.0.jmod").write_bytes(b"TWO!")
        status, text = run(["publish", "--official", *r], root=root)
        check(status == 0 and "2 published, 0 already there, 0 refused" in text and "4 bytes" in text,
              f"publish --official: {text!r}")
        status, text = run(["publish", "--official", *r])
        check(status == 1 and "only in a JimOS checkout" in text, f"--official outside a checkout: {text!r}")

        # yank, unyank
        status, text = run(["yank", "biz.jimos.alice.hum", "0.1.0", "--reason", "too loud", *r])
        check(status == 0 and "yanked" in text, f"yank: {text!r}")
        check(Fake.seen[-1][2] == {"id": "biz.jimos.alice.hum", "version": "0.1.0", "yanked": True, "reason": "too loud"},
              f"yank body {Fake.seen[-1][2]}")
        status, text = run(["unyank", "biz.jimos.alice.hum", "0.1.0", *r])
        check(status == 0 and Fake.seen[-1][2] == {"id": "biz.jimos.alice.hum", "version": "0.1.0", "yanked": False},
              f"unyank: {text!r} {Fake.seen[-1][2]}")
        status, text = run(["yank", "biz.jimos.alice.hum", *r])
        check(status == 1 and "yank ID VERSION" in text, f"yank without a version: {text!r}")

        # identity (jimos module new): the account's own namespace first; None when signed out or no answer
        os.environ["JIMOS_REGISTRY"] = url
        check(reg.identity() == ("alice", "biz.jimos.alice"), f"identity: {reg.identity()}")
        os.environ["JIMOS_REGISTRY"] = "http://127.0.0.1:9"  # nothing listens there
        check(reg.identity(timeout=1) is None, "identity with no registry answering")
        del os.environ["JIMOS_REGISTRY"]
        check(reg.identity() is None, "identity signed out of the default registry")

        # JIMOS_REGISTRY_TOKEN over the saved one; logout forgets this registry's token alone
        os.environ["JIMOS_REGISTRY_TOKEN"] = "jimos_" + "Z" * 43
        status, text = run(["whoami", *r])
        check(status == 1 and "no such token" in text, f"JIMOS_REGISTRY_TOKEN not used: {text!r}")
        del os.environ["JIMOS_REGISTRY_TOKEN"]
        status, text = run(["logout", *r])
        check(status == 0 and "revoke it" in text, f"logout: {text!r}")
        check(json.loads(saved.read_text()) == {"https://other.example": NEW}, f"logout left {saved.read_text()}")
        status, text = run(["logout", *r])
        check(status == 0 and "no token saved" in text, f"logout twice: {text!r}")
        status, text = run(["frob"])
        check(status == 2 and "jimos login" in text, f"an unknown verb: {status}")
    server.shutdown()
    print(f"test_jimos_registry: {'%d FAILED' % len(failures) if failures else 'login, logout, whoami, publish and yank held'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
