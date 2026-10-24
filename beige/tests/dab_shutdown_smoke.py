#!/usr/bin/env python3
"""Check imported DAB audio restart and teardown in a new isolated profile."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import time
import urllib.request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, required=True)
    parser.add_argument('--plugin', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--cycles', type=int, default=8)
    parser.add_argument('--port', type=int, default=18885)
    args = parser.parse_args()
    args.work.mkdir(exist_ok=False)
    app = args.app.resolve()
    plugin = args.plugin.resolve()
    original_hash = hashlib.sha256(plugin.read_bytes()).hexdigest()
    url = f'http://127.0.0.1:{args.port}'

    def request(path, value=None):
        data = value.encode() if value is not None else None
        with urllib.request.urlopen(urllib.request.Request(url + path, data=data), timeout=10) as response:
            return response.read().decode()

    def wait(predicate):
        for _ in range(150):
            assert process.poll() is None, process.returncode
            try:
                if predicate():
                    return
            except OSError:
                pass
            time.sleep(.1)
        raise AssertionError('Timed out waiting for receiver state')

    results = []
    for cycle in range(args.cycles):
        root = args.work / str(cycle)
        root.mkdir()
        enabled = bool(cycle % 2)
        (root / 'config.json').write_text(json.dumps({
            'modulesDirectory': str(root / 'no-modules'),
            'resourcesDirectory': str(app / 'Contents/Resources'),
            'modules': [str(plugin), str(app / 'Contents/Plugins/null_audio_sink.dylib')],
            'moduleInstances': {'DAB Radio': {'module': 'dab_decoder', 'enabled': enabled},
                                'Null Audio Sink': {'module': 'null_audio_sink', 'enabled': True}},
            'maximized': False, 'windowSize': {'w': 1024, 'h': 700},
        }))
        (root / 'dab_plugin_config.json').write_text(json.dumps({'is_enabled': enabled}))
        with (root / 'receiver.log').open('w') as log:
            process = subprocess.Popen([str(app / 'Contents/MacOS/sdrpp'), '-r', str(root),
                                        '--http', str(args.port)], stdout=log, stderr=subprocess.STDOUT)
            try:
                wait(lambda: json.loads(request('/status'))['ready'])
                modules = json.loads(request('/modules'))
                assert set(modules) == {'DAB Radio', 'Null Audio Sink'}, modules
                assert modules['DAB Radio']['enabled'] == enabled, modules
                request('/proc/null_audio_sink/select', 'DAB Radio')
                samples = []
                if enabled:
                    for restart in range(4):
                        before = int(request('/proc/null_audio_sink/samples'))
                        wait(lambda: int(request('/proc/null_audio_sink/samples')) > before + 4800)
                        samples.append(int(request('/proc/null_audio_sink/samples')))
                        if restart < 3:
                            request('/module/DAB%20Radio/disable', 'true')
                            request('/module/DAB%20Radio/enable', 'true')
                request('/exit')
                code = process.wait(timeout=20)
                assert code == 0, (cycle, code)
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)
        results.append({'cycle': cycle, 'enabled': enabled, 'samples': samples, 'exit': code})
        print(json.dumps(results[-1]), flush=True)
    assert hashlib.sha256(plugin.read_bytes()).hexdigest() == original_hash
    (args.work / 'results.json').write_text(json.dumps(results, indent=2))


if __name__ == '__main__':
    main()
