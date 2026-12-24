"""Checks the presets against a checkout of Gunkride itself: the recipes in sounds/engines and the torque,
revs and gears in cars.

    python3 gunkride_parity.py <ngen_cli> <gunkride folder>
"""

import json
import os
import re
import subprocess
import sys
import tempfile

program, game = sys.argv[1:]
# What scenes/car.tscn and the scripts have when a car doesn't change it.
USUAL = {"Engine:peak_torque": 380, "Engine:max_rpm": 7600, "Gearbox:ratios": [17.0, 12.0, 9.0, 7.2, 6.0],
         "Gearbox:shift_up_rpm": 6900, "Gearbox:shift_down_rpm": 5400, "Gearbox:wheel_radius": 0.33}
NAMES = {"Engine:peak_torque": "peak_torque_nm", "Engine:max_rpm": "max_rpm", "Gearbox:ratios": "ratios",
         "Gearbox:shift_up_rpm": "shift_up_rpm", "Gearbox:shift_down_rpm": "shift_down_rpm", "Gearbox:wheel_radius": "wheel_radius_m"}


def words(text):
    return [[float(word) if word[0] in "-.0123456789" else word for word in line.split()] for line in text.strip().splitlines()]


wrong = checked = 0
for file in sorted(os.listdir(os.path.join(game, "cars"))):
    if not file.endswith(".tres"):
        continue
    name = file[:-5]
    checked += 1
    with open(os.path.join(game, "sounds", "engines", file)) as voice:
        theirs = words(re.search(r'recipe = "([^"]*)"', voice.read())[1])
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "engine.json")
        mine = words(subprocess.run([program, "--preset", name, "--print-recipe", "--export-json", path], capture_output=True, text=True, check=True).stdout)
        with open(path) as saved:
            drive = json.load(saved)["drive"]
    for a, b in zip(mine, theirs):
        if a != b:
            print(f"{name}: Ngen {a}, Gunkride {b}")
            wrong += 1
    wrong += len(mine) != len(theirs)
    with open(os.path.join(game, "cars", file)) as car:
        text = car.read()
    for key, usual in USUAL.items():
        found = re.search(re.escape(f'NodePath("{key}"): ') + r"(?:Array\[float\]\()?(\[[^\]]*\]|[-\d.]+)", text)
        wanted = json.loads(found[1]) if found else usual
        if drive[NAMES[key]] != wanted:
            print(f"{name} {key}: Ngen {drive[NAMES[key]]}, Gunkride {wanted}")
            wrong += 1
print(f"{checked} cars, {wrong} differences")
sys.exit(wrong > 0 or checked == 0)
