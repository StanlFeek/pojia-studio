import ctypes, ctypes.wintypes as wt, sys, time, os, subprocess
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
u = ctypes.windll.user32
SHOT = r"C:\Users\惠普\Documents\deepseek-harness\杂\pojia-studio\c\shot-window.py"
OUT = r"C:\Users\惠普\Documents\deepseek-harness\杂\pojia-studio\.shots"
TITLE = "POJIA STUDIO 安装"

def win():
    res = []
    def cb(h, _):
        n = u.GetWindowTextLengthW(h)
        if n:
            b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(h, b, n + 1)
            if b.value == TITLE and u.IsWindowVisible(h): res.append(h)
        return True
    u.EnumWindows(ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)(cb), 0)
    return res[0] if res else None

def kids(h):
    out = []
    def cb(c, _):
        n = u.GetWindowTextLengthW(c); b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(c, b, n + 1)
        k = ctypes.create_unicode_buffer(64); u.GetClassNameW(c, k, 64)
        out.append((c, k.value, b.value)); return True
    u.EnumChildWindows(h, ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)(cb), 0)
    return out

def click(h, needle):
    for c, k, t in kids(h):
        if k == "Button" and t.strip().startswith(needle):
            u.SendMessageW(c, 0x00F5, 0, 0); return True
    return False

def shot(name):
    subprocess.run([sys.executable, SHOT, TITLE, os.path.join(OUT, name)], capture_output=True)

def status(h):
    for c, k, t in kids(h):
        if k == "Static" and ("正在" in t or "完成" in t or "%" in t):
            return t.strip()
    return ""

subprocess.Popen([r"C:\Users\Public\pojia-setup-new.exe"])
for _ in range(40):
    time.sleep(0.25)
    if win(): break
h = win()
print("wizard", h)
time.sleep(1)
print("click next", click(h, "下一步"))
time.sleep(1.2)
print("click install", click(h, "安装"))
t0 = time.time()
didDetails = False
frames = 0
while time.time() - t0 < 90:
    h = win()
    if not h:
        print("window closed at", round(time.time() - t0, 2)); break
    st = status(h)
    txts = [t.strip() for c, k, t in kids(h) if k == "Button"]
    if not didDetails and any(x.startswith("显示详细信息") for x in txts):
        click(h, "显示详细信息"); didDetails = True
        print("opened details at", round(time.time() - t0, 2))
    if frames < 14 and any(x.startswith("完成") for x in txts):
        print("finished at", round(time.time() - t0, 2))
        shot("wiz-done.png"); break
    if frames < 14:
        shot(f"wiz-run-{frames:02d}.png"); frames += 1
    print(round(time.time() - t0, 2), "|", st[:70], "|", ",".join(txts))
    time.sleep(0.7)
