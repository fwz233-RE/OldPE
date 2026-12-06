import json
import os
import sys
import wave
import zipfile

LIB_SOUND_OFFSETS = {
    "fuse": 0x002E2650 - 0x1000,
    "eat3": 0x0031F5AA - 0x1000,
    "eat2": 0x00325584 - 0x1000,
    "eat1": 0x0032B55E - 0x1000,
    "creeperdeath": 0x00331538 - 0x1000,
    "creeper4": 0x0034B92E - 0x1000,
    "creeper3": 0x00356AF2 - 0x1000,
    "creeper2": 0x003609E6 - 0x1000,
    "creeper1": 0x0036B136 - 0x1000,
    "spiderdeath": 0x0037502A - 0x1000,
    "spider4": 0x003929F6 - 0x1000,
    "spider3": 0x0039A340 - 0x1000,
    "spider2": 0x003A5926 - 0x1000,
    "spider1": 0x003B0F0C - 0x1000,
    "skeletonhurt4": 0x003C018E - 0x1000,
    "skeletonhurt3": 0x003CBB80 - 0x1000,
    "skeletonhurt2": 0x003D6732 - 0x1000,
    "skeletonhurt1": 0x003E0DF8 - 0x1000,
    "skeletondeath": 0x003EB57E - 0x1000,
    "skeleton3": 0x003F80BC - 0x1000,
    "skeleton2": 0x0040434C - 0x1000,
    "skeleton1": 0x004121A4 - 0x1000,
    "fallsmall": 0x0041FFFC - 0x1000,
    "fallbig2": 0x0042B268 - 0x1000,
    "fallbig1": 0x00437968 - 0x1000,
    "bowhit4": 0x00448BDC - 0x1000,
    "bowhit3": 0x0045E474 - 0x1000,
    "bowhit2": 0x0047175E - 0x1000,
    "bowhit1": 0x004819D4 - 0x1000,
    "bow": 0x004916E8 - 0x1000,
    "zpighurt2": 0x0049B3C4 - 0x1000,
    "zpighurt1": 0x004A7AFE - 0x1000,
    "zpigdeath": 0x004B5454 - 0x1000,
    "zpigangry4": 0x004D97C6 - 0x1000,
    "zpigangry3": 0x004FDB38 - 0x1000,
    "zpigangry2": 0x0051D63E - 0x1000,
    "zpigangry1": 0x00528250 - 0x1000,
    "zpig4": 0x005422CE - 0x1000,
    "zpig3": 0x00554490 - 0x1000,
    "zpig2": 0x0055F9B0 - 0x1000,
    "zpig1": 0x00583D22 - 0x1000,
    "zombiehurt2": 0x0059EFBC - 0x1000,
    "zombiehurt1": 0x005B4854 - 0x1000,
    "zombiedeath": 0x005C8B64 - 0x1000,
    "zombie3": 0x005D8DDA - 0x1000,
    "zombie2": 0x00606A0C - 0x1000,
    "zombie1": 0x006243D8 - 0x1000,
    "cowhurt3": 0x006448B4 - 0x1000,
    "cowhurt2": 0x0064F762 - 0x1000,
    "cowhurt1": 0x00659330 - 0x1000,
    "cow4": 0x00662EFE - 0x1000,
    "cow3": 0x00687842 - 0x1000,
    "cow2": 0x006B295A - 0x1000,
    "cow1": 0x006D015A - 0x1000,
    "chickenhurt2": 0x006ED95A - 0x1000,
    "chickenhurt1": 0x006F5A9E - 0x1000,
    "chicken3": 0x00701C7C - 0x1000,
    "chicken2": 0x0070C8D0 - 0x1000,
    "pigdeath": 0x0071CB46 - 0x1000,
    "pig3": 0x007280D8 - 0x1000,
    "pig2": 0x0073021C - 0x1000,
    "pig1": 0x0073E446 - 0x1000,
    "sheep3": 0x00745AC6 - 0x1000,
    "sheep2": 0x0075B35E - 0x1000,
    "sheep1": 0x0076E0E6 - 0x1000,
    "ignite": 0x0078397E - 0x1000,
    "fire": 0x0078CC60 - 0x1000,
    "burp": 0x007B3FB0 - 0x1000,
    "break": 0x007BB1AC - 0x1000,
    "glass3": 0x007C377C - 0x1000,
    "glass2": 0x007D25CA - 0x1000,
    "glass1": 0x007E1418 - 0x1000,
    "chestopen": 0x007F0266 - 0x1000,
    "chestclosed": 0x007FAEBA - 0x1000,
    "door_close": 0x00805B0E - 0x1000,
    "door_open": 0x0080E1B4 - 0x1000,
    "hurt": 0x00818E08 - 0x1000,
    "pop2": 0x0082DF80 - 0x1000,
    "pop": 0x008327F0 - 0x1000,
    "splash": 0x008363EC - 0x1000,
    "explode": 0x00841E70 - 0x1000,
    "click": 0x00854000 - 0x1000,
    "wood4": 0x008600C0 - 0x1000,
    "wood3": 0x0086AD14 - 0x1000,
    "wood2": 0x00875968 - 0x1000,
    "wood1": 0x008805BC - 0x1000,
    "stone4": 0x0088B210 - 0x1000,
    "stone3": 0x00895E64 - 0x1000,
    "stone2": 0x008A0AB8 - 0x1000,
    "stone1": 0x008AB70C - 0x1000,
    "sand4": 0x008B6360 - 0x1000,
    "sand3": 0x008BCF1C - 0x1000,
    "sand2": 0x008C3AD8 - 0x1000,
    "sand1": 0x008CA694 - 0x1000,
    "gravel4": 0x008D1250 - 0x1000,
    "gravel3": 0x008DBEA4 - 0x1000,
    "gravel2": 0x008E6AF8 - 0x1000,
    "gravel1": 0x008F174C - 0x1000,
    "grass4": 0x008FC3A0 - 0x1000,
    "grass3": 0x00906FF4 - 0x1000,
    "grass2": 0x00911C48 - 0x1000,
    "grass1": 0x0091C89C - 0x1000,
    "cloth4": 0x009274F0 - 0x1000,
    "cloth3": 0x0092BB1A - 0x1000,
    "cloth2": 0x00930144 - 0x1000,
    "cloth1": 0x0093476E - 0x1000,
}


def main():
    apk_path = sys.argv[1]
    out_dir = sys.argv[2]
    os.makedirs(out_dir, exist_ok=True)
    sounds_dir = os.path.join(out_dir, "sounds")
    os.makedirs(sounds_dir, exist_ok=True)

    manifest = []

    with zipfile.ZipFile(apk_path, "r") as z:
        # 1. Extract needed assets/ (skip iOS/AAC files not used by OpenAL desktop/web build)
        for name in z.namelist():
            if not name.startswith("assets/") or name.endswith("/"):
                continue
            if name.startswith("assets/app/") or name.startswith("assets/sound/"):
                continue
            dst = os.path.join(out_dir, name)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as f:
                f.write(z.read(name))
            manifest.append("/" + name)

        # 2. Extract 106 PCM sounds from libminecraftpe.so -> WAV
        so_bytes = z.read("lib/armeabi-v7a/libminecraftpe.so")
        for name, off in LIB_SOUND_OFFSETS.items():
            channels = int.from_bytes(so_bytes[off:off + 4], "little")
            bps = int.from_bytes(so_bytes[off + 4:off + 8], "little")
            rate = int.from_bytes(so_bytes[off + 8:off + 12], "little")
            frames = int.from_bytes(so_bytes[off + 12:off + 16], "little")
            pcm = so_bytes[off + 16:off + 16 + bps * channels * frames]
            wav_path = os.path.join(sounds_dir, f"{name}.wav")
            with wave.open(wav_path, "wb") as wf:
                wf.setparams((channels, bps, rate, 0, "NONE", "NONE"))
                wf.writeframes(pcm)
            manifest.append(f"/sounds/{name}.wav")

    manifest_path = os.path.join(out_dir, "manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f)
    print(f"Extracted {len(manifest)} files into {out_dir}")


if __name__ == "__main__":
    main()
