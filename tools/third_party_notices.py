"""Write licenses/THIRD-PARTY.txt: the notices for third-party code JUCE compiles into Def Box 110.

Usage (repo root, after a configure has fetched JUCE): python -P tools/third_party_notices.py
Re-run it when the JUCE version changes and commit the result. The list below is what our build links:
juce_audio_utils and its dependencies, plus the VST3 and Standalone plugin clients, with JUCE's
default options (FLAC, Ogg Vorbis, Opus, PNG, JPEG and WebP on; ASIO, LV2 hosting, AAX and AU off).
Names, versions and licences come from JUCE's SBOM (JUCE.spdx.json).
"""
import json
import os

JUCE = os.environ.get("JUCE_SRC", os.path.join("build", "_deps", "juce-src"))  # JUCE_SRC: a JUCE checkout used via FETCHCONTENT_SOURCE_DIR_JUCE
M = os.path.join(JUCE, "modules")
LICENCE_FILES = {  # SBOM package name -> licence file under modules/
    "zlib": "juce_core/zip/zlib/LICENSE",
    "HarfBuzz": "juce_graphics/fonts/harfbuzz/COPYING",
    "SheenBidi": "juce_graphics/unicode/sheenbidi/LICENSE",
    "LunaSVG": "juce_graphics/drawables/lunasvg/LICENSE",
    "PlutoVG": "juce_graphics/drawables/lunasvg/plutovg/LICENSE",
    "libpng": "juce_graphics/image_formats/pnglib/LICENSE",
    "jpeglib": "juce_graphics/image_formats/jpglib/README",
    "libwebp": "juce_graphics/image_formats/libwebp/COPYING",
    "FLAC": "juce_audio_formats/codecs/flac/Flac Licence.txt",
    "libogg": "juce_audio_formats/codecs/ogg/COPYING",
    "libvorbis": "juce_audio_formats/codecs/vorbis/COPYING",
    "Opus": "juce_audio_formats/codecs/opus/opus/COPYING",
    "opusfile": "juce_audio_formats/codecs/opus/opusfile/COPYING",
    "libopusenc": "juce_audio_formats/codecs/opus/libopusenc/COPYING",
    "VST3 SDK": "juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt",
}

sbom = json.load(open(os.path.join(JUCE, "JUCE.spdx.json"), encoding="utf-8"))
pkgs = {p["name"]: p for p in sbom["packages"]}
out = [
    "Third-party software in Def Box 110",
    "==================================",
    "",
    f"Def Box 110 is built with the JUCE framework {pkgs['JUCE']['versionInfo']} (AGPLv3). JUCE compiles the",
    "following third-party code into the app and the plugin. Each is listed with its version, its",
    "licence and the licence text as shipped in JUCE's source tree.",
    "",
]
for name, rel in LICENCE_FILES.items():
    p = pkgs[name]
    text = open(os.path.join(M, rel), encoding="utf-8", errors="replace").read().strip()
    out += [f"== {name} {p['versionInfo']} ({p['licenseConcluded']}) ==", f"Home: {p['downloadLocation']}", "", text, "", ""]

os.makedirs("licenses", exist_ok=True)
with open(os.path.join("licenses", "THIRD-PARTY.txt"), "w", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(out).rstrip() + "\n")
print(f"wrote licenses/THIRD-PARTY.txt ({len(LICENCE_FILES)} packages)")
