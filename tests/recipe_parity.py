"""Checks that the C++ recipes are the ones that Gunkride's recipes.py writes, number by number.

    python3 recipe_parity.py <ngen_cli> <reference folder>
"""

import subprocess
import sys
import types

program, folder = sys.argv[1:]
sys.dont_write_bytecode = True
sys.path.insert(0, folder)
# recipes.py wants these to measure Gunkride's loops, which writing a recipe doesn't need.
sys.modules["make_sounds"] = types.SimpleNamespace(HERE=".", OUT=".")
sys.modules.setdefault("numpy", types.SimpleNamespace())
import engines
import recipes


def words(text):
    for line in text.strip().splitlines():
        yield [float(word) if word[0] in "-.0123456789" else word for word in line.split()]


wrong = 0
for name in engines.ALL:
    mine = list(words(subprocess.run([program, "--preset", name, "--print-recipe"], capture_output=True, text=True, check=True).stdout))
    # The loudness and the pops come from elsewhere, so take over what C++ has.
    sound = next(line for line in mine if line[0] == "sound")
    pops = next(line for line in mine if line[0] == "pops")[1]
    theirs = list(words(recipes.recipe(name, pops, sound[5], sound[6])))
    for number, (a, b) in enumerate(zip(mine, theirs)):
        if a != b:
            print(f"{name} line {number + 1}: C++ {a}, Python {b}")
            wrong += 1
    if len(mine) != len(theirs):
        print(f"{name}: {len(mine)} lines in C++, {len(theirs)} in Python")
        wrong += 1
print(f"{len(engines.ALL)} engines, {wrong} differences")
sys.exit(wrong > 0)
