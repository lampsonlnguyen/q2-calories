#!/usr/bin/env python3
"""Checks defaults/foods.tsv: kind, name, calories, serving, with no name twice."""
import pathlib, sys
seen = set()
count = {"in": 0, "out": 0}
for n, line in enumerate(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8").splitlines(), 1):
    if not line or line.startswith("#"):
        continue
    part = line.split("\t")
    where = f"line {n}: {line!r}"
    assert len(part) == 4, where
    kind, name, cal, serving = part
    assert kind in count, where
    assert 0 < len(name) < 28 and name.isascii() and name == name.strip(), where
    assert cal.isdigit() and int(cal) <= 2000, where
    assert 0 < len(serving) < 28 and serving.isascii(), where
    assert (kind, name.lower()) not in seen, "twice, " + where
    seen.add((kind, name.lower()))
    count[kind] += 1
assert sum(count.values()) <= 700
print("foods.tsv:", count["in"], "foods,", count["out"], "activities")
