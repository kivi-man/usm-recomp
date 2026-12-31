"""Ultimate Spider-Man (2005): a save of the PC version as a save of the Xbox version. NOTES.md, "Saves of the PC version".

  python tools/pc_save.py PC_SAVE OUT [--settings XBOX_SAVE]   converts; never overwrites OUT, never touches PC_SAVE
  python tools/pc_save.py --info SAVE ...                      what a save of either version holds

The game does the same by itself for files in pc_saves/ beside the exe (sdk/runtime/app/pc_saves.cpp).
"""
import hashlib, hmac, struct, sys

VARS = 0x17C0                          # the scripts' variables, twice: as they are, as a new game has them
PC_SIZE, PC_OPTIONS, PC_VARS = 0x4000, 0x3C, 0x190
SIZE, OPTIONS, OPTIONS_SIZE, VARS_AT, SIGNED = 0x8000, 0x48, 0x158, 0x1A0, 0x7FE0
# the members of game_settings that are settings, from its start: score display to controller layout, run sensitivity
# and what the stick is relative to, the camera's inversion
SETTINGS = [(0x30, 0x44), (0x58, 0x5F), (0x6C, 0x6E)]
DEFAULTS = {0x30: bytes([1, 1, 0, 0]), 0x34: struct.pack("<I", 1), 0x38: struct.pack("<f", 1), 0x3C: struct.pack("<f", 0.6),
            0x40: bytes(4), 0x58: struct.pack("<f", 0.7), 0x5C: bytes(3), 0x6C: bytes(2)}

def signature(b):
    """XCalculateSignature with the runtime's keys, which are zero"""
    return hmac.new(bytes(16), b[:SIGNED], hashlib.sha1).digest()

def why_not_pc(b):
    """None, or why this is no save of the PC version"""
    if len(b) != PC_SIZE: return "size %d, not %d" % (len(b), PC_SIZE)
    year, month, day, hour, minute, second = struct.unpack_from("<6H", b)
    if not (2005 <= year < 2100 and 1 <= month <= 12 and 1 <= day <= 31 and hour < 24 and minute < 60 and second < 60): return "no date"
    if struct.unpack_from("<I", b, 0x10)[0] != VARS: return "another size of the scripts' variables"
    if struct.unpack_from("<3I", b, PC_OPTIONS + 0x1C) != (1000, 3000, 7000): return "the hero meter's levels are not where they should be"
    if not b[PC_OPTIONS + 0x114:].startswith(b"ultimate_spiderman\0"): return "the city's name is not where it should be"
    if any(b[PC_VARS + 2 * VARS:]): return "something behind the scripts' variables"
    played = struct.unpack_from("<f", b, PC_VARS)[0]
    if not 0 <= played < 1e8 or int(played) != struct.unpack_from("<I", b, 0xC)[0]: return "the playing time does not agree"
    return None

def is_xbox(b):
    return len(b) == SIZE and b[SIGNED:SIGNED + 20] == signature(b)

def convert(pc, settings=None):
    out = bytearray(SIZE)
    out[0:0x14] = pc[0:0x14]                      # date, playing time in seconds, size of the variables
    out[0x14:0x1C] = b"21:34:50"                  # when the Xbox version was built
    name = pc[0x2E:0x3A].split(b"\0")[0].strip()
    if not name or any(c < 0x20 or c > 0x7E for c in name): name = b"PLAYER01"
    out[0x2E:0x2E + min(len(name), 11)] = name[:11]
    out[0x3A:0x45] = b"AV05301W-AV"
    o = bytearray(pc[PC_OPTIONS:PC_OPTIONS + 0x114] + bytes(4) + pc[PC_OPTIONS + 0x114:PC_VARS])
    assert len(o) == OPTIONS_SIZE
    for at, v in DEFAULTS.items(): o[at:at + len(v)] = v
    if settings:
        for a, z in SETTINGS: o[a:z] = settings[OPTIONS + a:OPTIONS + z]
    out[OPTIONS:VARS_AT] = o
    out[VARS_AT:VARS_AT + 2 * VARS] = pc[PC_VARS:PC_VARS + 2 * VARS]
    out[SIGNED:SIGNED + 20] = signature(out)
    return bytes(out)

def info(path):
    b = open(path, "rb").read()
    pc = why_not_pc(b) is None
    if not pc and not is_xbox(b): return "%s: neither (%s)" % (path, why_not_pc(b))
    if not pc and not any(b[:SIGNED]): return "%s: Xbox, empty" % path
    y, mo, d, h, mi, s = struct.unpack_from("<6H", b)
    o = PC_OPTIONS if pc else OPTIONS
    v = b[PC_VARS if pc else VARS_AT:]
    i = lambda at: struct.unpack_from("<I", b, o + at)[0]
    f = lambda at: struct.unpack_from("<f", v, at)[0]
    return ("%s: %s, %04d-%02d-%02d %02d:%02d:%02d, played %s, tokens %d/%d, races %d/%d, combat tours %d/%d, city events %d/%d"
            % (path, "PC" if pc else "Xbox", y, mo, d, h, mi, s, "%d:%02d:%02d" % (f(0) // 3600, f(0) // 60 % 60, f(0) % 60), i(0xF4), i(0x104), i(0xF8), i(0x108), i(0xFC), i(0x10C), i(0x100), i(0x110)))

if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "--info":
        for p in a[1:]: print(info(p))
        sys.exit()
    settings = None
    if "--settings" in a:
        k = a.index("--settings")
        settings = open(a[k + 1], "rb").read()
        if not is_xbox(settings) or not any(settings[:SIGNED]): sys.exit(a[k + 1] + ": no Xbox save")
        del a[k:k + 2]
    if len(a) != 2: sys.exit(__doc__)
    pc = open(a[0], "rb").read()
    if why := why_not_pc(pc): sys.exit("%s is no PC save: %s" % (a[0], why))
    with open(a[1], "xb") as f: f.write(convert(pc, settings))
    print(info(a[1]))
