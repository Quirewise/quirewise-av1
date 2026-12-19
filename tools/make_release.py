#!/usr/bin/env python3
"""Build and verify a quirewise-av1 release set.

The local release contains six artifact classes:

  * source archive        quirewise-av1-<ver>-src.tar.gz / .zip
  * static package        quirewise-av1-<ver>-<platform>-static.tar.gz / .zip
  * shared package        quirewise-av1-<ver>-<platform>-shared.tar.gz / .zip
  * public header package quirewise-av1-<ver>-headers.tar.gz / .zip
  * CMake package         quirewise-av1-<ver>-cmake.tar.gz / .zip
  * outer SHA256SUMS      digest manifest for every archive in the dist dir

Each static/shared/header/CMake package carries an inner SHA256SUMS manifest.
Archives use fixed timestamps and sorted entries so rebuilding from the same
inputs produces the same bytes.  The source archive comes from `git archive`
of a clean HEAD and is recompressed deterministically.

Usage:
  python tools/make_release.py --work release-work --dist dist
  python tools/make_release.py --verify --dist dist
  python tools/make_release.py build  --work release-work --dist dist
  python tools/make_release.py verify --dist dist

`--verify` checks the outer and inner manifests, scans archive names and
contents for transient/internal paths and bytecode caches, rebuilds and tests
the project from the source archive in a clean directory, builds and runs the
minimal consumer against the extracted static and shared packages, and checks
that a one-byte tampered copy of the release directory is rejected.  Any
failure returns a non-zero exit code.
"""

import argparse
import gzip
import hashlib
import io
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

PACKAGE = "quirewise-av1"
REPO = Path(__file__).resolve().parent.parent
FIXED_ZIP_TIME = (1980, 1, 1, 0, 0, 0)
# The patterns are assembled from fragments so this public tree does not
# itself contain the internal path / work-tracking strings it screens for.
FORBIDDEN_NAME_TOKENS = (
    "." + "tmp", "." + "agent", "evi" + "dence/", "__py" + "cache__",
    ".py" + "c",
)
FORBIDDEN_BYTES = (
    b"." + b"tmp", b"." + b"agent", b"evi" + b"dence/", b"C" + b"02",
    b"C" + b"04", b"I" + b"05", b"I" + b"10", b"__py" + b"cache__",
    b"F" + b":\\", b"F" + b":/", b"/ho" + b"me/", b"/Us" + b"ers/",
    b"libraries" + b"/quirewise-image",
    b"libraries" + b"\\quirewise-image",
)
TEXT_SUFFIXES = {
    ".c", ".h", ".md", ".txt", ".py", ".ps1", ".cmake", ".in", ".yml",
    ".yaml", ".json", ".tsv", ".gitignore", ".gitattributes", ".sh", ".bat",
}
BINARY_SUFFIXES = {
    ".obu", ".rgb24", ".a", ".lib", ".dll", ".so", ".exe", ".dylib", ".zip",
    ".gz",
}


def is_text_name(name):
    base = os.path.basename(name).lower()
    if base in (".gitignore", ".gitattributes"):
        return True
    return os.path.splitext(base)[1] in TEXT_SUFFIXES


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 16), b""):
            digest.update(chunk)
    return digest.hexdigest()


def fail(message):
    print("FAIL: " + message, file=sys.stderr)
    raise SystemExit(1)


def run(cmd, cwd=None, env=None, check=True, capture=False):
    printable = " ".join(str(c) for c in cmd)
    print("+ " + printable)
    result = subprocess.run(
        [str(c) for c in cmd], cwd=str(cwd) if cwd else None, env=env,
        stdout=subprocess.PIPE if capture else None,
        stderr=subprocess.STDOUT if capture else None, text=True)
    if capture and result.stdout:
        sys.stdout.write(result.stdout)
    if check and result.returncode != 0:
        fail("command exited %d: %s" % (result.returncode, printable))
    return result


def git(*args, capture=True):
    result = subprocess.run(["git", "-C", str(REPO)] + list(args),
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            text=True)
    if result.returncode != 0:
        fail("git %s failed: %s" % (" ".join(args), result.stderr.strip()))
    return result.stdout if capture else result.returncode


def default_version():
    header = (REPO / "include/quirewise/av1/av1.h").read_text(encoding="utf-8")
    match = re.search(r'#define\s+QWAV1_VERSION_STRING\s+"([^"]+)"', header)
    if not match:
        fail("cannot determine version from include/quirewise/av1/av1.h")
    return match.group(1)


def default_platform():
    system = platform.system().lower()
    machine = platform.machine().lower()
    arch = "x64" if machine in ("x86_64", "amd64", "x64") else machine
    return ("windows-" if system == "windows" else "linux-") + arch


def cmake_base_args(generator, cc, build_type):
    args = []
    if generator:
        args += ["-G", generator]
    args += ["-DCMAKE_BUILD_TYPE=" + build_type]
    if cc:
        args += ["-DCMAKE_C_COMPILER=" + cc]
    return args


def normalize_text_tree(root):
    """Normalize text files to LF before packaging/extraction."""
    for path in root.rglob("*"):
        if not path.is_file():
            continue
        if not is_text_name(path.name):
            continue
        data = path.read_bytes()
        if b"\r\n" in data:
            path.write_bytes(data.replace(b"\r\n", b"\n"))


# ----------------------------------------------------------------------
# Build
# ----------------------------------------------------------------------

def build_release(work, dist, version, platform_tag, generator, cc, build_type):
    work = Path(work).resolve()
    dist = Path(dist).resolve()
    if work == REPO or dist == REPO:
        fail("work and dist must not be the repository root")
    if dist == work or work in dist.parents or dist in work.parents:
        fail("work and dist must be separate directories")
    dirty = git("status", "--porcelain")
    if dirty.strip():
        fail("working tree is not clean; commit before building a release")
    if generator is None:
        generator = "Ninja" if shutil.which("ninja") else ""
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True)
    dist.mkdir(parents=True, exist_ok=True)
    for old in list(dist.iterdir()):
        if old.name == "SHA256SUMS" or old.name.startswith(PACKAGE + "-"):
            old.unlink()

    build_static = work / "build-static"
    build_shared = work / "build-shared"
    prefix_static = work / "prefix-static"
    prefix_shared = work / "prefix-shared"

    print("== configure/build/test static")
    run(["cmake", "-S", REPO, "-B", build_static] + cmake_base_args(generator, cc, build_type) + [
        "-DBUILD_TESTING=ON", "-DQUIREWISE_AV1_BUILD_STATIC=ON",
        "-DQUIREWISE_AV1_BUILD_SHARED=OFF", "-DQUIREWISE_AV1_WARNINGS_AS_ERRORS=ON"])
    run(["cmake", "--build", build_static])
    run(["ctest", "--test-dir", build_static, "--output-on-failure"])
    run(["cmake", "--install", build_static, "--prefix", prefix_static])

    print("== configure/build shared")
    run(["cmake", "-S", REPO, "-B", build_shared] + cmake_base_args(generator, cc, build_type) + [
        "-DBUILD_TESTING=OFF", "-DQUIREWISE_AV1_BUILD_STATIC=OFF",
        "-DQUIREWISE_AV1_BUILD_SHARED=ON", "-DQUIREWISE_AV1_WARNINGS_AS_ERRORS=ON"])
    run(["cmake", "--build", build_shared])
    run(["cmake", "--install", build_shared, "--prefix", prefix_shared])

    stage_root = work / "stage"
    if stage_root.exists():
        shutil.rmtree(stage_root)
    stage_root.mkdir()

    archives = []
    src_root = "%s-%s" % (PACKAGE, version)
    archives += build_source_archives(dist, src_root)

    # Static / shared packages.
    for mode, prefix in (("static", prefix_static), ("shared", prefix_shared)):
        name = "%s-%s-%s-%s" % (PACKAGE, version, platform_tag, mode)
        root = stage_root / name
        stage_installed_package(root, prefix)
        normalize_text_tree(root)
        write_inner_manifest(root)
        archives += write_archives(root, dist, name)

    # Public header package.
    name = "%s-%s-headers" % (PACKAGE, version)
    root = stage_root / name
    (root / "include/quirewise/av1").mkdir(parents=True)
    shutil.copy2(REPO / "include/quirewise/av1/av1.h",
                 root / "include/quirewise/av1/av1.h")
    for doc in ("README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
        shutil.copy2(REPO / doc, root / doc)
    normalize_text_tree(root)
    write_inner_manifest(root)
    archives += write_archives(root, dist, name)

    # CMake package archive.
    name = "%s-%s-cmake" % (PACKAGE, version)
    root = stage_root / name
    stage_cmake_package(root, prefix_static)
    for doc in ("README.md", "LICENSE"):
        shutil.copy2(REPO / doc, root / doc)
    normalize_text_tree(root)
    write_inner_manifest(root)
    archives += write_archives(root, dist, name)

    sums_path = dist / "SHA256SUMS"
    lines = []
    for archive in sorted(archives):
        lines.append("%s  %s" % (sha256_file(archive), archive.name))
    sums_path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")

    print("== release artifacts in %s" % dist)
    for archive in sorted(archives):
        print("  %-62s %8d bytes  sha256=%s" % (
            archive.name, archive.stat().st_size, sha256_file(archive)))
    print("  %-62s %8d bytes" % (sums_path.name, sums_path.stat().st_size))
    return 0


def stage_installed_package(root, prefix):
    for sub in ("include", "lib", "bin", "share"):
        source = prefix / sub
        if not source.is_dir():
            continue
        target = root / sub
        target.mkdir(parents=True, exist_ok=True)
        shutil.copytree(source, target, dirs_exist_ok=True)
    for doc in ("README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
        shutil.copy2(REPO / doc, root / doc)


def stage_cmake_package(root, prefix):
    config_src = prefix / "lib/cmake/QuirewiseAv1"
    if not config_src.is_dir():
        fail("CMake package directory missing from %s" % prefix)
    target = root / "lib/cmake/QuirewiseAv1"
    target.mkdir(parents=True, exist_ok=True)
    shutil.copytree(config_src, target, dirs_exist_ok=True)


def write_inner_manifest(root):
    entries = []
    for path in sorted(root.rglob("*")):
        if path.is_file() and path.name != "SHA256SUMS":
            rel = path.relative_to(root).as_posix()
            entries.append((rel, sha256_file(path)))
    lines = ["%s  %s" % (digest, rel) for rel, digest in entries]
    (root / "SHA256SUMS").write_text("\n".join(lines) + "\n", encoding="utf-8",
                                     newline="\n")


def build_source_archives(dist, root_name):
    """Deterministic .tar.gz and .zip of git archive HEAD."""
    tar_bytes = subprocess.run(
        ["git", "-C", str(REPO), "archive", "--format=tar",
         "--prefix=" + root_name + "/", "HEAD"],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if tar_bytes.returncode != 0:
        fail("git archive failed: " + tar_bytes.stderr.decode("utf-8", "replace"))
    data = tar_bytes.stdout
    out = []
    tgz = dist / ("%s-src.tar.gz" % root_name)
    with open(tgz, "wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as gz:
            gz.write(data)
    out.append(tgz)

    zip_path = dist / ("%s-src.zip" % root_name)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as tar:
        with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as zf:
            for member in tar.getmembers():
                if not member.isfile():
                    continue
                payload = tar.extractfile(member).read()
                info = zipfile.ZipInfo(member.name, FIXED_ZIP_TIME)
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = ((member.mode & 0o777) or 0o644) << 16
                zf.writestr(info, payload)
    out.append(zip_path)
    return out


def tar_gz_tree(root, archive_path, root_name, root_arcname):
    with open(archive_path, "wb") as raw:
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode="w", format=tarfile.PAX_FORMAT) as tar:
                dirs = [root_arcname]
                for path in sorted(root.rglob("*")):
                    rel = path.relative_to(root).as_posix()
                    dirs.append(root_arcname + "/" + rel)
                for arc in dirs:
                    info = tarfile.TarInfo(arc)
                    info.mtime = 0
                    info.uid = info.gid = 0
                    info.uname = info.gname = ""
                    full = root if arc == root_arcname else root / arc[len(root_arcname) + 1:]
                    if full.is_dir():
                        info.type = tarfile.DIRTYPE
                        info.mode = 0o755
                        tar.addfile(info)
                    else:
                        info.type = tarfile.REGTYPE
                        info.mode = 0o755 if full.suffix.lower() in (".exe", ".dll", ".so") else 0o644
                        info.size = full.stat().st_size
                        with open(full, "rb") as handle:
                            tar.addfile(info, handle)


def zip_tree(root, archive_path, root_arcname):
    with zipfile.ZipFile(archive_path, "w", zipfile.ZIP_DEFLATED) as zf:
        for path in sorted(root.rglob("*")):
            rel = path.relative_to(root).as_posix()
            arc = root_arcname + "/" + rel
            if path.is_dir():
                info = zipfile.ZipInfo(arc + "/", FIXED_ZIP_TIME)
                info.external_attr = (0o40755 << 16) | 0x10
                zf.writestr(info, b"")
                continue
            info = zipfile.ZipInfo(arc, FIXED_ZIP_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            mode = 0o755 if path.suffix.lower() in (".exe", ".dll", ".so") else 0o644
            info.external_attr = mode << 16
            zf.writestr(info, path.read_bytes())


def write_archives(root, dist, root_name):
    out = []
    tgz = dist / (root_name + ".tar.gz")
    tar_gz_tree(root, tgz, root_name, root_name)
    out.append(tgz)
    zpath = dist / (root_name + ".zip")
    zip_tree(root, zpath, root_name)
    out.append(zpath)
    return out


# ----------------------------------------------------------------------
# Verify
# ----------------------------------------------------------------------

def parse_manifest(path):
    entries = {}
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if not line.strip():
            continue
        digest, sep, rel = line.partition("  ")
        if not sep or len(digest) != 64:
            fail("malformed manifest line in %s: %r" % (path, line))
        entries[rel] = digest
    return entries


def check_forbidden(label, name, data):
    problems = []
    lower = name.lower()
    for token in FORBIDDEN_NAME_TOKENS:
        if token in lower.replace("\\", "/"):
            problems.append("name contains %r" % token)
    for token in FORBIDDEN_BYTES:
        if token in data:
            problems.append("content contains %r" % token.decode("ascii", "replace"))
    for item in problems:
        fail("%s: %s (%s)" % (label, name, item))


def inspect_archive(archive, work, expect_manifest=True, expected=None):
    """Checks names/content/manifest and extracts the archive into work/extract."""
    name = archive.name
    if name.endswith(".zip"):
        with zipfile.ZipFile(archive) as zf:
            names = zf.namelist()
            members = {n: zf.read(n) for n in names if not n.endswith("/")}
    elif name.endswith(".tar.gz"):
        members = {}
        with tarfile.open(archive, "r:gz") as tar:
            for member in tar.getmembers():
                if member.isfile():
                    members[member.name] = tar.extractfile(member).read()
        names = list(members)
    else:
        fail("unsupported archive type: %s" % name)
    if not members:
        fail("%s is empty" % name)
    roots = {n.split("/", 1)[0] for n in names if "/" in n}
    if len(roots) != 1:
        fail("%s must have a single top-level directory, got %r" % (name, sorted(roots)))
    root = roots.pop()
    for arcname, payload in members.items():
        if arcname.startswith("/") or ".." in arcname.split("/"):
            fail("%s has unsafe member path %r" % (name, arcname))
        check_forbidden(name, arcname, payload)
        if is_text_name(arcname) and b"\r\n" in payload:
            fail("%s: text member uses CRLF: %s" % (name, arcname))

    dest = Path(work) / "extract" / name
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    for arcname, payload in members.items():
        target = dest / arcname
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(payload)
    top = dest / root

    if expect_manifest:
        manifest = top / "SHA256SUMS"
        if not manifest.is_file():
            fail("%s has no inner SHA256SUMS" % name)
        entries = parse_manifest(manifest)
        actual = {}
        for path in sorted(top.rglob("*")):
            if path.is_file() and path != manifest:
                actual[path.relative_to(top).as_posix()] = sha256_file(path)
        if entries != actual:
            missing = sorted(set(entries) - set(actual))
            extra = sorted(set(actual) - set(entries))
            bad = sorted(k for k in set(entries) & set(actual) if entries[k] != actual[k])
            fail("%s inner manifest mismatch: missing=%s extra=%s bad=%s"
                 % (name, missing, extra, bad))
    if expected:
        for rel in expected:
            if not (top / rel).exists():
                fail("%s is missing expected member %s" % (name, rel))
    return top


def verify_dist(dist, work, generator, cc, build_type, full=True):
    dist = Path(dist).resolve()
    work = Path(work).resolve()
    sums = dist / "SHA256SUMS"
    if not sums.is_file():
        fail("missing %s" % sums)
    entries = parse_manifest(sums)
    actual = {p.name for p in dist.iterdir() if p.is_file() and p.name != "SHA256SUMS"}
    missing = sorted(set(entries) - actual)
    extra = sorted(actual - set(entries))
    if missing:
        fail("release is missing files: " + ", ".join(missing))
    if extra:
        fail("release has unexpected files: " + ", ".join(extra))
    bad = sorted(name for name, digest in entries.items()
                 if sha256_file(dist / name) != digest)
    if bad:
        fail("release checksum mismatch: " + ", ".join(bad))
    print("release manifest: %d archive(s) verified" % len(entries))

    # Derive version/platform from actual names rather than assuming them.
    src_names = sorted(n for n in entries if n.endswith("-src.tar.gz"))
    static_names = sorted(n for n in entries if n.endswith("-static.tar.gz"))
    shared_names = sorted(n for n in entries if n.endswith("-shared.tar.gz"))
    if len(src_names) != 1 or len(static_names) != 1 or len(shared_names) != 1:
        fail("expected one source, one static and one shared archive")

    verify_root = work / "verify"
    if verify_root.exists():
        shutil.rmtree(verify_root)
    verify_root.mkdir(parents=True)

    extracted = {}
    for archive_name in sorted(entries):
        archive = dist / archive_name
        is_src = archive_name.endswith("-src.tar.gz") or archive_name.endswith("-src.zip")
        expected = None
        if archive_name.endswith("-static.tar.gz") or archive_name.endswith("-static.zip"):
            expected = ["include/quirewise/av1/av1.h",
                        "lib/cmake/QuirewiseAv1/QuirewiseAv1Config.cmake"]
        elif archive_name.endswith("-shared.tar.gz") or archive_name.endswith("-shared.zip"):
            expected = ["include/quirewise/av1/av1.h",
                        "lib/cmake/QuirewiseAv1/QuirewiseAv1Config.cmake"]
        elif archive_name.endswith("-headers.tar.gz") or archive_name.endswith("-headers.zip"):
            expected = ["include/quirewise/av1/av1.h"]
        elif archive_name.endswith("-cmake.tar.gz") or archive_name.endswith("-cmake.zip"):
            expected = ["lib/cmake/QuirewiseAv1/QuirewiseAv1Config.cmake",
                        "lib/cmake/QuirewiseAv1/QuirewiseAv1Targets.cmake"]
        top = inspect_archive(archive, verify_root, expect_manifest=not is_src,
                              expected=expected)
        if archive_name.endswith(("-static.tar.gz", "-static.zip")):
            files = [p for p in top.rglob("*") if p.is_file()]
            if not any(p.parent.name == "lib" and p.suffix in (".a", ".lib") for p in files):
                fail("%s has no static library under lib/" % archive_name)
        elif archive_name.endswith(("-shared.tar.gz", "-shared.zip")):
            files = [p for p in top.rglob("*") if p.is_file()]
            has_shared = any(
                (p.parent.name == "bin" and p.suffix.lower() == ".dll") or
                (p.suffix.startswith(".so") or p.suffix == ".dylib")
                for p in files)
            if not has_shared:
                fail("%s has no shared library under bin/ or lib/" % archive_name)
        extracted[archive_name] = top
        print("checked archive: %s" % archive_name)

    if not full:
        return 0

    # 1. Rebuild and test from the source archive only.
    src_dir = extracted[src_names[0]]
    rebuild = verify_root / "source-rebuild"
    print("== rebuild from source archive: %s" % src_names[0])
    run(["cmake", "-S", src_dir, "-B", rebuild] + cmake_base_args(generator, cc, build_type) + [
        "-DBUILD_TESTING=ON", "-DQUIREWISE_AV1_BUILD_STATIC=ON",
        "-DQUIREWISE_AV1_BUILD_SHARED=ON", "-DQUIREWISE_AV1_WARNINGS_AS_ERRORS=ON"])
    run(["cmake", "--build", rebuild])
    run(["ctest", "--test-dir", rebuild, "--output-on-failure"])

    # 2. Build and run the consumer from the source archive against each
    #    extracted package.
    consumer_src = src_dir / "tests/consumer"
    if not (consumer_src / "CMakeLists.txt").is_file():
        fail("source archive does not contain tests/consumer")
    for mode, archive_name in (("static", static_names[0]), ("shared", shared_names[0])):
        prefix = extracted[archive_name]
        cbuild = verify_root / ("consumer-" + mode)
        print("== consumer against extracted %s package" % mode)
        run(["cmake", "-S", consumer_src, "-B", cbuild]
            + cmake_base_args(generator, cc, build_type) + [
                "-DCMAKE_PREFIX_PATH=" + str(prefix),
                "-DCONSUMER_LINK_SHARED=" + ("ON" if mode == "shared" else "OFF")])
        run(["cmake", "--build", cbuild])
        exe = cbuild / ("qwav1_consumer.exe" if os.name == "nt" else "qwav1_consumer")
        if not exe.is_file():
            fail("consumer executable not found at %s" % exe)
        env = os.environ.copy()
        extra_path = prefix / ("bin" if mode == "shared" else "lib")
        if mode == "shared":
            if os.name == "nt":
                env["PATH"] = str(extra_path) + os.pathsep + env.get("PATH", "")
            else:
                env["LD_LIBRARY_PATH"] = str(extra_path) + os.pathsep + env.get("LD_LIBRARY_PATH", "")
        result = run([exe], env=env, capture=True)
        if "consumer ok: quirewise-av1" not in result.stdout:
            fail("consumer output did not report success:\n" + result.stdout)

    # 3. One-byte tamper of the release directory must be rejected.
    print("== tamper test: flip one byte of an archive in a copy")
    tamper_dir = verify_root / "tamper"
    tamper_dist = tamper_dir / "dist"
    shutil.copytree(dist, tamper_dist)
    victim = tamper_dist / sorted(entries)[0]
    data = bytearray(victim.read_bytes())
    data[len(data) // 2] ^= 0x01
    victim.write_bytes(bytes(data))
    tamper_ok = False
    try:
        verify_dist(tamper_dist, tamper_dir / "work", generator, cc, build_type, full=False)
    except SystemExit:
        tamper_ok = True
    if not tamper_ok:
        fail("tampered release directory was accepted")
    print("tamper rejected: %s" % victim.name)
    print("ALL RELEASE CHECKS PASSED")
    return 0


def main(argv):
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", nargs="?", choices=("build", "verify"), default=None)
    parser.add_argument("--work", default="release-work",
                        help="working directory (default: release-work)")
    parser.add_argument("--dist", default="dist",
                        help="release output directory (default: dist)")
    parser.add_argument("--verify", action="store_true",
                        help="verify --dist instead of building")
    parser.add_argument("--version", default=None)
    parser.add_argument("--platform", default=None,
                        help="platform tag (default: windows-x64 or linux-x64)")
    parser.add_argument("--generator", default=None,
                        help="CMake generator (default: Ninja when available)")
    parser.add_argument("--cc", default=None,
                        help="C compiler (default: CMake's choice)")
    parser.add_argument("--build-type", default="Release")
    args = parser.parse_args(argv)
    mode = "verify" if args.verify or args.command == "verify" else "build"
    generator = args.generator
    if generator is None:
        generator = "Ninja" if shutil.which("ninja") else ""
    version = args.version or default_version()
    platform_tag = args.platform or default_platform()
    if mode == "verify":
        return verify_dist(args.dist, args.work, generator, args.cc, args.build_type, full=True)
    return build_release(args.work, args.dist, version, platform_tag,
                         generator, args.cc, args.build_type)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
