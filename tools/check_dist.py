"""Check the release archive made by the `dist` target for the platform this runs on.

Usage (repo root):  Windows: python -P tools/check_dist.py
                    Linux:   DEFBOX_BUILD=~/defbox110-build python3 tools/check_dist.py
DEFBOX_BUILD is the build tree the archive was made from (default: build).
Prints DIST OK and exits 0, or lists what's wrong and exits 1.
"""
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import zipfile

LINUX = sys.platform.startswith("linux")
version = re.search(r"project\(DefBox110 VERSION (\d+\.\d+\.\d+)", open("CMakeLists.txt", encoding="utf-8").read()).group(1)
name = f"DefBox110-{version}-{'linux-x64' if LINUX else 'win64'}"
apath = os.path.join("dist", name + (".tar.gz" if LINUX else ".zip"))
build = os.path.expanduser(os.environ.get("DEFBOX_BUILD", "build"))
if LINUX:
    app, vst_bin = "Def Box 110", "Def Box 110.vst3/Contents/x86_64-linux/Def Box 110.so"
    platform_files = (app, vst_bin)
    # The C++ runtime is linked in (-static-libstdc++), so the plugin can't clash with a DAW's own copy.
    runtime_libs = (b"libstdc++.so.6",)
else:
    app, vst_bin = "Def Box 110.exe", "Def Box 110.vst3/Contents/x86_64-win/Def Box 110.vst3"
    platform_files = (app, vst_bin, "Def Box 110.vst3/Plugin.ico", "Def Box 110.vst3/desktop.ini")
    # Static CRT, so it runs without the Visual C++ Redistributable.
    runtime_libs = (b"vcruntime140.dll", b"vcruntime140_1.dll", b"msvcp140.dll")
expected = {f"{name}/{p}" for p in platform_files + (
    "Def Box 110.vst3/Contents/Resources/moduleinfo.json",
    "README.md",
    "LICENSE",
    "docs/images/panel.png",
    "licenses/D-DIN-OFL.txt",
    "licenses/THIRD-PARTY.txt",
)}
# Third-party code JUCE compiles into the app and plugin (see tools/third_party_notices.py).
THIRD_PARTY = ("zlib", "HarfBuzz", "SheenBidi", "LunaSVG", "PlutoVG", "libpng", "jpeglib", "libwebp",
               "FLAC", "libogg", "libvorbis", "Opus", "opusfile", "libopusenc", "VST3 SDK")
problems = []

if not os.path.exists(apath):
    problems.append(f"archive missing: {apath}")
else:
    if LINUX:
        with tarfile.open(apath) as t:
            members = {m.name: m for m in t.getmembers() if m.isfile()}
            contents = {n: t.extractfile(m).read() for n, m in members.items()}
            # Modes as a user unpacking it would get them (root keeps them as-is): nothing writable by
            # group/other, and only the two binaries executable.
            for m in t.getmembers():
                if m.mode & 0o022:
                    problems.append(f"{m.name} is group/other-writable ({oct(m.mode)})")
                if m.isfile() and bool(m.mode & 0o111) != (m.name in (f"{name}/{app}", f"{name}/{vst_bin}")):
                    problems.append(f"{m.name} has the wrong execute bit ({oct(m.mode)})")
    else:
        with zipfile.ZipFile(apath) as z:
            contents = {n: z.read(n) for n in z.namelist() if not n.endswith("/")}
    files = set(contents)
    for n in sorted(expected - files):
        problems.append(f"missing from archive: {n}")
    for n in sorted(files - expected):
        problems.append(f"unexpected in archive: {n}")
    built = os.path.join(build, "DefBox110_artefacts", "Release", "Standalone", app)
    if f"{name}/{app}" in files and open(built, "rb").read() != contents[f"{name}/{app}"]:
        problems.append(f"archived app differs from the current Release build in {build}")
    notices = f"{name}/licenses/THIRD-PARTY.txt"
    if notices in files:
        text = contents[notices].decode("utf-8")
        for pkg in THIRD_PARTY:
            if f"== {pkg} " not in text:
                problems.append(f"THIRD-PARTY.txt has no section for {pkg}")
    readme = f"{name}/README.md"
    if readme in files:  # every relative link in the README must work inside the archive too
        for link in re.findall(r"\]\(([^)#]+)\)", contents[readme].decode("utf-8")):
            if not link.startswith("http") and f"{name}/{link}" not in files:
                problems.append(f"README link broken inside the archive: {link}")
    for n in (f"{name}/{app}", f"{name}/{vst_bin}"):
        if n in files:
            data = contents[n].lower()
            for lib in runtime_libs:
                if lib in data:
                    problems.append(f"{n.split('/')[-1]} needs {lib.decode()} (install-dependent C++ runtime)")
ignored = subprocess.run(["git", "-c", "safe.directory=*", "check-ignore", "-q", apath.replace(os.sep, "/")])
if ignored.returncode != 0:
    problems.append("dist/ is not git-ignored")

if LINUX and not problems:
    # The plugin may export only its VST3 entry points; anything else (the built-in C++ runtime, WebP)
    # could be bound to the DAW's own copies instead of ours.
    with tempfile.NamedTemporaryFile(suffix=".so", delete=False) as f:
        f.write(contents[f"{name}/{vst_bin}"])
    nm = subprocess.run(["nm", "-D", "--defined-only", f.name], capture_output=True, text=True).stdout.split()
    os.unlink(f.name)
    extra = sorted({w for w in nm[2::3]} - {"GetPluginFactory", "ModuleEntry", "ModuleExit"})
    if extra:
        problems.append(f"plugin exports {len(extra)} symbols besides its entry points, e.g. {extra[:3]}")
    # JACK support is compiled in (JUCE loads libjack at runtime when it's installed).
    if b"libjack.so" not in contents[f"{name}/{app}"]:
        problems.append("app has no JACK support (JUCE_JACK is off)")

for p in problems:
    print("FAIL", p)
print("DIST OK" if not problems else f"{len(problems)} PROBLEM(S)")
sys.exit(1 if problems else 0)
