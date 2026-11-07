#!/usr/bin/env python3
"""Test toolbar recording, tuning locks and IQ WAV reopening in a disposable receiver."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import time
import urllib.request

import numpy as np


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--fixture', type=Path, required=True)
    parser.add_argument('--port', type=int, default=18891)
    args = parser.parse_args()
    app = args.app.resolve()
    args.work.mkdir(exist_ok=False)
    profile = args.work / 'profile'
    profile.mkdir()
    assert args.fixture.is_file()
    names = {'File Source': 'file_source', 'Radio': 'radio', 'Noise Reduction logmmse': 'noise_reduction_logmmse',
             'Null Audio Sink': 'null_audio_sink', 'Recorder': 'recorder'}
    (profile / 'config.json').write_text(json.dumps({
        'modulesDirectory': str(profile / 'no-modules'), 'resourcesDirectory': str(app / 'Contents/Resources'),
        'modules': [str(app / f'Contents/Plugins/{value}.dylib') for value in names.values()],
        'moduleInstances': {key: {'module': value, 'enabled': True} for key, value in names.items()},
        'source': 'File', 'frequency': 7100000, 'maximized': False, 'windowSize': {'w': 1200, 'h': 800},
    }))
    (profile / 'recorder_config.json').write_text(json.dumps({'Recorder': {'sampleType': 3, 'stereo': True, 'audioStream': 'Radio'}}))
    url = f'http://127.0.0.1:{args.port}'

    def req(path, value=None):
        with urllib.request.urlopen(urllib.request.Request(url + path,
                data=value.encode() if value is not None else None), timeout=20) as response:
            return response.read().decode()

    def get(path):
        return json.loads(req(path))

    def wait(predicate):
        for _ in range(200):
            assert process.poll() is None, process.returncode
            try:
                if predicate():
                    return
            except OSError:
                pass
            time.sleep(.1)
        raise AssertionError('Receiver state timed out')

    def command(module, cmd, arg=''):
        return get_command(req('/module/' + module + '/command', json.dumps({'cmd': cmd, 'args': arg})))

    def get_command(value):
        return json.loads(value)

    def recording():
        return get('/proc/recording/status')

    def iq():
        return get('/proc/iq-replay/status')

    def finish():
        req('/proc/recording/stop', 'true')
        wait(lambda: not recording()['active'] and not recording()['finishing'])
        s = recording()
        assert not s['error'] and s['frames'] > 10000, s
        return s

    def read_wav(path):
        data = Path(path).read_bytes()
        assert data[:4] == b'RIFF' and data[8:12] == b'WAVE' and len(data) == struct.unpack_from('<I', data, 4)[0] + 8
        offset, rate, samples = 12, 0, None
        while offset + 8 <= len(data):
            tag, size = struct.unpack_from('<4sI', data, offset)
            if tag == b'fmt ':
                codec, channels, rate = struct.unpack_from('<HHI', data, offset + 8)
                assert codec == 3 and channels == 2
            if tag == b'data':
                samples = np.frombuffer(data, dtype='<f4', offset=offset + 8, count=size // 4).reshape(-1, 2)
                break
            offset += 8 + size + size % 2
        assert samples is not None and rate > 0
        assert len(samples) > 10000 and np.isfinite(samples).all()
        return rate, samples

    def peak(samples, rate):
        samples = np.asarray(samples, dtype=float)
        sp = np.abs(np.fft.rfft((samples - samples.mean()) * np.hanning(len(samples))))
        sp[:5] = 0
        return float(np.argmax(sp) * rate / len(samples))

    with (args.work / 'receiver.log').open('w') as log:
        process = subprocess.Popen([str(app / 'Contents/MacOS/sdrpp'), '-r', str(profile), '--http', str(args.port)],
                                   stdout=log, stderr=subprocess.STDOUT)
        try:
            wait(lambda: get('/status')['ready'])
            req('/proc/null_audio_sink/select', 'Radio')
            req('/proc/null_audio_sink/realtime', 'true')
            command('File%20Source', 'set_path', str(args.fixture))
            command('Radio', 'set_demod', 'AM')
            command('Radio', 'set_bandwidth', '8000')
            req('/vfo/set_offset?name=Radio&offset=20000')
            nr = '/proc/modules/noise_reduction_logmmse/Noise%20Reduction%20logmmse/'
            for field in ['baseband_nr', 'audio/Radio/nr2', 'audio/Radio/neural']:
                req(nr + field, 'false')
            req('/sdr/start')
            wait(lambda: iq()['head'] > iq()['rate'] * 5)
            req('/proc/iq-replay/seek', json.dumps({'receiver': 'Radio', 'epoch': iq()['epoch'],
                                                  'sample': 800000, 'frequency': 7080000}))
            wait(lambda: iq()['replaying'])
            req('/proc/recording/start', 'audio')
            wait(lambda: recording()['active'] and recording()['frames'] > 24000)
            before_iq, before_rf = iq(), get('/proc/display/ham-band-state')
            req('/proc/iq-replay/frequency', '7120000')
            req('/proc/iq-replay/time-step', '-1')
            req('/proc/audio-rewind/seek', '3')
            req('/proc/audio-rewind/live', 'true')
            req('/vfo/set_offset?name=Radio&offset=-10000')
            req('/proc/display/ham-band', '20m')
            command('Radio', 'set_demod', 'LSB')
            assert command('Radio', 'get_demod')['demod'] == 'AM'
            after_iq = iq()
            assert after_iq['revision'] == before_iq['revision'] and after_iq['frequency'] == 7080000
            assert get('/proc/display/ham-band-state') == before_rf
            command('Recorder', 'start')
            time.sleep(1.1)
            command('Recorder', 'stop')
            audio = finish()
            rate, samples = read_wav(audio['path'])
            assert rate == 48000 and len(samples) == audio['frames']
            heard = peak(samples[5000:, 0], rate)
            assert abs(heard - 1800) < 20, heard
            old_file = next(p for p in (profile / 'recordings').glob('*.wav') if str(p) != audio['path'])
            rate, samples = read_wav(old_file)
            live_peak = peak(samples[:, 0], rate)
            assert 350 < live_peak < 1000, live_peak
            req('/proc/iq-replay/frequency', '7120000')
            assert iq()['frequency'] == 7120000
            req('/proc/audio-rewind/live', 'true')
            req('/proc/recording/start', 'spectrum')
            wait(lambda: recording()['active'] and recording()['frames'] > 400000)
            view = get('/proc/display/view')
            req('/proc/display/view', json.dumps({'bandwidth': 400000, 'offset': 10000}))
            assert get('/proc/display/view') == view
            req('/proc/display/ham-band', '20m')
            command('Radio', 'set_freq', '14000000')
            assert get('/proc/display/ham-band-state')['spectrum_center'] == 7100000
            req('/vfo/set_offset?name=Radio&offset=-20000')
            assert get('/proc/display/ham-band-state')['vfo_offset'] == -20000
            time.sleep(.7)
            spectrum = finish()
            rate, samples = read_wav(spectrum['path'])
            assert rate == 800000 and len(samples) == spectrum['frames']
            req('/proc/display/view', json.dumps({'bandwidth': 400000}))
            assert get('/proc/display/view')['bandwidth'] == 400000
            req('/proc/display/view', json.dumps({'bandwidth': view['bandwidth'], 'offset': view['offset']}))
            req('/sdr/stop')
            command('File%20Source', 'set_path', spectrum['path'])
            assert get('/proc/display/ham-band-state')['spectrum_center'] == 7100000
            req('/vfo/set_offset?name=Radio&offset=-20000')
            playback_started = time.monotonic()
            req('/sdr/start')
            time.sleep(.8)
            paced = iq()
            playback_elapsed = time.monotonic() - playback_started
            assert .4 < paced['head'] / (paced['rate'] * playback_elapsed) < 2, paced
            reopened = peak(get('/proc/null_audio_sink/audio'), 48000)
            assert abs(reopened - 1800) < 20, reopened
            assert int(req('/proc/null_audio_sink/invalid_samples')) == 0
            # A real directory error exercises asynchronous cleanup and recovery.
            recordings = profile / 'recordings'
            backup = profile / 'recordings-test-backup'
            recordings.rename(backup)
            try:
                recordings.write_text('Intentional write fault in disposable QA profile')
                req('/proc/recording/start', 'spectrum')
                wait(lambda: not recording()['active'] and bool(recording()['error']))
                wait(lambda: not recording()['finishing'])
                fault = recording()['error']
            finally:
                recordings.unlink()
                backup.rename(recordings)
            req('/proc/recording/start', 'spectrum')
            wait(lambda: recording()['active'] and recording()['frames'] > 400000)
            pending = recording()['path']
            req('/exit')
            assert process.wait(timeout=20) == 0
            rate, samples = read_wav(pending)
            result = {'audio': audio, 'audio_peak_hz': heard, 'recorder_live_peak_hz': live_peak, 'spectrum': spectrum,
                      'reopened_peak_hz': reopened, 'write_fault': fault, 'quit_finalized_frames': len(samples)}
            result['file_playback_rate_ratio'] = paced['head'] / (paced['rate'] * playback_elapsed)
            (args.work / 'results.json').write_text(json.dumps(result, indent=2))
            print(json.dumps(result))
        finally:
            if process.poll() is None:
                req('/exit')
                process.wait(timeout=20)


if __name__ == '__main__':
    main()
