#!/usr/bin/env python3
"""pyrelm - fetch PyPI distributions for Pyrel migration projects."""

import argparse
import json
import os
import re
import shutil
import sys
import tarfile
import tempfile
import urllib.parse
import urllib.request
import zipfile

API = "https://pypi.org/pypi"
MANIFEST = ".pyrelm.json"
MAX_BYTES = 64 * 1024 * 1024
SPEC = re.compile(r"^([A-Za-z0-9_.-]+)(?:==([A-Za-z0-9_.+!-]+))?$")
NAME = re.compile(r"^\s*([A-Za-z0-9_.-]+)")


def default_cache():
    return os.environ.get("PYRELM_CACHE", os.path.join(os.path.expanduser("~"), ".cache", "pyrelm"))


def default_target():
    return os.environ.get("PYRELM_TARGET", os.path.join(os.getcwd(), "pyrel_packages"))


def canonical(name):
    return re.sub(r"[-_.]+", "-", name).lower()


def fetch_json(name, version=None):
    url = "%s/%s/json" % (API, urllib.parse.quote(name, safe=""))
    if version:
        url = "%s/%s/%s/json" % (API, urllib.parse.quote(name, safe=""), urllib.parse.quote(version, safe=""))
    req = urllib.request.Request(url, headers={"User-Agent": "pyrelm/1.0"})
    with urllib.request.urlopen(req, timeout=30) as response:
        return json.load(response)


def choose_artifact(data, source=False):
    urls = data.get("urls") or []
    if not source:
        wheels = [u for u in urls if u.get("packagetype") == "bdist_wheel"]
        wheels.sort(key=lambda u: (u.get("python_tag") or "").startswith("py3"), reverse=True)
        for item in wheels:
            tags = (item.get("python_tag") or "").split(".")
            platforms = (item.get("platform_tag") or "").split(".")
            if "py3" in tags and "any" in platforms:
                return item
        if wheels:
            return wheels[0]
    for item in urls:
        if item.get("packagetype") == "sdist":
            return item
    if urls:
        return urls[0]
    return None


def download(url, dest):
    os.makedirs(os.path.dirname(dest) or ".", exist_ok=True)
    req = urllib.request.Request(url, headers={"User-Agent": "pyrelm/1.0"})
    with urllib.request.urlopen(req, timeout=60) as response:
        declared = response.headers.get("Content-Length")
        if declared and int(declared) > MAX_BYTES:
            raise RuntimeError("artifact exceeds %d bytes" % MAX_BYTES)
        data = response.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise RuntimeError("artifact exceeds %d bytes" % MAX_BYTES)
    with open(dest, "wb") as out:
        out.write(data)
    return dest


def safe_members_zip(zf):
    for info in zf.infolist():
        name = info.filename
        if name.startswith("/") or ".." in name.replace("\\", "/").split("/"):
            raise RuntimeError("unsafe path in archive: %s" % name)
        yield info, name


def safe_members_tar(tf):
    for member in tf.getmembers():
        name = member.name
        if name.startswith("/") or ".." in name.replace("\\", "/").split("/"):
            raise RuntimeError("unsafe path in archive: %s" % name)
        if not (member.isfile() or member.isdir()):
            continue
        yield member, name


def unpack(artifact, dest):
    os.makedirs(dest, exist_ok=True)
    if artifact.endswith(".whl") or artifact.endswith(".zip"):
        with zipfile.ZipFile(artifact) as zf:
            for info, name in safe_members_zip(zf):
                zf.extract(info, dest)
    else:
        with tarfile.open(artifact, "r:*") as tf:
            for member, name in safe_members_tar(tf):
                tf.extract(member, dest)


def load_manifest(target):
    path = os.path.join(target, MANIFEST)
    if not os.path.exists(path):
        return {}
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def save_manifest(target, manifest):
    os.makedirs(target, exist_ok=True)
    path = os.path.join(target, MANIFEST)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2, sort_keys=True)
        f.write("\n")


def parse_spec(spec):
    match = SPEC.match(spec)
    if not match:
        raise RuntimeError("invalid package spec: %s" % spec)
    return match.group(1), match.group(2)


def dependencies(data):
    out = []
    for raw in data.get("info", {}).get("requires_dist") or []:
        if ";" in raw:
            marker = raw.split(";", 1)[1]
            if any(k in marker for k in ("sys_platform", "platform_system", "python_version", "extra ==")):
                continue
        match = NAME.match(raw)
        if match:
            out.append(match.group(1))
    return out


def install(spec, target, cache, source=False, no_deps=False, depth=0):
    if depth > 4:
        raise RuntimeError("dependency depth limit reached")
    name, version = parse_spec(spec)
    data = fetch_json(name, version)
    real = data.get("info", {}).get("name", name)
    key = canonical(real)
    data_version = data.get("info", {}).get("version", version or "0")
    manifest = load_manifest(target)
    if key in manifest and not version:
        return manifest[key]

    artifact = choose_artifact(data, source)
    if not artifact:
        raise RuntimeError("no downloadable artifact for %s" % real)
    filename = artifact.get("filename") or os.path.basename(urllib.parse.urlparse(artifact["url"]).path)
    cached = os.path.join(cache, filename)
    if not os.path.exists(cached):
        download(artifact["url"], cached)
    folder = "%s-%s" % (key, data_version)
    dest = os.path.join(target, folder)
    unpack(cached, dest)

    manifest[key] = {"name": real, "version": data_version, "path": folder, "artifact": filename}
    save_manifest(target, manifest)
    print("installed %s %s" % (real, data_version))
    if not no_deps:
        for dep in dependencies(data):
            if canonical(dep) not in manifest:
                install(dep, target, cache, source, no_deps, depth + 1)
    return manifest[key]


def cmd_download(args):
    name, version = parse_spec(args.spec)
    data = fetch_json(name, version)
    artifact = choose_artifact(data, args.source)
    if not artifact:
        raise RuntimeError("no artifact for %s" % name)
    filename = artifact.get("filename") or os.path.basename(urllib.parse.urlparse(artifact["url"]).path)
    dest = os.path.join(args.dir, filename)
    download(artifact["url"], dest)
    print(dest)


def cmd_install(args):
    install(args.spec, args.target, args.cache, args.source, args.no_deps)


def cmd_list(args):
    manifest = load_manifest(args.target)
    if not manifest:
        print("no packages installed in %s" % args.target)
        return
    for key in sorted(manifest):
        item = manifest[key]
        print("%s %s  %s" % (item["name"], item["version"], os.path.join(args.target, item["path"])))


def cmd_uninstall(args):
    manifest = load_manifest(args.target)
    key = canonical(args.name)
    if key not in manifest:
        raise RuntimeError("%s is not installed" % args.name)
    path = os.path.join(args.target, manifest[key]["path"])
    if os.path.isdir(path):
        shutil.rmtree(path)
    del manifest[key]
    save_manifest(args.target, manifest)
    print("removed %s" % args.name)


def cmd_path(args):
    manifest = load_manifest(args.target)
    key = canonical(args.name)
    if key not in manifest:
        raise RuntimeError("%s is not installed" % args.name)
    print(os.path.join(args.target, manifest[key]["path"]))


def build_parser():
    parser = argparse.ArgumentParser(prog="pyrelm", description="PyPI package fetcher for Pyrel projects")
    parser.add_argument("--version", action="version", version="pyrelm 1.0")
    sub = parser.add_subparsers(dest="command", required=True)

    p = sub.add_parser("install", help="download and unpack a PyPI distribution")
    p.add_argument("spec", help="name or name==version")
    p.add_argument("--target", default=default_target())
    p.add_argument("--cache", default=default_cache())
    p.add_argument("--source", action="store_true", help="prefer a source distribution")
    p.add_argument("--no-deps", action="store_true")
    p.set_defaults(func=cmd_install)

    p = sub.add_parser("download", help="download an artifact without installing")
    p.add_argument("spec")
    p.add_argument("-d", "--dir", default=os.getcwd())
    p.add_argument("--source", action="store_true")
    p.set_defaults(func=cmd_download)

    p = sub.add_parser("list", help="list installed packages")
    p.add_argument("--target", default=default_target())
    p.set_defaults(func=cmd_list)

    p = sub.add_parser("uninstall", help="remove an installed package")
    p.add_argument("name")
    p.add_argument("--target", default=default_target())
    p.set_defaults(func=cmd_uninstall)

    p = sub.add_parser("path", help="print the install path of a package")
    p.add_argument("name")
    p.add_argument("--target", default=default_target())
    p.set_defaults(func=cmd_path)

    return parser


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        args.func(args)
    except Exception as error:
        print("pyrelm: %s" % error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
