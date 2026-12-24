#!/usr/bin/env python3
"""Releases of this fork ("friends", src/product.h NPLN_FORK): X.Y.Z+friends.N, tag friends-vX.Y.Z.N, on its own page.

    python tools/release/friends.py key <folder>                     once: makes the signing key in a new file there and
                                                                     puts its public half into the sources
    python tools/release/friends.py pack <version> <key file> --zig <zig>    builds, tests, packs, signs and checks
    python tools/release/friends.py publish <version>                puts what pack made on the release page (gh)

pack leaves build/friends/<version>/: mkwmp-mod-<version>.zip, SHA256SUMS, SHA256SUMS.sig, notes.md (the version's part
of CHANGELOG.md). It stops when the signature is not one the packed updater itself accepts. publish asks nothing and
changes nothing else; it stops when the sources of this version are not on the page yet (the AGPL asks for them).
The key file is private: never in the repository, never sent.
"""
import argparse
import base64
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
PROBE = ROOT / "native" / "probe"
sys.path.insert(0, str(PROBE))


def product():
    import build
    return build.PRODUCT


def run(*cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def tag_of(version):
    m = re.fullmatch(r"(\d+\.\d+\.\d+)\+friends\.([1-9]\d*)", version)
    if not m:
        sys.exit(f"{version}: not X.Y.Z+friends.N")
    return f"friends-v{m[1]}.{m[2]}"


def out_of(version):
    return ROOT / "build" / "friends" / version


def replace(path, pattern, new):
    data = path.read_bytes().decode("utf-8")
    data, n = re.subn(pattern, lambda m: m[1] + new + m[2], data)
    if n != 1:
        sys.exit(f"{path}: {n} places for the key")
    path.write_bytes(data.encode("utf-8"))


def key(folder):
    from cryptography.hazmat.primitives import serialization
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
    folder = pathlib.Path(folder).resolve()
    if folder == ROOT or ROOT in folder.parents:
        sys.exit("the key does not belong in the repository")
    folder.mkdir(parents=True, exist_ok=True)
    private = Ed25519PrivateKey.generate()
    seed = private.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw, serialization.NoEncryption())
    raw = private.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    path = folder / "mkw-friends-release.key"
    with open(path, "x") as f:   # never over an old one: players' updaters know that one only
        f.write(base64.urlsafe_b64encode(seed).decode().rstrip("=") + "\n")
    if os.name == "nt":
        run("icacls", path, "/inheritance:r", "/grant:r", f"{os.environ['USERNAME']}:F", stdout=subprocess.DEVNULL)
    else:
        path.chmod(0o600)
    entry = "friends1:" + base64.urlsafe_b64encode(raw).decode().rstrip("=")
    replace(PROBE / "build.py", r'(release_key=")[^"]*(")', entry)
    replace(PROBE / "src" / "updater" / "updater.c", r'(kKeys\[\] = \{\r?\n    ")[^"]*(")', entry)
    replace(PROBE / "src" / "updater" / "mkwmp-updater.sh", r'(\nRELEASE_KEYS=")[^"]*(")',
            base64.b64encode(bytes.fromhex("302a300506032b6570032100") + raw).decode())
    print("made", path, "\npublic key:", entry)


def notes(version):
    text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
    m = re.search(rf"^## {re.escape(version)}\b[^\n]*\n(.*?)(?=^## |\Z)", text, re.M | re.S)
    if not m or not m[1].strip():
        sys.exit(f"CHANGELOG.md has nothing about {version}")
    return m[1].strip() + "\n"


def pack(version, key_file, zig):
    tag_of(version)
    text = notes(version)
    out = out_of(version)
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    run(sys.executable, "build_plugin.py", "--zig", zig, "--target", "windows", "--version", version, "--test-ui", "--package",
        *(["--test"] if sys.platform == "linux" else []), cwd=PROBE)
    made = [p for p in (PROBE / "build" / "plugin").glob("*.zip")]
    if len(made) != 1:
        sys.exit(f"which package? {made}")
    zip_path = out / f"mkwmp-mod-{version}.zip"
    shutil.copy(made[0], zip_path)
    (out / "notes.md").write_text(text, encoding="utf-8", newline="\n")
    run(sys.executable, "-I", ROOT / "tools/release/sign_sums.py", version, pathlib.Path(key_file).resolve(), zip_path, cwd=out)
    check(version)
    print("ready:", out)


def check(version):
    """The packed updater accepts the signed list, and the zip is the list's."""
    import hashlib
    import json
    out = out_of(version)
    zip_path = out / f"mkwmp-mod-{version}.zip"
    sums = (out / "SHA256SUMS").read_text()
    if f"{hashlib.sha256(zip_path.read_bytes()).hexdigest()}  {zip_path.name}\n" not in sums:
        sys.exit("SHA256SUMS is not of this package")
    with tempfile.TemporaryDirectory() as tmp, zipfile.ZipFile(zip_path) as z:
        if json.loads(z.read("mkwmp/mod.json"))["version"] != version:
            sys.exit("the package says another version")
        exe = z.extract("mkwmp/mkwmp-updater.exe", tmp)
        if subprocess.run([exe, "--verify-sums", str(out / "SHA256SUMS"), str(out / "SHA256SUMS.sig"), version]).returncode:
            sys.exit("the packed updater refuses this signature: another key?")


def publish(version):
    tag, repo, out = tag_of(version), product()["update_repo"] if "update_repo" in product() else product()["NPLN_UPDATE_REPO"], out_of(version)
    check(version)
    if subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=ROOT, capture_output=True, text=True).stdout.strip():
        sys.exit("changes that are not committed: the page would show other sources than the package's")
    head = run("git", "rev-parse", "HEAD", cwd=ROOT, capture_output=True, text=True).stdout.strip()
    core = run("git", "rev-parse", "HEAD:npln", cwd=ROOT, capture_output=True, text=True).stdout.strip()
    for commit in (head, core):
        if subprocess.run(["gh", "api", f"repos/{repo}/commits/{commit}", "--silent"]).returncode:
            sys.exit(f"{commit} is not on {repo}: push the sources first (this repository, and npln's branch)")
    run("gh", "release", "create", tag, "--repo", repo, "--target", head, "--title", f"MKWRecompMP {version}", "--notes-file", out / "notes.md",
        "--latest", out / f"mkwmp-mod-{version}.zip", out / "SHA256SUMS", out / "SHA256SUMS.sig")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="do", required=True)
    sub.add_parser("key").add_argument("folder")
    p = sub.add_parser("pack")
    p.add_argument("version"), p.add_argument("key_file"), p.add_argument("--zig", default="zig")
    sub.add_parser("publish").add_argument("version")
    a = ap.parse_args()
    if a.do == "key":
        key(a.folder)
    elif a.do == "pack":
        pack(a.version, a.key_file, a.zig)
    else:
        publish(a.version)


if __name__ == "__main__":
    main()
