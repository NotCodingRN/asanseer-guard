# Walks through the app on an emulator. The debug build talks to aws/dev.mjs, the release build to the real AWS sign-in.
import os, re, subprocess, time, urllib.request
import xml.etree.ElementTree as ET

os.makedirs('smoke', exist_ok=True)
def adb(*a, check=True): return subprocess.run(['adb', *a], check=check, capture_output=True, timeout=90).stdout.decode(errors='replace')
def shot(name): open(f'smoke/{name}.png', 'wb').write(subprocess.run(['adb', 'exec-out', 'screencap', '-p'], capture_output=True).stdout)
def nodes():
    adb('shell', 'uiautomator', 'dump', '/sdcard/ui.xml', check=False)
    try: return [n.attrib for n in ET.fromstring(adb('exec-out', 'cat', '/sdcard/ui.xml', check=False)).iter('node')]
    except ET.ParseError: return []
def find(text, timeout=25, scroll=False):
    end = time.time() + timeout
    while time.time() < end:
        for n in nodes():
            if text in n['text'] or text in n['content-desc']:
                x1, y1, x2, y2 = map(int, re.findall(r'\d+', n['bounds']))
                if y2 > y1: return (x1 + x2) // 2, (y1 + y2) // 2
        if scroll: adb('shell', 'input', 'swipe', '500', '1500', '500', '800', '250')
        time.sleep(.5)
    shot('failed'); raise SystemExit(f'not on the screen: {text}\n' + str([n['text'] for n in nodes() if n['text']]))
def tap(text, **k): x, y = find(text, **k); adb('shell', 'input', 'tap', str(x), str(y)); time.sleep(1)
def write(t): adb('shell', 'input', 'text', t.replace(' ', '%s'))
def notes(p): return adb('shell', 'dumpsys', 'notification', '--noredact')

def wait_note(text, timeout):
    end = time.time() + timeout
    while time.time() < end:
        if text in notes(''): return
        time.sleep(2)
    shot('failed'); raise SystemExit('no notification: ' + text)

server = subprocess.Popen(['node', 'aws/dev.mjs'], stdout=open('smoke/server.txt', 'w'), stderr=subprocess.STDOUT)
D = 'com.asanseer.guard.debug'
try:
    adb('install', 'debug.apk'); adb('reverse', 'tcp:8080', 'tcp:8080'); adb('logcat', '-c')
    adb('shell', 'pm', 'grant', D, 'android.permission.POST_NOTIFICATIONS'); adb('shell', 'dumpsys', 'deviceidle', 'whitelist', '+' + D)
    adb('shell', 'am', 'start', '-W', '-n', f'{D}/com.asanseer.guard.MainActivity')
    find('Who are you?'); shot('1-signin')
    tap('Admin'); tap('Password'); write('wrong'); adb('shell', 'input', 'keyevent', '66'); find('Wrong password')
    tap('•'); adb('shell', 'input', 'keyevent', '123', *['67'] * 8); write('password'); adb('shell', 'input', 'keyevent', '66')
    find('Landing doors'); find('Live'); shot('2-lift')
    find('Touch the graph', scroll=True); adb('shell', 'input', 'swipe', '500', '1500', '500', '900', '300'); time.sleep(1)
    x, y = find('above the normal range'); adb('shell', 'input', 'tap', '960', str(y)); find('above normal  ·'); shot('3-graph')
    tap('Chat'); find('Hi, I am your elevator'); tap('Is any door open?'); find('pretend reply'); shot('4-chat')
    tap('Alerts'); find('Door left open on first floor'); shot('5-alerts')
    tap('Usage'); find('Busiest hours'); shot('6-usage')
    tap('Settings'); find('Your details (admin)'); tap('Save'); find('Saved. The lift monitor'); shot('7-settings')
    adb('shell', 'input', 'swipe', '500', '1700', '500', '700', '400'); find('Record ground floor', scroll=True); shot('8-admin')
    tap('Lift')
    for _ in range(4): adb('shell', 'input', 'swipe', '500', '700', '500', '1900', '150')
    x, y = find('Phone alerts'); adb('shell', 'input', 'tap', '950', str(y + 30)); wait_note('Watching the lift', 20)
    time.sleep(5); adb('shell', 'input', 'keyevent', '3'); time.sleep(2)                # app closed, then somebody presses the button
    urllib.request.urlopen('http://localhost:8080/api/dev-sos'); wait_note('Emergency button pressed near first floor', 50)
    adb('shell', 'cmd', 'statusbar', 'expand-notifications'); time.sleep(2); shot('9-notification'); adb('shell', 'cmd', 'statusbar', 'collapse')
    adb('shell', 'am', 'start', '-W', '-n', f'{D}/com.asanseer.guard.MainActivity'); find('Emergency button pressed'); shot('10-emergency')
    server.terminate(); server.wait(); find('No connection'); find('Last known position'); shot('11-offline')
    adb('shell', 'am', 'force-stop', D); adb('shell', 'am', 'start', '-W', '-n', f'{D}/com.asanseer.guard.MainActivity'); find('Last known position'); shot('12-offline-restart')
    adb('uninstall', D)
    R = 'com.asanseer.guard'; adb('install', 'Asanseer-Guard.apk'); adb('shell', 'am', 'start', '-W', '-n', f'{R}/.MainActivity')
    find('Who are you?'); tap('Password'); write('not-the-password'); adb('shell', 'input', 'keyevent', '66'); find('Wrong password', timeout=40); shot('13-release')
finally:
    server.kill(); log = adb('logcat', '-d', check=False); open('smoke/log.txt', 'w').write(log)
if re.search(r'FATAL EXCEPTION[\s\S]{0,200}com\.asanseer\.guard', log): raise SystemExit('the app crashed, see log.txt')
print('all screens work')
