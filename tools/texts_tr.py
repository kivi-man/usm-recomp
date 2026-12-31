"""Check a translation of the game's texts and write the file the game reads (assets/texts_tr.tsv).

    python -I tools/texts_tr.py    # extracted/texts/tr1.txt + tr2.txt ("number|text") -> dist-retail/assets/texts_tr.tsv

Checked against the game's own table (extracted/texts/game_texts.tsv): the button pictures (~cross...) all there, the
values (%d, %z...) in the same order, as many line breaks, only letters the fonts have. Both files are game content:
never share.
"""
import os
import re
from collections import Counter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
D = os.path.join(ROOT, "extracted", "texts")
en = [l.split("\t", 1)[1] for l in open(os.path.join(D, "game_texts.tsv"), encoding="utf-8-sig", newline="").read().split("\r\n")[1:] if l]
tr, bad = {}, 0
SAVE_NAME = 425  # the name of the save's folder: stays (src/retail/game_texts.cpp)
for name in ("tr1.txt", "tr2.txt"):
    for line in open(os.path.join(D, name), encoding="utf-8"):
        n, text = line.rstrip("\n").split("|", 1)
        if int(n) == SAVE_NAME: print("stays as it is:", n); bad += 1
        if int(n) in tr: print("twice", n); bad += 1
        tr[int(n)] = text
BUTTON = re.compile(r"~(?:circle|cross|square|triangle|[lr]2|updown|start|select|registered|both_lr)")
for n, t in sorted(tr.items()):
    e, why = en[n], []
    if set(BUTTON.findall(e)) != set(BUTTON.findall(t)) or t.count("~") != len(BUTTON.findall(t)): why.append("buttons")
    if re.findall(r"%[a-z]+", e) != re.findall(r"%[a-z]+", t): why.append("values")
    if e.count("\\n") != t.count("\\n"): why.append("breaks")
    odd = set(re.sub(r"~\w+|%[a-z]+|\\n", "", t)) - set("ABCÇDEFGĞHIİJKLMNOÖPQRSŞTUÜVWXYZ0123456789 .,:;!?'\"()/-=+")
    if odd: why.append(f"letters {odd}")
    if why: print(n, why, e, "->", t); bad += 1
    if len(t) > 1.6 * len(e) + 6: print("long", n, e, "->", t)
print(len(tr), "translated; as they were:", [f"{i} {e}" for i, e in enumerate(en) if i not in tr])
if not bad:
    out = os.path.join(ROOT, "dist-retail", "assets", "texts_tr.tsv")
    open(out, "w", encoding="utf-8", newline="").write("".join(f"{n}\t{t}\n" for n, t in sorted(tr.items())))
    print("written", out)
