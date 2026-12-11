"""Extract the game's bitmap fonts and turn them into TrueType fonts.

The game draws text with ngl fonts: a text table (.FDF, "; font file") that
gives each character's rectangle in a DXT texture atlas. Both sit in the GAME
pack of packs/amalga_xb.pak. This tool:

  1. finds the GAME pack through the pak's pack table,
  2. pulls out the four FDF tables and their atlases (pairing below),
  3. cuts every glyph to a PNG (exact pixels, with colour and alpha),
  4. traces each glyph into vector outlines and writes a colour TrueType font
     (COLR/CPAL layers: outer halo or shadow first, inner body last). Apps that
     cannot show colour fonts get the plain silhouette.

Output goes to extracted/fonts/ (game content: keep it to yourself, never share).

    python -I tools/font_extract.py [path/to/amalga_xb.pak]
"""
import io
import os
import re
import struct
import sys

import cv2
import numpy as np
from PIL import Image
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAK = os.path.join(ROOT, "dist-retail", "assets", "data", "packs", "amalga_xb.pak")
OUT = os.path.join(ROOT, "extracted", "fonts")

# FDF header line -> (font name, atlas size, layers). The atlas is matched by
# size and by glyph coverage (checked by eye on the decoded textures).
FONTS = [
    # (cellheight, numglyphs), name, atlas size, fourcc, colour layers, atlas offset in GAME
    ((51, 12), "USM Digits", (256, 128), b"DXT1", 3, 0x12DE00),
    ((24, 215), "USM Comic", (512, 256), b"DXT3", 2, 0xA1680),
    ((29, 31), "USM Buttons", (256, 256), b"DXT3", 4, 0xCB000),
    ((34, 189), "USM Title", (512, 256), b"DXT3", 3, 0xF0780),
]
SCALE = 8  # upsampling before tracing, for smooth outlines


def find_pack(pak, name):
    """Return (offset, size) of a named pack in the pak's pack table."""
    head = pak[:0x100000]
    count = struct.unpack_from("<I", head, 4)[0]
    for i in range(count):
        e = 0x38 + i * 80
        off, size = struct.unpack_from("<2I", head, e + 8)
        if head[e + 0x30:e + 0x50].split(b"\0")[0] == name:
            return off, size
    raise SystemExit(f"pack {name!r} not found")


def read_fdfs(pack):
    fdfs = []
    for m in re.finditer(rb"; font file", pack):
        end = m.start()
        while pack[end] in b"\r\n\t ;-.#0123456789" or 0x20 <= pack[end] < 0x7F:
            end += 1
        text = pack[m.start():end].decode("latin1")
        head = re.search(r"cellheight (\d+) ascent (\d+)\s+firstglyph (\d+) numglyphs (\d+)", text)
        glyphs = {}
        for g in re.finditer(r"^\s*(\d+) x (-?\d+) y (-?\d+) w (-?\d+) gx (-?\d+) gy (-?\d+) gw (\d+) gh (\d+)",
                             text, re.M):
            c, x, y, w, gx, gy, gw, gh = map(int, g.groups())
            glyphs[c] = dict(x=x, y=y, w=w, gx=gx, gy=gy, gw=gw, gh=gh)
        fdfs.append(dict(text=text, cell=int(head[1]), ascent=int(head[2]), num=int(head[4]), glyphs=glyphs))
    return fdfs


def read_atlases(pack):
    atl = []
    for m in re.finditer(rb"DDS ", pack):
        o = m.start()
        size, _, h, w = struct.unpack_from("<4I", pack, o + 4)
        cc = pack[o + 84:o + 88]
        if size != 124 or cc not in (b"DXT1", b"DXT3", b"DXT5"):
            continue
        n = 128 + max(1, w // 4) * max(1, h // 4) * (8 if cc == b"DXT1" else 16)
        img = Image.open(io.BytesIO(pack[o:o + n])).convert("RGBA")
        atl.append(dict(off=o, w=w, h=h, cc=cc, img=np.array(img)))
    return atl


def coverage(atlas, fdf):
    """Share of glyph rectangles that hold visible pixels: picks the atlas."""
    a = atlas["img"][:, :, 3]
    hit = 0
    for g in fdf["glyphs"].values():
        r = a[max(0, g["y"]):g["y"] + g["gh"], max(0, g["x"]):g["x"] + g["gw"]]
        hit += r.size > 0 and r.max() > 128
    return hit / max(1, len(fdf["glyphs"]))


def char_of(code, name):
    if name == "USM Buttons":
        return code  # the game writes button icons with these ASCII codes
    return ord(bytes([code]).decode("cp1252", errors="replace"))


def layer_masks(crop, palette):
    """Split a glyph into nested masks, outermost colour first."""
    alpha = crop[:, :, 3] > 100
    if not alpha.any():
        return []
    rgb = crop[:, :, :3].reshape(-1, 3).astype(np.float32)
    label = np.argmin(((rgb[:, None, :] - palette[None]) ** 2).sum(2), 1).reshape(alpha.shape)
    return [alpha & (label >= k) for k in range(len(palette))]


def font_palette(img, rects, k):
    """k colours ordered from the glyph edge inwards (halo/shadow -> body)."""
    px, depth = [], []
    for (x, y, w, h) in rects:
        c = img[y:y + h, x:x + w]
        a = c[:, :, 3] > 100
        if not a.any():
            continue
        d = cv2.distanceTransform(np.pad(a, 1).astype(np.uint8), cv2.DIST_L2, 3)[1:-1, 1:-1]
        px.append(c[a][:, :3]); depth.append(d[a])
    px = np.concatenate(px).astype(np.float32); depth = np.concatenate(depth)
    _, lab, cen = cv2.kmeans(px, k, None, (cv2.TERM_CRITERIA_EPS + cv2.TERM_CRITERIA_MAX_ITER, 50, 0.5),
                             4, cv2.KMEANS_PP_CENTERS)
    lab = lab.ravel()
    order = np.argsort([depth[lab == i].mean() if (lab == i).any() else 0 for i in range(k)])
    return cen[order]


def trace(mask, pen, ox, oy, s):
    """Draw a pixel mask as TrueType contours. (ox, oy): mask origin in font units."""
    big = cv2.resize(mask.astype(np.float32), None, fx=SCALE, fy=SCALE, interpolation=cv2.INTER_CUBIC)
    big = cv2.GaussianBlur(big, (0, 0), SCALE * 0.35) > 0.5
    cs, hier = cv2.findContours(big.astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)
    n = 0
    for i, c in enumerate(cs):
        c = cv2.approxPolyDP(c, SCALE * 0.12, True)[:, 0, :]
        if len(c) < 3:
            continue
        pts = [(round(ox + (px / SCALE) * s), round(oy - (py / SCALE) * s)) for px, py in c]
        hole = hier[0][i][3] >= 0
        # TrueType: outer contours clockwise, holes counter-clockwise (y up).
        area = sum(x0 * y1 - x1 * y0 for (x0, y0), (x1, y1) in zip(pts, pts[1:] + pts[:1]))
        if (area > 0) != hole:
            pts.reverse()
        pen.moveTo(pts[0])
        for p in pts[1:]:
            pen.lineTo(p)
        pen.closePath(); n += 1
    return n


def build(name, fdf, atlas, k):
    img = atlas["img"]
    upm, cell = 1024, fdf["cell"]
    s = upm / cell
    asc = round(fdf["ascent"] * s)
    rects = [(max(0, g["x"]), max(0, g["y"]), g["gw"], g["gh"]) for g in fdf["glyphs"].values()]
    pal = font_palette(img, rects, k)
    tag = name.replace(" ", "")
    gdir = os.path.join(OUT, tag, "glyphs"); os.makedirs(gdir, exist_ok=True)

    order, cmap, glyphs, metrics, colr = [".notdef"], {}, {}, {".notdef": (upm // 2, 0)}, {}
    glyphs[".notdef"] = TTGlyphPen(None).glyph()
    for code, g in sorted(fdf["glyphs"].items()):
        x, y, gw, gh = max(0, g["x"]), max(0, g["y"]), g["gw"], g["gh"]
        crop = img[y:y + gh, x:x + gw]
        if crop.size == 0:  # space and the like: advance only
            crop = np.zeros((1, 1, 4), np.uint8)
        Image.fromarray(crop).save(os.path.join(gdir, f"{code:03d}.png"))
        gname = f"g{code:03d}"
        # The glyph box sits gx right of the pen and gy below the cell top.
        ox, oy = g["gx"] * s, asc - g["gy"] * s
        masks = layer_masks(crop, pal)
        base = TTGlyphPen(None)
        if masks:
            trace(masks[0], base, ox, oy, s)
        glyphs[gname] = base.glyph()
        adv = max(0, round(g["w"] * s))
        metrics[gname] = (adv, 0)
        order.append(gname)
        cmap[char_of(code, name)] = gname
        layers = []
        for li, m in enumerate(masks):
            if not m.any():
                continue
            ln = f"{gname}.l{li}"
            p = TTGlyphPen(None)
            trace(m, p, ox, oy, s)
            glyphs[ln] = p.glyph(); metrics[ln] = (adv, 0); order.append(ln)
            layers.append((ln, li))
        if layers:
            colr[gname] = layers
    fb = FontBuilder(upm, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap(cmap)
    fb.setupGlyf(glyphs)
    glyf = fb.font["glyf"]
    for gn in order:
        glyf[gn].recalcBounds(glyf)
    fb.setupHorizontalMetrics({gn: (metrics[gn][0], getattr(glyf[gn], "xMin", 0)) for gn in order})
    desc = round((cell - fdf["ascent"]) * s)
    fb.setupHorizontalHeader(ascent=asc, descent=-desc)
    fb.setupNameTable({"familyName": name, "styleName": "Regular",
                       "uniqueFontIdentifier": f"{tag}-extracted",
                       "fullName": name, "psName": tag,
                       "version": "Version 1.0",
                       "description": "Traced from the game's own bitmap font for personal use."})
    fb.setupOS2(sTypoAscender=asc, sTypoDescender=-desc, usWinAscent=asc, usWinDescent=desc)
    fb.setupPost()
    fb.setupCPAL([[tuple(float(v) / 255 for v in c) + (1.0,) for c in pal]])  # RGBA, 0..1
    fb.setupCOLR(colr, version=0)
    path = os.path.join(OUT, f"{tag}.ttf")
    fb.save(path)

    # Exact-pixel atlas and table, for engines that draw the bitmap directly.
    Image.fromarray(img).save(os.path.join(OUT, tag, "atlas.png"))
    with open(os.path.join(OUT, tag, "font.fdf"), "w", encoding="latin1") as f:
        f.write(fdf["text"])
    return path, len(fdf["glyphs"]), pal


def preview(path, sample, out):
    from PIL import ImageDraw, ImageFont
    f = ImageFont.truetype(path, 48, layout_engine=ImageFont.Layout.BASIC)
    im = Image.new("RGBA", (1400, 90 * len(sample)), (90, 110, 150, 255))
    d = ImageDraw.Draw(im)
    for i, line in enumerate(sample):
        d.text((10, 10 + i * 90), line, font=f, embedded_color=True)
    im.save(out)


def main():
    pak_path = sys.argv[1] if len(sys.argv) > 1 else PAK
    with open(pak_path, "rb") as fp:
        pak = fp.read()
    off, size = find_pack(pak, b"GAME")
    pack = pak[off:off + size]
    os.makedirs(OUT, exist_ok=True)
    fdfs, atlases = read_fdfs(pack), read_atlases(pack)
    for (key, name, wh, cc, k, at) in FONTS:
        fdf = next(f for f in fdfs if (f["cell"], f["num"]) == key)
        cand = [a for a in atlases if (a["w"], a["h"]) == wh and a["cc"] == cc]
        # The known offset first; another pak build falls back to glyph coverage.
        atlas = next((a for a in cand if a["off"] == at), None) or max(cand, key=lambda a: coverage(a, fdf))
        path, n, pal = build(name, fdf, atlas, k)
        chars = "".join(chr(c) for c in sorted(set(char_of(c, name) for c in fdf["glyphs"])) if c > 32)
        sample = [chars[i:i + 40] for i in range(0, len(chars), 40)]
        preview(path, sample, os.path.join(OUT, name.replace(" ", "") + "_preview.png"))
        print(f"{name}: {n} glyphs, atlas @0x{atlas['off']:X}, colours {pal.astype(int).tolist()} -> {path}")


if __name__ == "__main__":
    main()
