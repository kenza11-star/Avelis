#!/usr/bin/env python3
"""Exercise the Android application's real export/import filters through Krita CLI."""
import io
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import time
from zipfile import ZipFile, BadZipFile

PACKAGE = 'org.avelis.paint.debug'
ACTIVITY = f'{PACKAGE}/org.krita.android.MainActivity'
OUT = Path(sys.argv[1])
OUT.mkdir(parents=True, exist_ok=True)


def adb(*args):
    return subprocess.check_output(['adb', *args], timeout=90)


def read_file(path):
    return adb('shell', '-T', 'run-as', PACKAGE, 'cat', path)


def change_format(source, destination):
    adb('shell', 'am', 'force-stop', PACKAGE)
    adb('logcat', '-c')
    args = '\t'.join(['--export', f'--export-filename={destination}', source])
    adb('shell', f'am start -W -n {ACTIVITY} --es applicationArguments {shlex.quote(args)}')
    previous = b''
    for _ in range(35):
        try:
            output = read_file(destination)
            if output and output == previous:
                return output
            previous = output
        except subprocess.CalledProcessError:
            previous = b''
        time.sleep(2)
    logs = adb('logcat', '-d', '-s', 'AVELIS_STARTUP:I')
    (OUT / f'{Path(destination).name}.log').write_bytes(logs)
    raise RuntimeError(f'No final output for {Path(destination).name}')


def check_kra(result):
    with ZipFile(io.BytesIO(result)) as kra:
        xml = kra.read('maindoc.xml')
        if b'<IMAGE ' not in xml:
            raise RuntimeError('Round-trip failed to create a Krita image')
        return xml


def check_layers(result):
    with ZipFile(io.BytesIO(result)) as archive:
        bad = archive.testzip()
        if bad:
            raise RuntimeError(f'Archive CRC is invalid for {bad}')
        document = json.loads(archive.read('layers.json'))
        size = document['width'], document['height']
        names = {node['name'] for node in document['nodes']}
        if 'topmost layer' not in names or 'Group 2 (nested in Group 1)' not in names:
            raise RuntimeError('Archive lost reference layer/group names')
        if not any(n['parent'] for n in document['nodes']):
            raise RuntimeError('Archive lost nested parent IDs')
        layers = [node['png'] for node in document['nodes'] if 'png' in node]
        if len(layers) < 5:
            raise RuntimeError(f'Only {len(layers)} PNG layers were exported')
        for layer in layers:
            png = archive.read(layer)
            if not png.startswith(b'\x89PNG\r\n\x1a\n') or struct.unpack('>II', png[16:24]) != size or png[25] not in (4, 6):
                raise RuntimeError(f'Missing PNG alpha or canvas dimensions in {layer}')
        (OUT / 'layers.json').write_text(json.dumps(document, indent=2))
        return f'{len(layers)} transparent-capable layer PNGs at {size[0]} × {size[1]}'


def push_fixture(path, data):
    subprocess.run(['adb', 'shell', '-T', f"run-as {PACKAGE} sh -c 'mkdir -p files && cat > {path}'"],
                   input=data, check=True, timeout=25)
    if read_file(path) != data:
        raise RuntimeError(f'Fixture bytes differ at {path}')


def extended_formats(home, tests):
    # A PSB v2 header with a 64-bit section size and raw RGB channel planes.
    psb = (struct.pack('>4sH6xHIIHHIIQH', b'8BPS', 2, 3, 2, 3, 8, 3, 0, 0, 0, 0)
           + bytes([255, 128, 64, 32, 16, 0] + [32, 64, 128, 255, 0, 16] + [16, 0, 32, 64, 128, 255]))
    svg = (b'<svg xmlns="http://www.w3.org/2000/svg" width="96" height="64">'
           b'<rect x="8" y="8" width="40" height="30" fill="#26689f"/></svg>')
    for suffix, data in [('psb', psb), ('svg', svg)]:
        try:
            path = home + f'/files/fixture.{suffix}'
            push_fixture(path, data)
            result = change_format(path, home + f'/files/reopened-{suffix}.kra')
            xml = check_kra(result)
            if suffix == 'psb' and (b'width="3"' not in xml or b'height="2"' not in xml):
                raise RuntimeError('PSB dimensions were not preserved')
            if suffix == 'svg' and b'nodetype="shapelayer"' not in xml:
                raise RuntimeError('SVG reopened without the original vector layer')
            (OUT / f'{suffix}-reopened.xml').write_bytes(xml)
            tests.append((suffix, 'PASS', 'Import verified by saving to KRA'))
        except (RuntimeError, BadZipFile, KeyError, subprocess.SubprocessError) as error:
            tests.append((suffix, 'FAILED', str(error)))
        (OUT / 'formats.json').write_text(json.dumps(tests, indent=2))
        print(tests[-1], flush=True)


def main():
    home = adb('shell', 'run-as', PACKAGE, 'pwd').decode().strip()
    source = home + '/files/layer-fixture.kra'
    push_fixture(source, Path('libs/ui/tests/data/load_test.kra').read_bytes())

    adb('shell', 'am', 'force-stop', PACKAGE)
    adb('logcat', '-c')
    adb('shell', 'am', 'start', '-W', '-n', ACTIVITY)
    for _ in range(65):
        logs = adb('logcat', '-d', '-s', 'AVELIS_STARTUP:I')
        if b'Qt event loop processing events' in logs:
            break
        time.sleep(3)
    else:
        (OUT / 'first-start.log').write_bytes(logs)
        raise RuntimeError('App initialization did not finish before format testing')

    signatures = {
        'kra': b'PK', 'krz': b'PK', 'psd': b'8BPS', 'ora': b'PK',
        'png': b'\x89PNG', 'jpg': b'\xff\xd8', 'webp': b'RIFF',
        'bmp': b'BM', 'tif': None, 'tga': None, 'gif': b'GIF',
    }
    tests = []
    entries = [] if os.environ.get('AVELIS_EXTENDED_ONLY') else [('zip', b'PK'), *signatures.items()]
    for suffix, signature in entries:
        try:
            path = home + f'/files/roundtrip.{suffix}'
            result = change_format(source, path)
            if signature and not result.startswith(signature):
                raise RuntimeError('Wrong file signature')
            if suffix == 'webp' and result[8:12] != b'WEBP':
                raise RuntimeError('RIFF content is not WebP')
            if suffix == 'tif' and result[:4] not in (b'II*\0', b'MM\0*'):
                raise RuntimeError('Missing TIFF magic')
            if suffix == 'zip':
                tests.append((suffix, 'PASS', check_layers(result)))
            else:
                back = change_format(path, home + f'/files/reopened-{suffix}.kra')
                xml = check_kra(back)
                (OUT / f'{suffix}-reopened.xml').write_bytes(xml)
                tests.append((suffix, 'PASS', 'Format reopened and saved as readable KRA'))
        except (RuntimeError, BadZipFile, KeyError, subprocess.SubprocessError) as error:
            tests.append((suffix, 'FAILED', str(error)))
        (OUT / 'formats.json').write_text(json.dumps(tests, indent=2))
        print(tests[-1], flush=True)
        if suffix == 'zip' and tests[-1][1] == 'FAILED':
            (OUT / 'zip-diagnostic.txt').write_bytes(adb('logcat', '-d', '-t', '1000'))
    extended_formats(home, tests)
    if any(status == 'FAILED' for _, status, _ in tests):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
