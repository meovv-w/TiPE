#!/usr/bin/env python3
"""Native Wayland Chromium/foot popup corners; only owned windows get keys.

The compositor screenshot proves complete popup bounds. The client's own
text-input-v3 cursor rectangle proves the anchor; compositor IPC only moves
the newly created test window. Product positioning never uses that IPC.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import tempfile
import time

import numpy as np
from PIL import Image, ImageDraw

from desktop_keys import send
from desktop_pointer import point

ROOT = Path(__file__).resolve().parent.parent


def windows():
    return json.loads(subprocess.check_output(['niri', 'msg', '-j', 'windows']))


def action(*args):
    subprocess.run(['niri', 'msg', 'action', *args], check=True)


def popup(path, capture=None):
    """Find the pane enclosing the actual highlighted candidate."""
    if capture is None:
        subprocess.run(['grim', str(path)], check=True)
    else:
        capture(path)
    pixels = np.array(Image.open(path).convert('RGB'))
    found = []
    for background, selected in [((21, 21, 21), (53, 53, 53)),
                                 ((250, 247, 241), (233, 230, 220))]:
        body = np.all(pixels == background, axis=2)
        selection = np.all(pixels == selected, axis=2)
        rows = np.where(selection.sum(axis=1) >= 12)[0]
        # A dense 16px glyph can obscure most of the fill on a 1x keycap.
        # Use the two edges for its center so the glyph cannot shift it.
        for band in np.split(rows, np.where(np.diff(rows) > 16)[0] + 1):
            if len(band) < 10:
                continue
            y = (int(band[0]) + int(band[-1]) + 1) // 2
            # Measure the fill near its top edge, above the text and keycap.
            xs = np.where(selection[band[2]])[0]
            run = max(np.split(xs, np.where(np.diff(xs) > 1)[0] + 1), key=len)
            left, right = int(run[0]), int(run[-1])
            top = int(band[0])
            for sx, sy in [(left + 10, top - 5), (left - 5, y), (right + 7, y)]:
                if not (0 <= sx < pixels.shape[1] and 0 <= sy < pixels.shape[0] and body[sy, sx]):
                    continue
                mask = Image.fromarray((body * 255).astype('uint8')).copy()
                ImageDraw.floodfill(mask, (sx, sy), 128, thresh=0)
                yy, xx = np.where(np.array(mask) == 128)
                if not len(yy):
                    continue
                bounds = [int(xx.min()) - 2, int(yy.min()) - 2,
                          int(xx.max()) + 3, int(yy.max()) + 3]
                if bounds[0] < left and bounds[2] > right and bounds[1] < top and bounds[3] > band[-1]:
                    found.append((bounds, (int(run[len(run) // 2]), y)))
                    break
    assert len(found) == 1, f'Expected one visible candidate pane, found {len(found)}'
    return found[0]


READER = '''import codecs,json,os,pathlib,select,socket,sys,termios,tty
target=pathlib.Path(sys.argv[1]);server=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM)
server.bind(sys.argv[2]);original=termios.tcgetattr(0);tty.setraw(0)
decoder=codecs.getincrementaldecoder('utf-8')();text=''
def publish():
 temp=target.with_suffix('.tmp');temp.write_text(json.dumps(text,ensure_ascii=False));temp.replace(target)
publish()
try:
 while True:
  ready,_,_=select.select([0,server],[],[])
  if server in ready:
   data,peer=server.recvfrom(100);corner=data.decode();text='';decoder.reset();publish()
   columns,rows=os.get_terminal_size(0)
   col=columns if 'right' in corner else 1;row=rows if 'bottom' in corner else 1
   os.write(1,('\x1b[2J\x1b[%d;%dH'%(row,col)).encode());server.sendto(b'ok',peer)
  if 0 in ready:
   data=os.read(0,256)
   if not data:break
   text+=decoder.decode(data);publish()
finally:
 termios.tcsetattr(0,termios.TCSANOW,original);server.close()
'''


def check_pointer_hover(wid, output, directory, keys, value, x11):
    """A moving popup must not act like a moving pointer."""
    workspaces = json.loads(subprocess.check_output(['niri', 'msg', '-j', 'workspaces']))
    empty = next(w for w in workspaces if w['active_window_id'] is None)
    action('move-window-to-workspace', '--window-id', str(wid), str(empty['idx']))
    action('move-floating-window', '--id', str(wid), '-x', '180', '-y', '160')
    time.sleep(.4)
    # XWayland bridges can associate the candidate popup with the last
    # hovered client. Park inside the fixture before showing its popup.
    if x11:
        point(wid, 220, 195, (200, 180, 60, 90))
        time.sleep(.25)

    def capture(label):
        return popup(directory / (label + '.png'))

    # Record the keyboard selection before a click can teach TiPE to prefer
    # the clicked candidate on the next composition.
    keys('sdf', '-k', 'space')
    keyboard = value()
    assert keyboard and not keyboard.isascii(), keyboard
    keys('-M', 'ctrl', 'a', '-m', 'ctrl', '-k', 'BackSpace')
    assert not value()

    keys('s')
    first_bounds, first_primary = capture('00-first-key')
    keys('df')
    bounds, primary = capture('01-keyboard')
    keys('f')
    _, longer = capture('02-add-letter')
    keys('-k', 'BackSpace')
    assert capture('03-delete-letter')[1] == primary

    # Aim at a later candidate in the compact strip. An absolute warp positions
    # the virtual pointer, then a relative event models a real mouse movement.
    scale = output['scale']
    px = int(min(left + .44 * (right - left)
                 for left, _, right, _ in (first_bounds, bounds)) / scale)
    py = int(primary[1] / scale)
    region = (px - 12, py - 12, 25, 25)
    point(wid, px, py, region)
    time.sleep(.25)
    if not x11:
        assert capture('04-position-only')[1] == primary
    point(wid, px, py, region, relative_from=(px - 8, py))
    time.sleep(.25)
    assert capture('05-moved')[1][0] > primary[0], 'Moving the pointer did not highlight a later candidate'

    keys('f')
    assert capture('06-stationary-add')[1] == longer
    keys('-k', 'BackSpace')
    assert capture('07-stationary-delete')[1] == primary
    keys('-k', 'Escape', 's')
    assert capture('08-first-key-under-pointer')[1] == first_primary
    keys('df')
    assert capture('09-continues-under-pointer')[1] == primary

    point(wid, px, py, region, click=True)
    time.sleep(.3)
    clicked = value()
    assert clicked and not clicked.isascii() and clicked != keyboard, (clicked, keyboard)
    print('PASS', 'XWayland' if x11 else 'Wayland',
          'pointer hover, stationary typing, click and keyboard selection', flush=True)


def run(name, out, output, results, pointer_hover=False):
    directory = out/name
    directory.mkdir(parents=True, exist_ok=True)
    token = str(time.monotonic_ns())
    original = next((w['id'] for w in windows() if w['is_focused']), None)
    profile = directory/('profile-'+token)
    log = (directory/'client.log').open('w')
    process = None
    wid = None
    control = None
    x11 = name == 'x11'
    browser = name != 'foot'
    app_class = 'tipe-native-popup-' + token
    env = dict(os.environ, WAYLAND_DEBUG='client')
    with tempfile.TemporaryDirectory(prefix='tipe-native-popup-') as private:
        server = str(Path(private)/'reader.sock')
        if browser:
            page = directory/'input.html'
            page.write_text('''<!doctype html><meta charset=utf-8><title>TiPE owned native popup</title>
<style>body{background:white}input{position:fixed;width:88px;height:32px;font:22px sans-serif}</style>
<input autofocus><script>window.events=[];const e=document.querySelector('input');
for(const t of ['input','compositionstart','compositionupdate','compositionend'])
e.addEventListener(t,x=>events.push({type:t,data:x.data,value:e.value}));</script>''')
            command = [shutil.which('chromium-browser') or 'chromium',
                       '--user-data-dir='+str(profile), '--class='+app_class,
                       '--no-first-run', '--no-default-browser-check', '--disable-extensions',
                       '--disable-background-networking', '--remote-debugging-port=0',
                       '--app='+page.as_uri()]
            if x11:
                command.extend(['--ozone-platform=x11', '--gtk-version=3'])
                env['GTK_IM_MODULE'] = 'fcitx'
            else:
                command.extend(['--ozone-platform=wayland', '--enable-wayland-ime',
                                '--wayland-text-input-version=3'])
        else:
            reader = directory/'reader.py';reader.write_text(READER)
            command = ['foot', '--app-id=tipe-native-popup-'+token,
                       '--title=TiPE owned native popup', 'python3', '-u', str(reader),
                       str(directory/'text.json'), server]
            control = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
            control.bind(str(Path(private)/'controller.sock'));control.settimeout(5)
        try:
            process = subprocess.Popen(command, stdout=log, stderr=log,
                                       start_new_session=True, env=env)
            for _ in range(150):
                assert process.poll() is None, 'Owned fixture exited'
                if x11:
                    matches = [w for w in windows()
                               if (w['app_id'] or '').lower() == app_class]
                else:
                    matches = [w for w in windows() if w['pid'] == process.pid]
                ready = (profile/'DevToolsActivePort').exists() if browser else Path(server).exists()
                if len(matches) == 1 and ready:break
                time.sleep(.1)
            assert len(matches) == 1 and ready, 'Owned native fixture missing'
            wid = matches[0]['id']
            action('focus-window', '--id', str(wid))
            action('move-window-to-floating', '--id', str(wid))
            for axis, size in [('width', 640), ('height', 300)]:
                action('set-window-'+axis, '--id', str(wid), str(size))
            subprocess.run(['fcitx5-remote', '-s', 'tipe'], check=True)
            subprocess.run(['fcitx5-remote', '-o'], check=True)

            def keys(*args):
                send(None if x11 else process.pid, args, window_id=wid);time.sleep(.2)

            def cdp(expression):
                return json.loads(subprocess.check_output(
                    ['node', str(ROOT/'scripts/browser-cdp.mjs'), str(profile), expression], text=True))

            def value():
                return (cdp('document.querySelector("input").value') if browser
                        else json.loads((directory/'text.json').read_text()))

            if pointer_hover:
                check_pointer_hover(wid, output, directory, keys, value, x11)
                return

            sizes = {}
            for corner in ['top-left', 'top-right', 'bottom-left', 'bottom-right']:
                x = 12 if 'left' in corner else output['width']-652
                y = 12 if 'top' in corner else output['height']-312
                action('move-floating-window', '--id', str(wid), '-x', str(x), '-y', str(y))
                time.sleep(.3)
                for spelling, expected in [('nihao', '你好'), ('zhonghuarenmingongheguo', '中华人民共和国')]:
                    records = []
                    for method in ['keyboard', 'mouse']:
                        if name == 'browser':
                            keys('-k', 'Escape', '-M', 'ctrl', 'a', '-m', 'ctrl', '-k', 'BackSpace')
                            side = ('left' if 'left' in corner else 'right')
                            vertical = ('top' if 'top' in corner else 'bottom')
                            cdp("(()=>{const e=document.querySelector('input');e.style.cssText="+
                                json.dumps(side+':8px;'+vertical+':8px;')+";e.focus();return true})()")
                        else:
                            control.sendto(corner.encode(), server)
                            assert control.recv(10) == b'ok'
                            time.sleep(.15)
                        assert value() == '', (name, 'fixture reset failed')
                        keys(spelling)
                        prefix = corner+'-'+('long' if len(spelling)>10 else 'short')+'-'+method
                        compact, _ = popup(directory/(prefix+'-compact.png'))
                        keys('-k', 'Down', '-k', 'Home')
                        expanded, selected = popup(directory/(prefix+'-expanded.png'))
                        width = lambda b:b[2]-b[0]
                        height = lambda b:b[3]-b[1]
                        assert abs(width(compact)-width(expanded)) <= 4, (compact, expanded)
                        assert height(expanded) > height(compact), (compact, expanded)
                        size = (width(expanded), height(expanded))
                        if spelling in sizes:
                            assert all(abs(a-b)<=4 for a,b in zip(size,sizes[spelling])), ('Clipped or unstable pane',size,sizes[spelling])
                        sizes[spelling] = size
                        matches = re.findall(r'zwp_text_input_v3#\d+\.set_cursor_rectangle\((-?\d+), (-?\d+), (\d+), (\d+)\)',
                                             (directory/'client.log').read_text())
                        assert matches, 'Client never supplied a real text rectangle'
                        rectangle = [int(v) for v in matches[-1]]
                        owner = next(w for w in windows() if w['id'] == wid)
                        ox, oy = owner['layout']['tile_pos_in_workspace_view']
                        dx, dy = owner['layout']['window_offset_in_tile']
                        cx, cy, cw, ch = rectangle
                        caret = [ox+dx+cx, oy+dy+cy, ox+dx+cx+cw, oy+dy+cy+ch]
                        pane = [v/output['scale'] for v in expanded]
                        assert pane[0]-24 <= caret[0] <= pane[2]+24, (corner,'horizontal anchor',pane,caret)
                        assert min(abs(pane[1]-caret[3]),abs(pane[3]-caret[1])) <= 40, (corner,'vertical anchor',pane,caret)
                        if method == 'keyboard':keys('-k', 'space')
                        else:
                            px,py = (int(v/output['scale']) for v in selected)
                            point(wid, px, py, (px-3,py-3,7,7), click=True);time.sleep(.3)
                        actual = value()
                        assert actual == expected, (name,corner,method,actual,expected)
                        records.append(dict(method=method, compact=compact, expanded=expanded,
                                            protocol_rectangle=rectangle, caret=caret, actual=actual))
                    result = dict(frontend=name,corner=corner,spelling=spelling,expected=expected,
                                  observations=records,passed=True)
                    results.append(result)
                    (out/'results.json').write_text(json.dumps(results,ensure_ascii=False,indent=2)+'\n')
                    print(name, corner, spelling, 'PASS', flush=True)
            if name == 'browser':
                text = (directory/'client.log').read_text()
                assert 'The selection range for surrounding text is invalid.' not in text
                assert 'The deletion range needs to cover whole selection range.' not in text
        finally:
            restore = wid is not None and any(w['id']==wid and w['is_focused'] for w in windows())
            if process is not None:
                process.terminate()
                try:process.wait(timeout=5)
                except subprocess.TimeoutExpired:process.kill();process.wait()
            log.close()
            if control is not None:control.close()
            if profile.exists():shutil.rmtree(profile,ignore_errors=True)
            if restore and original is not None:action('focus-window','--id',str(original))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('frontends',nargs='*',choices=['browser','foot','x11'])
    parser.add_argument('--pointer-hover', action='store_true',
                        help='check pointer hover during Wayland and XWayland typing in Chromium')
    args=parser.parse_args()
    if args.pointer_hover and 'foot' in args.frontends:
        parser.error('--pointer-hover requires a browser frontend')
    if not args.pointer_hover and 'x11' in args.frontends:
        parser.error('x11 requires --pointer-hover')
    outputs=json.loads(subprocess.check_output(['niri','msg','-j','outputs']))
    active=[o['logical'] for o in outputs.values() if o.get('logical')]
    assert len(active)==1 and active[0]['x']==active[0]['y']==0, 'Live fixture requires a single output at origin'
    out=ROOT/'build/native-popup-regression';out.mkdir(parents=True,exist_ok=True)
    results=[]
    if args.pointer_hover:
        for name in args.frontends or ['browser', 'x11']:
            run(name, out / 'pointer-hover', active[0], results, pointer_hover=True)
        return
    for name in args.frontends or ['browser','foot']:run(name,out,active[0],results)
    print('PASS native popup corner cases:',len(results))


if __name__=='__main__':main()
