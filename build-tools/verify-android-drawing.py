#!/usr/bin/env python3
import argparse
from pathlib import Path
import re
import struct
import subprocess
import time
import xml.etree.ElementTree as ET


PACKAGE = 'org.avelis.paint.debug'
ACTIVITY = PACKAGE + '/org.krita.android.MainActivity'
TRACE = '/data/misc/perfetto-traces/avelis-drawing.pftrace'


def adb(*args, timeout=40):
    return subprocess.check_output(['adb', *map(str, args)], timeout=timeout)


def visible_canvas(frame):
    width, height = struct.unpack_from('<II', frame)
    start = len(frame) - width * height * 4
    if start not in (12, 16):
        raise RuntimeError('Unexpected raw screencap pixel format')
    pixels = memoryview(frame)[start:]

    def white(x, y):
        pos = (width * y + x) * 4
        return min(pixels[pos:pos + 3]) >= 244

    longest = None
    for y in range(height // 4, 3 * height // 4, 12):
        first = None
        for x in range(width // 10, 9 * width // 10, 8):
            if white(x, y) and white(x, y - 44) and white(x, y + 44):
                first = x if first is None else first
                if x - first >= width * .18 and (longest is None or x - first > longest[1] - longest[0]):
                    longest = first, x, y
            else:
                first = None
    if longest is None:
        return None
    left, right, y = longest
    return width, height, left + (right - left) // 4, right - (right - left) // 4, y


def screenshot(path):
    path.write_bytes(adb('exec-out', 'screencap', '-p'))


def click_known_popup():
    xml_path = '/sdcard/avelis-window.xml'
    try:
        adb('shell', 'uiautomator', 'dump', xml_path, timeout=10)
        nodes = list(ET.fromstring(adb('shell', 'cat', xml_path)).iter('node'))
    except (subprocess.SubprocessError, ET.ParseError):
        return False
    descriptions = [(n.get('text', ''), n.get('content-desc', '')) for n in nodes]
    scaling = any('Interface scale:' in text for text, _ in descriptions)
    brush_sheet = any('Brush Presets' in text for text, _ in descriptions)
    labels = {'Got it'}
    if scaling:
        labels.add('OK')
    if brush_sheet:
        labels.add('Close')
    for node, (text, description) in zip(nodes, descriptions):
        if labels.intersection((text, description)):
            coords = list(map(int, re.findall(r'\d+', node.get('bounds', ''))))
            if len(coords) == 4:
                x1, y1, x2, y2 = coords
                adb('shell', 'input', 'tap', (x1 + x2) // 2, (y1 + y2) // 2)
                return True
    return False


def changed_pixels(before, after, canvas):
    width, height, left, right, row = canvas
    stride = width * 4
    return sum(
        abs(int(p) - int(q)) > 20
        for y in range(row - 36, row + 37)
        for p, q in zip(
            before[len(before) - height * stride + y * stride + left * 4:
                   len(before) - height * stride + y * stride + right * 4:4],
            after[len(after) - height * stride + y * stride + left * 4:
                  len(after) - height * stride + y * stride + right * 4:4],
        )
    )


def rollback_safe_smoke(out, baseline):
    adb('shell', 'am', 'force-stop', PACKAGE)
    adb('logcat', '-c')
    adb('shell', 'settings', 'put', 'system', 'accelerometer_rotation', 0)
    adb('shell', 'settings', 'put', 'system', 'user_rotation', 0)
    adb('shell', 'am', 'start', '-W', '-n', ACTIVITY, '--es', 'applicationArguments',
        '--new-image=RGBA,U8,640,480', timeout=90)
    for _ in range(60):
        logs = adb('logcat', '-d', '-s', 'AVELIS_STARTUP:I')
        (out / 'milestones.txt').write_bytes(logs)
        if b'First canvas frame' in logs and b'Qt event loop processing events' in logs:
            break
        time.sleep(3)
    else:
        raise RuntimeError('Canvas readiness milestones were missing')

    time.sleep(3)
    screenshot(out / 'initial.png')
    for _ in range(4):
        if not click_known_popup():
            break
        time.sleep(1)
    before = adb('exec-out', 'screencap')
    canvas = visible_canvas(before)
    if not canvas and baseline:
        width, height = struct.unpack_from('<II', before)
        # The recovery build can open the Brushes docker over the new canvas.
        adb('shell', 'input', 'tap', round(width * .928), round(height * .24))
        time.sleep(1)
        before = adb('exec-out', 'screencap')
        canvas = visible_canvas(before)
    screenshot(out / 'before.png')
    if not canvas:
        raise RuntimeError('Could not locate the visible white canvas')
    _, _, left, right, row = canvas
    config = '''
buffers { size_kb: 32768 fill_policy: RING_BUFFER }
data_sources {
  config {
    name: "linux.ftrace"
    ftrace_config {
      atrace_apps: "org.avelis.paint.debug"
      atrace_categories: "input"
      atrace_categories: "gfx"
    }
  }
}
data_sources {
  config {
    name: "linux.process_stats"
    process_stats_config { scan_all_processes_on_start: true proc_stats_poll_ms: 1000 }
  }
}
data_sources { config { name: "android.surfaceflinger.frametimeline" } }
duration_ms: 16000
'''
    adb('shell', 'rm', '-f', TRACE)
    with (out / 'perfetto.log').open('wb') as log:
        with subprocess.Popen(['adb', 'shell', 'perfetto', '--txt', '-c', '-', '-o', TRACE],
                              stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT) as perfetto:
            perfetto.stdin.write(config.encode())
            perfetto.stdin.close()
            time.sleep(2)
            adb('shell', 'input', 'touchscreen', 'swipe', left, row, right, row, 280)
            time.sleep(1)
            drawn = adb('exec-out', 'screencap')
            ink_pixels = changed_pixels(before, drawn, canvas)
            screenshot(out / 'painted.png')
            if ink_pixels < 40:
                raise RuntimeError(f'Touch stroke changed only {ink_pixels} sampled pixels')
            adb('shell', 'input', 'keycombination', 'KEYCODE_CTRL_LEFT', 'KEYCODE_Z')
            time.sleep(1)
            undone = adb('exec-out', 'screencap')
            undo_delta = changed_pixels(before, undone, canvas)
            adb('shell', 'input', 'keycombination', 'KEYCODE_CTRL_LEFT',
                'KEYCODE_SHIFT_LEFT', 'KEYCODE_Z')
            time.sleep(1)
            redone = adb('exec-out', 'screencap')
            redo_delta = changed_pixels(before, redone, canvas)
            print(f'Visible ink {ink_pixels}, after undo {undo_delta}, after redo {redo_delta}', flush=True)

            for index in range(12):
                offset = -36 + 6 * index
                adb('shell', 'input', 'touchscreen', 'swipe', left, row + offset, right, row + offset, 280)
            perfetto.wait(timeout=35)
    adb('pull', TRACE, out / 'drawing.pftrace')
    (out / 'meminfo-drawing.txt').write_bytes(adb('shell', 'dumpsys', 'meminfo', PACKAGE))
    (out / 'outcomes.txt').write_text(f'ink_pixels={ink_pixels}\nundo_pixels={undo_delta}\nredo_pixels={redo_delta}\n')
    if not baseline and (undo_delta > ink_pixels // 3 or redo_delta < ink_pixels // 2):
        raise RuntimeError('Touch drew correctly, but injected undo/redo did not restore the sampled canvas')

    if not baseline:
        pid = adb('shell', 'pidof', '-s', PACKAGE).strip()
        deadline = time.monotonic() + 180
        sample = 0
        while time.monotonic() < deadline:
            for index in range(8):
                offset = 8 * index - 24
                adb('shell', 'input', 'touchscreen', 'swipe', left, row + offset, right, row + offset, 200)
            adb('shell', 'input', 'keyevent', 'KEYCODE_HOME')
            adb('shell', 'am', 'start', '-W', '-n', ACTIVITY)
            if adb('shell', 'pidof', '-s', PACKAGE).strip() != pid:
                raise RuntimeError('Drawing stress changed the application process')
            (out / f'grip-{sample:03}.meminfo.txt').write_bytes(adb('shell', 'dumpsys', 'meminfo', PACKAGE))
            sample += 1
            time.sleep(8)
        screenshot(out / 'stress.png')
        with (out / 'outcomes.txt').open('a') as f:
            f.write(f'stress_seconds=180\nstress_samples={sample}\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('output', type=Path)
    parser.add_argument('--baseline', action='store_true')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    try:
        rollback_safe_smoke(args.output, args.baseline)
    finally:
        (args.output / 'crash.txt').write_bytes(adb('logcat', '-d', '-b', 'crash'))
