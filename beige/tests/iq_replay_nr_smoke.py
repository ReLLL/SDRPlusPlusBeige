#!/usr/bin/env python3
"""Verify audible NR2/neural processing on IQ replay without changing live RF."""
import argparse
import json
from pathlib import Path
import statistics
import subprocess
import time
import urllib.request
import wave

import numpy as np


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--port', type=int, default=18888)
    args = parser.parse_args()
    app = args.app.resolve()
    args.work.mkdir(exist_ok=False)
    profile = args.work / 'profile'
    profile.mkdir()
    names = {'File Source': 'file_source', 'Radio': 'radio',
             'Noise Reduction logmmse': 'noise_reduction_logmmse',
             'Null Audio Sink': 'null_audio_sink', 'Recorder': 'recorder'}
    (profile / 'config.json').write_text(json.dumps({
        'modulesDirectory': str(profile / 'no-modules'),
        'resourcesDirectory': str(app / 'Contents/Resources'),
        'modules': [str(app / f'Contents/Plugins/{value}.dylib') for value in names.values()],
        'moduleInstances': {key: {'module': value, 'enabled': True} for key, value in names.items()},
        'source': 'File', 'frequency': 7100000, 'waterfallReplay': True,
        'maximized': False, 'windowSize': {'w': 1200, 'h': 800},
    }))
    fixture = args.work / 'noise-iq_7100000Hz.wav'
    rng = np.random.default_rng(179)
    # A stationary noisy AM carrier. Suppression here proves DSP engagement,
    # not speech intelligibility; human listening remains a separate check.
    with wave.open(str(fixture), 'wb') as wav:
        wav.setparams((2, 2, 800000, 0, 'NONE', 'not compressed'))
        for sec in range(24):
            t = (np.arange(800000) + sec * 800000) / 800000
            noise = rng.standard_normal(48000)
            bins = np.fft.rfft(noise)
            bins[:400] = 0
            bins[3500:] = 0
            noise = np.fft.irfft(bins)
            noise /= np.std(noise)
            af = np.interp(np.arange(800000) * .06, np.arange(48000), noise)
            z = (.18 + .012 * af + .025 * np.cos(2 * np.pi * 900 * t)) * np.exp(2j * np.pi * 20000 * t)
            wav.writeframes((np.column_stack((z.real, z.imag)) * 32767).astype('<i2').tobytes())

    url = f'http://127.0.0.1:{args.port}'

    def req(path, value=None):
        data = value.encode() if value is not None else None
        with urllib.request.urlopen(urllib.request.Request(url + path, data=data), timeout=20) as response:
            return response.read().decode()

    def state():
        return json.loads(req('/proc/iq-replay/status'))

    def wait(predicate):
        for _ in range(200):
            assert process.poll() is None, process.returncode
            try:
                if predicate():
                    return
            except (OSError, ValueError):
                pass
            time.sleep(.1)
        raise AssertionError('Receiver state timed out')

    def command(cmd, value):
        return req('/module/Radio/command', json.dumps({'cmd': cmd, 'args': value}))

    audio = '/proc/modules/noise_reduction_logmmse/Noise%20Reduction%20logmmse/audio/Radio/'

    def select(method):
        req(audio + 'nr2', 'false')
        req(audio + 'neural', 'false')
        if method != 'off':
            req(audio + method, 'true')

    def seek():
        s = state()
        req('/proc/iq-replay/seek', json.dumps({'receiver': 'Radio', 'epoch': s['epoch'],
                                              'sample': 800000, 'frequency': 7120000}))
        assert state()['replaying'], state()

    def measure():
        time.sleep(1.2)
        power, rms, fps = [], [], []
        before = state()
        for _ in range(6):
            a = np.asarray(json.loads(req('/proc/null_audio_sink/audio')), dtype=float)
            assert a.size >= 2048 and np.isfinite(a).all()
            bins = np.abs(np.fft.rfft((a - a.mean()) * np.hanning(len(a)))) ** 2
            frequencies = np.fft.rfftfreq(len(a), 1 / 48000)
            power.append(float(np.sum(bins[(frequencies >= 2000) & (frequencies <= 3200)])))
            rms.append(float(np.sqrt(np.mean(a * a))))
            fps.append(json.loads(req('/proc/display/spectrum-stats'))['ui_fps'])
            time.sleep(.2)
        after = state()
        assert after['audio_rendered'] > before['audio_rendered']
        assert after['audio_underruns'] == before['audio_underruns'], (before, after)
        assert int(req('/proc/null_audio_sink/invalid_samples')) == 0
        return {'noise_power': statistics.median(power), 'rms': statistics.median(rms),
                'fps': statistics.median(fps), 'underruns': after['audio_underruns']}

    with (args.work / 'receiver.log').open('w') as log:
        process = subprocess.Popen([str(app / 'Contents/MacOS/sdrpp'), '-r', str(profile),
                                    '--http', str(args.port)], stdout=log, stderr=subprocess.STDOUT)
        try:
            wait(lambda: json.loads(req('/status'))['ready'])
            req('/proc/null_audio_sink/select', 'Radio')
            req('/proc/null_audio_sink/realtime', 'true')
            req('/module/File%20Source/command', json.dumps({'cmd': 'set_path', 'args': str(fixture)}))
            command('set_demod', 'AM')
            command('set_bandwidth', '8000')
            req('/vfo/set_offset?name=Radio&offset=20000')
            req(audio.replace('audio/Radio/', 'baseband_nr'), 'false')
            select('off')
            req('/proc/iq-replay/enabled', 'true')
            req('/sdr/start')
            wait(lambda: state()['head'] > 800000 * 12)
            req('/sdr/stop')
            time.sleep(.2)
            live = json.loads(req('/proc/display/ham-band-state'))
            results = {}
            for method in ['off', 'nr2', 'neural', 'off_again']:
                select('off' if method == 'off_again' else method)
                seek()
                results[method] = measure()
                print(json.dumps({method: results[method]}), flush=True)
            for method in ['nr2', 'neural']:
                ratio = results[method]['noise_power'] / results['off']['noise_power']
                assert ratio < .7, (method, ratio, results)  # Actual listening samples, not just checkboxes.
                results[method]['noise_ratio'] = ratio
            assert .5 < results['off_again']['noise_power'] / results['off']['noise_power'] < 2
            # Changes while playing must not rebuild/seek the decoder.
            for method in ['nr2', 'neural', 'off', 'neural', 'nr2']:
                before = state()
                select(method)
                time.sleep(.7)
                after = state()
                assert after['replaying'] and after['revision'] == before['revision']
                assert after['cursor'] > before['cursor'] and after['frequency'] == before['frequency']
                stats = json.loads(req(audio + 'replay'))
                assert stats['method'] == {'off': 0, 'nr2': 1, 'neural': 2}[method], stats
                assert stats['output_frames'] > 0 and stats['status'] >= 0, stats
                results.setdefault('switches', []).append(stats)
            for option in ['detail', 'syllables', 'voice_lift']:
                req(audio + option, 'true')
            select('neural')
            results['modes'] = []
            for mode in ['USB', 'LSB', 'AM', 'DSB', 'NFM', 'CW', 'RAW', 'WFM', 'AM']:
                command('set_demod', '0' if mode == 'NFM' else mode)
                command('set_bandwidth', '8000' if mode in ['AM', 'DSB'] else '2800')
                seek()
                time.sleep(.6)
                stats = json.loads(req(audio + 'replay'))
                assert stats['method'] == (0 if mode in ['CW', 'RAW', 'WFM'] else 2), (mode, stats)
                assert int(req('/proc/null_audio_sink/invalid_samples')) == 0
                results['modes'].append({'mode': mode, **stats})
            for key in ['spectrum_center', 'vfo_offset', 'center_tuning', 'single_click_vfo']:
                assert json.loads(req('/proc/display/ham-band-state'))[key] == live[key]
            before = state()
            req('/module/Noise%20Reduction%20logmmse/disable', 'true')
            time.sleep(.4)
            assert state()['replaying'] and state()['revision'] == before['revision']
            req('/module/Noise%20Reduction%20logmmse/enable', 'true')
            time.sleep(.8)
            stats = json.loads(req(audio + 'replay'))
            assert stats['method'] == 2 and stats['status'] == 1, stats
            assert state()['revision'] == before['revision']
            results['disable_enable'] = stats
            req('/sdr/start')
            wait(lambda: state()['head'] > 800000 * 6)
            seek()
            for method in ['nr2', 'neural']:
                select(method)
                before = state()
                time.sleep(1.2)
                stats = json.loads(req(audio + 'replay'))
                live_cpu = float(req(audio + method + '_cpu'))
                after = state()
                assert after['replaying'] and after['revision'] == before['revision']
                assert after['head'] > before['head'] and after['cursor'] > before['cursor']
                assert stats['status'] == 1 and stats['cpu'] >= 0 and live_cpu >= 0, (method, stats, live_cpu)
                assert int(req('/proc/null_audio_sink/invalid_samples')) == 0
                results.setdefault('simultaneous_live', []).append({'method': method, 'live_cpu': live_cpu, **stats})
            req('/proc/audio-rewind/live', 'true')
            assert not state()['replaying']
            req('/sdr/stop')
            req('/exit')
            assert process.wait(timeout=20) == 0
            (args.work / 'results.json').write_text(json.dumps(results, indent=2))
        finally:
            if process.poll() is None:
                req('/exit')
                process.wait(timeout=20)


if __name__ == '__main__':
    main()
