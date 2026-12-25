#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2026 Harm van den Brink
"""Makes t190_fonts.h and t190_emoji.h for the T190 colour screen. Run it with assets.sh.

usage: make_assets.py <cache folder> <output folder>
The fonts are downloaded to the cache folder when they are not there yet, and checked against a fixed SHA-256.

Fonts: Inter (OFL). Glyphs are stored with 16 levels of anti-aliasing. The small sizes are drawn at
several horizontal sub-pixel positions ("phases"), which keeps the letter spacing even on a small screen.
Emoji: Noto Color Emoji (OFL), scaled from 128 px, as a 4-bit alpha mask plus RGB565 colours.
"""
import hashlib
import io
import sys
import unicodedata
import urllib.request
import zipfile
from pathlib import Path

import freetype as ft
import numpy as np
import uharfbuzz as hb
from fontTools.ttLib import TTFont
from PIL import Image

SRC, OUT = Path(sys.argv[1]), Path(sys.argv[2])

# ---------------------------------------------------------------- downloads

INTER = (
    "Inter-4.1.zip",
    "https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip",
    "9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e",
)
NOTO = (
    "NotoColorEmoji.ttf",  # tag v2026-09-24-unicode18_0
    "https://raw.githubusercontent.com/googlefonts/noto-emoji/e20cbc2bbec1926686be9f9bee7d1d2cfa1fea0e/2D/fonts/NotoColorEmoji.ttf",
    "15671215ab769fdc7162a045d56fd7d7e477c51b04e6b3c761d914d8fdd6cc44",
)


def fetch(source):
    name, url, sha256 = source
    path = SRC / name
    if not path.exists():
        print("downloading", url)
        with urllib.request.urlopen(url, timeout=120) as r:
            path.write_bytes(r.read())
    if hashlib.sha256(path.read_bytes()).hexdigest() != sha256:
        sys.exit(f"{path} is not the expected file, remove it and try again")
    return path


def fetch_inter():
    with zipfile.ZipFile(fetch(INTER)) as z:
        for file in {f[1] for f in FONTS}:
            (SRC / f"{file}.ttf").write_bytes(z.read(f"extras/ttf/{file}.ttf"))


# ---------------------------------------------------------------- fonts

# name, file, em size in px, phases, rows above the baseline, line height, emoji size, emoji rows above the baseline
FONTS = [
    ("Small", "Inter-Medium", 13, 4, 12, 15, 15, 12),
    ("Body", "Inter-Medium", 16, 4, 16, 19, 18, 15),
    ("BodyBold", "Inter-Bold", 16, 4, 16, 19, 18, 15),
    ("Title", "Inter-Bold", 19, 2, 20, 24, 18, 16),
    ("Large", "Inter-Bold", 26, 2, 26, 32, 27, 23),
    ("Big", "InterDisplay-Bold", 36, 1, 34, 42, 36, 31),
]
LATIN_ONLY = {"Big"}  # used for numbers, so no Greek and Cyrillic
COVERAGE_GAMMA = 0.85  # below 1 makes thin light strokes on a dark screen a little stronger

CHARS = (
    list(range(0x20, 0x7F))
    + [c for c in range(0xA1, 0x180) if c != 0xAD]
    + [ord(c) for c in "ƒȘșȚțẀẁẂẃẄẅẞỲỳ"]
    + [c for c in range(0x384, 0x3CF)]                          # Greek
    + list(range(0x400, 0x460)) + [0x490, 0x491]                # Cyrillic
    + [ord(c) for c in "–—‘’‚“”„†‡•…‰′″‹›⁄‼ⁿ₂₹₺₽₿₩₴€№™Ω←↑→↓↔↕↖↗↘↙↩↪∂∆∑−√∞∫≈≠≤≥◊■□▪▲△▶▼▽◀◆◇○●★☆✓✗"]
    + [ord(c) for c in "⁰⁴⁵⁶⁷⁸⁹₀₁₃₄⅓⅔⅛⅜⅝⅞"]
)


def glyph(face, char, dx, up, down):
    """Coverage 0..15, left bearing and rows above the baseline. Hinting only moves things vertically."""
    face.set_transform(ft.Matrix(0x10000, 0, 0, 0x10000), ft.Vector(dx, 0))
    face.load_char(chr(char), ft.FT_LOAD_TARGET_LIGHT | ft.FT_LOAD_NO_BITMAP)
    face.glyph.render(ft.FT_RENDER_MODE_NORMAL)
    b = face.glyph.bitmap
    if not b.width or not b.rows:
        return np.zeros((0, 0), int), 0, 0
    a = np.array(b.buffer, float).reshape(b.rows, b.pitch)[:, : b.width] / 255
    left, top = face.glyph.bitmap_left, face.glyph.bitmap_top
    # A few glyphs (ring on a capital, comma below) are a row taller than the line: drop the emptiest row.
    while top > up:
        a = np.delete(a, int(np.argmin(a[: max(1, top - up + 4)].sum(axis=1))), axis=0)
        top -= 1
    while a.shape[0] - top > down:
        a = np.delete(a, top + int(np.argmin(a[top:].sum(axis=1))), axis=0)
    a = np.round(a**COVERAGE_GAMMA * 15).astype(int)
    rows, cols = np.flatnonzero(a.any(axis=1)), np.flatnonzero(a.any(axis=0))
    if not len(rows):
        return np.zeros((0, 0), int), 0, 0
    a = a[rows[0] : rows[-1] + 1, cols[0] : cols[-1] + 1]
    return a, left + int(cols[0]), top - int(rows[0])


def nibbles(values):
    v = [int(x) for x in values]
    if len(v) & 1:
        v.append(0)
    return bytes(v[i] << 4 | v[i + 1] for i in range(0, len(v), 2))


def kerning(path):
    """Kerning for every pair of printable ASCII, in 1/256 em."""
    face = hb.Face(hb.Blob.from_file_path(str(path)))
    font, upm = hb.Font(face), face.upem
    off = {"calt": False, "liga": False, "clig": False, "ccmp": False}

    def width(text, kern):
        buf = hb.Buffer()
        buf.add_str(text)
        buf.guess_segment_properties()
        hb.shape(font, buf, {**off, "kern": kern})
        return sum(p.x_advance for p in buf.glyph_positions)

    chars = [chr(c) for c in range(0x20, 0x7F)]
    table = []
    for a in chars:
        for b in chars:
            k = round((width(a + b, True) - width(a + b, False)) * 256 / upm)
            table.append(max(-127, min(127, k)))
    return table


def array(f, ctype, name, values, per_line=32):
    f.write(f"static const {ctype} {name}[] = {{\n")
    values = list(values)
    for i in range(0, len(values), per_line):
        f.write(",".join(str(v) for v in values[i : i + per_line]) + ",\n")
    f.write("};\n")


def make_fonts():
    fetch_inter()
    total = 0
    with open(OUT / "t190_fonts.h", "w", encoding="utf-8") as f:
        f.write(
            "// SPDX-License-Identifier: OFL-1.1\n"
            "// Made by t190/tools/make_assets.py, do not edit. Only for t190_text.cpp.\n"
            "// Inter, Copyright (c) 2016 The Inter Project Authors, SIL Open Font License 1.1 (t190/licenses).\n"
            "#pragma once\n#include <stdint.h>\n\nnamespace t190 {\nnamespace fontdata {\n\n"
            "// One drawn glyph: 4-bit coverage, rows top to bottom without padding, high nibble first.\n"
            "struct Bitmap { uint32_t offset; int8_t left, top; uint8_t w, h; };\n"
            "struct FontData {\n"
            "  const uint16_t* codes;    // sorted code points\n"
            "  const uint16_t* advance;  // per code point, 1/64 px\n"
            "  const Bitmap* bitmaps;    // per code point, then per phase\n"
            "  const uint8_t* bits;\n"
            "  const int8_t* kern;       // 95 x 95 printable ASCII, 1/256 em\n"
            "  uint16_t count;\n"
            "  uint8_t em, phases, baseline, height, capHeight, emojiSize, emojiAscent;\n"
            "};\n\n"
        )
        kern_names, structs, missing = {}, [], set()
        for name, file, em, phases, up, height, esize, eup in FONTS:
            path = SRC / f"{file}.ttf"
            if file not in kern_names:
                kern_names[file] = "kKern" + file.replace("-", "")
                array(f, "int8_t", kern_names[file], kerning(path), 95)
                total += 95 * 95
            face = ft.Face(str(path))
            face.set_pixel_sizes(0, em)
            wanted = [c for c in CHARS if not (name in LATIN_ONLY and 0x384 <= c < 0x492)]
            codes = sorted({c for c in wanted if face.get_char_index(c)})
            missing |= {c for c in wanted if unicodedata.name(chr(c), "")} - set(codes)
            advance, bitmaps, bits = [], [], bytearray()
            for c in codes:
                for p in range(phases):
                    a, left, top = glyph(face, c, p * 64 // phases, up, height - up)
                    bitmaps.append((len(bits), left, top, a.shape[1], a.shape[0]))
                    bits += nibbles(a.flatten())
                advance.append(round(face.glyph.linearHoriAdvance / 1024))
            cap = glyph(face, ord("H"), 0, up, height - up)[2]
            array(f, "uint16_t", f"k{name}Codes", codes)
            array(f, "uint16_t", f"k{name}Advance", advance)
            array(f, "Bitmap", f"k{name}Bitmaps", ["{%d,%d,%d,%d,%d}" % b for b in bitmaps], 12)
            array(f, "uint8_t", f"k{name}Bits", bits, 48)
            size = len(codes) * 4 + len(bitmaps) * 8 + len(bits)
            total += size
            print(f"font {name}: {em} px, {len(codes)} glyphs, {phases} phases, cap height {cap}, {size} bytes")
            structs.append(
                f"  {{k{name}Codes, k{name}Advance, k{name}Bitmaps, k{name}Bits, {kern_names[file]}, "
                f"{len(codes)}, {em}, {phases}, {up}, {height}, {cap}, {esize}, {eup}}},"
            )
        f.write("\n// In the order of enum class Font.\nstatic const FontData kFonts[] = {\n" + "\n".join(structs) + "\n};\n")

        # Base letter + combining mark -> one character (some phones send accents that way).
        known, pairs = set(CHARS), []
        for c in CHARS:
            d = unicodedata.decomposition(chr(c)).split()
            if len(d) == 2 and not d[0].startswith("<"):
                base, mark = int(d[0], 16), int(d[1], 16)
                if base in known and 0x300 <= mark < 0x370:
                    pairs.append((base, mark, c))
        f.write("\nstruct Compose { uint16_t base, mark, out; };\n")
        array(f, "Compose", "kCompose", ["{%d,%d,%d}" % p for p in sorted(pairs)], 16)
        total += 6 * len(pairs)
        f.write("\n}  // namespace fontdata\n}  // namespace t190\n")
    print(f"fonts total: {total} bytes; not in the font: {' '.join(chr(c) for c in sorted(missing)) or 'none'}")


# ---------------------------------------------------------------- emoji

SIZES = (15, 18)

# Every emoji of Emoji 17.0 that is a single character (and the keycaps), in the order of Unicode's emoji-test.txt, so that a
# message never has a box where the phone shows a picture.
EMOJI = """
😀 😃 😄 😁 😆 😅 🤣 😂 🙂 🙃 🫠 😉 😊 😇
🥰 😍 🤩 😘 😗 ☺️ 😚 😙 🥲
😋 😛 😜 🤪 😝 🤑
🤗 🤭 🫢 🫣 🤫 🤔 🫡
🤐 🤨 😐 😑 😶 🫥 😏 😒 🙄 😬 🤥 🫨
😌 😔 😪 🤤 😴 🫩
😷 🤒 🤕 🤢 🤮 🤧 🥵 🥶 🥴 😵 🤯
🤠 🥳 🥸
😎 🤓 🧐
😕 🫤 😟 🙁 ☹️ 😮 😯 😲 😳 🫪 🥺 🥹 😦 😧 😨 😰 😥 😢 😭 😱 😖 😣 😞 😓 😩 😫 🥱
😤 😡 😠 🤬 😈 👿 💀 ☠️
💩 🤡 👹 👺 👻 👽 👾 🤖
😺 😸 😹 😻 😼 😽 🙀 😿 😾
🙈 🙉 🙊
💌 💘 💝 💖 💗 💓 💞 💕 💟 ❣️ 💔 ❤️ 🩷 🧡 💛 💚 💙 🩵 💜 🤎 🖤 🩶 🤍
💋 💯 💢 🫯 💥 💫 💦 💨 🕳️ 💬 🗨️ 🗯️ 💭 💤
👋 🤚 🖐️ ✋ 🖖 🫱 🫲 🫳 🫴 🫷 🫸
👌 🤌 🤏 ✌️ 🤞 🫰 🤟 🤘 🤙
👈 👉 👆 🖕 👇 ☝️ 🫵
👍 👎 ✊ 👊 🤛 🤜
👏 🙌 🫶 👐 🤲 🤝 🙏
✍️ 💅 🤳
💪 🦾 🦿 🦵 🦶 👂 🦻 👃 🧠 🫀 🫁 🦷 🦴 👀 👁️ 👅 👄 🫦
👶 🧒 👦 👧 🧑 👱 👨 🧔 👩 🧓 👴 👵
🙍 🙎 🙅 🙆 💁 🙋 🧏 🙇 🤦 🤷
👮 🕵️ 💂 🥷 👷 🫅 🤴 👸 👳 👲 🧕 🤵 👰 🤰 🫃 🫄 🤱
👼 🎅 🤶 🦸 🦹 🧙 🧚 🧛 🧜 🧝 🧞 🧟 🧌 🫈
💆 💇 🚶 🧍 🧎 🏃 💃 🕺 🕴️ 👯 🧖 🧗
🤺 🏇 ⛷️ 🏂 🏌️ 🏄 🚣 🏊 ⛹️ 🏋️ 🚴 🚵 🤸 🤼 🤽 🤾 🤹
🧘 🛀 🛌
👭 👫 👬 💏 💑
🗣️ 👤 👥 🫂 👪 👣 🫆
🐵 🐒 🦍 🦧 🐶 🐕 🦮 🐩 🐺 🦊 🦝 🐱 🐈 🦁 🐯 🐅 🐆 🐴 🫎 🫏 🐎 🦄 🦓 🦌 🦬 🐮 🐂 🐃 🐄 🐷 🐖 🐗 🐽 🐏 🐑 🐐 🐪 🐫 🦙 🦒
🐘 🦣 🦏 🦛 🐭 🐁 🐀 🐹 🐰 🐇 🐿️ 🦫 🦔 🦇 🐻 🐨 🐼 🦥 🦦 🦨 🦘 🦡 🐾
🦃 🐔 🐓 🐣 🐤 🐥 🐦 🐧 🕊️ 🦅 🦆 🦢 🦉 🦤 🪶 🦩 🦚 🦜 🪽 🪿
🐸
🐊 🐢 🦎 🐍 🐲 🐉 🦕 🦖
🐳 🐋 🐬 🫍 🦭 🐟 🐠 🐡 🦈 🐙 🐚 🪸 🪼 🦀 🦞 🦐 🦑 🦪
🐌 🦋 🐛 🐜 🐝 🪲 🐞 🦗 🪳 🕷️ 🕸️ 🦂 🦟 🪰 🪱 🦠
💐 🌸 💮 🪷 🏵️ 🌹 🥀 🌺 🌻 🌼 🌷 🪻
🌱 🪴 🌲 🌳 🌴 🌵 🌾 🌿 ☘️ 🍀 🍁 🍂 🍃 🪹 🪺 🍄 🪾
🍇 🍈 🍉 🍊 🍋 🍌 🍍 🥭 🍎 🍏 🍐 🍑 🍒 🍓 🫐 🥝 🍅 🫒 🥥
🥑 🍆 🥔 🥕 🌽 🌶️ 🫑 🥒 🥬 🥦 🧄 🧅 🥜 🫘 🌰 🫚 🫛 🫜
🍞 🥐 🥖 🫓 🥨 🥯 🥞 🧇 🧀 🍖 🍗 🥩 🥓 🍔 🍟 🍕 🌭 🥪 🌮 🌯 🫔 🥙 🧆 🥚 🍳 🥘 🍲 🫕 🥣 🥗 🍿 🧈 🧂 🥫
🍱 🍘 🍙 🍚 🍛 🍜 🍝 🍠 🍢 🍣 🍤 🍥 🥮 🍡 🥟 🥠 🥡
🍦 🍧 🍨 🍩 🍪 🎂 🍰 🧁 🥧 🍫 🍬 🍭 🍮 🍯
🍼 🥛 ☕ 🫖 🍵 🍶 🍾 🍷 🍸 🍹 🍺 🍻 🥂 🥃 🫗 🥤 🧋 🧃 🧉 🧊
🥢 🍽️ 🍴 🥄 🔪 🫙 🏺
🌍 🌎 🌏 🌐 🗺️ 🗾 🧭
🏔️ ⛰️ 🛘 🌋 🗻 🏕️ 🏖️ 🏜️ 🏝️ 🏞️
🏟️ 🏛️ 🏗️ 🧱 🪨 🪵 🛖 🏘️ 🏚️ 🏠 🏡 🏢 🏣 🏤 🏥 🏦 🏨 🏩 🏪 🏫 🏬 🏭 🏯 🏰 💒 🗼 🗽
⛪ 🕌 🛕 🕍 ⛩️ 🕋
⛲ ⛺ 🌁 🌃 🏙️ 🌄 🌅 🌆 🌇 🌉 ♨️ 🎠 🛝 🎡 🎢 💈 🎪
🚂 🚃 🚄 🚅 🚆 🚇 🚈 🚉 🚊 🚝 🚞 🚋 🚌 🚍 🚎 🚐 🚑 🚒 🚓 🚔 🚕 🚖 🚗 🚘 🚙 🛻 🚚 🚛 🚜 🏎️ 🏍️ 🛵 🦽 🦼 🛺 🚲 🛴 🛹 🛼 🚏
🛣️ 🛤️ 🛢️ ⛽ 🛞 🚨 🚥 🚦 🛑 🚧
⚓ 🛟 ⛵ 🛶 🚤 🛳️ ⛴️ 🛥️ 🚢
✈️ 🛩️ 🛫 🛬 🪂 💺 🚁 🚟 🚠 🚡 🛰️ 🚀 🛸
🛎️ 🧳
⌛ ⏳ ⌚ ⏰ ⏱️ ⏲️ 🕰️ 🕛 🕧 🕐 🕜 🕑 🕝 🕒 🕞 🕓 🕟 🕔 🕠 🕕 🕡 🕖 🕢 🕗 🕣 🕘 🕤 🕙 🕥 🕚 🕦
🌑 🌒 🌓 🌔 🌕 🌖 🌗 🌘 🌙 🌚 🌛 🌜 🌡️ ☀️ 🌝 🌞 🪐 ⭐ 🌟 🌠 🌌 ☁️ ⛅ ⛈️ 🌤️ 🌥️ 🌦️ 🌧️ 🌨️ 🌩️ 🌪️ 🌫️ 🌬️ 🌀 🌈 🌂 ☂️ ☔ ⛱️ ⚡
❄️ ☃️ ⛄ ☄️ 🔥 💧 🌊
🎃 🎄 🎆 🎇 🧨 ✨ 🎈 🎉 🎊 🎋 🎍 🎎 🎏 🎐 🎑 🧧 🎀 🎁 🎗️ 🎟️ 🎫
🎖️ 🏆 🏅 🥇 🥈 🥉
⚽ ⚾ 🥎 🏀 🏐 🏈 🏉 🎾 🥏 🎳 🏏 🏑 🏒 🥍 🏓 🏸 🥊 🥋 🥅 ⛳ ⛸️ 🎣 🤿 🎽 🎿 🛷 🥌
🎯 🪀 🪁 🔫 🎱 🔮 🪄 🎮 🕹️ 🎰 🎲 🧩 🧸 🪅 🪩 🪆 ♠️ ♥️ ♦️ ♣️ ♟️ 🃏 🀄 🎴
🎭 🖼️ 🎨 🧵 🪡 🧶 🪢
👓 🕶️ 🥽 🥼 🦺 👔 👕 👖 🧣 🧤 🧥 🧦 👗 👘 🥻 🩱 🩲 🩳 👙 👚 🪭 👛 👜 👝 🛍️ 🎒 🩴 👞 👟 🥾 🥿 👠 👡 🩰 👢 🪮 👑 👒 🎩 🎓
🧢 🪖 ⛑️ 📿 💄 💍 💎
🔇 🔈 🔉 🔊 📢 📣 📯 🔔 🔕
🎼 🎵 🎶 🎙️ 🎚️ 🎛️ 🎤 🎧 📻
🎷 🎺 🪊 🪗 🎸 🎹 🎻 🪕 🥁 🪘 🪇 🪈 🪉
📱 📲 ☎️ 📞 📟 📠
🔋 🪫 🔌 💻 🖥️ 🖨️ ⌨️ 🖱️ 🖲️ 💽 💾 💿 📀 🧮
🎥 🎞️ 📽️ 🎬 📺 📷 📸 📹 📼 🔍 🔎 🕯️ 💡 🔦 🏮 🪔
📔 📕 📖 📗 📘 📙 📚 📓 📒 📃 📜 📄 📰 🗞️ 📑 🔖 🏷️
🪙 💰 🪎 💴 💵 💶 💷 💸 💳 🧾 💹
✉️ 📧 📨 📩 📤 📥 📦 📫 📪 📬 📭 📮 🗳️
✏️ ✒️ 🖋️ 🖊️ 🖌️ 🖍️ 📝
💼 📁 📂 🗂️ 📅 📆 🗒️ 🗓️ 📇 📈 📉 📊 📋 📌 📍 📎 🖇️ 📏 📐 ✂️ 🗃️ 🗄️ 🗑️
🔒 🔓 🔏 🔐 🔑 🗝️
🔨 🪓 ⛏️ ⚒️ 🛠️ 🗡️ ⚔️ 💣 🪃 🏹 🛡️ 🪚 🔧 🪛 🔩 ⚙️ 🗜️ ⚖️ 🦯 🔗 ⛓️ 🪝 🧰 🧲 🪜 🪏
⚗️ 🧪 🧫 🧬 🔬 🔭 📡
💉 🩸 💊 🩹 🩼 🩺 🩻
🚪 🛗 🪞 🪟 🛏️ 🛋️ 🪑 🚽 🪠 🚿 🛁 🪤 🪒 🧴 🧷 🧹 🧺 🧻 🪣 🧼 🫧 🪥 🧽 🧯 🛒
🚬 ⚰️ 🪦 ⚱️ 🧿 🪬 🗿 🪧 🪪
🏧 🚮 🚰 ♿ 🚹 🚺 🚻 🚼 🚾 🛂 🛃 🛄 🛅
⚠️ 🚸 ⛔ 🚫 🚳 🚭 🚯 🚱 🚷 📵 🔞 ☢️ ☣️
⬆️ ↗️ ➡️ ↘️ ⬇️ ↙️ ⬅️ ↖️ ↕️ ↔️ ↩️ ↪️ ⤴️ ⤵️ 🔃 🔄 🔙 🔚 🔛 🔜 🔝
🛐 ⚛️ 🕉️ ✡️ ☸️ ☯️ ✝️ ☦️ ☪️ ☮️ 🕎 🔯 🪯
♈ ♉ ♊ ♋ ♌ ♍ ♎ ♏ ♐ ♑ ♒ ♓ ⛎
🔀 🔁 🔂 ▶️ ⏩ ⏭️ ⏯️ ◀️ ⏪ ⏮️ 🔼 ⏫ 🔽 ⏬ ⏸️ ⏹️ ⏺️ ⏏️ 🎦 🔅 🔆 📶 🛜 📳 📴
♀️ ♂️ ⚧️
✖️ ➕ ➖ ➗ 🟰 ♾️
‼️ ⁉️ ❓ ❔ ❕ ❗ 〰️
💱 💲
⚕️ ♻️ ⚜️ 🔱 📛 🔰 ⭕ ✅ ☑️ ✔️ ❌ ❎ ➰ ➿ 〽️ ✳️ ✴️ ❇️ ©️ ®️ ™️ 🫟
#️⃣ *️⃣ 0️⃣ 1️⃣ 2️⃣ 3️⃣ 4️⃣ 5️⃣ 6️⃣ 7️⃣ 8️⃣ 9️⃣ 🔟
🔠 🔡 🔢 🔣 🔤 🅰️ 🆎 🅱️ 🆑 🆒 🆓 ℹ️ 🆔 Ⓜ️ 🆕 🆖 🅾️ 🆗 🅿️ 🆘 🆙 🆚 🈁 🈂️ 🈷️ 🈶 🈯 🉐 🈹 🈚 🈲 🉑 🈸 🈴 🈳 ㊗️ ㊙️ 🈺 🈵
🔴 🟠 🟡 🟢 🔵 🟣 🟤 ⚫ ⚪ 🟥 🟧 🟨 🟩 🟦 🟪 🟫 ⬛ ⬜ ◼️ ◻️ ◾ ◽ ▪️ ▫️ 🔶 🔷 🔸 🔹 🔺 🔻 💠 🔘 🔳 🔲
""".split()

# Joined emoji. Others are drawn as their parts.
JOINED = """
😮‍💨 😵‍💫 😶‍🌫️ ❤️‍🔥 ❤️‍🩹 🏴‍☠️ 🏳️‍🌈 🐻‍❄️ 👁️‍🗨️ ⛓️‍💥 🧑‍🎄 🧑‍🚀 🧑‍💻 👨‍💻 👩‍💻 👨‍⚕️ 👩‍⚕️ 👨‍🚒 👩‍🚒 👨‍🔧 👩‍🔧 👨‍🍳 👩‍🍳 👨‍🌾 👩‍🌾 👨‍🏫 👩‍🏫
👩‍❤️‍👨 👩‍❤️‍💋‍👨 👨‍👩‍👧 👨‍👩‍👧‍👦
""".split()

PLAIN_FLAGS = "🏁 🚩 🎌 🏴 🏳️".split()

# Drawn in dark grey by Noto, which is hard to see on a dark screen: these are stored lighter.
LIGHTER = "✔✖➕➖➗🟰🎵🎶🎼♣♠📞➰➿〰©®™"

FLAGS = """
AD AL AM AT AZ BA BE BG BY CH CY CZ DE DK EE ES EU FI FO FR GB GE GG GI GR HR HU IE IM IS IT JE LI LT LU LV MC MD ME MK MT
NL NO PL PT RO RS RU SE SI SK SM TR UA VA XK
US CA AU JP NZ
""".split()
SUBDIVISIONS = ["gbeng", "gbsct", "gbwls"]

ZWJ, VS16, KEYCAP = 0x200D, 0xFE0F, 0x20E3
KEY_FLAG, KEY_KEYCAP, KEY_SEQUENCE = 0x80000000, 0x40000000, 0x20000000


def emoji_images():
    """Returns a function: text -> 128 x 128 RGBA picture from the font's own bitmaps."""
    path = fetch(NOTO)
    tt = TTFont(path)
    strike, order = tt["CBDT"].strikeData[0], tt.getGlyphOrder()
    font = hb.Font(hb.Face(hb.Blob.from_file_path(str(path))))

    def get(text):
        buf = hb.Buffer()
        buf.add_str(text)
        buf.guess_segment_properties()
        hb.shape(font, buf)
        names = [order[i.codepoint] for i, p in zip(buf.glyph_infos, buf.glyph_positions) if p.x_advance]
        if len(names) != 1 or names[0] not in strike or names[0] == ".notdef":
            sys.exit(f"no single glyph for {text!r}: {names}")
        im = Image.open(io.BytesIO(strike[names[0]].imageData)).convert("RGBA")
        assert im.size == (136, 128), im.size
        return im.crop((4, 0, 132, 128))

    return get


def scale(im, size):
    """Lanczos on premultiplied colour, then a light unsharp mask, so small faces keep their eyes."""
    a = np.asarray(im, np.float32) / 255
    alpha = a[..., 3]
    layers = [a[..., i] * alpha for i in range(3)] + [alpha]
    small = [np.asarray(Image.fromarray(l).resize((size, size), Image.Resampling.LANCZOS)) for l in layers]
    out = []
    for l in small:
        p = np.pad(l, 1, mode="edge")
        blur = (p[:-2, 1:-1] + p[2:, 1:-1] + p[1:-1, :-2] + p[1:-1, 2:]) / 4
        out.append(l + 0.18 * (l - blur))
    alpha = np.clip(out[3], 0, 1)
    colour = np.stack(out[:3], -1) / np.maximum(alpha, 1e-3)[..., None]
    return np.clip(colour, 0, 1), np.round(alpha * 15).astype(int)


def pack(im, size, lighter):
    colour, alpha = scale(im, size)
    if lighter:
        colour = colour * 0.4 + 0.58
    data = bytearray(nibbles(alpha.flatten()))
    for y in range(size):
        for x in range(size):
            if alpha[y, x]:
                r, g, b = colour[y, x]
                v = round(r * 31) << 11 | round(g * 63) << 5 | round(b * 31)
                data += v.to_bytes(2, "little")
    return data


def make_emoji():
    singles, sequences, texts = {}, [], {}
    for e in EMOJI + JOINED + PLAIN_FLAGS:
        cps = [ord(c) for c in e if ord(c) != VS16]
        if len(cps) == 1:
            key = cps[0]
        elif cps[-1] == KEYCAP:
            key = KEY_KEYCAP | cps[0]
        else:
            key = KEY_SEQUENCE | len(sequences)
            sequences.append(cps)
        if key in singles:
            sys.exit(f"{e} is listed twice")
        singles[key] = e if len(cps) > 1 or VS16 in map(ord, e) else e + chr(VS16)
    for cc in FLAGS:
        singles[KEY_FLAG | ord(cc[0]) << 8 | ord(cc[1])] = "".join(chr(0x1F1E6 + ord(c) - 65) for c in cc)
    for sub in SUBDIVISIONS:
        cps = [0x1F3F4] + [0xE0000 + ord(c) for c in sub] + [0xE007F]
        singles[KEY_SEQUENCE | len(sequences)] = "".join(map(chr, cps))
        sequences.append(cps)
    # Longest sequence first, so the first match is the best match.
    order = sorted(range(len(sequences)), key=lambda i: -len(sequences[i]))
    renumber = {KEY_SEQUENCE | old: KEY_SEQUENCE | new for new, old in enumerate(order)}
    singles = {renumber.get(k, k): v for k, v in singles.items()}
    keys = sorted(singles)
    image = emoji_images()
    pictures = [(image(singles[k]), k < 0x20000 and chr(k) in LIGHTER) for k in keys]

    total = len(keys) * 4
    with open(OUT / "t190_emoji.h", "w", encoding="utf-8") as f:
        f.write(
            "// SPDX-License-Identifier: OFL-1.1\n"
            "// Made by t190/tools/make_assets.py, do not edit. Only for t190_text.cpp.\n"
            "// Noto Color Emoji, Copyright 2022 Google Inc., SIL Open Font License 1.1 (t190/licenses).\n"
            "#pragma once\n#include <stdint.h>\n\nnamespace t190 {\nnamespace emojidata {\n\n"
            "// Sorted keys: a code point, or one of these with extra data in the low bits.\n"
            f"static const uint32_t kKeyFlag = 0x{KEY_FLAG:08X};      // two letters, 'N' << 8 | 'L'\n"
            f"static const uint32_t kKeyKeycap = 0x{KEY_KEYCAP:08X};    // the digit, # or *\n"
            f"static const uint32_t kKeySequence = 0x{KEY_SEQUENCE:08X};  // index in kSequences\n"
            f"static const int kCount = {len(keys)};\n"
        )
        array(f, "uint32_t", "kKeys", keys, 12)
        flat = []
        for i in order:
            flat += [len(sequences[i])] + sequences[i]
        f.write(
            "\n// Joined emoji, longest first: length, then code points without variation selectors.\n"
            f"static const int kSequenceCount = {len(sequences)};\n"
        )
        array(f, "uint32_t", "kSequences", flat, 12)
        total += len(flat) * 4
        f.write(
            "\n// Per picture: size * size alpha values of 4 bits (high nibble first), then RGB565 (low byte first)\n"
            "// for every pixel with alpha above 0.\n"
        )
        for size in SIZES:
            blob, offsets = bytearray(), []
            for im, lighter in pictures:
                offsets.append(len(blob))
                blob += pack(im, size, lighter)
            array(f, "uint32_t", f"kOffsets{size}", offsets, 16)
            array(f, "uint8_t", f"kData{size}", blob, 48)
            total += len(blob) + len(offsets) * 4
            print(f"emoji {size} px: {len(blob)} bytes")
        f.write("\n}  // namespace emojidata\n}  // namespace t190\n")
    print(f"emoji total: {len(keys)} pictures, {len(sequences)} of them joined, {total} bytes")


if __name__ == "__main__":
    make_fonts()
    make_emoji()
