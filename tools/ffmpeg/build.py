#!/usr/bin/env python3
"""Build the small Windows ffmpeg.exe that CameraTools' Render video feeds frames to, on macOS.

It reads raw frames from a pipe and writes H.264 in MP4, and nothing else: x264 for the encoder, swscale for the
conversion from the back buffer's RGB to 4:2:0, and the rawvideo demuxer, the mp4 muxer and the pipe and file protocols.
The toolchain is llvm-mingw with UCRT, and NASM for x264's and swscale's assembly; both are downloaded into the toolchain
folder. Every download is pinned by its SHA-256.

The result is GPL, because x264 is, so the output folder gets the licenses and a SOURCES.txt naming the exact sources.

    python3 tools/ffmpeg/build.py --work <scratch folder> --toolchain <toolchain folder> --out-dir <folder>
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import tarfile
import urllib.request
from pathlib import Path

LLVM_MINGW = ("llvm-mingw-20261202-ucrt-macos-universal",
              "https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/llvm-mingw-20261202-ucrt-macos-universal.tar.xz",
              "cbf33e0d169989c45f250c01e22f6db85471def1c53474a9b408419de2f2e4fa")
NASM = ("nasm-3.02", "https://www.nasm.us/pub/nasm/releasebuilds/3.02/nasm-3.02.tar.xz",
        "87336eba53b4acfe917424ab5d500d2b0054d9f5148d35c2273ccf2cfb712f0d")
X264_COMMIT = "b35605ace3ddf7c1a5d67a2eb553f034aef41d55"
X264 = (f"x264-{X264_COMMIT}", f"https://code.videolan.org/videolan/x264/-/archive/{X264_COMMIT}/x264-{X264_COMMIT}.tar.bz2",
        "6eeb82934e69fd51e043bd8c5b0d152839638d1ce7aa4eea65a3fedcf83ff224")
FFMPEG = ("ffmpeg-9.1", "https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz",
          "1a4d394ae63d190a526cd052eb4415c156b5c5e2df37efab41a7de0b8fde2433")

HOST = "x86_64-w64-mingw32"
# The llvm-mingw sysroots of the other targets, which this build never uses: about 1 GB of the extracted toolchain.
UNUSED_SYSROOTS = ("aarch64-w64-mingw32", "armv7-w64-mingw32", "i686-w64-mingw32", "arm64ec-w64-mingw32")

FFMPEG_CONFIGURE = [
    "--enable-cross-compile", "--target-os=mingw32", "--arch=x86_64", f"--cross-prefix={HOST}-",
    "--disable-everything", "--disable-autodetect", "--disable-network", "--disable-doc", "--disable-debug",
    "--disable-ffplay", "--disable-ffprobe", "--disable-avdevice", "--enable-small", "--enable-w32threads",
    "--enable-gpl", "--enable-libx264", "--enable-encoder=libx264", "--enable-muxer=mp4",
    "--enable-demuxer=rawvideo", "--enable-decoder=rawvideo", "--enable-protocol=pipe,file,fd",
    "--enable-filter=crop,scale,format,null", "--enable-swscale", "--enable-x86asm",
    "--pkg-config=pkg-config", "--pkg-config-flags=--static", "--extra-ldflags=-static",
]


def fetch(work: Path, source) -> Path:
    name, url, digest = source
    archive = work / "downloads" / url.rsplit("/", 1)[1]
    if not archive.exists():
        archive.parent.mkdir(parents=True, exist_ok=True)
        print(f"Downloading {url}")
        with urllib.request.urlopen(url) as response, open(f"{archive}.part", "wb") as out:
            shutil.copyfileobj(response, out)
        os.replace(f"{archive}.part", archive)
    got = hashlib.sha256(archive.read_bytes()).hexdigest()
    if got != digest:
        raise SystemExit(f"{archive} has SHA-256 {got}, expected {digest}. Delete it to download it again.")
    return archive


def extract(archive: Path, into: Path, name: str) -> Path:
    folder = into / name
    if not folder.exists():
        into.mkdir(parents=True, exist_ok=True)
        with tarfile.open(archive) as tar:
            tar.extractall(into, filter="tar")
    return folder


def run(command, cwd: Path, env):
    print("+", " ".join(str(part) for part in command))
    subprocess.run([str(part) for part in command], cwd=cwd, env=env, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--work", type=Path, required=True, help="downloads, sources and build folders")
    parser.add_argument("--toolchain", type=Path, required=True, help="where llvm-mingw and NASM are kept")
    parser.add_argument("--out-dir", type=Path, required=True, help="gets ffmpeg.exe, its licenses and SOURCES.txt")
    args = parser.parse_args()
    work, toolchain, out_dir = args.work.resolve(), args.toolchain.resolve(), args.out_dir.resolve()
    jobs = str(os.cpu_count() or 4)

    mingw = extract(fetch(work, LLVM_MINGW), toolchain, LLVM_MINGW[0])
    for sysroot in UNUSED_SYSROOTS:
        shutil.rmtree(mingw / sysroot, ignore_errors=True)

    nasm = toolchain / "nasm/bin/nasm"
    if not nasm.exists():
        source = extract(fetch(work, NASM), work / "src", NASM[0])
        run(["./configure", f"--prefix={toolchain / 'nasm'}"], source, None)
        run(["make", "-j", jobs, "nasm"], source, None)
        nasm.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source / "nasm", nasm)

    env = dict(os.environ, PATH=f"{mingw / 'bin'}:{nasm.parent}:{os.environ['PATH']}")
    prefix = work / "prefix"
    env["PKG_CONFIG_LIBDIR"] = str(prefix / "lib/pkgconfig")
    env.pop("PKG_CONFIG_PATH", None)

    if not (prefix / "lib/libx264.a").exists():
        source = extract(fetch(work, X264), work / "src", X264[0])
        run(["./configure", f"--host={HOST}", f"--cross-prefix={HOST}-", f"--prefix={prefix}", "--enable-static",
             "--disable-cli", "--disable-opencl", "--bit-depth=8", "--chroma-format=420", "--disable-avs", "--disable-swscale",
             "--disable-lavf", "--disable-ffms", "--disable-gpac", "--disable-lsmash"], source, env)
        run(["make", "-j", jobs], source, env)
        run(["make", "install-lib-static"], source, env)

    source = extract(fetch(work, FFMPEG), work / "src", FFMPEG[0])
    build = work / "ffmpeg-build"
    shutil.rmtree(build, ignore_errors=True)
    build.mkdir(parents=True)
    # ffmpeg.exe keeps its configure options as text, so these paths are relative, to keep the build machine's out of it.
    run([source / "configure", *FFMPEG_CONFIGURE, f"--extra-cflags=-I{os.path.relpath(prefix / 'include', build)}",
         f"--extra-ldflags=-L{os.path.relpath(prefix / 'lib', build)}"], build, env)
    run(["make", "-j", jobs, "ffmpeg.exe"], build, env)

    out_dir.mkdir(parents=True, exist_ok=True)
    run([mingw / "bin" / "llvm-strip", "-o", out_dir / "ffmpeg.exe", build / "ffmpeg.exe"], build, env)
    shutil.copy2(source / "COPYING.GPLv2", out_dir / "ffmpeg-COPYING.GPLv2.txt")
    (out_dir / "ffmpeg-SOURCES.txt").write_text(
        "ffmpeg.exe is FFmpeg with x264, under the GNU GPL version 2 or later (ffmpeg-COPYING.GPLv2.txt).\n"
        "It was built from these sources, unchanged, by CameraTools' tools/ffmpeg/build.py:\n\n"
        f"FFmpeg {FFMPEG[0].removeprefix('ffmpeg-')}: {FFMPEG[1]} (SHA-256 {FFMPEG[2]})\n"
        f"x264 {X264_COMMIT}: https://code.videolan.org/videolan/x264/-/tree/{X264_COMMIT}\n"
        f"Toolchain: {LLVM_MINGW[1]}\n\n"
        "FFmpeg configure options:\n" + " ".join(FFMPEG_CONFIGURE) + "\n")
    size = (out_dir / "ffmpeg.exe").stat().st_size
    print(f"Wrote {out_dir / 'ffmpeg.exe'} ({size / 2**20:.1f} MiB)")


if __name__ == "__main__":
    main()
