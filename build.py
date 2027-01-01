"""Builds Brute Force DX from your own default.xbe and the code in src/ and netplay/.

usage: python build.py [--test] [--noise] [--iso]
  out/default.xbe is written. --test: rooms are opened from outside, by tools that write to memory (src/bf_room.c)
  --noise for tests: sines and the like are wrong in their last bits, as if another processor had calculated them. Made as out/noise.xbe
          (and dx-noise.iso); has to stay in step with the normal one
  out/console.xbe is the same with its own title number, for a hard disk; out/debug.xbe the same for a debug console
  --as=1  it takes itself for build 1, to try the way to a newer one
  --iso   also a test disc, dx.iso in the folder "discs" of config.json (a copy; your disc image is only read)

The game's code and data stay where they are. Ours goes into a new section behind them; the game's calls into its own network library,
which can only talk to other Xboxes on the same network, are pointed at ours."""
import hashlib, json, os, shutil, struct, subprocess, sys, zlib
from steady import steady
HERE = os.path.dirname(os.path.abspath(__file__)); C = json.load(open(os.path.join(HERE, "config.json")))
XBE_SHA = "b6ea5d4dd6500ae86c3f5e3e4618bc9b1e3facddcb483170dfee7a787087c721"
BASE, NEW_VA, SECTION, SECTOR = 0x10000, 0x4D0000, b"BFDX", 2048
FLAGS = ["/nologo", "/c", "/O2", "/G6", "/arch:SSE", "/Gy", "/GF", "/MT", "/W3", "/D_XBOX", "/DNDEBUG", "/DNP_MAX_PEERS=1", "/we4013"]
SOURCES = [("src/bf_net.c", []), ("src/bf_room.c", []), ("src/bf_screens.c", []), ("src/bf_menu.c", []), ("src/bf_score.c", []), ("src/bf_friends.c", []), ("src/bf_update.c", []), ("src/online_latest.c", []), ("src/bf_sdk.c", []), ("netplay/game/online_net.c", []), ("netplay/game/online_store.c", []), ("netplay/game/online_netplay.cpp", ["/TP"])]
LIBS = ["xnet.lib", "xapilib.lib", "libcmt.lib"]
GAME = {"_GetLastError@0": 0x2F5017, "_SetLastError@4": 0x2F503F, "__tls_index": 0x412670}         # the game's own, for each thread
GAME_CreateThread = 0x2F4D98                                                                       # used by address in bf_room.c
# the game's calls into its network library: (what it was) -> ours, at these places
CALLS = {
    "XNetRandom": (0x344FEF, [0x2E70A6]), "XNetCreateKey": (0x344FFA, [0x2E6D46]), "XNetRegisterKey": (0x345005, [0x2E6D4D, 0x2E716B]),
    "XNetUnregisterKey": (0x345010, [0x2E7325]), "XNetXnAddrToInAddr": (0x34501B, [0x2E16AF]), "XNetQosListen": (0x345054, [0x2E5DF7, 0x2E5E2E, 0x2E72B6]),
    "XNetQosRelease": (0x345063, [0x2E58A1, 0x2E7042]), "XNetGetTitleXnAddr": (0x34506E, [0x1ECBA5, 0x2E1B54, 0x2E294A]), "socket": (0x345079, [0x2E34C0]),
    "closesocket": (0x345084, [0x2E2FDB, 0x2E33AB, 0x2E346B, 0x2E349B]), "shutdown": (0x34508F, [0x2E3368]), "ioctlsocket": (0x34509A, [0x2E310D]),
    "setsockopt": (0x3450A5, [0x2E3327]), "bind": (0x3450B4, [0x2E307A]), "connect": (0x3450BF, [0x2E30BD]), "listen": (0x3450CA, [0x2E3148]),
    "accept": (0x3450D5, [0x2E3026]), "select": (0x3450E0, [0x2E0E25]), "recv": (0x345109, [0x2E3192]), "recvfrom": (0x345123, [0x2E3215]),
    "send": (0x345132, [0x2E3272]), "sendto": (0x34514C, [0x2E32D6]), "XNetInAddrToXnAddr": (0x345195, [0x2E1529]), "XNetUnregisterInAddr": (0x3451AC, [0x2E174D]),
    "XNetStartup": (0x3453BD, [0x2E4089]), "WSAStartup": (0x3453D4, [0x2E40A8])}
EDITS = {0x1EC1AE: ("0d00004242", "0d00004442"),                               # the mark of its search for sessions: consoles with DX and without would not stay in step, so they do not see each other
         0x1EA2EF: ("e84db91000", "b801000000"),                               # the region is told to the other consoles: all of ours say the same
         0x1EF580: ("83fa047f16", "83fa097f16"), 0x1EF5B2: ("c7450005000000", "c745000a000000")}       # a mission's first ticks have no input: 10 of them, not 5, as bf_ticks may be 10
HOOKS = {0x69825: (0x69270, "_bf_frameHook"), 0x6941C: (0x36DF50, "_bf_flipHook"), 0x1F326D: (0x37FDB6, "_bf_XInputGetState@8"),         # calls of the game that go through ours: once a frame
         0xFC3B5: (0xFD9A0, "_bf_buildHook"), 0xFC3BD: (0xFC150, "_bf_builtHook"),   # while a menu is built
         0x116028: (0x125F40, "_bf_killed@8"), 0xFA99D: (0x1EDA80, "_bf_overHook"), 0x106FAB: (0x1EDA80, "_bf_overHook"),   # somebody dies; a result screen opens
         0x8827C: (0x2F29AB, "_bf_matchClock@0"), 0x88287: (0x2F29AB, "_bf_matchClock@0"), 0x89403: (0x2F29AB, "_bf_matchClock@0"), 0x8940C: (0x2F29AB, "_bf_matchClock@0")}   # how long a match has lasted
TABLES = {0x39E51C: (0xF8AB0, "_bf_chosenHook")}                               # addresses of functions that the game keeps: ours instead
TEST_HOOKS = {0x89CA3: (0x89D30, "_bf_missionHook"), 0x893D4: (0x89830, "_bf_matchHook")}                               # only with --test: a campaign mission can be won from outside
RECORD_HOOKS = {0x89CA3: (0x89D30, "_bf_recordHook"), 0x1EC41A: (0x2E5A70, "_bf_cableHook")}                       # only with --record: a normal build that keeps what it did at every tick
JUMPS = {0x1E97C0: ("51a170994600", "_bf_textHook"),                         # the text with a name: some are ours
         0x1EDD11: ("8b3283c0033bc6", "_bf_ticksAhead")}                       # how many ticks ahead the pad is sent: ours instead of 3
DATA, BSS, WRITE, CODE = 0x40, 0x80, 0x80000000, 0x20
up = lambda n, a: (n + a - 1) & ~(a - 1)
class Refused(Exception): pass

class Obj:
    def __init__(self, d, src):
        self.src = src; self.secs = []; self.syms = {}
        _, ns, _, sp, n, opt, _ = struct.unpack_from("<HHIIIHH", d); st = sp + n * 18; i = 0
        name = lambda b: d[(o := st + struct.unpack("<I", b[4:])[0]):d.index(b"\0", o)].decode() if b[:4] == b"\0" * 4 else b.rstrip(b"\0").decode()
        while i < n:
            nm, v, s, ty, cl, ax = struct.unpack_from("<8sIhHBB", d, sp + i * 18)
            self.syms[i] = dict(name=name(nm), value=v, sec=s, func=ty == 0x20, cls=cl); i += 1 + ax
        for k in range(ns):
            nm, _, _, size, raw, rel, _, nr, _, ch = struct.unpack_from("<8s6IHHI", d, 20 + opt + k * 40)
            if ch & 0x01000000: raise Refused(f"{src}: too many relocations in one section")
            self.secs.append(dict(name=nm.rstrip(b"\0").decode(), size=size, ch=ch, data=b"\0" * size if ch & BSS or not raw else d[raw:raw + size],
                                  rels=[struct.unpack_from("<IIH", d, rel + r * 10) for r in range(nr)], align=1 << max(0, ((ch >> 20) & 15) - 1), va=None))

def members(path):
    """the files in a library"""
    d = open(path, "rb").read(); o = 8; longn = b""
    while o < len(d):
        n, size = d[o:o + 16].decode().rstrip(), int(d[o + 48:o + 58]); b = d[o + 60:o + 60 + size]; o += 60 + size + (size & 1)
        if n == "//": longn = b
        elif n != "/": yield (longn[int(n[1:]):].split(b"\0")[0].decode() if n[0] == "/" else n.rstrip("/")).split("\\")[-1], b

def compile(src, flags):
    x = C["xdk"]; b = os.path.join(x, "bin"); dst = os.path.join(HERE, "out", "obj"); os.makedirs(dst, exist_ok=True); obj = os.path.join(dst, os.path.basename(src) + ".obj")
    env = dict(os.environ, INCLUDE=os.path.join(x, "include"), PATH=os.path.join(b, "vc71") + ";" + b + ";" + os.environ["PATH"])
    r = subprocess.run([os.path.join(b, "vc71", "CL.Exe"), *FLAGS, *flags, "/I" + os.path.join(HERE, "netplay", "game"), "/Fo" + obj, os.path.join(HERE, src)], env=env, capture_output=True, text=True)
    text = "\n".join(l for l in (r.stdout + r.stderr).splitlines() if ":" in l)
    if text: print(text)
    if r.returncode: raise Refused(f"{src} does not compile")
    return Obj(open(obj, "rb").read(), os.path.basename(src))

class Program:
    def __init__(self, test, noise=False, record=False):
        self.xbe = open(C["xbe"], "rb").read(); self.hooks = {**HOOKS, **(TEST_HOOKS if test else {}), **(RECORD_HOOKS if record else {})}
        if hashlib.sha256(self.xbe).hexdigest() != XBE_SHA: raise Refused("default.xbe is not the supported one (USA)")
        u = lambda o: struct.unpack_from("<I", self.xbe, o)[0]; self.xsecs = [struct.unpack_from("<5I", self.xbe, u(0x120) - BASE + i * 56) for i in range(u(0x11C))]
        self.imports = {}; slot = 0x386340
        while (v := struct.unpack("<I", self.read(slot, 4))[0]): self.imports[v & 0x7FFFFFFF] = slot; slot += 4
        ours = [compile(s, f + (["/DBF_TEST"] if test else [])) for s, f in SOURCES + ([("src/bf_record.c", SOURCES[0][1])] if record else [])]; self.defs = {}; self.kernel = {}; self.stubs = {}
        for o in ours:
            for s in o.syms.values():
                if s["cls"] == 2 and (s["sec"] > 0 or s["value"]):
                    if s["sec"] <= 0: raise Refused(f"{o.src}: give {s['name']} an initial value or make it static")
                    if s["name"] in self.defs and s["name"].startswith(("_bf_", "_online_")): raise Refused(f"{s['name']} is defined twice")
                    self.defs.setdefault(s["name"], (o, s))
        lib = os.path.join(C["xdk"], "lib")
        for l in LIBS:
            for n, b in members(os.path.join(lib, l)):
                if b[:4] == b"\0\0\xff\xff": continue
                o = Obj(b, n)
                for s in o.syms.values():
                    if s["cls"] == 2 and s["sec"] > 0: self.defs.setdefault(s["name"], (o, s))
        for n, b in members(os.path.join(lib, "xboxkrnl.lib")):
            if b[:4] == b"\0\0\xff\xff": ordinal, kind = struct.unpack_from("<HH", b, 16); self.kernel[b[20:].split(b"\0")[0].decode()] = ordinal, kind & 3
        todo = [self.defs[n] for n in self.wanted()]; va = NEW_VA + 16; kept = []; literal = {}; missing = []
        while todo:
            o, s = todo.pop(0); sec = o.secs[s["sec"] - 1]
            if sec["va"] is not None: continue
            if s["name"].startswith(("??_C@", "__real@")):
                if s["name"] in literal: sec["va"] = literal[s["name"]]; continue
                literal[s["name"]] = up(va, max(4, sec["align"]))
            va = up(va, max(16 if sec["ch"] & CODE else 4, sec["align"])); sec["va"] = va; va += sec["size"]; kept.append((o, sec))
            for _, i, _ in sec["rels"]:
                try: p = self.place(o, o.syms[i])
                except Refused as e: missing.append(str(e)); continue
                if type(p) is tuple: todo.append(p)
        if missing: raise Refused("\n".join(sorted(set(missing))))
        for n in self.stubs: self.stubs[n] = va = up(va, 8); va += 6
        image = bytearray(va - NEW_VA); image[:14] = b"BRUTE FORCE DX"
        for n, at in self.stubs.items(): image[at - NEW_VA:at - NEW_VA + 6] = b"\xFF\x25" + struct.pack("<I", self.imports[self.kernel[n][0]])
        for o, sec in kept:
            body = bytearray(sec["data"])
            for off, i, t in sec["rels"]:
                if t not in (6, 0x14): raise Refused(f"{o.src}: relocation type {t:#x} for {o.syms[i]['name']}")
                p = self.place(o, o.syms[i]); to = self.at(p) if type(p) is tuple else p; old = struct.unpack_from("<I", body, off)[0]
                struct.pack_into("<I", body, off, (old + to - (sec["va"] + off + 4 if t == 0x14 else 0)) & 0xFFFFFFFF)
            image[sec["va"] - NEW_VA:sec["va"] - NEW_VA + sec["size"]] = body
        for quiet in ([False, True] if noise else [False]):                         # the build number is that of the normal one
            here, tail, self.steady, count = steady(self.read(self.xsecs[0][1], self.xsecs[0][4]), self.xsecs[0][1], [self.xbe[s[3]:s[3] + s[4]] for s in self.xsecs[1:] if s[1] in (0x386340, 0x3B5B00)], NEW_VA + len(image), [(a, len(b)) for a, b in self.changes().items()], quiet)
            whole = image + bytes(here - NEW_VA - len(image)) + tail
            if not quiet: number = struct.pack("<I", zlib.crc32(whole) & 0x7FFFFFFF)
        print("steady:", ", ".join(f"{n} {m}" for m, n in count.items()) + f"; {len(tail)} bytes"); image = bytearray(whole)
        a = self.at(self.defs["_bf_build"]) - NEW_VA; image[a:a + 4] = number; self.image = bytes(image)
        self.symbols = {n[1:]: self.at(p) for n, p in self.defs.items() if n.startswith("_bf_") and p[0].secs[p[1]["sec"] - 1]["va"]}
        parts = {}
        for o, sec in kept: parts[o.src] = parts.get(o.src, 0) + sec["size"]
        print(f"new section {len(image)} bytes; biggest:", ", ".join(f"{n} {s}" for n, s in sorted(parts.items(), key=lambda x: -x[1])[:6]))

    def wanted(self):
        r = [n for n in self.defs if n.startswith("_bf_")]
        if len([1 for n in CALLS if self.stub(n) in self.defs]) != len(CALLS): raise Refused("no function of ours for " + ", ".join(n for n in CALLS if self.stub(n) not in self.defs))
        return r

    def stub(self, n): return next((d for d in self.defs if d.startswith(f"_bf_{n}@")), None)

    @staticmethod
    def at(p): return p[0].secs[p[1]["sec"] - 1]["va"] + p[1]["value"]

    def place(self, o, s):
        """an address of the game, or (object, symbol)"""
        n = s["name"]
        if n == "__fltused": return 0x9875
        if n in GAME: return GAME[n]
        if s["sec"] > 0: return o, s
        if n in self.defs: return self.defs[n]
        slot = n.startswith("__imp_"); k = n[6:] if slot else n; number, kind = self.kernel.get(k, (None, 0))
        if number is None: raise Refused(f"{o.src}: {n} is not known")
        if number not in self.imports: raise Refused(f"{o.src}: the game does not import {k} ({number}) from the kernel")
        return self.imports[number] if slot or kind else self.stubs.setdefault(n, 0)

    def read(self, va, n):
        for _, v, _, ro, rs in self.xsecs:
            if v <= va and va + n <= v + rs: return self.xbe[ro + va - v:ro + va - v + n]

    def patches(self): return {**self.changes(), **self.steady}

    def changes(self):
        out = {}
        for n, (was, places) in CALLS.items():
            to = self.at(self.defs[self.stub(n)])
            for a in places:
                if self.read(a, 5) != b"\xE8" + struct.pack("<I", (was - a - 5) & 0xFFFFFFFF): raise Refused(f"{a:#x} does not call {n}")
                out[a] = b"\xE8" + struct.pack("<I", (to - a - 5) & 0xFFFFFFFF)
        for a, (was, n) in self.hooks.items():
            if self.read(a, 5) != b"\xE8" + struct.pack("<I", (was - a - 5) & 0xFFFFFFFF): raise Refused(f"{a:#x} does not call {was:#x}")
            out[a] = b"\xE8" + struct.pack("<I", (self.at(self.defs[n]) - a - 5) & 0xFFFFFFFF)
        for a, (was, n) in TABLES.items():
            if self.read(a, 4) != struct.pack("<I", was): raise Refused(f"{a:#x} is not {was:#x}")
            out[a] = struct.pack("<I", self.at(self.defs[n]))
        for a, (was, new) in EDITS.items():
            if self.read(a, len(was) // 2).hex() != was: raise Refused(f"{a:#x} is not what it should be")
            out[a] = bytes.fromhex(new)
        for a, (was, n) in JUMPS.items():
            if self.read(a, len(was) // 2).hex() != was: raise Refused(f"{a:#x} is not what it should be")
            out[a] = b"\xE9" + struct.pack("<I", (self.at(self.defs[n]) - a - 5) & 0xFFFFFFFF) + b"\x90" * (len(was) // 2 - 5)
        return out

CONSOLE_TITLE = 0x42464458                                                    # "BFDX", not the game's own 0x4d53xxxx: a save folder of its own

def write_xbe(p, console=False, debug=False):
    d = bytearray(p.xbe); u = lambda o: struct.unpack_from("<I", d, o)[0]; n, table = u(0x11C), u(0x120) - BASE; image = p.image
    heads = [list(struct.unpack_from("<9I20s", d, table + i * 56)) for i in range(n)]
    if max(h[1] + h[2] for h in heads) > NEW_VA: raise Refused("the image reaches into the new section")
    free = 0xEA0; size = (n + 1) * 56; end = free + size + 16
    if any(d[free:end]) or end > u(0x108): raise Refused("no room in the header")
    raw = up(len(d), 0x1000); d += b"\0" * (raw - len(d)) + image; d += b"\0" * (up(len(d), 0x1000) - len(d))
    name = free + size; d[name:name + len(SECTION) + 1] = SECTION + b"\0"; refs = name + 12
    heads.append([0x7, NEW_VA, len(image), raw, len(image), BASE + name, 0, BASE + refs, BASE + refs + 2, b""])
    for a, b in p.patches().items():
        h = next(h for h in heads if h[1] <= a < h[1] + h[4]); d[h[3] + a - h[1]:h[3] + a - h[1] + len(b)] = b
    for i, h in enumerate(heads):
        h[9] = hashlib.sha1(struct.pack("<I", h[4]) + d[h[3]:h[3] + h[4]]).digest(); struct.pack_into("<9I20s", d, free + i * 56, *h)
    struct.pack_into("<I", d, 0x11C, n + 1); struct.pack_into("<I", d, 0x120, BASE + free); struct.pack_into("<I", d, 0x10C, up(NEW_VA + len(image), 0x20) - BASE)
    if console or debug:
        cert = u(0x118) - BASE; struct.pack_into("<I", d, cert + 8, CONSOLE_TITLE); d[cert + 0xC:cert + 0x5C] = "Brute Force DX".encode("utf-16le").ljust(80, b"\0")
        struct.pack_into("<I", d, cert + 0x9C, u(cert + 0x9C) | 0xC00001FF)     # may run from the hard disk
    if debug:                                                                   # the start and the kernel table are hidden with another key on a debug console
        struct.pack_into("<I", d, 0x128, u(0x128) ^ 0xA8FC57AB ^ 0x94859D4B); struct.pack_into("<I", d, 0x158, u(0x158) ^ 0x5B6D40B6 ^ 0xEFB1F152)
    return bytes(d)

def write_iso(xbe, name="dx.iso"):
    """the executable goes behind the end of the copy, and the directory entry is pointed at it"""
    iso = os.path.join(C["discs"], name); end = os.path.getsize(C["iso"])
    if os.path.abspath(iso) == os.path.abspath(C["iso"]): raise Refused("the test disc would be your own image")
    if not os.path.exists(iso): shutil.copyfile(C["iso"], iso + ".tmp"); os.replace(iso + ".tmp", iso)
    with open(iso, "r+b") as f:
        f.seek(0x10000 + 20); root, size = struct.unpack("<II", f.read(8)); f.seek(root * SECTOR); t = f.read(size); o = t.lower().index(b"default.xbe") - 14
        f.seek(end); f.write(xbe); f.truncate(up(end + len(xbe), 0x8000)); f.seek(root * SECTOR + o + 4); f.write(struct.pack("<II", end // SECTOR, len(xbe)))
    return iso

if __name__ == "__main__":
    try:
        for a in [a for a in sys.argv if a.startswith("--as=")]: sys.argv.remove(a); FLAGS += [f'/DBF_VERSION="{int(a[5:])}"']
        if set(sys.argv[1:]) - {"--test", "--iso", "--noise", "--record"}: sys.exit(__doc__)
        noise = "--noise" in sys.argv; p = Program("--test" in sys.argv, noise, "--record" in sys.argv); xbe = write_xbe(p); out = os.path.join(HERE, "out")
        if not noise: json.dump(p.symbols, open(os.path.join(out, "symbols.json"), "w"), indent=1)
        file = "noise.xbe" if noise else "default.xbe"; open(os.path.join(out, file), "wb").write(xbe); print("out/" + file, len(xbe), "bytes")
        for f, a in (("console", (True, False)), ("debug", (True, True))):
            if not noise: open(os.path.join(out, f + ".xbe"), "wb").write(write_xbe(p, *a))
        if "--iso" in sys.argv: print(write_iso(xbe, "dx-noise.iso" if noise else "dx.iso"))
    except Refused as e: sys.exit("REFUSED:\n" + str(e))
