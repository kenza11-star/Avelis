#!/usr/bin/env python3
"""Capture the actual Android UI and exercise its Krita-backed document path."""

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
AUTOSAVE = 'files/krita-backup/.krita-8100-1-autosave.kra'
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


def click(label, fallback=None):
    for _ in range(2):
        pos = get_control(hierarchy(), label)
        if pos:
            adb('shell', 'input', 'tap', *pos)
            time.sleep(.7)
            return True
    if fallback:
        width, height = struct.unpack_from('<II', clip())
        x0, x1, bottom = 0, width, height
        displays = adb('shell', 'dumpsys', 'window', 'displays').decode(errors='replace')
        nav = re.search(r'type=navigationBars[^\n]*?frame=\[(\d+),\s*(\d+)\]\[(\d+),\s*(\d+)\][^\n]*visible=true', displays)
        if nav:
            left, top, right, end = map(int, nav.groups())
            if end == height and top > height // 2 and right - left >= width // 2:
                bottom = top
            elif right == width and left > width // 2:
                x1 = left
            elif left == 0 and right < width // 2:
                x0 = right
        elif height > width:
            bottom -= round(height * .065)
        scale = int(re.findall(r'Density:\s*(\d+)', adb('shell', 'wm', 'density').decode())[-1]) / 160
        x = round(x0 + (x1 - x0) * fallback[0])
        adb('shell', 'input', 'tap', x, round(bottom - 25 * scale))
        time.sleep(.8)
        return True
    return False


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
    for panel, control, x in [('brush', 'Brushes', .286), ('color', 'Color', .5), ('layers', 'Layers', .607)]:
        required_click(control, (x, .95))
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
    required_click('Save artwork', (.714, .95))
    shot('portrait-save')
    adb('shell', 'input', 'keyevent', 'KEYCODE_MOVE_END')
    for _ in range(len('Untitled')):
        adb('shell', 'input', 'keyevent', 'KEYCODE_DEL')
    adb('shell', 'input', 'text', 'AvelisSmoke')
    required_click('OK')
    path = 'files/Artworks/AvelisSmoke.kra'
    for _ in range(40):
        try:
            finished = adb('exec-out', 'run-as', PACKAGE, 'cat', path, timeout=10)
            with zipfile.ZipFile(io.BytesIO(finished)) as project:
                corrupt = project.testzip()
                if corrupt:
                    raise RuntimeError(f'Saved artwork had a corrupt item: {corrupt}')
                xml = project.read('maindoc.xml')
                if b'<IMAGE ' not in xml or b'width="2048"' not in xml or b'height="2048"' not in xml:
                    raise RuntimeError('Canvas was not saved with the confirmed dimensions')
                (OUT / 'saved-project.xml').write_bytes(xml)
                break
        except (subprocess.SubprocessError, zipfile.BadZipFile):
            time.sleep(.5)
    else:
        raise RuntimeError('Save did not create a readable 2048 × 2048 Krita project')
    required_click('Return to gallery', (.821, .95))
    shot('portrait-gallery-after-save')
    required_click('AvelisSmoke')
    shot('portrait-reopened')


def recovery(orientation):
    start('Main window created')
    time.sleep(2)
    doc = shot(f'{orientation}-recovery')
    if not get_control(doc, 'Recover selected'):
        raise RuntimeError('The app did not expose the recovery controls')
    required_click('Cancel')
    adb('shell', 'run-as', PACKAGE, 'test', '-f', AUTOSAVE)


def smoke():
    seed('files/Artworks/Layer-study.kra', FIXTURE)
    seed('files/Artworks/Value-study.kra', FIXTURE)
    rotate(0, False)
    start('Qt event loop processing events')
    doc = shot('portrait-gallery')
    failures = []
    if not any(get_control(doc, title) for title in ('My Gallery (2)', 'Galeri Saya (2)')):
        failures.append('The Android hierarchy did not expose the gallery count for the two fixtures')
    try:
        required_click('New', (.12, .95))
        shot('portrait-new-canvas')
        required_click('Create canvas')
        time.sleep(3)
    except RuntimeError as error:
        failures.append(f'Gallery to canvas: {error}')
        start('First canvas frame', arguments='--new-image=RGBA,U8,640,480')
    render_panels('portrait')
    try:
        canvas_ink()
        save_and_reopen()
    except RuntimeError as error:
        failures.append(f'Drawing or save: {error}')

    try:
        rotate(1, True)
        start('First canvas frame', arguments='--new-image=RGBA,U8,640,480')
        render_panels('landscape')
        start('Qt event loop processing events')
        shot('landscape-gallery')
        required_click('New', (.12, .95))
        shot('landscape-new-canvas')
        required_click('Cancel')
    except RuntimeError as error:
        failures.append(f'Landscape: {error}')

    seed(AUTOSAVE, FIXTURE)
    for angle, orientation in [(1, 'landscape'), (0, 'portrait')]:
        try:
            rotate(angle, angle == 1)
            recovery(orientation)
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
