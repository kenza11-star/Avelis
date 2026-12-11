#!/usr/bin/env python3
"""Capture the actual Android UI and exercise its Krita-backed document path."""

import csv
import io
from pathlib import Path
import re
import struct
import subprocess
import sys
import time
import xml.etree.ElementTree as ET
import zipfile

from importlib import import_module

drawing = import_module('verify-android-drawing')
adb = drawing.adb
PACKAGE = drawing.PACKAGE
ACTIVITY = drawing.ACTIVITY
OUT = Path(sys.argv[1])
OUT.mkdir(parents=True, exist_ok=True)
FIXTURE = Path('libs/ui/tests/data/load_test.kra').read_bytes()
DUMP = '/data/local/tmp/avelis-screen.xml'


def clip():
    return adb('exec-out', 'screencap')


def hierarchy():
    try:
        adb('shell', 'uiautomator', 'dump', DUMP, timeout=12)
        return adb('shell', 'cat', DUMP, timeout=10)
    except subprocess.SubprocessError:
        return b''


def nodes(document):
    try:
        return list(ET.fromstring(document).iter('node'))
    except ET.ParseError:
        return []


def get_control(document, label):
    for node in nodes(document):
        if label in (node.get('text'), node.get('content-desc')):
            bounds = list(map(int, re.findall(r'\d+', node.get('bounds', ''))))
            if len(bounds) == 4 and bounds[2] > bounds[0] and bounds[3] > bounds[1]:
                return (bounds[0] + bounds[2]) // 2, (bounds[1] + bounds[3]) // 2
    return None


def shot(name):
    drawing.screenshot(OUT / f'{name}.png')
    doc = hierarchy()
    (OUT / f'{name}.xml').write_bytes(doc)
    return doc


def visual_control(label):
    png = adb('exec-out', 'screencap', '-p')
    result = subprocess.run(['tesseract', 'stdin', 'stdout', '--psm', '11', 'tsv'],
                            input=png, check=True, capture_output=True, timeout=20)
    lines = {}
    rows = csv.DictReader(io.StringIO(result.stdout.decode(errors='replace')), delimiter='\t')
    for cell in rows:
        if cell['text']:
            key = cell['page_num'], cell['block_num'], cell['par_num'], cell['line_num']
            lines.setdefault(key, []).append(cell)
    wanted = label.casefold().split()
    for cells in lines.values():
        words = [cell['text'].casefold() for cell in cells]
        for i in range(len(words) - len(wanted) + 1):
            if words[i:i + len(wanted)] == wanted:
                part = cells[i:i + len(wanted)]
                x = int(part[0]['left'])
                right = int(part[-1]['left']) + int(part[-1]['width'])
                y = int(part[0]['top']) + int(part[0]['height']) // 2
                return (x + right) // 2, y
    return None


def click(label, fallback=None):
    doc = hierarchy()
    pos = get_control(doc, label)
    if not pos and fallback is None:
        pos = visual_control(label)
    if not pos and fallback:
        width, height = struct.unpack_from('<II', clip())
        content = next((node for node in nodes(doc) if node.get('resource-id') == 'android:id/content'), None)
        if content is not None:
            x0, _, x1, bottom = map(int, re.findall(r'\d+', content.get('bounds', '')))
        else:
            x0, x1, bottom = 0, width, height - (round(height * .065) if height > width else 0)
        density = re.findall(r'density:\s*(\d+)', adb('shell', 'wm', 'density').decode(), re.I)
        scale = int(density[-1]) / 160 if density else width / 411
        if fallback[0] == 'toolbar':
            x = (x0 + x1) / 2 + (fallback[1] - 3) * 44 * scale
        else:
            x = x0 + (x1 - x0) * fallback[0]
        pos = round(x), round(bottom - 25 * scale)
    if not pos:
        return False
    adb('shell', 'input', 'tap', *pos)
    time.sleep(.7)
    return True


def required_click(label, fallback=None):
    if not click(label, fallback):
        raise RuntimeError(f'Action was not visible: {label}')


def rotate(number, expected):
    adb('shell', 'settings', 'put', 'system', 'accelerometer_rotation', 0)
    adb('shell', 'settings', 'put', 'system', 'user_rotation', number)
    for _ in range(20):
        width, height = struct.unpack_from('<II', clip())
        if (width > height) == expected:
            time.sleep(1)
            return
        time.sleep(1)
    raise RuntimeError('Display did not rotate')


def seed(path, data):
    folder = path.rpartition('/')[0]
    subprocess.run(['adb', 'shell', '-T', f"run-as {PACKAGE} sh -c 'mkdir -p {folder} && cat > {path}'"],
                   input=data, check=True, timeout=20)
    stored = adb('shell', '-T', 'run-as', PACKAGE, 'cat', path)
    if stored != data:
        raise RuntimeError(f'Fixture bytes could not be verified at {path}')


def start(marker, force_stop=True, arguments=None):
    if force_stop:
        adb('shell', 'am', 'force-stop', PACKAGE)
    adb('logcat', '-c')
    options = ('--es', 'applicationArguments', arguments) if arguments else ()
    adb('shell', 'am', 'start', '-W', '-n', ACTIVITY, *options, timeout=90)
    for _ in range(65):
        log = adb('logcat', '-d', '-s', 'AVELIS_STARTUP:I')
        if marker.encode() in log:
            (OUT / f'{marker.replace(" ", "-").lower()}.milestones.txt').write_bytes(log)
            time.sleep(1)
            return
        time.sleep(3)
    raise RuntimeError(f'Startup milestone missing: {marker}')


def render_panels(orientation):
    shot(f'{orientation}-editor')
    for panel, control, index in [('brush', 'Brushes', 1), ('color', 'Color', 3), ('layers', 'Layers', 4)]:
        required_click(control, ('toolbar', index))
        time.sleep(1.2)
        shot(f'{orientation}-{panel}')
        if not click('Close panel'):
            adb('shell', 'input', 'keyevent', 'KEYCODE_ESCAPE')
            time.sleep(.5)


def canvas_ink():
    before = clip()
    canvas = drawing.visible_canvas(before)
    if canvas is None:
        raise RuntimeError('The visible editor had no white canvas')
    _, _, left, right, row = canvas
    adb('shell', 'input', 'touchscreen', 'swipe', left, row, right, row, 280)
    time.sleep(1)
    painted = drawing.changed_pixels(before, clip(), canvas)
    shot('portrait-painted')
    if painted < 40:
        raise RuntimeError(f'Brush touch only changed {painted} sampled pixels')
    adb('shell', 'input', 'keycombination', 'KEYCODE_CTRL_LEFT', 'KEYCODE_Z')
    time.sleep(.7)
    undone = drawing.changed_pixels(before, clip(), canvas)
    adb('shell', 'input', 'keycombination', 'KEYCODE_CTRL_LEFT', 'KEYCODE_SHIFT_LEFT', 'KEYCODE_Z')
    time.sleep(.7)
    redone = drawing.changed_pixels(before, clip(), canvas)
    print(f'Touch stroke changed {painted} pixels, undo {undone}, redo {redone}', flush=True)
    if undone > painted / 3 or redone < painted / 2:
        raise RuntimeError('Undo and redo did not restore the expected ink')


def save_and_reopen():
    required_click('Save artwork', ('toolbar', 5))
    shot('portrait-save')
    adb('shell', 'input', 'keycombination', 'KEYCODE_CTRL_LEFT', 'KEYCODE_A')
    adb('shell', 'input', 'text', 'AvelisSmoke')
    shot('portrait-save-entered')
    if not click('OK'):
        adb('shell', 'input', 'keyevent', 'KEYCODE_ENTER')
    home = adb('shell', 'run-as', PACKAGE, 'pwd').decode().strip()
    candidates = [f'{home}/files/Artworks/AvelisSmoke.kra',
                  f'/sdcard/Android/data/{PACKAGE}/files/Artworks/AvelisSmoke.kra']
    diagnostics = []
    for _ in range(40):
        for path in candidates:
            result = subprocess.run(['adb', 'shell', '-T', 'run-as', PACKAGE, 'cat', path],
                                    capture_output=True, timeout=20)
            try:
                with zipfile.ZipFile(io.BytesIO(result.stdout)) as project:
                    corrupt = project.testzip()
                    if corrupt:
                        raise RuntimeError(f'Saved artwork had a corrupt item: {corrupt}')
                    xml = project.read('maindoc.xml')
                    image = next(e for e in ET.fromstring(xml).iter() if e.tag.rsplit('}', 1)[-1] == 'IMAGE')
                    if (image.get('width'), image.get('height')) != ('2048', '2048'):
                        raise RuntimeError('Canvas was not saved with the confirmed dimensions')
            except zipfile.BadZipFile:
                diagnostics.append(f'{path}: {len(result.stdout)} bytes, {result.stderr.decode(errors="replace").strip()}')
                continue
            (OUT / 'saved-project.xml').write_bytes(xml)
            break
        else:
            time.sleep(.5)
            continue
        break
    else:
        (OUT / 'save-diagnostic.txt').write_text('\n'.join(dict.fromkeys(diagnostics)))
        shot('portrait-save-result')
        raise RuntimeError('Save did not create a readable 2048 × 2048 Krita project')
    required_click('Return to gallery', ('toolbar', 6))
    shot('portrait-gallery-after-save')
    required_click('AvelisSmoke')
    shot('portrait-reopened')
    if drawing.visible_canvas(clip()) is None:
        raise RuntimeError('Reopening artwork from the gallery did not return to the canvas')
    return str(Path(path).parent.parent)


def recovery(orientation, autosave):
    start('Main window created')
    rotate(1 if orientation == 'landscape' else 0, orientation == 'landscape')
    for _ in range(8):
        if get_control(hierarchy(), 'Recover selected') or visual_control('Recover selected'):
            shot(f'{orientation}-recovery')
            break
        time.sleep(1)
    else:
        shot(f'{orientation}-recovery')
        raise RuntimeError('The app did not expose the recovery controls')
    if not click('Cancel'):
        adb('shell', 'input', 'keyevent', 'KEYCODE_ESCAPE')
    adb('shell', 'run-as', PACKAGE, 'test', '-f', autosave)


def smoke():
    rotate(0, False)
    start('Qt event loop processing events')
    doc = shot('portrait-gallery')
    failures = []
    if not any(visual_control(title) for title in ('My Gallery (0)', 'Galeri Saya (0)')):
        print('The initial gallery heading was not machine-readable', flush=True)
    try:
        required_click('New', (.12, .95))
        shot('portrait-new-canvas')
        required_click('Create canvas')
        time.sleep(3)
    except RuntimeError as error:
        failures.append(f'Gallery to canvas: {error}')
        start('First canvas frame', arguments='--new-image=RGBA,U8,640,480')
    render_panels('portrait')
    data_directory = 'files'
    try:
        canvas_ink()
        data_directory = save_and_reopen()
        seed(f'{data_directory}/Artworks/Layer-study.kra', FIXTURE)
        seed(f'{data_directory}/Artworks/Value-study.kra', FIXTURE)
        start('Qt event loop processing events')
        shot('portrait-gallery-artwork')
    except RuntimeError as error:
        failures.append(f'Drawing or save: {error}')

    try:
        rotate(1, True)
        start('First canvas frame', arguments='--new-image=RGBA,U8,640,480')
        rotate(1, True)
        render_panels('landscape')
        start('Qt event loop processing events')
        rotate(1, True)
        shot('landscape-gallery')
        required_click('New', (.12, .95))
        shot('landscape-new-canvas')
        if not click('Cancel'):
            adb('shell', 'input', 'keyevent', 'KEYCODE_ESCAPE')
    except RuntimeError as error:
        failures.append(f'Landscape: {error}')

    private_folders = adb('shell', 'run-as', PACKAGE, 'find', 'files', '-type', 'd', '-name', 'krita-backup').decode().splitlines()
    (OUT / 'autosave-folders.txt').write_text('\n'.join(private_folders))
    folder = next(iter(private_folders), 'files/krita-backup')
    for angle, orientation in [(1, 'landscape'), (0, 'portrait')]:
        try:
            rotate(angle, angle == 1)
            adb('shell', 'am', 'force-stop', PACKAGE)
            autosave = f'{folder}/.krita-8100-{angle + 1}-autosave.kra'
            seed(autosave, FIXTURE)
            recovery(orientation, autosave)
        except RuntimeError as error:
            failures.append(f'{orientation} recovery: {error}')
    if failures:
        raise RuntimeError('\n'.join(failures))



if __name__ == '__main__':
    try:
        smoke()
    finally:
        (OUT / 'last-screen.xml').write_bytes(hierarchy())
        drawing.screenshot(OUT / 'last-screen.png')
        (OUT / 'startup.txt').write_bytes(adb('logcat', '-d', '-s', 'AVELIS_STARTUP:I'))
        (OUT / 'crash.txt').write_bytes(adb('logcat', '-b', 'crash', '-d'))
