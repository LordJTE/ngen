"""Makes the loops of two engines and listens to where they repeat, and looks into the zip files with them.

    loops_test.py <ngen_cli>
"""
import json
import os
import subprocess
import sys
import tempfile
import wave
import zipfile
from array import array

wrong = 0
with tempfile.TemporaryDirectory() as folder:
    for engine in ('jeep_willys', 'red_bull_rb1'):
        path = os.path.join(folder, engine)
        subprocess.run([sys.argv[1], '--preset', engine, '--sound', 'real', '--loops', path], check=True, stderr=subprocess.DEVNULL)
        files = sorted(os.listdir(path))
        kinds = {kind: sum(f.startswith(kind) for f in files) for kind in ('on_', 'off_')}
        if kinds['on_'] < 6 or kinds['on_'] != kinds['off_']:
            print('WRONG', engine, kinds)
            wrong += 1
        for name in files:
            with wave.open(os.path.join(path, name)) as file:
                rate, sound = file.getframerate(), array('h', file.readframes(file.getnframes()))
            rpm = float(name[:-4].split('_')[1])
            cycles = len(sound) / rate * rpm / 120
            steps = sorted(abs(a - b) for a, b in zip(sound, sound[1:]))
            seam, usual = abs(sound[0] - sound[-1]), steps[int(len(steps) * 0.999)]
            if seam > 1.5 * usual + 8 or abs(cycles - round(cycles)) > 0.02 or max(sound) < 300:
                print('WRONG', engine, name, 'seam', seam, 'beside', usual, 'cycles', cycles, 'peak', max(sound))
                wrong += 1
    # The download: one engine of one's own as it is, and one through the recordings, which have to be credited.
    plan = '{"shape":"v90","cylinders":8,"bore_mm":101,"stroke_mm":88,"redline_rpm":6500}'
    for engine, sound, inside, folders, credits in (
            (['--plan', plan], ['--sound', 'real'], [], '5_6_v8', []),
            (['--preset', 'jeep_willys'], ['--sound', 'recorded', '--place', 'tunnel'], ['--seat', '1'], 'jeep_willys', ['underground station', 'inside of a car', 'CC BY 4.0']),
            (['--preset', 'jeep_willys'], ['--sound', 'recorded', '--recordings', '0'], [], 'jeep_willys', [])):
        path = os.path.join(folder, 'sounds.zip')
        subprocess.run([sys.argv[1], *engine, *sound, *inside, '--zip', path], check=True, stderr=subprocess.DEVNULL)
        with zipfile.ZipFile(path) as pack:
            names = [name.partition('/') for name in pack.namelist()]
            papers = {file: pack.read(f'{top}/{file}').decode() for top, _, file in names if not file.endswith('.wav')}
            thanks = papers.get('CREDITS.txt', '')
            fine = pack.testzip() is None and {top for top, _, _ in names} == {folders} and len(names) - len(papers) >= 12
            fine = fine and json.loads(papers['engine.json'])['block'] and bool(thanks) == bool(credits) == ('CREDITS.txt' in papers['README.txt'])
            if not fine or not all(each in thanks for each in credits):
                print('WRONG', path, names, thanks)
                wrong += 1
print('all fine' if not wrong else f'{wrong} wrong')
sys.exit(wrong > 0)
