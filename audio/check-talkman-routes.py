#!/usr/bin/env python3
"""Check wired playback and combined speaker/SCO PCM routes offline."""
import argparse
from pathlib import Path
import xml.etree.ElementTree as ET


def check_audio(directory, kernel=None):
    errors = []
    graph = {p.attrib['name']: p for p in ET.parse(directory / 'mixer_paths.xml').getroot().findall('path')}
    backend = {d.attrib['name']: d.attrib for d in ET.parse(directory / 'audio_platform_info.xml').findall('backend_names/device')}

    def controls(name, active=()):
        if name in active:
            raise ValueError(f'path cycle: {active + (name,)}')
        result = {}
        for item in graph[name]:
            if item.tag == 'ctl':
                result[item.attrib['name']] = item.attrib['value']
            elif item.tag == 'path':
                result.update(controls(item.attrib['name'], active + (name,)))
        return result

    def require(ok, message):
        if not ok:
            errors.append(message)

    for name in ('SPEAKER', 'SPEAKER_SAFE', 'SPEAKER_REVERSE'):
        entry = backend['SND_DEVICE_OUT_' + name]
        require((entry['backend'], entry['interface']) == ('speaker', 'QUAT_MI2S_RX'), f'{name}: incorrect backend')
    for name in ('speaker', 'speaker-reverse'):
        ctl = controls(name)
        require(ctl.get('TAS2552 Input Channel Mux') == 'Mono' and ctl.get('TAS2552 Mute') == '0',
                f'{name}: not mixing both channels into the mono amp')
    for name in ('SPEAKER_AND_HEADPHONES', 'SPEAKER_SAFE_AND_HEADPHONES', 'SPEAKER_AND_LINE', 'SPEAKER_SAFE_AND_LINE'):
        entry = backend['SND_DEVICE_OUT_' + name]
        require((entry['backend'], entry['interface']) == ('speaker-and-headphones', 'QUAT_MI2S_RX-and-SLIMBUS_0_RX'),
                f'{name}: incorrect combination backend')
    streams = {'deep-buffer-playback': 1, 'low-latency-playback': 5, 'audio-ull-playback': 3}
    streams.update({f'compress-offload-playback{num if num > 1 else ""}': pcm
                    for num, pcm in enumerate((4, 7, 10, 11, 12, 13, 14, 15, 16), 1)})
    driver = (kernel / 'sound/soc/msm/qdsp6v2/msm-pcm-routing-v2.c').read_text() if kernel else None
    if kernel:
        tas = (kernel / 'sound/soc/codecs/tas2552.c').read_text()
        require('"TAS2552 Input Channel Mux"' in tas and '"Mono"' in tas, 'TAS driver missing mono control')
    for stream, fe in streams.items():
        mode = {f'{be} Audio Mixer MultiMedia{fe}': '1' for be in ('QUAT_MI2S_RX', 'SLIMBUS_0_RX')}
        require(controls(stream + ' speaker-and-headphones') == mode, f'{stream}: combo does not feed both outputs')
        for be, dev in (('QUAT_MI2S_RX', 'speaker'), ('SLIMBUS_0_RX', 'headphones')):
            require(controls(f'{stream} {dev}') == {f'{be} Audio Mixer MultiMedia{fe}': '1'}, f'{stream}: wrong {dev} route')
            if driver is not None:
                require(f'{{"{be} Audio Mixer", "MultiMedia{fe}", "MM_DL{fe}"}}' in driver, f'{stream}: absent kernel DAPM leg {be}')
    # The 24 MSM8992 CAF HAL appends this product's literal backend suffix to
    # a single PCM usecase, even though it enables the two endpoints separately.
    sco = backend['SND_DEVICE_OUT_SPEAKER_AND_BT_SCO']
    require(sco['interface'] == 'QUAT_MI2S_RX-and-SEC_AUX_PCM_RX', 'unexpected combined SCO interface')
    for stream, fe in (('low-latency-playback', 5), ('audio-ull-playback', 3), ('deep-buffer-playback', 1)):
        combo = f"{stream} {sco['backend']}"
        bt_leg = {f'SEC_AUX_PCM_RX Audio Mixer MultiMedia{fe}': '1'}
        speaker_leg = {f'QUAT_MI2S_RX Audio Mixer MultiMedia{fe}': '1'}
        require(controls(f'{stream} bt-sco') == bt_leg, f'{stream}: SCO-only output changed')
        if combo not in graph:
            errors.append(f'missing combined PCM mixer path: {combo}')
        else:
            require(controls(combo) == {**speaker_leg, **bt_leg},
                    f'{combo}: expected only speaker and SCO on this frontend')
        if driver is not None:
            require(f'{{"SEC_AUX_PCM_RX Audio Mixer", "MultiMedia{fe}", "MM_DL{fe}"}}' in driver,
                    f'{combo}: absent kernel DAPM leg SEC_AUX_PCM_RX')
    if errors:
        raise SystemExit('\n'.join(errors))
    print(f'PASS: {len(streams)} wired and 3 combined SCO playback graphs (static, not on hardware)')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--audio', type=Path, default=Path(__file__).resolve().parent)
    cli.add_argument('--kernel', type=Path, help='selected MSM kernel source, for DAPM checks')
    args = cli.parse_args()
    check_audio(args.audio, args.kernel)
