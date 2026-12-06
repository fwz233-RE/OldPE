"""Helper for build_vr_apk.ps1: stages APK assets, draws the launcher icon, injects native libs."""
import hashlib
import os
import shutil
import struct
import sys
import zlib
import zipfile
import random


def stage_assets(public_dir, out_dir):
    dst_root = os.path.join(out_dir, "oldpe")
    if os.path.isdir(dst_root):
        shutil.rmtree(dst_root)
    files = []
    h = hashlib.sha1()
    for sub in ("assets", "sounds"):
        src = os.path.join(public_dir, sub)
        for root, _dirs, names in os.walk(src):
            for n in sorted(names):
                full = os.path.join(root, n)
                rel = os.path.relpath(full, public_dir).replace("\\", "/")
                dst = os.path.join(dst_root, rel)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copyfile(full, dst)
                files.append(rel)
                with open(full, "rb") as f:
                    h.update(rel.encode())
                    h.update(f.read())
    files.sort()
    with open(os.path.join(dst_root, "manifest.txt"), "w", newline="\n") as f:
        f.write(h.hexdigest()[:16] + "\n")
        for rel in files:
            f.write(rel + "\n")
    print("staged %d asset files" % len(files))


def write_png(path, w, h, rgba_rows):
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + bytes(row) for row in rgba_rows)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(png)


def make_icon(res_dir):
    # 16x16 pixel-art grass block with a small "VR" visor stripe, scaled up (MCPE pixel style).
    rnd = random.Random(233)
    px = [[None] * 16 for _ in range(16)]
    for y in range(16):
        for x in range(16):
            if y < 4 or (y == 4 and rnd.random() < 0.6):
                g = rnd.choice([(89, 166, 52), (102, 181, 61), (74, 140, 43), (95, 172, 56)])
                px[y][x] = g
            else:
                d = rnd.choice([(134, 96, 67), (121, 85, 58), (150, 108, 74), (104, 74, 50)])
                if rnd.random() < 0.08:
                    d = (125, 125, 125)
                px[y][x] = d
    # VR visor band
    for x in range(3, 13):
        for y in (8, 9, 10):
            px[y][x] = (24, 24, 32)
    for x in (5, 6, 9, 10):
        px[9][x] = (90, 200, 255)
    for density, size in (("mdpi", 48), ("hdpi", 72), ("xhdpi", 96), ("xxhdpi", 144), ("xxxhdpi", 192)):
        scale = size / 16.0
        rows = []
        for yy in range(size):
            row = []
            for xx in range(size):
                c = px[int(yy / scale)][int(xx / scale)]
                row += [c[0], c[1], c[2], 255]
            rows.append(row)
        write_png(os.path.join(res_dir, "mipmap-" + density, "ic_launcher.png"), size, size, rows)


def add_libs(apk, abi, libs, dex_path=None):
    # Rewrite the whole archive (instead of appending) so every local header matches the central
    # directory; zipalign/PackageManager are strict about that.
    tmp = apk + ".tmp"
    with zipfile.ZipFile(apk, "r") as src, zipfile.ZipFile(tmp, "w") as dst:
        for info in src.infolist():
            if info.filename == "classes.dex" and dex_path:
                continue
            data = src.read(info.filename)
            ct = zipfile.ZIP_STORED if (info.compress_type == zipfile.ZIP_STORED or info.filename == "resources.arsc") else zipfile.ZIP_DEFLATED
            zi = zipfile.ZipInfo(info.filename, date_time=(2026, 1, 1, 0, 0, 0))
            zi.compress_type = ct
            zi.external_attr = 0o644 << 16
            dst.writestr(zi, data)
        if dex_path and os.path.isfile(dex_path):
            zi = zipfile.ZipInfo("classes.dex", date_time=(2026, 1, 1, 0, 0, 0))
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o644 << 16
            with open(dex_path, "rb") as f:
                dst.writestr(zi, f.read())
            print("added classes.dex")
        for src_path in libs:
            name = "lib/" + abi + "/" + os.path.basename(src_path)
            zi = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
            zi.compress_type = zipfile.ZIP_DEFLATED
            zi.external_attr = 0o755 << 16
            with open(src_path, "rb") as f:
                dst.writestr(zi, f.read())
    os.replace(tmp, apk)
    print("added %d native libs" % len(libs))


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "assets":
        stage_assets(sys.argv[2], sys.argv[3])
    elif cmd == "icon":
        make_icon(sys.argv[2])
    elif cmd == "libs":
        args = sys.argv[4:]
        dex = None
        if len(args) >= 2 and args[0] == "--dex":
            dex = args[1]
            args = args[2:]
        add_libs(sys.argv[2], sys.argv[3], args, dex_path=dex)
    else:
        raise SystemExit("unknown command " + cmd)
