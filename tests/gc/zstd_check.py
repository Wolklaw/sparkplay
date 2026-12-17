"""Cross-checks core/gc/zstd.c against Python's compression.zstd.
usage: python3 -I zstd_check.py <zstd_test binary> <workdir>
Generates data of several kinds and sizes, compresses it at many levels (with and without
checksums, one-shot and streamed), and has the C decoder reproduce it."""
import os, random, struct, subprocess, sys
from compression import zstd

exe, work = sys.argv[1], sys.argv[2]
rng = random.Random(1234)
CP = zstd.CompressionParameter

def words(n):
    vocab = [bytes(rng.choices(b"abcdefghijklmnopqrstuvwxyz", k=rng.randint(2, 9))) for _ in range(400)]
    out = bytearray()
    while len(out) < n:
        out += rng.choice(vocab) + rng.choice([b" ", b" ", b", ", b".\n"])
    return bytes(out[:n])

def structured(n):
    out = bytearray()
    i = 0
    while len(out) < n:
        out += struct.pack(">IHHf", i * 4, rng.randint(0, 40), i % 7, rng.random() * 100)
        i += 1
    return bytes(out[:n])

def mixed(n):
    out = bytearray()
    while len(out) < n:
        k = rng.randint(0, 3)
        m = rng.randint(1, 3000)
        out += [os.urandom(m), bytes(m), words(m), bytes([rng.randint(0, 255)]) * m][k]
    return bytes(out[:n])

kinds = {"words": words, "struct": structured, "mixed": mixed,
         "random": lambda n: rng.randbytes(n), "zero": lambda n: bytes(n),
         "skew": lambda n: bytes(rng.choices(range(256), weights=[1 + (i < 8) * 200 for i in range(256)], k=n))}
sizes = [0, 1, 2, 5, 31, 32, 100, 1000, 4097, 65535, 131072, 131073, 300000, 1 << 20, 3_500_000, 6_000_000]
levels = [1, 3, 9, 19, 22, -3]

fails = n = 0
def check(name, comp, data):
    global fails, n
    cp, ep = os.path.join(work, "c.zst"), os.path.join(work, "e.bin")
    open(cp, "wb").write(comp); open(ep, "wb").write(data)
    r = subprocess.run([exe, cp, ep], capture_output=True, text=True)
    n += 1
    if r.returncode:
        fails += 1
        print("FAIL", name, r.stdout.strip(), r.stderr.strip())
        keep = os.path.join(work, "fail%d" % fails)
        os.replace(cp, keep + ".zst"); os.replace(ep, keep + ".bin")

for kind, gen in kinds.items():
    for size in sizes:
        if kind in ("zero", "skew") and size > 1 << 20: continue
        data = gen(size)
        for lv in levels:
            if lv == 22 and size > 1 << 20: continue
            cs = rng.choice([0, 1])
            opts = {CP.compression_level: lv, CP.checksum_flag: cs}
            check(f"{kind}/{size}/L{lv}/ck{cs}", zstd.compress(data, options=opts), data)
            if size and lv in (3, 19):
                # streamed in pieces: no content size in the header, several blocks
                c = zstd.ZstdCompressor(options={CP.compression_level: lv, CP.checksum_flag: 1})
                out = bytearray()
                for i in range(0, size, 100000):
                    out += c.compress(data[i:i + 100000])
                out += c.flush()
                check(f"{kind}/{size}/L{lv}/stream", bytes(out), data)

# several frames back to back, with a skippable frame between
a, b = words(70000), structured(90000)
skip = struct.pack("<II", 0x184D2A5B, 5) + b"hello"
check("multiframe", zstd.compress(a) + skip + zstd.compress(b), a + b)
# a small window
data = mixed(2_000_000)
check("window10", zstd.compress(data, options={CP.compression_level: 19, CP.window_log: 10}), data)
check("long-match", zstd.compress(data + data, options={CP.compression_level: 19, CP.enable_long_distance_matching: 1, CP.window_log: 24}), data + data)
print(f"{n - fails}/{n} cases match")
sys.exit(1 if fails else 0)
