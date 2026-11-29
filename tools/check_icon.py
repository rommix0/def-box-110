"""Check the built app icon. Usage (from the repo root): python -P tools/check_icon.py [build_dir]

Prints ICON OK and exits 0, or lists what's wrong and exits 1. Also writes
<build>/renders/icon_sizes.png (every frame of the .ico, side by side) to look at.
"""
import os
import sys
from PIL import Image, ImageChops, ImageStat

build = sys.argv[1] if len(sys.argv) > 1 else "build"
ico = os.path.join(build, "DefBox110_artefacts", "JuceLibraryCode", "icon.ico")
vst_ico = os.path.join(build, "DefBox110_artefacts", "Release", "VST3", "Def Box 110.vst3", "Plugin.ico")
problems = []


def frame(path, size):
    im = Image.open(path)
    im.size = (size, size)  # pick that frame of the .ico
    return im.convert("RGBA")


def blue_share(im):  # the keys' sky blue
    b = im.tobytes()  # RGBA
    px = [b[i:i + 4] for i in range(0, len(b), 4)]
    return sum(1 for r, g, bl, a in px if a > 128 and r < 130 and 110 < g < 200 and bl > 170 and bl - r > 70) / len(px)


if not os.path.exists(ico):
    problems.append("icon.ico missing (is ICON_BIG/ICON_SMALL set?)")
else:
    sizes = Image.open(ico).info.get("sizes", set())
    for s in (16, 32, 48, 256):
        if (s, s) not in sizes:
            problems.append(f"icon.ico has no {s} px frame")
    if not os.path.exists(vst_ico):
        problems.append("VST3 bundle has no Plugin.ico")
    elif open(vst_ico, "rb").read() != open(ico, "rb").read():
        problems.append("VST3 Plugin.ico differs from the app's icon.ico")
    # Explorer reads a folder's desktop.ini only when the folder and the ini carry the System flag.
    installed = os.path.join(os.environ.get("ProgramW6432", r"C:\Program Files"), "Common Files", "VST3", "Def Box 110.vst3")
    if os.name == "nt" and os.path.isdir(installed):
        for p in (installed, os.path.join(installed, "desktop.ini")):
            if not os.path.exists(p) or not os.stat(p).st_file_attributes & 0x4:  # FILE_ATTRIBUTE_SYSTEM
                problems.append(f"installed VST3: {os.path.basename(p)} lacks the System flag, so Explorer shows no icon")
    if not problems:
        f16, f256 = frame(ico, 16), frame(ico, 256)
        shrunk = f256.resize((16, 16), Image.LANCZOS)
        diff = sum(ImageStat.Stat(ImageChops.difference(f16, shrunk).convert("L")).mean)
        share = blue_share(f16)
        print(f"16 px frame: differs from the shrunk 256 px frame by {diff:.1f}/255, blue share {share:.0%} (shrunk {blue_share(shrunk):.0%})")
        # The bold small drawing keeps a solid two-pixel blue rule and solid blue keys at 16 px (14% blue);
        # the detailed one shrinks the rule to a hairline and blurs the keys (6%).
        if share < 0.10 or diff < 8:
            problems.append("16 px frame looks like the big drawing shrunk, not icon_small.svg")
        frames = [frame(ico, s) for s in (256, 48, 32, 16)]
        sheet = Image.new("RGBA", (sum(f.size[0] for f in frames) + 20 * 5, 296), (0xf3, 0xf3, 0xf3, 255))
        x = 20
        for f in frames:
            sheet.paste(f, (x, 20 + (256 - f.size[1]) // 2), f)
            x += f.size[0] + 20
        os.makedirs(os.path.join(build, "renders"), exist_ok=True)
        sheet.save(os.path.join(build, "renders", "icon_sizes.png"))

for p in problems:
    print("FAIL", p)
print("ICON OK" if not problems else f"{len(problems)} PROBLEM(S)")
sys.exit(1 if problems else 0)
