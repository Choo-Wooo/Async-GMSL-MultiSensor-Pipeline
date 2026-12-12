#!/usr/bin/env python3
"""Full E2E single-timeline orchestrator (ST-10/14, ST-11, ST-12/15/16).

One collector process, one Compose project, one monotonic timeline:

    empty GET /status 404 -> /openapi.json == server/openapi.json
    collector boot (idle) -> video/availability online -> H0 (boot POST, once)
    POST /control start(A) 202 -> running; same id other body 409; bad body 422
    H1 (+25 s) received, saved_files (D=2 s) committed, no .part
    stop api right after H1 -> H2 really fails (collector counter / log / MQTT)
    start api -> H3 real HTTP 200, last_http_at moves  (T_recover recorded)
    stop broker -> POST /control 503 -> start broker -> on_connect resubscribe
        -> stop(B) applied                                (T_recover recorded)
    start(A) redelivered (raw MQTT + API) -> stays idle
    3 restarts -> distinct run_id, earlier runs byte-identical
    SIGTERM while running -> exit 0 within 2 s, no .part, verify_run.py PASS
    separate short boot: SIGKILL -> LWT offline -> start published while down
        -> reboot: incomplete_segments == .part count, .part kept unpublished,
           offline start not replayed

Subcommands
    run          (default) execute the timeline, write --json-out / events.csv
    make-config  write a collector JSON config (shared with smoke/bench)

Collector CLI (docs/CONTRACTS.md): ``sv_recorder --config FILE --idle --out DIR
--segment-sec S --http-url URL --mqtt-host H --mqtt-port P``; the JSON config
carries the same values (CLI wins).  Extra arguments: env
SV_RECORDER_EXTRA_ARGS (shell-split).

Only the Python 3 standard library is used.  MQTT is observed with the
``mosquitto_sub``/``mosquitto_pub`` clients (host first, else ``docker
compose exec`` into the broker service).
"""

from __future__ import annotations

import argparse
import copy
import csv
import hashlib
import json
import os
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable, Dict, Iterable, List, Optional, Tuple

REPO_ROOT = Path(__file__).resolve().parents[2]
POLL_S = 0.2
HTTP_PERIOD_S = 25.0
STATUS_PERIOD_S = 5.0
STATUSES = ("PASS", "FAIL", "WARN", "SKIP", "BLOCKED", "TIMEOUT")


def mono() -> float:
    return time.monotonic()


# ===========================================================================
# Config generation (shared by smoke_test.sh and bench_suite.sh)
# Key names follow docs/CONTRACTS.md "Recorder CLI and configuration".
# ===========================================================================
DEFAULT_CONFIG: Dict[str, Any] = {
    "collector_id": "sv-01", "out": "out", "idle": False,
    "segment_sec": 2, "codec": "x264", "queue_depth": 3, "pool_slots": 8,
    "video": {"width": 1920, "height": 1080, "fps_num": 25, "fps_den": 1,
              "x264_threads": 1, "opencv_threads": 0},
    "sources": [{"type": "synthetic"}, {"type": "synthetic"}, {"type": "synthetic"}],
    "sensor": {"type": "simulated", "seed": 42}, "sensor_hz": 10,
    "network": {"enabled": True, "http_url": "http://127.0.0.1:8000/status",
                "mqtt_host": "127.0.0.1", "mqtt_port": 1883},
}


def set_path(cfg: Any, dotted: str, value: Any) -> None:
    parts = dotted.split(".")
    node = cfg
    for i, part in enumerate(parts[:-1]):
        if isinstance(node, list):
            node = node[int(part)]
            continue
        if part not in node or not isinstance(node[part], (dict, list)):
            node[part] = [] if parts[i + 1].isdigit() else {}
        node = node[part]
    last = parts[-1]
    if isinstance(node, list):
        idx = int(last)
        while len(node) <= idx:
            node.append(None)
        node[idx] = value
    else:
        node[last] = value


def source_entry(kind: str, ch: int, uris: List[str], loop: bool, high_motion: bool) -> Dict[str, Any]:
    uri = uris[ch % len(uris)] if uris else None
    if kind == "synthetic":
        return {"type": "synthetic", "seed": ch, "high_motion": high_motion}
    if kind in ("file", "preloaded"):
        if uri is None:
            raise ValueError(f"--source {kind} needs --uri per channel")
        return {"type": "file", "path": uri, "loop": loop, "preloaded": kind == "preloaded"}
    if kind == "network":
        if uri is None:
            raise ValueError("--source network needs --uri")
        return {"type": "network", "url": uri}
    if kind == "webcam":
        dev = uri if uri is not None else str(ch)
        return {"type": "webcam", "device": int(dev) if dev.isdigit() else dev}
    raise ValueError(f"unknown source kind {kind}")


def parse_set(expr: str) -> Tuple[str, Any]:
    if "=" not in expr:
        raise ValueError(f"--set expects path=value, got {expr!r}")
    path, raw = expr.split("=", 1)
    try:
        value = json.loads(raw)
    except json.JSONDecodeError:
        value = raw
    return path.strip(), value


def make_config(args: argparse.Namespace) -> Dict[str, Any]:
    if args.template:
        with open(args.template, "r", encoding="utf-8") as fh:
            cfg = json.load(fh)
    else:
        cfg = copy.deepcopy(DEFAULT_CONFIG)
    num, _, den = args.fps.partition("/")
    cfg["collector_id"] = args.collector_id
    cfg["segment_sec"] = args.segment_sec
    cfg["idle"] = bool(args.idle)
    if args.max_sets:
        cfg["max_sets"] = args.max_sets
    if args.out_dir:
        cfg["out"] = args.out_dir
    if args.codec:
        cfg["codec"] = args.codec
    if args.queue_depth is not None:
        cfg["queue_depth"] = args.queue_depth
    if args.pool_slots is not None:
        cfg["pool_slots"] = args.pool_slots
    video = cfg.setdefault("video", {})
    video.update({"width": args.width, "height": args.height, "fps_num": int(num), "fps_den": int(den or 1)})
    if args.x264_threads is not None:
        video["x264_threads"] = args.x264_threads
    if args.opencv_threads is not None:
        video["opencv_threads"] = args.opencv_threads
    cfg["sources"] = [source_entry(args.source, ch, list(args.uri or []), args.loop, args.high_motion)
                      for ch in range(args.channels)]
    if args.sensor_csv:
        cfg["sensor"] = {"type": "csv", "path": args.sensor_csv}
    elif args.seed is not None:
        cfg["sensor"] = {"type": "simulated", "seed": args.seed}
    net = cfg.setdefault("network", {})
    if args.no_network:
        net["enabled"] = False
    if args.api_base:
        net["http_url"] = args.api_base.rstrip("/") + "/status"
    if args.mqtt_host:
        net["mqtt_host"] = args.mqtt_host
    if args.mqtt_port:
        net["mqtt_port"] = int(args.mqtt_port)
    sets = list(args.set or [])
    sets += [x for x in os.environ.get("SV_E2E_CONFIG_SET", "").split(";") if x.strip()]
    for expr in sets:
        path, value = parse_set(expr)
        set_path(cfg, path, value)
    return cfg


def cmd_make_config(argv: List[str]) -> int:
    p = argparse.ArgumentParser(prog="run_e2e_timeline.py make-config",
                                description="Write a collector config JSON (docs/CONTRACTS.md keys).")
    p.add_argument("--output", required=True)
    p.add_argument("--template", default=os.environ.get("SV_CONFIG_TEMPLATE", ""))
    p.add_argument("--channels", type=int, default=3)
    p.add_argument("--fps", default="25", help="N or NUM/DEN (e.g. 30000/1001)")
    p.add_argument("--width", type=int, default=1920)
    p.add_argument("--height", type=int, default=1080)
    p.add_argument("--segment-sec", type=int, default=2)
    p.add_argument("--max-sets", type=int, default=0)
    p.add_argument("--source", default="synthetic",
                   choices=("synthetic", "file", "preloaded", "network", "webcam"))
    p.add_argument("--uri", action="append", help="per-channel path/URL/device (cycled)")
    p.add_argument("--loop", action="store_true")
    p.add_argument("--high-motion", action="store_true", help="synthetic H content")
    p.add_argument("--out-dir", default="")
    p.add_argument("--idle", action="store_true")
    p.add_argument("--no-network", action="store_true")
    p.add_argument("--api-base", default="")
    p.add_argument("--mqtt-host", default="")
    p.add_argument("--mqtt-port", default="")
    p.add_argument("--collector-id", default="sv-01")
    p.add_argument("--codec", default="", choices=("", "x264", "raw", "null"))
    p.add_argument("--x264-threads", type=int)
    p.add_argument("--opencv-threads", type=int)
    p.add_argument("--queue-depth", type=int)
    p.add_argument("--pool-slots", type=int)
    p.add_argument("--sensor-csv", default="")
    p.add_argument("--seed", type=int)
    p.add_argument("--set", action="append", help="dotted.path=JSON value override (repeatable)")
    args = p.parse_args(argv)
    cfg = make_config(args)
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    tmp = out.with_suffix(out.suffix + ".tmp")
    tmp.write_text(json.dumps(cfg, indent=2) + "\n", encoding="utf-8")
    os.replace(tmp, out)
    print(str(out))
    return 0


# ===========================================================================
# Result bookkeeping
# ===========================================================================
@dataclass
class Case:
    id: str
    sub: str
    name: str
    status: str
    required: bool
    duration_s: float
    message: str
    evidence: List[str] = field(default_factory=list)


class Results:
    def __init__(self, t0: float) -> None:
        self.t0 = t0
        self.cases: List[Case] = []
        self.events: List[Dict[str, Any]] = []
        self.runs: List[Dict[str, Any]] = []
        self._lock = threading.Lock()

    def add(self, case_id: str, sub: str, name: str, status: str, message: str,
            started: float, required: bool = True, evidence: Iterable[str] = ()) -> Case:
        assert status in STATUSES, status
        case = Case(case_id, sub, name, status, required, round(mono() - started, 3),
                    message, list(evidence))
        with self._lock:
            self.cases.append(case)
        print(f"[e2e] {status:7s} {sub:28s} {message}", flush=True)
        return case

    def event(self, event: str, detail: str = "", value: Any = "", at: Optional[float] = None) -> None:
        t = (at if at is not None else mono()) - self.t0
        with self._lock:
            self.events.append({"t_s": round(t, 3), "event": event, "detail": detail, "value": value})


class StepTimeout(Exception):
    pass


class Budget:
    def __init__(self, total_s: float) -> None:
        self.deadline = mono() + total_s

    def remaining(self) -> float:
        return self.deadline - mono()

    def cap(self, timeout: float) -> float:
        rem = self.remaining()
        if rem <= 0:
            raise StepTimeout("global E2E budget exhausted")
        return min(timeout, rem)


def wait_until(pred: Callable[[], Any], timeout: float, interval: float = POLL_S) -> Any:
    """Poll ``pred`` until it returns a truthy value; return it or None on timeout."""
    end = mono() + timeout
    while True:
        value = pred()
        if value:
            return value
        if mono() >= end:
            return None
        time.sleep(min(interval, max(0.0, end - mono())))


# ===========================================================================
# Infrastructure wrappers
# ===========================================================================
def run(cmd: List[str], timeout: float = 60.0, env: Optional[Dict[str, str]] = None,
        check: bool = False) -> subprocess.CompletedProcess:
    proc = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True, timeout=timeout, env=env)
    if check and proc.returncode != 0:
        raise RuntimeError(f"{' '.join(cmd)} -> {proc.returncode}: {proc.stderr.strip()[-400:]}")
    return proc


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def tcp_open(host: str, port: int, timeout: float = 0.5) -> bool:
    try:
        with socket.create_connection((host, port), timeout=timeout):
            return True
    except OSError:
        return False


class Compose:
    def __init__(self, project: str, compose_file: Path, env: Dict[str, str], log_dir: Path) -> None:
        self.project = project
        self.base = ["docker", "compose", "-p", project, "-f", str(compose_file),
                     "--project-directory", str(compose_file.parent)]
        self.env = env
        self.log_dir = log_dir

    def __call__(self, *args: str, timeout: float = 120.0, check: bool = True) -> subprocess.CompletedProcess:
        return run(self.base + list(args), timeout=timeout, env=self.env, check=check)

    def port(self, service: str, container_port: int) -> Optional[int]:
        proc = self("port", service, str(container_port), timeout=20, check=False)
        text = proc.stdout.strip().splitlines()
        if proc.returncode != 0 or not text:
            return None
        try:
            return int(text[0].rsplit(":", 1)[1])
        except (IndexError, ValueError):
            return None

    def save_logs(self, name: str = "compose.log") -> None:
        try:
            proc = self("logs", "--no-color", "--timestamps", timeout=60, check=False)
            (self.log_dir / name).write_text(proc.stdout + proc.stderr, encoding="utf-8")
        except (subprocess.TimeoutExpired, OSError):
            pass

    def down(self) -> None:
        try:
            self("down", "-v", "--remove-orphans", "-t", "3", timeout=120, check=False)
        except subprocess.TimeoutExpired:
            pass


class Api:
    def __init__(self, base: str) -> None:
        self.base = base.rstrip("/")
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def request(self, method: str, path: str, body: Any = None, raw: Optional[bytes] = None,
                timeout: float = 3.0) -> Tuple[Optional[int], Any]:
        data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
        headers = {"Content-Type": "application/json"} if data is not None else {}
        req = urllib.request.Request(self.base + path, data=data, method=method, headers=headers)
        try:
            with self.opener.open(req, timeout=timeout) as resp:
                code, payload = resp.status, resp.read()
        except urllib.error.HTTPError as exc:
            code, payload = exc.code, exc.read()
        except (urllib.error.URLError, OSError, ValueError) as exc:
            return None, str(exc)
        try:
            return code, json.loads(payload.decode("utf-8")) if payload else None
        except (UnicodeDecodeError, json.JSONDecodeError):
            return code, payload.decode("utf-8", "replace")

    def status(self) -> Tuple[Optional[int], Any]:
        return self.request("GET", "/status")

    def control(self, command_id: str, command: str, timeout: float = 3.0, **extra: Any) -> Tuple[Optional[int], Any]:
        body = {"command_id": command_id, "command": command}
        body.update(extra)
        return self.request("POST", "/control", body, timeout=timeout)


@dataclass
class MqttMsg:
    t: float
    topic: str
    retained: bool
    payload: str

    def json(self) -> Optional[Dict[str, Any]]:
        try:
            value = json.loads(self.payload)
        except json.JSONDecodeError:
            return None
        return value if isinstance(value, dict) else None


class Mqtt:
    """mosquitto_sub/pub wrapper; restarts the subscriber if it ever exits."""

    def __init__(self, host: str, port: int, compose: Compose, broker_service: str,
                 broker_container_port: int, log_path: Path) -> None:
        self.host, self.port = host, port
        self.compose = compose
        self.service = broker_service
        self.cport = broker_container_port
        self.use_host = shutil.which("mosquitto_sub") is not None and shutil.which("mosquitto_pub") is not None
        self.msgs: List[MqttMsg] = []
        self.lock = threading.Lock()
        self.stop_flag = threading.Event()
        self.proc: Optional[subprocess.Popen] = None
        self.log = open(log_path, "a", encoding="utf-8")
        self.thread = threading.Thread(target=self._loop, name="mqtt-monitor", daemon=True)

    def _client(self, tool: str) -> List[str]:
        if self.use_host:
            return [tool, "-h", self.host, "-p", str(self.port)]
        return self.compose.base + ["exec", "-T", self.service, tool, "-h", "localhost", "-p", str(self.cport)]

    def start(self) -> None:
        self.thread.start()

    def _loop(self) -> None:
        cmd = self._client("mosquitto_sub") + ["-v", "-q", "1", "-t", "video/#",
                                               "-F", "%t\t%r\t%p", "-i", f"sv-e2e-mon-{os.getpid()}"]
        while not self.stop_flag.is_set():
            try:
                self.proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                             stderr=subprocess.STDOUT, text=True, env=self.compose.env)
            except OSError as exc:
                self.log.write(f"{mono():.3f}\t!spawn\t{exc}\n")
                return
            assert self.proc.stdout is not None
            for line in self.proc.stdout:
                line = line.rstrip("\n")
                if not line:
                    continue
                parts = line.split("\t", 2)
                now = mono()
                self.log.write(f"{now:.3f}\t{line}\n")
                self.log.flush()
                if len(parts) != 3:
                    continue
                with self.lock:
                    self.msgs.append(MqttMsg(now, parts[0], parts[1] in ("1", "true"), parts[2]))
            self.proc.wait()
            if not self.stop_flag.wait(0.25):
                self.log.write(f"{mono():.3f}\t!restart-subscriber\n")

    def close(self) -> None:
        self.stop_flag.set()
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        self.thread.join(timeout=3)
        self.log.close()

    def publish(self, topic: str, payload: str, qos: int = 1, retain: bool = False) -> bool:
        cmd = self._client("mosquitto_pub") + ["-q", str(qos), "-t", topic, "-m", payload]
        if retain:
            cmd.append("-r")
        return run(cmd, timeout=10, env=self.compose.env).returncode == 0

    def probe_retained(self, topic: str, wait_s: int = 2) -> Optional[MqttMsg]:
        cmd = self._client("mosquitto_sub") + ["--retained-only", "-C", "1", "-W", str(wait_s),
                                               "-t", topic, "-F", "%r\t%p"]
        cp = run(cmd, timeout=wait_s + 5, env=self.compose.env)
        for line in cp.stdout.splitlines():
            parts = line.split("\t", 1)
            if len(parts) == 2:
                return MqttMsg(mono(), topic, parts[0] in ("1", "true"), parts[1])
        return None

    def since(self, t: float, topic: Optional[str] = None) -> List[MqttMsg]:
        with self.lock:
            return [m for m in self.msgs if m.t >= t and (topic is None or m.topic == topic)]

    def wait(self, pred: Callable[[MqttMsg], bool], since: float, timeout: float,
             topic: Optional[str] = None) -> Optional[MqttMsg]:
        def probe() -> Optional[MqttMsg]:
            for m in self.since(since, topic):
                if pred(m):
                    return m
            return None
        return wait_until(probe, timeout)

    def statuses(self, since: float) -> List[Dict[str, Any]]:
        out = []
        for m in self.since(since, "video/status"):
            data = m.json()
            if data is not None:
                data["_t"] = m.t
                out.append(data)
        return out

    def last_status(self) -> Optional[Dict[str, Any]]:
        sts = self.statuses(0.0)
        return sts[-1] if sts else None


def availability_is(msg: MqttMsg, word: str) -> bool:
    if msg.topic != "video/availability":
        return False
    data = msg.json()
    text = json.dumps(data).lower() if data is not None else msg.payload.lower()
    return word in text and not (word == "online" and "offline" in text)


def dig(d: Any, dotted: str) -> Any:
    for part in dotted.split("."):
        if not isinstance(d, dict) or part not in d:
            return None
        d = d[part]
    return d


HTTP_FAIL_KEY = re.compile(r"(http|report|post).*(fail|error|timeout)|(fail|error).*(http|report)", re.I)
HTTP_FAIL_LOG = re.compile(
    r"(http|status[ _-]?report|curl|POST /status).{0,120}"
    r"(fail|error|refused|timed? ?out|couldn't connect|could not connect|unreachable)", re.I)
DIRTY_LOG = re.compile(r"(AddressSanitizer|ThreadSanitizer|UndefinedBehaviorSanitizer|runtime error:|"
                       r"terminate called|Segmentation fault|\bpanic\b|\bFATAL\b|double free)", re.I)


def http_fail_metric(status: Dict[str, Any]) -> Tuple[float, str]:
    """Largest numeric HTTP-failure counter + any HTTP-related last_error text."""
    best = 0.0
    texts: List[str] = []

    def walk(node: Any, key: str = "") -> None:
        nonlocal best
        if isinstance(node, dict):
            for k, v in node.items():
                walk(v, k)
        elif isinstance(node, list):
            for v in node:
                walk(v, key)
        elif isinstance(node, (int, float)) and not isinstance(node, bool) and HTTP_FAIL_KEY.search(key):
            best = max(best, float(node))
        elif isinstance(node, str) and key in ("last_error", "last_http_error", "http_error"):
            if re.search(r"http|status|curl|connect", node, re.I):
                texts.append(node)
    walk(status)
    return best, " | ".join(texts)


# ===========================================================================
# Collector process
# ===========================================================================
class Collector:
    def __init__(self, binary: str, config: Path, out_dir: Path, segment_sec: int,
                 log_path: Path, env: Dict[str, str], http_url: str, mqtt_port: int) -> None:
        self.cmd = [binary, "--config", str(config), "--idle", "--out", str(out_dir),
                    "--segment-sec", str(segment_sec), "--http-url", http_url,
                    "--mqtt-host", "127.0.0.1", "--mqtt-port", str(mqtt_port)]
        self.cmd += shlex.split(os.environ.get("SV_RECORDER_EXTRA_ARGS", ""))
        self.log_path = log_path
        self.env = env
        self.proc: Optional[subprocess.Popen] = None
        self.t_start = 0.0

    def start(self) -> None:
        self.log_offset = self.log_path.stat().st_size if self.log_path.exists() else 0
        self.logf = open(self.log_path, "ab")
        self.t_start = mono()
        self.proc = subprocess.Popen(self.cmd, stdin=subprocess.DEVNULL, stdout=self.logf,
                                     stderr=subprocess.STDOUT, env=self.env, start_new_session=True)

    def alive(self) -> bool:
        return self.proc is not None and self.proc.poll() is None

    def log_text(self, from_offset: int = 0) -> str:
        try:
            with open(self.log_path, "rb") as fh:
                fh.seek(from_offset)
                return fh.read().decode("utf-8", "replace")
        except OSError:
            return ""

    def log_size(self) -> int:
        try:
            return self.log_path.stat().st_size
        except OSError:
            return 0

    def signal(self, sig: int) -> float:
        assert self.proc is not None
        t = mono()
        self.proc.send_signal(sig)
        return t

    def wait_exit(self, timeout: float) -> Optional[int]:
        assert self.proc is not None
        try:
            return self.proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            return None

    def ensure_dead(self) -> None:
        if self.proc is not None and self.proc.poll() is None:
            try:
                os.killpg(self.proc.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                self.proc.kill()
            self.proc.wait(timeout=10)
        if getattr(self, "logf", None):
            self.logf.close()
            self.logf = None


# ===========================================================================
# Filesystem helpers
# ===========================================================================
def segment_dirs(root: Path) -> Tuple[List[Path], List[Path]]:
    done, part = [], []
    if not root.exists():
        return done, part
    for p in root.rglob("segment_*"):
        if p.is_dir():
            (part if p.name.endswith(".part") else done).append(p)
    return sorted(done), sorted(part)


def run_dirs(root: Path) -> List[Path]:
    if not root.exists():
        return []
    found = {p.parent for p in root.rglob("segment_*") if p.is_dir()}
    return sorted(found)


def run_dir_for(root: Path, run_id: str) -> Optional[Path]:
    for d in run_dirs(root):
        if d.name == run_id or d.name == f"run_{run_id}" or d.name.endswith(str(run_id)):
            return d
    return None


def tree_hash(path: Path) -> str:
    h = hashlib.sha256()
    for f in sorted(p for p in path.rglob("*") if p.is_file() and ".part" not in p.as_posix()):
        h.update(f.relative_to(path).as_posix().encode())
        with open(f, "rb") as fh:
            for chunk in iter(lambda: fh.read(1 << 20), b""):
                h.update(chunk)
    return h.hexdigest()


def resolve(schema: Dict[str, Any], doc: Dict[str, Any]) -> Dict[str, Any]:
    for _ in range(32):
        if not (isinstance(schema, dict) and "$ref" in schema):
            break
        node: Any = doc
        for part in schema["$ref"][2:].split("/"):
            node = node[part]
        schema = node
    return schema


def validate(instance: Any, schema: Dict[str, Any], doc: Dict[str, Any], path: str = "$") -> List[str]:
    types = {"object": dict, "array": list, "string": str, "boolean": bool,
             "integer": int, "number": (int, float), "null": type(None)}
    schema = resolve(schema, doc)
    errs: List[str] = []
    if not schema or (instance is None and schema.get("nullable")):
        return errs
    for key in ("anyOf", "oneOf"):
        if key in schema:
            if all(validate(instance, b, doc, path) for b in schema[key]):
                errs.append(f"{path}: no {key} branch matches")
            return errs
    for b in schema.get("allOf", []):
        errs += validate(instance, b, doc, path)
    t = schema.get("type")
    if t:
        ok = False
        for tt in (t if isinstance(t, list) else [t]):
            py = types.get(tt)
            if py is None or (isinstance(instance, py) and not (tt in ("integer", "number")
                                                               and isinstance(instance, bool))):
                ok = True
        if not ok:
            return errs + [f"{path}: expected {t}"]
    if "enum" in schema and instance not in schema["enum"]:
        errs.append(f"{path}: {instance!r} not in enum")
    if isinstance(instance, dict):
        errs += [f"{path}: missing '{k}'" for k in schema.get("required", []) if k not in instance]
        for k, sub in schema.get("properties", {}).items():
            if k in instance:
                errs += validate(instance[k], sub, doc, f"{path}.{k}")
    if isinstance(instance, list) and "items" in schema:
        for i, item in enumerate(instance):
            errs += validate(item, schema["items"], doc, f"{path}[{i}]")
    return errs


def get_status_schema(doc: Dict[str, Any]) -> Dict[str, Any]:
    content = (doc.get("paths", {}).get("/status", {}).get("get", {}).get("responses", {})
               .get("200", {}).get("content", {}))
    media = content.get("application/json") or {}
    return media.get("schema", {})


# ===========================================================================
# Timeline
# ===========================================================================
class Timeline:
    def __init__(self, args: argparse.Namespace) -> None:
        self.args = args
        self.out = Path(args.out_dir).resolve()
        self.out.mkdir(parents=True, exist_ok=True)
        self.rec_out = self.out / "recordings"
        self.rec_out.mkdir(exist_ok=True)
        self.t0 = mono()
        self.res = Results(self.t0)
        self.budget = Budget(args.budget_s)
        env = dict(os.environ)
        env["SV_API_HOST_PORT"] = str(args.api_host_port or free_port())
        env["SV_BROKER_HOST_PORT"] = str(args.broker_host_port or free_port())
        env.setdefault("COMPOSE_PROGRESS", "quiet")
        self.env = env
        self.compose = Compose(args.project, Path(args.compose_file).resolve(), env, self.out)
        self.api: Optional[Api] = None
        self.mqtt: Optional[Mqtt] = None
        self.collector: Optional[Collector] = None
        self.api_port: Optional[int] = None
        self.broker_port: Optional[int] = None
        self.commands: Dict[str, Dict[str, Any]] = {}
        self.run_ids: List[str] = []
        self.run_hashes: Dict[str, str] = {}
        self.boot_seq: Optional[int] = None
        self.openapi: Dict[str, Any] = {}
        self.fatal = False

    # ------------------------------------------------------------------ utils
    def step(self, sub: str) -> float:
        if self.budget.remaining() <= 0:
            raise StepTimeout(f"budget exhausted before {sub}")
        return mono()

    def state_now(self) -> Optional[str]:
        st = self.mqtt.last_status() if self.mqtt else None
        return st.get("state") if st else None

    def wait_state(self, state: str, since: float, timeout: float,
                   extra: Optional[Callable[[Dict[str, Any]], bool]] = None) -> Optional[Dict[str, Any]]:
        assert self.mqtt is not None

        def probe() -> Optional[Dict[str, Any]]:
            for st in self.mqtt.statuses(since):
                if st.get("state") == state and (extra is None or extra(st)):
                    return st
            return None
        return wait_until(probe, self.budget.cap(timeout))

    def hold_state(self, state: str, seconds: float) -> Tuple[bool, str]:
        """Observe for ``seconds``: every status published must stay ``state``."""
        assert self.mqtt is not None
        start = mono()
        end = start + self.budget.cap(seconds)
        while mono() < end:
            bad = [s for s in self.mqtt.statuses(start) if s.get("state") != state]
            if bad:
                return False, f"state became {bad[0].get('state')!r} (run_id={bad[0].get('run_id')})"
            time.sleep(POLL_S)
        seen = self.mqtt.statuses(start)
        if not seen:
            return False, f"no video/status published within {seconds:.1f}s"
        return True, f"{len(seen)} status messages, all {state!r}"

    def control(self, command_id: str, command: str, **extra: Any) -> Tuple[Optional[int], Any]:
        assert self.api is not None
        code, body = self.api.control(command_id, command, **extra)
        self.commands.setdefault(command_id, {"command": command, **extra})
        self.res.event("control_post", f"{command_id}:{command}", code)
        return code, body

    def new_collector(self) -> Collector:
        return Collector(self.args.recorder_bin, self.config_path, self.rec_out, self.args.segment_sec,
                         self.out / "collector.log", dict(self.env),
                         f"http://127.0.0.1:{self.api_port}/status", int(self.broker_port or 0))

    def committed_for(self, run_id: str) -> List[Path]:
        d = run_dir_for(self.rec_out, run_id)
        if d is None:
            return []
        return [p for p in d.glob("segment_*") if p.is_dir() and not p.name.endswith(".part")]

    # ---------------------------------------------------------------- phases
    def phase_infra(self) -> bool:
        t = self.step("ST-01.e2e-env")
        missing = [tool for tool in ("docker",) if shutil.which(tool) is None]
        if not Path(self.args.recorder_bin).is_file() or not os.access(self.args.recorder_bin, os.X_OK):
            missing.append(f"recorder binary {self.args.recorder_bin}")
        if not Path(self.args.compose_file).is_file():
            missing.append(f"compose file {self.args.compose_file}")
        if missing:
            self.res.add("ST-01", "ST-01.e2e-env", "E2E prerequisites", "BLOCKED",
                         "missing: " + ", ".join(missing), t)
            return False
        try:
            self.compose("up", "-d", "--remove-orphans", timeout=self.budget.cap(90))
        except (RuntimeError, subprocess.TimeoutExpired) as exc:
            self.res.add("ST-01", "ST-01.e2e-env", "compose up", "BLOCKED", f"compose up failed: {exc}", t)
            return False
        self.api_port = self.compose.port(self.args.api_service, self.args.api_port)
        self.broker_port = self.compose.port(self.args.broker_service, self.args.broker_port)
        if not self.api_port or not self.broker_port:
            self.res.add("ST-01", "ST-01.e2e-env", "compose ports", "BLOCKED",
                         f"cannot resolve published ports api={self.api_port} broker={self.broker_port}", t)
            return False
        self.api = Api(f"http://127.0.0.1:{self.api_port}")
        healthy = wait_until(lambda: self.api.request("GET", "/healthz")[0] == 200, self.budget.cap(30))
        broker_up = wait_until(lambda: tcp_open("127.0.0.1", self.broker_port), self.budget.cap(15))
        if not healthy or not broker_up:
            self.res.add("ST-01", "ST-01.e2e-env", "services ready", "BLOCKED",
                         f"api healthy={bool(healthy)} broker tcp={bool(broker_up)}", t)
            return False
        self.res.event("compose_ready", self.args.project, f"api:{self.api_port},broker:{self.broker_port}")
        self.mqtt = Mqtt("127.0.0.1", self.broker_port, self.compose, self.args.broker_service,
                         self.args.broker_port, self.out / "mqtt.log")
        self.mqtt.start()
        self.res.add("ST-01", "ST-01.e2e-env", "isolated compose project", "PASS",
                     f"project={self.args.project} api=127.0.0.1:{self.api_port} "
                     f"broker=127.0.0.1:{self.broker_port} mqtt-client={'host' if self.mqtt.use_host else 'exec'}", t)
        return True

    def phase_empty_and_openapi(self) -> None:
        assert self.api is not None
        t = self.step("ST-10.empty-404")
        code, body = self.api.status()
        self.res.add("ST-10", "ST-10.empty-404", "first GET /status on empty volume",
                     "PASS" if code == 404 else "FAIL", f"HTTP {code}", t)

        t = self.step("ST-10.openapi")
        code, live = self.api.request("GET", "/openapi.json")
        committed_path = REPO_ROOT / "server" / "openapi.json"
        if code != 200 or not isinstance(live, dict):
            self.res.add("ST-10", "ST-10.openapi", "OpenAPI diff", "FAIL", f"/openapi.json HTTP {code}", t)
            return
        self.openapi = live
        if not committed_path.is_file():
            self.res.add("ST-10", "ST-10.openapi", "OpenAPI diff", "BLOCKED", "server/openapi.json missing", t)
            return
        committed = json.loads(committed_path.read_text(encoding="utf-8"))
        a = json.dumps(committed, sort_keys=True, indent=1).splitlines()
        b = json.dumps(live, sort_keys=True, indent=1).splitlines()
        if a == b:
            self.res.add("ST-10", "ST-10.openapi", "OpenAPI diff", "PASS", "normalized diff = 0", t)
        else:
            import difflib
            diff = list(difflib.unified_diff(a, b, "server/openapi.json", "/openapi.json", lineterm="", n=1))
            (self.out / "openapi.diff").write_text("\n".join(diff) + "\n", encoding="utf-8")
            self.res.add("ST-10", "ST-10.openapi", "OpenAPI diff", "FAIL",
                         f"{sum(1 for l in diff if l[:1] in '+-')} differing lines (openapi.diff)", t,
                         evidence=["openapi.diff"])

    def phase_boot(self) -> Optional[Dict[str, Any]]:
        assert self.mqtt is not None and self.api is not None
        t = self.step("ST-10.boot-h0")
        self.collector = self.new_collector()
        boot_t = mono()
        self.collector.start()
        self.res.event("collector_boot", "main", self.collector.proc.pid if self.collector.proc else "")
        online = self.mqtt.wait(lambda m: availability_is(m, "online"), boot_t, self.budget.cap(15),
                                "video/availability")

        def h0() -> Optional[Dict[str, Any]]:
            code, body = self.api.status()
            return body if code == 200 and isinstance(body, dict) else None
        first = wait_until(h0, self.budget.cap(15))
        if not self.collector.alive():
            self.res.add("ST-10", "ST-10.boot-h0", "collector boot", "FAIL",
                         f"collector exited rc={self.collector.proc.returncode} (see collector.log)", t,
                         evidence=["collector.log"])
            self.fatal = True
            return None
        if not first:
            self.res.add("ST-10", "ST-10.boot-h0", "boot H0", "FAIL",
                         "no H0 POST /status within 15 s of boot", t)
            self.fatal = True
            return None
        first["_t"] = mono()
        self.boot_seq = first.get("boot_seq")
        status = "PASS" if online and first.get("state") == "idle" else "FAIL"
        msg = (f"availability online={'yes' if online else 'NO'}; H0 after {first['_t'] - boot_t:.2f}s "
               f"boot_seq={self.boot_seq} state={first.get('state')!r}")
        self.res.add("ST-10", "ST-10.boot-h0", "boot online + H0 (idle)", status, msg, t)
        self.res.event("H0", "http", first.get("last_http_at", ""), at=first["_t"])

        t = self.step("ST-10.schema")
        schema = get_status_schema(self.openapi)
        if not schema:
            self.res.add("ST-10", "ST-10.schema", "GET /status schema", "FAIL",
                         "OpenAPI declares no 200 JSON schema for GET /status", t)
        else:
            errs = validate(first, schema, self.openapi)
            self.res.add("ST-10", "ST-10.schema", "GET /status schema", "FAIL" if errs else "PASS",
                         "; ".join(errs[:5]) if errs else "H0 body validates against served schema", t)
        return first

    def phase_start_and_errors(self) -> bool:
        assert self.mqtt is not None and self.api is not None
        t = self.step("ST-11.start-202")
        since = mono()
        code, body = self.control("e2e-A", "start")
        ok_body = isinstance(body, dict) and body.get("command_id") == "e2e-A"
        running = self.wait_state("running", since, 10) if code == 202 else None
        if running:
            self.run_ids.append(str(running.get("run_id")))
        status = "PASS" if code == 202 and ok_body and running else "FAIL"
        self.res.add("ST-11", "ST-11.start-202", "start(A) accepted and applied", status,
                     f"HTTP {code}, command_id echoed={ok_body}, running={'yes' if running else 'NO'} "
                     f"run_id={running.get('run_id') if running else None}", t)
        self.res.event("run_started", str(running.get("run_id")) if running else "", "e2e-A")

        t = self.step("ST-11.conflict-409")
        code, _ = self.api.control("e2e-A", "stop")
        self.res.add("ST-11", "ST-11.conflict-409", "same command_id, different body",
                     "PASS" if code == 409 else "FAIL", f"HTTP {code}", t)

        t = self.step("ST-11.malformed-422")
        codes = [
            # A missing command_id is generated by the server (202), so it is not a 422 case.
            self.api.request("POST", "/control", {"command_id": "", "command": "start"})[0],
            self.api.request("POST", "/control", {"command_id": "e2e-bad", "command": "dance"})[0],
            self.api.request("POST", "/control", raw=b"{oops")[0],
        ]
        self.res.add("ST-11", "ST-11.malformed-422", "malformed control", "PASS" if codes == [422] * 3 else "FAIL",
                     f"HTTP {codes}", t)
        hold_ok = self.state_now() == "running"
        return bool(running) and hold_ok

    def phase_http_timeline(self, h0: Dict[str, Any]) -> None:
        assert self.mqtt is not None and self.api is not None and self.collector is not None
        # ---------------- H1
        t = self.step("ST-14.h1")
        h0_t = h0["_t"]
        lh0 = h0.get("last_http_at")
        early: List[float] = []

        def h1() -> Optional[Dict[str, Any]]:
            code, body = self.api.status()
            if code == 200 and isinstance(body, dict) and body.get("last_http_at") != lh0:
                body["_t"] = mono()
                if body["_t"] - h0_t < 20.0:
                    early.append(body["_t"] - h0_t)
                return body
            return None
        first = wait_until(h1, self.budget.cap(max(1.0, h0_t + HTTP_PERIOD_S + 8 - mono())))
        if not first:
            self.res.add("ST-14", "ST-14.h1", "H1 periodic POST", "FAIL", "no H1 within 33 s of H0", t)
            return
        gap = first["_t"] - h0_t
        ok = 20.0 <= gap <= 30.0 and not early
        self.res.add("ST-14", "ST-14.h1", "H1 at absolute 25 s period (H0 once per boot)",
                     "PASS" if ok else "FAIL",
                     f"H0->H1 {gap:.2f}s (window 20..30 s)" + (f"; extra POST at +{early[0]:.2f}s" if early else ""), t)
        self.res.event("H1", "http", first.get("last_http_at", ""), at=first["_t"])

        t = self.step("ST-10.saved-files")
        files = first.get("saved_files") or []
        parts = [f for f in files if ".part" in json.dumps(f)]
        total = first.get("total_files")
        ok = bool(files) and not parts and isinstance(total, int) and total >= len(files) and len(files) <= 50
        self.res.add("ST-10", "ST-10.saved-files", "saved_files after H1 (D=2 s)", "PASS" if ok else "FAIL",
                     f"{len(files)} entries, total_files={total}, .part entries={len(parts)}", t)

        # ---------------- H2 (API down)
        t = self.step("ST-12.a-h2-fail")
        before = self.mqtt.last_status() or {}
        fail0, _ = http_fail_metric(before)
        written0 = dig(before, "sync_status.written_sets")
        segs0 = len(segment_dirs(self.rec_out)[0])
        log_off = self.collector.log_size()
        t_stop = mono()
        self.compose("stop", "-t", "2", self.args.api_service, timeout=self.budget.cap(30))
        self.res.event("outage_start", "api", "", at=t_stop)
        h2_due = h0_t + 2 * HTTP_PERIOD_S

        def h2_evidence() -> Optional[str]:
            if mono() < h2_due:
                return None
            ev = []
            last = self.mqtt.last_status() or {}
            fail1, text = http_fail_metric(last)
            if fail1 > fail0:
                ev.append(f"MQTT counter {fail0:g}->{fail1:g}")
            if text and last.get("_t", 0) >= h2_due:
                ev.append(f"MQTT last_error='{text[:80]}'")
            m = HTTP_FAIL_LOG.search(self.collector.log_text(log_off))
            if m:
                ev.append(f"log '{m.group(0)[:80]}'")
            return "; ".join(ev) or None
        evidence = wait_until(h2_evidence, self.budget.cap(max(1.0, h2_due + 4 + 8 - mono())))
        after = self.mqtt.last_status() or {}
        written1 = dig(after, "sync_status.written_sets")
        segs1 = len(segment_dirs(self.rec_out)[0])
        progressed = (isinstance(written0, int) and isinstance(written1, int) and written1 > written0) or segs1 > segs0
        self.res.add("ST-12", "ST-12.a-h2-fail", "H2 real HTTP failure observed", "PASS" if evidence else "FAIL",
                     evidence or "no failure counter / log line / MQTT error after H2 was due", t)
        self.res.add("ST-12", "ST-12.a-isolation", "recording continues during API outage",
                     "PASS" if progressed else "FAIL",
                     f"written_sets {written0}->{written1}, committed segments {segs0}->{segs1}", t)

        # ---------------- H3 (API restored)
        t = self.step("ST-12.a-h3-recover")
        self.compose("start", self.args.api_service, timeout=self.budget.cap(60))
        ready = wait_until(lambda: self.api.request("GET", "/healthz")[0] == 200, self.budget.cap(30))
        t_ready = mono()
        self.res.event("service_ready", "api", "", at=t_ready)
        port_now = self.compose.port(self.args.api_service, self.args.api_port)
        if port_now != self.api_port:
            self.res.add("ST-12", "ST-12.a-h3-recover", "H3 after API restore", "BLOCKED",
                         f"api host port changed {self.api_port}->{port_now}; compose.yaml must honour "
                         "SV_API_HOST_PORT for a restartable endpoint", t)
            return
        code, persisted = self.api.status()
        lh_persist = persisted.get("last_http_at") if isinstance(persisted, dict) else None
        seq_persist = persisted.get("status_seq") if isinstance(persisted, dict) else None
        h3_due = h0_t + 3 * HTTP_PERIOD_S

        def h3() -> Optional[Dict[str, Any]]:
            c, body = self.api.status()
            if c == 200 and isinstance(body, dict) and body.get("last_http_at") != lh_persist \
                    and (seq_persist is None or body.get("status_seq", 0) > seq_persist
                         or body.get("boot_seq") != persisted.get("boot_seq")):
                body["_t"] = mono()
                return body
            return None
        got = wait_until(h3, self.budget.cap(max(1.0, h3_due + 10 - mono()))) if ready else None
        if not got:
            self.res.add("ST-12", "ST-12.a-h3-recover", "H3 after API restore", "FAIL",
                         f"healthz={'ok' if ready else 'DOWN'}; no new HTTP 200 POST by +{h3_due + 10 - h0_t:.0f}s", t)
            return
        self.res.event("function_confirmed", "api", round(got["_t"] - t_ready, 3), at=got["_t"])
        retry_early = got["_t"] < h0_t + 2 * HTTP_PERIOD_S + 20
        status = "WARN" if retry_early else "PASS"
        self.res.add("ST-12", "ST-12.a-h3-recover", "H3 real HTTP 200 + last_http_at moved", status,
                     f"H3 at +{got['_t'] - h0_t:.2f}s, T_recover={got['_t'] - t_ready:.2f}s, "
                     f"stale={got.get('stale')}" + ("; re-sent <20 s after H2 attempt" if retry_early else ""), t)

    def phase_broker(self) -> None:
        assert self.mqtt is not None and self.api is not None
        t = self.step("ST-12.b-broker")
        t_out = mono()
        self.compose("stop", "-t", "2", self.args.broker_service, timeout=self.budget.cap(30))
        self.res.event("outage_start", "broker", "", at=t_out)
        probes = iter(range(1, 10_000))
        got_503 = wait_until(lambda: self.api.control(f"e2e-probe-{next(probes)}", "start", timeout=2.0)[0] == 503,
                             self.budget.cap(10), interval=0.25)
        self.compose("start", self.args.broker_service, timeout=self.budget.cap(60))
        wait_until(lambda: tcp_open("127.0.0.1", self.broker_port), self.budget.cap(20))
        t_ready = mono()
        self.res.event("service_ready", "broker", "", at=t_ready)
        port_now = self.compose.port(self.args.broker_service, self.args.broker_port)
        if port_now != self.broker_port:
            self.res.add("ST-12", "ST-12.b-broker", "broker restart", "BLOCKED",
                         f"broker host port changed {self.broker_port}->{port_now}; compose.yaml must honour "
                         "SV_BROKER_HOST_PORT", t)
            return
        online = self.mqtt.wait(lambda m: availability_is(m, "online"), t_ready, self.budget.cap(20),
                                "video/availability")
        accepted = wait_until(lambda: self.api.control("e2e-B", "stop", timeout=2.0)[0] == 202,
                              self.budget.cap(15), interval=0.25)
        self.commands.setdefault("e2e-B", {"command": "stop"})
        idle = self.wait_state("idle", t_ready, 12) if accepted else None
        if idle:
            self.res.event("function_confirmed", "broker", round(idle["_t"] - t_ready, 3), at=idle["_t"])
        ok = bool(got_503 and online and accepted and idle)
        self.res.add("ST-12", "ST-12.b-broker", "broker restart: 503 -> resubscribe -> stop(B) applied",
                     "PASS" if ok else "FAIL",
                     f"503 during outage={'yes' if got_503 else 'NO'}, collector online again="
                     f"{'yes' if online else 'NO'}, stop(B) 202={'yes' if accepted else 'NO'}, idle="
                     f"{'yes' if idle else 'NO'}" + (f", T_recover={idle['_t'] - t_ready:.2f}s" if idle else ""), t)
        if self.run_ids:
            d = run_dir_for(self.rec_out, self.run_ids[0])
            if d is not None:
                self.run_hashes[self.run_ids[0]] = tree_hash(d)

    def phase_redelivery(self) -> None:
        assert self.mqtt is not None and self.api is not None
        t = self.step("ST-11.redelivery")
        raw = [m for m in self.mqtt.since(0.0, "video/control") if "e2e-A" in m.payload]
        sent_raw = self.mqtt.publish("video/control", raw[0].payload, qos=1) if raw else False
        code, _ = self.api.control("e2e-A", "start")
        ok, why = self.hold_state("idle", STATUS_PERIOD_S + 1.5)
        status = "PASS" if ok and code in (200, 202) else "FAIL"
        self.res.add("ST-11", "ST-11.redelivery", "start(A)->stop(B)->start(A) redelivered stays idle", status,
                     f"raw MQTT redelivery={'sent' if sent_raw else 'NOT captured'}, API re-POST HTTP {code}; {why}", t)

        t = self.step("ST-11.target-boot-seq")
        if self.boot_seq is None:
            self.res.add("ST-11", "ST-11.target-boot-seq", "target_boot_seq mismatch", "SKIP",
                         "boot_seq unknown", t, required=False)
            return
        # The API forwards target_boot_seq; the collector refuses a mismatch.
        code, _ = self.api.control("e2e-wrongboot", "start", target_boot_seq=int(self.boot_seq) + 1000)
        ok2, why2 = self.hold_state("idle", STATUS_PERIOD_S + 1.5) if code == 202 else (False, "not forwarded")
        self.res.add("ST-11", "ST-11.target-boot-seq", "mismatched target_boot_seq not applied by collector",
                     "PASS" if code == 202 and ok2 else "FAIL", f"HTTP {code}; {why2}", t)

    def phase_restarts(self) -> None:
        assert self.mqtt is not None and self.api is not None
        t = self.step("ST-11.restart3")
        problems: List[str] = []
        for i in range(1, 4):
            since = mono()
            extra = {"target_boot_seq": self.boot_seq} if i == 2 and self.boot_seq is not None else {}
            code, _ = self.control(f"e2e-R{i}-start", "start", **extra)
            st = self.wait_state("running", since, 10,
                                 lambda s: str(s.get("run_id")) not in self.run_ids) if code == 202 else None
            if not st:
                problems.append(f"restart {i}: start HTTP {code}, no new running run_id")
                break
            rid = str(st.get("run_id"))
            self.run_ids.append(rid)
            self.res.event("run_started", rid, f"e2e-R{i}-start")
            if not wait_until(lambda: self.committed_for(rid), self.budget.cap(self.args.segment_sec * 3 + 6)):
                problems.append(f"restart {i}: no committed segment for {rid}")
            since = mono()
            code, _ = self.control(f"e2e-R{i}-stop", "stop")
            if code != 202 or not self.wait_state("idle", since, 10):
                problems.append(f"restart {i}: stop HTTP {code} / idle not reached")
                break
            d = run_dir_for(self.rec_out, rid)
            if d is not None:
                self.run_hashes[rid] = tree_hash(d)
        distinct = len(set(self.run_ids)) == len(self.run_ids)
        changed = []
        for rid, digest in self.run_hashes.items():
            d = run_dir_for(self.rec_out, rid)
            if d is None or tree_hash(d) != digest:
                changed.append(rid)
        if not distinct:
            problems.append(f"run_id reused: {self.run_ids}")
        if changed:
            problems.append(f"earlier runs modified after stop: {changed}")
        self.res.add("ST-11", "ST-11.restart3", "3 restarts: distinct run_id, earlier runs immutable",
                     "FAIL" if problems else "PASS",
                     "; ".join(problems) or f"run_ids={self.run_ids}", t)

    def phase_sigterm(self) -> None:
        assert self.mqtt is not None and self.collector is not None
        t = self.step("ST-16.sigterm")
        since = mono()
        code, _ = self.control("e2e-T-start", "start")
        st = self.wait_state("running", since, 10, lambda s: str(s.get("run_id")) not in self.run_ids)
        rid = str(st.get("run_id")) if st else None
        if rid:
            self.run_ids.append(rid)
            wait_until(lambda: self.committed_for(rid), self.budget.cap(self.args.segment_sec * 3 + 6))
        log_off = self.collector.log_size()
        t_sig = self.collector.signal(signal.SIGTERM)
        rc = self.collector.wait_exit(15)
        dt = mono() - t_sig
        self.res.event("sigterm_exit", rid or "", round(dt, 3))
        parts = []
        if rid:
            d = run_dir_for(self.rec_out, rid)
            parts = [p.name for p in d.glob("*.part")] if d else ["<run dir missing>"]
        offline = self.mqtt.wait(lambda m: availability_is(m, "offline"), t_sig, 3, "video/availability")
        dirty = DIRTY_LOG.search(self.collector.log_text(0))
        self.collector.ensure_dead()
        problems = []
        if code != 202 or not rid:
            problems.append(f"start before SIGTERM failed (HTTP {code})")
        if rc is None:
            problems.append("did not exit within 15 s")
        elif rc != 0:
            problems.append(f"exit code {rc}")
        if parts:
            problems.append(f".part left after graceful stop: {parts}")
        if dirty:
            problems.append(f"log not clean: '{dirty.group(0)}'")
        if problems:
            status = "FAIL"
        elif dt > 2.0 or not offline:
            status = "WARN"
        else:
            status = "PASS"
        self.res.add("ST-16", "ST-16.sigterm", "SIGTERM while running: exit 0, last segment committed", status,
                     "; ".join(problems) or f"exit {rc} in {dt:.2f}s (WARN >2 s), "
                     f"offline published={'yes' if offline else 'no'}", t)
        _ = log_off

    def phase_verify(self) -> None:
        t = self.step("ST-12.verify-runs")
        runs = [d for d in run_dirs(self.rec_out) if not list(d.glob("*.part"))]
        if not runs:
            self.res.add("ST-12", "ST-12.verify-runs", "verify_run.py on every run", "FAIL", "no run directories", t)
            return
        failed = []
        for d in runs:
            out = self.out / f"verify_{d.name}.json"
            proc = run([sys.executable, str(self.args.verify_run), str(d), "--json-out", str(out)],
                       timeout=self.budget.cap(60))
            self.res.runs.append({"run_dir": d.name, "verify_rc": proc.returncode, "json": out.name})
            if proc.returncode != 0:
                failed.append(f"{d.name}(rc={proc.returncode})")
                (self.out / f"verify_{d.name}.log").write_text(proc.stdout + proc.stderr, encoding="utf-8")
        self.res.add("ST-12", "ST-12.verify-runs", "verify_run.py hard checks on every run",
                     "FAIL" if failed else "PASS",
                     f"{len(runs) - len(failed)}/{len(runs)} PASS" + (f"; failed: {failed}" if failed else ""), t,
                     evidence=[f"verify_{d.name}.json" for d in runs])

    def phase_sigkill(self) -> None:
        assert self.mqtt is not None and self.api is not None
        t = self.step("ST-15.sigkill")
        problems: List[str] = []
        boot = self.new_collector()
        t_boot = mono()
        boot.start()
        try:
            if not self.mqtt.wait(lambda m: availability_is(m, "online"), t_boot, self.budget.cap(15),
                                  "video/availability"):
                problems.append("second boot never announced online")
            since = mono()
            code, _ = self.control("e2e-K-start", "start")
            st = self.wait_state("running", since, 10, lambda s: str(s.get("run_id")) not in self.run_ids)
            rid = str(st.get("run_id")) if st else None
            if not rid:
                raise RuntimeError(f"start before SIGKILL failed (HTTP {code})")
            self.run_ids.append(rid)
            wait_until(lambda: self.committed_for(rid) and segment_dirs(self.rec_out)[1],
                       self.budget.cap(self.args.segment_sec * 3 + 6))
            t_kill = boot.signal(signal.SIGKILL)
            boot.wait_exit(10)
            self.res.event("sigkill", rid, "", at=t_kill)
        finally:
            boot.ensure_dead()
        parts_after_kill = segment_dirs(self.rec_out)[1]
        k = len(parts_after_kill)
        lwt = self.mqtt.wait(lambda m: availability_is(m, "offline"), t_kill, self.budget.cap(15),
                             "video/availability")
        if not lwt:
            problems.append("no LWT 'offline' on video/availability after SIGKILL")
        else:
            # Per MQTT 3.1.1 §3.3.1.3, live subscribers receive retain=0; verify retention via a fresh subscriber.
            fresh_lwt = self.mqtt.probe_retained("video/availability")
            if fresh_lwt and fresh_lwt.retained and availability_is(fresh_lwt, "offline"):
                self.res.add("ST-15", "ST-15.lwt-retain", "LWT retained", "PASS",
                             "fresh subscriber received retained 'offline' LWT", t, required=False)
            else:
                self.res.add("ST-15", "ST-15.lwt-retain", "LWT retained", "WARN",
                             "offline LWT observed live but fresh subscriber did not see retained offline",
                             t, required=False)
        if k == 0:
            problems.append("no .part directory existed at SIGKILL (cannot prove incomplete accounting)")
        code_off, _ = self.control("e2e-K-offline-start", "start")

        reboot = self.new_collector()
        t_re = mono()
        reboot.start()
        try:
            prev_boot = self.boot_seq

            def h0() -> Optional[Dict[str, Any]]:
                c, body = self.api.status()
                if c == 200 and isinstance(body, dict) and body.get("_none") is None \
                        and body.get("received_at") and body.get("state") == "idle" \
                        and (prev_boot is None or (body.get("boot_seq") or 0) > prev_boot + 0):
                    return body
                return None
            got = wait_until(h0, self.budget.cap(20))
            if not got:
                problems.append("no H0 from the rebooted collector")
            else:
                inc = got.get("incomplete_segments")
                if inc != k:
                    problems.append(f"incomplete_segments={inc} but {k} .part dir(s) on disk")
                if any(".part" in json.dumps(f) for f in got.get("saved_files") or []):
                    problems.append(".part exposed in saved_files")
            parts_now = segment_dirs(self.rec_out)[1]
            if sorted(parts_now) != sorted(parts_after_kill):
                problems.append(".part set changed on reboot (auto-published or deleted)")
            ok, why = self.hold_state("idle", STATUS_PERIOD_S + 1.5)
            if not ok:
                problems.append(f"start published while offline was replayed: {why}")
            t_sig = reboot.signal(signal.SIGTERM)
            rc = reboot.wait_exit(15)
            if rc != 0:
                problems.append(f"rebooted collector SIGTERM exit={rc}")
            self.res.event("sigterm_exit", "reboot", round(mono() - t_sig, 3))
        finally:
            reboot.ensure_dead()
        self.res.add("ST-15", "ST-15.sigkill", "SIGKILL -> LWT offline -> reboot incomplete_segments, no replay",
                     "FAIL" if problems else "PASS",
                     "; ".join(problems) or f"LWT offline ok, {k} .part kept & counted, offline start (HTTP "
                     f"{code_off}) not replayed, reboot in {mono() - t_re:.1f}s", t)

    # ----------------------------------------------------------------- driver
    def write_config(self) -> None:
        self.config_path = self.out / "collector_config.json"
        argv = ["--output", str(self.config_path), "--channels", str(self.args.channels),
                "--fps", self.args.fps, "--segment-sec", str(self.args.segment_sec), "--source", "synthetic",
                "--out-dir", str(self.rec_out), "--api-base", f"http://127.0.0.1:{self.api_port}",
                "--mqtt-host", "127.0.0.1", "--mqtt-port", str(self.broker_port),
                "--collector-id", f"sv-e2e-{os.getpid()}", "--width", str(self.args.width),
                "--height", str(self.args.height), "--idle"]
        if self.args.config_template:
            argv += ["--template", self.args.config_template]
        with open(os.devnull, "w") as devnull:
            old = sys.stdout
            sys.stdout = devnull
            try:
                cmd_make_config(argv)
            finally:
                sys.stdout = old

    def run(self) -> int:
        try:
            if self.phase_infra():
                self.phase_empty_and_openapi()
                self.write_config()
                h0 = self.phase_boot()
                if h0 and not self.fatal:
                    self.phase_start_and_errors()
                    self.phase_http_timeline(h0)
                    self.phase_broker()
                    self.phase_redelivery()
                    self.phase_restarts()
                    self.phase_sigterm()
                    self.phase_verify()
                    if not self.args.skip_sigkill:
                        self.phase_sigkill()
        except StepTimeout as exc:
            self.res.add("ST-12", "E2E.budget", "global E2E budget", "TIMEOUT", str(exc), self.t0)
        except Exception as exc:  # noqa: BLE001 - recorded, never swallowed silently
            self.res.add("ST-12", "E2E.internal", "orchestrator error", "FAIL", f"{type(exc).__name__}: {exc}", self.t0)
        finally:
            if self.collector is not None:
                self.collector.ensure_dead()
            if self.mqtt is not None:
                self.mqtt.close()
            self.compose.save_logs()
            if not self.args.keep_up:
                self.compose.down()
        return self.write_outputs()

    def write_outputs(self) -> int:
        duration = mono() - self.t0
        doc = {
            "schema": "sv-e2e-timeline/1",
            "project": self.args.project,
            "duration_s": round(duration, 3),
            "budget_s": self.args.budget_s,
            "cases": [c.__dict__ for c in self.res.cases],
            "events": self.res.events,
            "runs": self.res.runs,
            "run_ids": self.run_ids,
        }
        json_out = Path(self.args.json_out) if self.args.json_out else self.out / "e2e_results.json"
        json_out.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
        with open(self.out / "events.csv", "w", newline="", encoding="utf-8") as fh:
            w = csv.writer(fh, lineterminator="\n")
            w.writerow(["run_id", "t_s", "event", "detail", "value"])
            for ev in self.res.events:
                w.writerow([f"e2e-{self.args.project}", ev["t_s"], ev["event"], ev["detail"], ev["value"]])
        statuses = {c.status for c in self.res.cases if c.required}
        print(f"[e2e] done in {duration:.1f}s -> {json_out}", flush=True)
        if "FAIL" in statuses:
            return 1
        if "TIMEOUT" in statuses:
            return 3
        if "BLOCKED" in statuses:
            return 2
        return 0


def cmd_run(argv: List[str]) -> int:
    p = argparse.ArgumentParser(prog="run_e2e_timeline.py run", description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    build_root = os.environ.get("SV_BUILD_ROOT", str(Path.home() / "build" / "sv-recorder"))
    p.add_argument("--out-dir", required=True, help="raw evidence directory (ext4)")
    p.add_argument("--json-out", default="")
    p.add_argument("--project", default=f"sv-smoke-{os.getppid()}")
    p.add_argument("--compose-file", default=str(REPO_ROOT / "compose.yaml"))
    p.add_argument("--recorder-bin", default=os.environ.get("SV_RECORDER_BIN",
                                                            str(Path(build_root) / "release" / "sv_recorder")))
    p.add_argument("--verify-run", default=str(REPO_ROOT / "tools" / "verify_run.py"))
    p.add_argument("--config-template", default=os.environ.get("SV_CONFIG_TEMPLATE", ""))
    p.add_argument("--api-service", default="api")
    p.add_argument("--broker-service", default="broker")
    p.add_argument("--api-port", type=int, default=8000, help="container port of the API")
    p.add_argument("--broker-port", type=int, default=1883, help="container port of the broker")
    p.add_argument("--api-host-port", type=int, default=0, help="0 = pick a free loopback port")
    p.add_argument("--broker-host-port", type=int, default=0)
    p.add_argument("--channels", type=int, default=3)
    p.add_argument("--fps", default="25")
    p.add_argument("--width", type=int, default=1920)
    p.add_argument("--height", type=int, default=1080)
    p.add_argument("--segment-sec", type=int, default=2)
    p.add_argument("--budget-s", type=float, default=175.0)
    p.add_argument("--skip-sigkill", action="store_true")
    p.add_argument("--keep-up", action="store_true", help="leave the compose project running")
    args = p.parse_args(argv)
    timeline = Timeline(args)

    def on_signal(signum: int, _frame: Any) -> None:
        raise KeyboardInterrupt(f"signal {signum}")
    signal.signal(signal.SIGTERM, on_signal)
    try:
        return timeline.run()
    except KeyboardInterrupt:
        if timeline.collector is not None:
            timeline.collector.ensure_dead()
        timeline.compose.down()
        return 3


def main(argv: List[str]) -> int:
    if argv and argv[0] == "make-config":
        return cmd_make_config(argv[1:])
    if argv and argv[0] == "run":
        argv = argv[1:]
    return cmd_run(argv)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
