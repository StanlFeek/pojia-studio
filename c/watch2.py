import ctypes, ctypes.wintypes as wt, sys, time, os
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
u = ctypes.windll.user32
g = ctypes.windll.gdi32
from PIL import Image
OUT = r"C:\Users\惠普\Documents\deepseek-harness\杂\pojia-studio\.shots"
TITLE = "POJIA STUDIO 安装"


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long), ("r", ctypes.c_long), ("b", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", ctypes.c_long), ("biHeight", ctypes.c_long),
                ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ctypes.c_long), ("biYPelsPerMeter", ctypes.c_long),
                ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD)]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [("bmiHeader", BITMAPINFOHEADER), ("bmiColors", wt.DWORD * 3)]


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


def shot_fast(h, path):
    r = RECT(); u.GetWindowRect(h, ctypes.byref(r))
    w, hh = r.r - r.l, r.b - r.t
    hdc = u.GetWindowDC(h); mdc = g.CreateCompatibleDC(hdc)
    bmp = g.CreateCompatibleBitmap(hdc, w, hh); g.SelectObject(mdc, bmp)
    u.PrintWindow(h, mdc, 2)
    bi = BITMAPINFO()
    bi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -hh
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = 0
    buf = ctypes.create_string_buffer(w * hh * 4)
    g.GetDIBits(mdc, bmp, 0, hh, buf, ctypes.byref(bi), 0)
    img = Image.frombuffer("RGBA", (w, hh), buf, "raw", "BGRA", 0, 1).convert("RGB")
    img.save(path)
    g.DeleteObject(bmp); g.DeleteDC(mdc); u.ReleaseDC(h, hdc)


import subprocess
subprocess.Popen([r"C:\Users\Public\pojia-setup-new.exe"])
for _ in range(60):
    time.sleep(0.2)
    if win(): break
h = win()
print("wizard", h)
time.sleep(1)
print("next", click(h, "下一步"))
time.sleep(0.9)
print("install", click(h, "安装"))
t0 = time.time()
did = False
n = 0
while time.time() - t0 < 60:
    h = win()
    if not h: print("closed", round(time.time() - t0, 2)); break
    txts = [t.strip() for c, k, t in kids(h) if k == "Button"]
    if not did and any(x.startswith("显示详细信息") for x in txts):
        click(h, "显示详细信息"); did = True; print("details at", round(time.time() - t0, 2))
        time.sleep(0.25)
        shot_fast(h, os.path.join(OUT, "wiz-prog-detail.png"))
    if any(x.startswith("完成") for x in txts):
        print("done at", round(time.time() - t0, 2)); shot_fast(h, os.path.join(OUT, "wiz-prog-done.png")); break
    if n < 8:
        shot_fast(h, os.path.join(OUT, f"wiz-prog-{n:02d}.png")); n += 1
    time.sleep(0.2)
