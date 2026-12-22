#!/usr/bin/env python3
"""msm_therm steps of thermal-engine-talkman.conf are never looser than the
19.1 Lumia 950 ones or the previous ones of this tree. Host check only."""
from pathlib import Path

# (action, limits as {temperature: frequency}) from 19.1 and the earlier file.
BOUNDS = {
    'MONITOR-BOARD-A57': ({48: 1632000, 52: 1344000, 56: 960000},
                          {50: 1440000, 54: 1248000, 58: 960000}),
    'MONITOR-BOARD-A53': ({52: 1248000, 56: 960000}, {56: 1248000, 60: 960000}),
    'MONITOR-BOARD-GPU': ({52: 450000000, 56: 300000000},
                          {52: 490000000, 56: 367000000, 60: 300000000}),
}
text = (Path(__file__).resolve().parents[3] /
        'configs/thermal-engine-talkman.conf').read_text()
for name, references in BOUNDS.items():
    body = text.split(f'[{name}]\n')[1].split('\n\n')[0]
    keys = {line.split()[0]: line.split()[1:] for line in body.splitlines()}
    on = [int(v) // 1000 for v in keys['thresholds']]
    off = [int(v) // 1000 for v in keys['thresholds_clr']]
    limit = [int(v) for v in keys['action_info']]
    assert len(on) == len(off) == len(limit) == len(keys['actions']), name
    assert on == sorted(on) and off == sorted(off), name
    assert limit == sorted(limit, reverse=True), name
    assert all(c < t for c, t in zip(off, on)), name
    for reference in references:
        for temperature, frequency in reference.items():
            now = min(f for t, f in zip(on, limit) if t <= temperature)
            assert now <= frequency, (name, temperature, now, frequency)
print('OK: talkman thermal steps')
