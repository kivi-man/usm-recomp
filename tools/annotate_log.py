"""usm-recomp tool: adds game function names to every guest code address in a log (or any text).
Usage: python tools/annotate_log.py <log> [generated/retail]   -> prints the log with "<addr> [sub_X+off name (file)]"
Names come from config/retail_names.tsv through the generated function table, as the runtime's x86_describe does."""
import bisect, re, sys, os
log = sys.argv[1]; gen = sys.argv[2] if len(sys.argv) > 2 else "generated/retail"
src = open(os.path.join(gen, "x86_func_mapping.cpp"), encoding="utf-8").read()
starts = sorted(int(m, 16) for m in re.findall(r"\{0x([0-9A-F]+)u, sub_", src))
names = {int(a, 16): (n, s) for a, n, s in re.findall(r'\{0x([0-9A-F]+)u, "((?:[^"\]|\.)*)", "((?:[^"\]|\.)*)"\}', src)}
lo = int(re.search(r"X86CodeBase = 0x([0-9A-F]+)u", src).group(1), 16)
hi = int(re.search(r"X86CodeEnd = 0x([0-9A-F]+)u", src).group(1), 16)
def describe(va):
    i = bisect.bisect_right(starts, va) - 1
    if i < 0 or not lo <= va < hi: return None
    f = starts[i]
    out = f"sub_{f:08X}" + (f"+{va - f:X}" if va != f else "")
    n, s = names.get(f, ("", ""))
    return out + (f" {n}" if n else "") + (f" ({s})" if s else "")
def sub(m):
    d = describe(int(m.group(0), 16))
    return f"{m.group(0)} [{d}]" if d and "[" not in m.string[m.end():m.end() + 2] else m.group(0)
for line in open(log, encoding="utf-8", errors="replace"):
    sys.stdout.write(re.sub(r"\b[0-9A-F]{8}\b", sub, line))
