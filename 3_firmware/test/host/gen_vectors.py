#!/usr/bin/env python3
"""jolt's decoder baseline (tools/fixtures/meb_platform_baseline.json) -> C test vectors.
   python3 gen_vectors.py <jolt>/tools/fixtures/meb_platform_baseline.json > vectors.h"""
import json, sys
d = json.load(open(sys.argv[1]))
print("/* GENERATED from jolt's meb_platform_baseline.json */")
print("typedef struct { int q; int nframes; unsigned char f[8][8]; unsigned char fl[8]; int nexp; struct { const char *name; int isnull; double v; int rounded; } e[8]; } vec_t;")
print("static const vec_t VEC[] = {")
n = 0
for row in d["rows"]:
    names = [row["name"]] + list(row["also"])
    for case in row["decoded"]:
        frames = []
        for line in case["response"].split("\n"):
            h = "".join(c for c in line if c in "0123456789abcdefABCDEF")
            h = h[3:] if len(h) % 2 else h[8:]
            frames.append([int(h[i:i + 2], 16) for i in range(0, len(h), 2)])
        v = case["value"]
        exp = []
        if isinstance(v, dict):
            exp.append((names[0], v["val"], 0))
            for nm in names[1:]:
                exp.append((nm, v["further"].get(nm), 1))
        else:
            exp.append((names[0], v, 0))
            for nm in names[1:]:
                exp.append((nm, None, 2))      # jolt returns null as a whole here; not comparable per value
        fr = ", ".join("{" + ", ".join(str(b) for b in f) + "}" for f in frames)
        ex = ", ".join('{"%s", %d, %r, %d}' % (nm, val is None, 0.0 if val is None else float(val), rd) for nm, val, rd in exp)
        print("  { %d, %d, {%s}, {%s}, %d, {%s} }," % (row["order"], len(frames), fr, ", ".join(str(len(f)) for f in frames), len(exp), ex))
        n += 1
print("};")
print("#define NVEC %d" % n)
