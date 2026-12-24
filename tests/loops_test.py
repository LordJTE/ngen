"""Makes the loops of two engines and listens to where they repeat.  loops_test.py <ngen_cli>"""
import os
import subprocess
import sys
import tempfile
import wave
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
print('all fine' if not wrong else f'{wrong} wrong')
sys.exit(wrong > 0)
