"""Check the subtitles' lines and write the file the game reads (assets/subtitles.tsv, src/retail/subtitles.cpp).

    python -I tools/subtitles.py [out.tsv]    # default: dist-retail/assets/subtitles.tsv

From extracted/subtitles, both UTF-8, both game content (as is the file written): never share.
  scenes.txt  the cut scenes and films, by hand: "#HASH", then "start end[?] English | Turkish", in seconds
  lines.txt   everything else, a text and all the sounds that say it: "[?]English | Turkish", then
              "  HASH HASH ..."; a long text has its pieces parted by " // " in both languages and each sound the times
              they part: "HASH:3.2,6.9". A line whose Turkish is "-" is not shown
"?": not surely heard. " / " in a text parts two speakers.
"""
import os
import re
import sys
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
D = os.path.join(ROOT, "extracted", "subtitles")
LETTERS = set("abcçdefgğhıijklmnoöpqrsştuüvwxyzABCÇDEFGĞHIİJKLMNOÖPQRSŞTUÜVWXYZâîûéÂÎÛÉ0123456789 .,:;!?'\"()/-%&$")
LONGEST = 135  # letters: two rows
bad = 0
out, state = [], Counter()


def wrong(*a):
    global bad
    bad += 1
    print(*a)


def check(where, en, tr):
    for t in (en, tr):
        if not t or t != " ".join(t.split()): wrong(where, "empty or odd blanks:", repr(t))
        if odd := set(t) - LETTERS: wrong(where, "letters", odd, t)
        if len(t) > LONGEST: wrong(where, "long", len(t), t)
        if t.count(" / ") > 1: wrong(where, "more than two speakers", t)
        if " / " in t and max(map(len, t.split(" / "))) > LONGEST // 2: wrong(where, "a speaker's row is long", t)
    if (" / " in en) != (" / " in tr): wrong(where, "speakers", en, "->", tr)


have, cues = set(), {}
wave, was = None, 0
for n, line in enumerate(open(os.path.join(D, "scenes.txt"), encoding="utf-8"), 1):
    line = line.rstrip("\n")
    if m := re.fullmatch(r"#([0-9A-F]{8})", line):
        wave, was = m[1], -1
        if wave in have: wrong("scenes", n, "twice", wave)
        have.add(wave)
    elif line and line[0] != "#":
        m = re.fullmatch(r"([\d.]+) ([\d.]+)(\??) (.+?) \| (.+)", line)
        if not m: wrong("scenes", n, line); continue
        a, b = float(m[1]), float(m[2])
        if not was <= a < b: wrong("scenes", n, "times", line)
        was = b
        check(f"scenes {n}", m[4], m[5])
        cues.setdefault(wave, []).append([a, b, m[3], m[4], m[5]])
for wave, c in cues.items():
    for i, q in enumerate(c):  # a moment longer than the voice, to be read, but not into the next one
        q[1] = min(max(q[1] + 0.35, q[0] + 1.1), c[i + 1][0] if i + 1 < len(c) else 1e9)
        out.append((wave, f"{q[0]:.2f}", f"{q[1]:.2f}", *q[2:]))
        state["scene" + q[2]] += 1

path = os.path.join(D, "lines.txt")
text = None
for n, line in enumerate(open(path, encoding="utf-8") if os.path.exists(path) else (), 1):
    line = line.rstrip("\n")
    if line.startswith("  "):
        en, tr, sure = text
        if tr == ["-"]: state["left out"] += len(line.split()); continue
        for w in line.split():
            w, _, t = w.partition(":")
            t = [0.0] + [float(x) for x in t.split(",") if x]
            if not re.fullmatch("[0-9A-F]{8}", w) or len(t) != len(en) or t != sorted(t): wrong("lines", n, w, t); continue
            if w in have: wrong("lines", n, "twice", w)
            have.add(w)
            state["line" + sure] += 1
            for i in range(len(en)):  # the last piece ends with the sound
                whole = len(en) == 1
                out.append((w, "" if whole else f"{t[i]:.2f}", "" if whole else f"{t[i + 1]:.2f}" if i + 1 < len(en) else "0", sure, en[i], tr[i]))
    elif line and line[0] != "#":
        m = re.fullmatch(r"(\??)(.+?) \| (.+)", line)
        if not m: wrong("lines", n, line); text = ([""], ["-"], ""); continue
        text = (m[2].split(" // "), m[3].split(" // "), m[1])
        if text[1] == ["-"]: continue
        if len(text[0]) != len(text[1]): wrong("lines", n, "pieces", line)
        for e, t in zip(*text[:2]): check(f"lines {n}", e, t)

print(dict(state), len(have), "sounds", len(out), "cues; wrong:", bad)
if not bad:
    to = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "dist-retail", "assets", "subtitles.tsv")
    with open(to, "w", encoding="utf-8", newline="") as f:
        f.write("# sound\tstart\tend\tnot sure\tEnglish\tTurkish\n" + "".join("\t".join(r) + "\n" for r in out))
    print("written", to)
sys.exit(bad > 0)
