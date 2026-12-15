#!/usr/bin/env python3
"""jimos login, logout, whoami, publish, yank, unyank: the module registry (jimos.biz, ADR 0022, ADR 0023) from this
computer. The checkout's ./jimos and the SDK's jimos both run these.

usage:
  jimos login [--no-browser]       this computer approved on the registry's site: a code shown here and in the
                                   browser (opened for you; --no-browser: the address printed), you approve it signed
                                   in, and a token for this computer is saved in ~/.config/jimos/registry.json (0600)
  jimos login --token              a token you already have (made on /account/, for CI): read from stdin, or asked
                                   for without echo; checked with the registry, then saved
  jimos logout                     forget the saved token (it stays valid until revoked on /account/)
  jimos whoami                     the account, scopes and namespaces of the saved token
  jimos publish DIR... [--source URL]
                                   each module folder: its module.json, its newest module file (DIR/build/, or a
                                   checkout's build/modules/ or build/bfin-sim/jmod/) and the screen its module.json
                                   names (required); one already published is skipped ("already")
  jimos publish --official         (a checkout) JimOS's own set, web/registry/official.json: a token of an org.jimos
                                   member
  jimos yank ID VERSION [--reason TEXT]   a release out of the listings (still downloadable by its address)
  jimos unyank ID VERSION                 back in

  --registry URL         default https://jimos.biz, or JIMOS_REGISTRY; plain http only to this computer
  JIMOS_REGISTRY_TOKEN   a token to use instead of the saved one

Nothing here writes anywhere but this computer's ~/.config/jimos and the registry's API.
"""
from __future__ import annotations

import base64
import getpass
import json
import os
import re
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from pathlib import Path

DEFAULT = "https://jimos.biz"
TOKEN = re.compile(r"^jimos_[A-Za-z0-9_-]{43}$")
SCREEN = re.compile(r"^[a-z0-9][a-z0-9_-]*\.png$")
LOCAL = {"localhost", "127.0.0.1", "::1"}
VERBS = ("login", "logout", "whoami", "publish", "yank", "unyank")


class Failed(Exception):
    """A message for the user, and exit status 1."""


def credentials_path() -> Path:
    return Path(os.environ.get("JIMOS_CONFIG_HOME") or Path.home() / ".config" / "jimos") / "registry.json"


def read_credentials() -> dict:
    try:
        saved = json.loads(credentials_path().read_text())
        return saved if isinstance(saved, dict) else {}
    except (OSError, ValueError):
        return {}


def write_credentials(saved: dict) -> None:
    path = credentials_path()
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(json.dumps(saved, indent=2) + "\n")
    os.chmod(path, 0o600)


def origin_of(url: str) -> str:
    """The registry's origin (scheme://host[:port]), refused if plain http to another computer."""
    u = urllib.parse.urlsplit(url)
    if u.scheme not in ("https", "http") or not u.hostname:
        raise Failed(f"{url}: not a registry address (https://...)")
    if u.scheme != "https" and u.hostname not in LOCAL:
        raise Failed(f"{u.scheme}://{u.netloc}: plain http only to this computer")
    return f"{u.scheme}://{u.netloc}"


class Registry:
    def __init__(self, origin: str, token: str | None = None):
        self.origin = origin
        self.token = token

    def saved_token(self) -> str:
        t = os.environ.get("JIMOS_REGISTRY_TOKEN") or self.token or read_credentials().get(self.origin)
        if not t:
            raise Failed(f"not signed in to {self.origin}: run `jimos login`" +
                         ("" if self.origin == DEFAULT else f" --registry {self.origin}"))
        return t

    def call(self, method: str, path: str, body: dict | None = None, auth: bool = True, timeout: float = 120) -> tuple[int, dict]:
        data = None if body is None else json.dumps(body).encode()
        headers = {"User-Agent": "jimos-cli", "Accept": "application/json"}
        if data is not None:
            headers["Content-Type"] = "application/json"
        if auth:
            headers["Authorization"] = f"Bearer {self.saved_token()}"
        req = urllib.request.Request(self.origin + path, data=data, method=method, headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=timeout) as res:
                status, text = res.status, res.read()
        except urllib.error.HTTPError as e:
            status, text = e.code, e.read()
        except (urllib.error.URLError, OSError) as e:
            raise Failed(f"{self.origin}: {getattr(e, 'reason', e)}") from None
        try:
            answer = json.loads(text or b"{}")
        except ValueError:
            answer = {}
        if not isinstance(answer, dict):
            answer = {}
        if status >= 400:
            answer.setdefault("error", str(status))
        return status, answer


# ---- login, logout, whoami ----

def save(origin: str, token: str) -> None:
    write_credentials({**read_credentials(), origin: token})


def describe(answer: dict) -> str:
    spaces = ", ".join(answer.get("namespaces") or []) or "no namespace yet"
    scopes = answer.get("scopes")
    return f"{answer.get('login', '?')}" + (f", may {', '.join(scopes)}" if scopes else "") + f" under {spaces}"


def read_token(origin: str) -> str:
    if sys.stdin.isatty():
        text = getpass.getpass(f"a token from {origin}/account/: ")
    else:
        text = sys.stdin.read()
    return text.strip()


def login_token(reg: Registry) -> int:
    token = read_token(reg.origin)
    if not TOKEN.match(token):
        raise Failed("that isn't a registry token (jimos_ and 43 characters)")
    reg.token = token
    os.environ.pop("JIMOS_REGISTRY_TOKEN", None)
    status, answer = reg.call("GET", "/api/v1/whoami")
    if status != 200:
        raise Failed(f"{reg.origin} doesn't take it: {answer['error']}")
    save(reg.origin, token)
    print(f"jimos: signed in to {reg.origin} as {describe(answer)} (saved in {credentials_path()})")
    return 0


def login_device(reg: Registry, browser: bool, sleep=time.sleep, clock=time.monotonic) -> int:
    status, start = reg.call("POST", "/api/v1/cli/start", {"name": socket.gethostname() or "a computer"}, auth=False)
    if status != 201:
        raise Failed(f"{reg.origin} can't start a sign-in: {start.get('error', status)}")
    code, url = start["user_code"], start["verify_url"]
    interval, deadline = float(start.get("interval", 2)), clock() + float(start.get("expires_in", 600))
    print(f"jimos: to approve this computer, open {url}\n       and check it shows the code {code}")
    if browser:
        try:
            webbrowser.open(url)
        except webbrowser.Error:
            pass
    print("jimos: waiting for you to approve it (Ctrl-C to stop)...", flush=True)
    while clock() < deadline:
        sleep(interval)
        status, answer = reg.call("POST", "/api/v1/cli/poll", {"device_code": start["device_code"]}, auth=False)
        if status == 202:
            continue
        if status == 429:
            interval += 2
            continue
        if status == 200 and TOKEN.match(answer.get("token", "")):
            save(reg.origin, answer["token"])
            until = f", until {answer['expires_at'][:10]}" if answer.get("expires_at") else ""
            print(f"jimos: signed in to {reg.origin} as {describe(answer)}{until} (saved in {credentials_path()})")
            return 0
        if status == 403:
            raise Failed("the sign-in was denied on the site")
        if status == 410:
            break
        raise Failed(f"{reg.origin}: {answer.get('error', status)}")
    raise Failed("the code expired before it was approved: run `jimos login` again")


def logout(reg: Registry) -> int:
    saved = read_credentials()
    if reg.origin not in saved:
        print(f"jimos: no token saved for {reg.origin}")
        return 0
    del saved[reg.origin]
    write_credentials(saved)
    print(f"jimos: forgot the token for {reg.origin}. It stays valid until you revoke it on {reg.origin}/account/")
    return 0


def whoami(reg: Registry) -> int:
    status, answer = reg.call("GET", "/api/v1/whoami")
    if status != 200:
        raise Failed(f"{reg.origin}: {answer['error']}")
    print(f"{reg.origin}: {describe(answer)}")
    return 0


def identity(timeout: float = 3.0) -> tuple[str, str] | None:
    """Who this computer is signed in as, for `jimos module new`: (login, the namespace a new module goes under: the
    account's own, biz.jimos.<login>, before any other), or None when not signed in or the registry doesn't answer in
    time. Never raises: a new module is made either way."""
    try:
        reg = Registry(origin_of(os.environ.get("JIMOS_REGISTRY") or DEFAULT))
        if not (os.environ.get("JIMOS_REGISTRY_TOKEN") or read_credentials().get(reg.origin)):
            return None
        status, answer = reg.call("GET", "/api/v1/whoami", timeout=timeout)
        spaces = [p for p in answer.get("namespaces") or [] if isinstance(p, str)]
        login = answer.get("login")
        if status != 200 or not isinstance(login, str) or not spaces:
            return None
        own = [p for p in spaces if p == f"biz.jimos.{login}"]
        return login, (own or spaces)[0]
    except (Failed, OSError, ValueError):
        return None


# ---- publish ----

def newest(paths: list[Path]) -> Path | None:
    there = [p for p in paths if p.is_file()]
    return max(there, key=lambda p: p.stat().st_mtime) if there else None


def source_url(folder: Path) -> str | None:
    """The folder on GitHub, when it is in a git checkout whose origin is there."""
    def git(*a: str) -> str:
        return subprocess.run(["git", "-C", str(folder), *a], capture_output=True, text=True).stdout.strip()
    try:
        top, remote = git("rev-parse", "--show-toplevel"), git("remote", "get-url", "origin")
    except OSError:
        return None
    m = re.search(r"github\.com[:/]([\w.-]+)/([\w.-]+?)(?:\.git)?$", remote)
    if not top or not m:
        return None
    rel = folder.resolve().relative_to(Path(top).resolve()).as_posix()
    repo = f"https://github.com/{m[1]}/{m[2]}"
    return repo if rel == "." else f"{repo}/tree/main/{rel}"


def gather(folder: Path, root: Path | None) -> tuple[dict, Path, Path]:
    """A module folder's manifest, its newest module file and its screen (the manifest's "screen")."""
    try:
        manifest = json.loads((folder / "module.json").read_text())
    except (OSError, ValueError) as e:
        raise Failed(f"{folder}: no readable module.json ({e})") from None
    mid, version = manifest.get("id"), manifest.get("version")
    candidates = [folder / "build" / f"{mid}-{version}.jmod"]
    if root:
        candidates += [root / "build" / "modules" / f"{mid}-{version}.jmod", root / "build" / "bfin-sim" / "jmod" / f"{mid}.jmod"]
    jmod = newest(candidates)
    if not jmod:
        raise Failed(f"{folder}: no module file: run `jimos module build {folder}`")
    screen = manifest.get("screen")
    if not isinstance(screen, str) or not SCREEN.match(screen):
        raise Failed(f'{folder}: module.json names no screen ("screen": "screen.png", a 320 x 160 PNG of its page): '
                     "the registry needs one")
    if not (folder / screen).is_file():
        raise Failed(f"{folder}: no {screen}")
    return manifest, jmod, folder / screen


def publish_one(reg: Registry, folder: Path, source: str | None, root: Path | None) -> str:
    manifest, jmod, screen = gather(folder, root)
    body = {"manifest": manifest, "jmod": base64.b64encode(jmod.read_bytes()).decode(),
            "screen": base64.b64encode(screen.read_bytes()).decode()}
    where = source or source_url(folder)
    if where:
        body["source"] = where
    status, answer = reg.call("POST", "/api/v1/publish", body)
    name = f"{manifest['id']} {manifest['version']}"
    if status == 201:
        print(f"published {answer.get('id')} {answer.get('version')}: {answer.get('bytes')} bytes, crc {answer.get('crc')} "
              f"({jmod.name}, {screen.name})")
        return "published"
    if status == 409:
        print(f"already   {name}")
        return "already"
    print(f"refused   {name} ({jmod}): {status} {answer['error']}", file=sys.stderr)
    for p in answer.get("problems") or []:
        print(f"            {p}", file=sys.stderr)
    return "refused"


def publish(reg: Registry, folders: list[str], source: str | None, official: bool, root: Path | None) -> int:
    if official:
        if not root or not (root / "web" / "registry" / "official.json").is_file():
            raise Failed("publish --official: only in a JimOS checkout (web/registry/official.json)")
        listed = json.loads((root / "web" / "registry" / "official.json").read_text())["modules"]
        dirs = [root / "modules" / d for d in listed]
    else:
        dirs = [Path(d).resolve() for d in folders]
    if not dirs:
        raise Failed("publish DIR... [--source URL] (or --official in a checkout)")
    counts = {"published": 0, "already": 0, "refused": 0}
    for d in dirs:
        try:
            counts[publish_one(reg, d, source, root)] += 1
        except Failed as e:
            print(f"refused   {d}: {e}", file=sys.stderr)
            counts["refused"] += 1
    if len(dirs) > 1:
        print(f"jimos: {counts['published']} published, {counts['already']} already there, {counts['refused']} refused")
    return 1 if counts["refused"] else 0


def yank(reg: Registry, args: list[str], yanked: bool, reason: str | None) -> int:
    if len(args) != 2:
        raise Failed(f"{'yank' if yanked else 'unyank'} ID VERSION" + (" [--reason TEXT]" if yanked else ""))
    body: dict = {"id": args[0], "version": args[1], "yanked": yanked}
    if reason:
        body["reason"] = reason
    status, answer = reg.call("POST", "/api/v1/yank", body)
    if status != 200:
        raise Failed(f"{args[0]} {args[1]}: {answer['error']}")
    print(f"jimos: {args[0]} {args[1]} {'yanked' if yanked else 'back in the listings'}")
    return 0


# ---- the verbs ----

def take(args: list[str], name: str, value: bool = True) -> str | bool | None:
    """An option out of args: its value (or True for a flag), None if absent."""
    if name not in args:
        return None
    i = args.index(name)
    if not value:
        del args[i]
        return True
    if i + 1 >= len(args):
        raise Failed(f"{name} needs a value")
    v = args[i + 1]
    del args[i:i + 2]
    return v


def main(args: list[str], root: Path | None = None) -> int:
    """`jimos VERB ...` for the registry's verbs; root: a JimOS checkout, when run from one."""
    args = list(args)
    if not args or args[0] not in VERBS or "-h" in args or "--help" in args:
        print(__doc__)
        return 0 if args and ("-h" in args or "--help" in args) else 2
    verb = args.pop(0)
    try:
        reg = Registry(origin_of(str(take(args, "--registry") or os.environ.get("JIMOS_REGISTRY") or DEFAULT)))
        if verb == "login":
            token, browser = take(args, "--token", False), not take(args, "--no-browser", False)
            if args:
                raise Failed("login [--no-browser] | login --token (the token on stdin, never on the command line)")
            return login_token(reg) if token else login_device(reg, browser)
        if verb == "logout":
            return logout(reg)
        if verb == "whoami":
            return whoami(reg)
        if verb == "publish":
            source, official = take(args, "--source"), take(args, "--official", False)
            return publish(reg, args, source if isinstance(source, str) else None, bool(official), root)
        reason = take(args, "--reason") if verb == "yank" else None
        return yank(reg, args, verb == "yank", reason if isinstance(reason, str) else None)
    except Failed as e:
        print(f"jimos: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("", file=sys.stderr)
        return 130


if __name__ == "__main__":
    HERE = Path(__file__).resolve().parent.parent
    sys.exit(main(sys.argv[1:], HERE if (HERE / "core").is_dir() else None))
