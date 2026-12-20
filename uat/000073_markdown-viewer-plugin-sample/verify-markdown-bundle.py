#!/usr/bin/env python3
"""Verify Markdown.tc4lplugin bundle layout and SDK 2 viewer wire behaviour."""

from __future__ import annotations

import argparse
import base64
import json
import os
import re
import stat
import struct
import subprocess
import sys
from pathlib import Path

PLUGIN_ID = "com.tc4linux.sample.markdown"
SDK_VERSION = 2
HOST_SERVICES = (1 << 0) | (1 << 1)  # singleReplyKeepAlive | requestCancellation
PRIORITY_DECLINE = 0
PRIORITY_FALLBACK = 1
PRIORITY_PREFERRED = 2

FORBIDDEN_STYLE_RE = re.compile(
    r"(style\s*=|class\s*=|color\s*=|bgcolor|background|<font|<style)",
    re.IGNORECASE,
)


def fail(msg: str) -> None:
    print(f"RESULT: FAIL - {msg}", file=sys.stderr)
    sys.exit(1)


def verify_bundle_layout(bundle: Path) -> Path:
    if bundle.is_symlink() or not bundle.is_dir():
        fail(f"bundle is not a regular directory: {bundle}")

    found_files: set[str] = set()
    for root, dirs, files in os.walk(bundle, followlinks=False):
        root_path = Path(root)
        for name in dirs + files:
            entry = root_path / name
            st = os.lstat(entry)
            if stat.S_ISLNK(st.st_mode):
                fail(f"symlink found in bundle: {entry}")
            if not (stat.S_ISREG(st.st_mode) or stat.S_ISDIR(st.st_mode)):
                fail(f"special file found in bundle: {entry}")
            if stat.S_ISREG(st.st_mode):
                found_files.add(entry.relative_to(bundle).as_posix())

    for stale in ("Contents/CHECKSUMS", "Contents/CHECKSUMS.minisig"):
        if stale in found_files:
            fail(f"stale seal file present in unsigned bundle: {stale}")

    expected = {"Contents/Linux/Markdown", "Contents/Resources/manifest.json"}
    if found_files != expected:
        fail(f"unexpected bundle file set: got {sorted(found_files)}, want {sorted(expected)}")

    exe = bundle / "Contents/Linux/Markdown"
    mode = stat.S_IMODE(os.lstat(exe).st_mode)
    if mode != 0o755:
        fail(f"executable mode is {oct(mode)}, expected 0o755")
    with exe.open("rb") as fh:
        magic = fh.read(4)
    if magic != b"\x7fELF":
        fail(f"executable is not an ELF binary: {exe}")

    manifest_path = bundle / "Contents/Resources/manifest.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if manifest.get("id") != PLUGIN_ID:
        fail(f"manifest id mismatch: {manifest.get('id')!r}")
    if manifest.get("executable") != "Markdown":
        fail(f"manifest executable mismatch: {manifest.get('executable')!r}")
    if manifest.get("types") != ["viewer"]:
        fail(f"manifest types mismatch: {manifest.get('types')!r}")

    return exe


def write_frame(stream, req_id: int, method: str, payload_obj: dict) -> None:
    inner = json.dumps(payload_obj, separators=(",", ":")).encode("utf-8")
    envelope = json.dumps(
        {
            "id": req_id,
            "method": method,
            "payload": base64.b64encode(inner).decode("ascii"),
        },
        separators=(",", ":"),
    ).encode("utf-8")
    stream.write(struct.pack("!I", len(envelope)))
    stream.write(envelope)
    stream.flush()


def read_exact(stream, count: int) -> bytes:
    buf = bytearray()
    while len(buf) < count:
        chunk = stream.read(count - len(buf))
        if not chunk:
            fail(f"unexpected EOF while reading {count} bytes from plugin stdout")
        buf.extend(chunk)
    return bytes(buf)


def read_final_response(stream, expected_id: int) -> dict:
    while True:
        header = read_exact(stream, 4)
        (length,) = struct.unpack("!I", header)
        if length == 0 or length > (64 << 20):
            fail(f"invalid frame length: {length}")
        body = read_exact(stream, length)
        resp = json.loads(body.decode("utf-8"))
        if resp.get("id") != expected_id:
            continue
        is_final = resp.get("isFinal", True)
        if is_final or "error" in resp:
            return resp


def decode_payload(resp: dict) -> dict:
    if "error" in resp:
        fail(f"unexpected error response: {resp['error']}")
    raw = base64.b64decode(resp["payload"])
    return json.loads(raw.decode("utf-8"))


def check_html_clean(html: str, label: str) -> None:
    if FORBIDDEN_STYLE_RE.search(html):
        fail(f"{label}: found forbidden hardcoded style/colour token in HTML")
    lower = html.lower()
    for banned in ("<img", "<script", "<style", "<iframe", "javascript:"):
        if banned in lower:
            fail(f"{label}: found forbidden token {banned!r} in HTML")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--bundle",
        default=str(Path.home() / "Developer/tc4/tc4linux-plugins-uat/Markdown.tc4lplugin"),
        help="Path to Markdown.tc4lplugin bundle",
    )
    args = parser.parse_args()

    fixture_dir = Path(__file__).resolve().parent
    docs_dir = fixture_dir / "docs"
    showcase = docs_dir / "showcase.md"
    no_ext = docs_dir / "no-ext-heading"
    binary_nul = docs_dir / "binary-nul.md"
    hostile = docs_dir / "hostile-xss.md"

    for path in (showcase, no_ext, binary_nul, hostile):
        if not path.is_file():
            fail(f"missing fixture file: {path}")

    exe = verify_bundle_layout(Path(args.bundle))

    proc = subprocess.Popen(
        [str(exe)],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    assert proc.stdin is not None and proc.stdout is not None and proc.stderr is not None

    try:
        # 1. hello
        write_frame(
            proc.stdin,
            1,
            "hello",
            {
                "hostVersion": "1.0.0",
                "minimumSDKVersion": SDK_VERSION,
                "sdkVersion": SDK_VERSION,
                "services": HOST_SERVICES,
            },
        )
        hello = decode_payload(read_final_response(proc.stdout, 1))
        if hello.get("id") != PLUGIN_ID or hello.get("sdkVersion") != SDK_VERSION:
            fail(f"unexpected hello payload: {hello}")

        # 2. viewer.priority
        cases = [
            (2, showcase, PRIORITY_PREFERRED, "Preferred"),
            (3, no_ext, PRIORITY_FALLBACK, "Fallback"),
            (4, binary_nul, PRIORITY_DECLINE, "Decline"),
        ]
        for req_id, doc_path, want_prio, label in cases:
            prefix = doc_path.read_bytes()[:8192]
            write_frame(
                proc.stdin,
                req_id,
                "viewer.priority",
                {
                    "path": str(doc_path),
                    "prefix": base64.b64encode(prefix).decode("ascii"),
                    "options": 0,
                },
            )
            prio = decode_payload(read_final_response(proc.stdout, req_id)).get("priority")
            if prio != want_prio:
                fail(f"priority for {doc_path.name}: got {prio}, expected {want_prio} ({label})")

        # 3. viewer.render on showcase.md
        write_frame(
            proc.stdin,
            5,
            "viewer.render",
            {"path": str(showcase), "prefix": "", "options": 0},
        )
        content = decode_payload(read_final_response(proc.stdout, 5))
        if content.get("kind") != "html":
            fail(f"showcase render kind={content.get('kind')!r}, expected 'html'")
        html = content.get("text", "")
        check_html_clean(html, "showcase.md")
        required_tokens = [
            "<h1>Markdown Viewer Showcase</h1>",
            "<s>strikethrough</s>",
            "\u2610 Open item",
            "\u2611 Completed item",
            "<table",
            '<th align="left">Left</th>',
            '<th align="center">Center</th>',
            '<th align="right">Right</th>',
            "<th>Plain</th>",
            "<code>a | b</code>",
            '<td align="left">alpha</td>',
            '<td align="center"><s>beta</s></td>',
            '<td align="right">gamma</td>',
            '<a href="https://example.com/docs">HTTPS</a>',
            '<a href="mailto:docs@example.com">Mail</a>',
            '<a href="./no-ext-heading">Relative</a>',
            "[alt text]",
        ]
        for token in required_tokens:
            if token not in html:
                fail(f"showcase.md missing expected HTML token: {token!r}")

        # 4. viewer.render on no-ext-heading
        write_frame(
            proc.stdin,
            6,
            "viewer.render",
            {"path": str(no_ext), "prefix": "", "options": 0},
        )
        no_ext_content = decode_payload(read_final_response(proc.stdout, 6))
        no_ext_html = no_ext_content.get("text", "")
        check_html_clean(no_ext_html, "no-ext-heading")
        if "<h1>Fallback Heading</h1>" not in no_ext_html:
            fail("no-ext-heading missing <h1>Fallback Heading</h1>")

        # 5. viewer.render on hostile-xss.md
        write_frame(
            proc.stdin,
            7,
            "viewer.render",
            {"path": str(hostile), "prefix": "", "options": 0},
        )
        hostile_content = decode_payload(read_final_response(proc.stdout, 7))
        hostile_html = hostile_content.get("text", "")
        check_html_clean(hostile_html, "hostile-xss.md")
        if "<a " in hostile_html.lower():
            fail("hostile-xss.md emitted an <a> tag for unsafe links")
        if "hi" not in hostile_html or "[blocked-img]" not in hostile_html:
            fail("hostile-xss.md did not preserve expected escaped text / image alt")

        proc.stdin.close()
        rc = proc.wait(timeout=5)
        stderr_text = proc.stderr.read().decode("utf-8", errors="replace").strip()
        if rc != 0:
            fail(f"plugin exited with code {rc}; stderr: {stderr_text}")
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()

    print("RESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
