# -*- coding: utf-8 -*-
"""走完 NSIS 向导，每页截图：python nsis-walk.py <installer.exe> <shots_dir>"""
import ctypes, ctypes.wintypes as w, sys, time, os, subprocess
from ctypes import windll, byref, sizeof
from PIL import Image

u = windll.user32
gdi = windll.gdi32

def find_hwnd(pred):
    res = []
    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def cb(h, l):
        n = u.GetWindowTextLengthW(h)
        if n and u.IsWindowVisible(h):
            b = ctypes.create_unicode_buffer(n + 1)
            u.GetWindowTextW(h, b, n + 1)
            cls = ctypes.create_unicode_buffer(256)
            u.GetClassNameW(h, cls, 256)
            if pred(b.value, cls.value):
                res.append(h)
        return True
    u.EnumWindows(cb, 0)
    return res

def children(h):
    out = []
    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def cb(c, l):
        out.append(c); return True
    u.EnumChildWindows(h, cb, 0)
    return out

def text_of(h):
    n = u.GetWindowTextLengthW(h)
    b = ctypes.create_unicode_buffer(n + 2)
    u.GetWindowTextW(h, b, n + 2)
    return b.value

def cls_of(h):
    b = ctypes.create_unicode_buffer(256)
    u.GetClassNameW(h, b, 256)
    return b.value

def shot(hwnd, path):
    r = w.RECT()
    u.GetClientRect(hwnd, byref(r))
    ww, hh = r.right, r.bottom
    if ww <= 0 or hh <= 0:
        return False
    hdc = u.GetDC(hwnd); mdc = gdi.CreateCompatibleDC(hdc)
    bmp = gdi.CreateCompatibleBitmap(hdc, ww, hh)
    gdi.SelectObject(mdc, bmp)
    u.PrintWindow(hwnd, mdc, 2)
    class BMI(ctypes.Structure):
        _fields_ = [("biSize", w.DWORD), ("biWidth", w.LONG), ("biHeight", w.LONG),
                    ("biPlanes", w.WORD), ("biBitCount", w.WORD), ("biCompression", w.DWORD),
                    ("biSizeImage", w.DWORD), ("biXPelsPerMeter", w.LONG), ("biYPelsPerMeter", w.LONG),
                    ("biClrUsed", w.DWORD), ("biClrImportant", w.DWORD)]
    bi = BMI(); bi.biSize = sizeof(BMI); bi.biWidth = ww; bi.biHeight = -hh
    bi.biPlanes = 1; bi.biBitCount = 32; bi.biCompression = 0
    buf = ctypes.create_string_buffer(ww * hh * 4)
    gdi.GetDIBits(mdc, bmp, 0, hh, buf, byref(bi), 0)
    gdi.DeleteObject(bmp); gdi.DeleteDC(mdc); u.ReleaseDC(hwnd, hdc)
    Image.frombuffer("RGBA", (ww, hh), buf, "raw", "BGRA", 0, 1).convert("RGB").save(path)
    return True

def buttons(h):
    return [(c, text_of(c).strip()) for c in children(h) if cls_of(c) == "Button"]

def click(h, prefix):
    for c, t in buttons(h):
        if t.startswith(prefix):
            u.SendMessageW(c, 0x00F5, 0, 0)
            return t
    return None

def main():
    exe, shots = sys.argv[1], sys.argv[2]
    os.makedirs(shots, exist_ok=True)
    p = subprocess.Popen([exe])
    h = None
    for _ in range(60):
        time.sleep(0.25)
        ws = find_hwnd(lambda t, c: t.startswith("POJIA STUDIO") and c == "#32770")
        if ws:
            h = ws[0]; break
    if not h:
        print("NO WINDOW"); return
    print("title:", text_of(h))
    for step in range(10):
        time.sleep(0.8)
        btns = buttons(h)
        labels = [t for _, t in btns]
        ok = shot(h, os.path.join(shots, "walk-%d.png" % step))
        print(step, "shot" if ok else "no-shot", "|", " ; ".join(labels))
        if any(t.startswith("完成") for t in labels):
            print("clicked:", click(h, "完成"))
            break
        if click(h, "安装"):
            continue
        if click(h, "下一步"):
            continue
        break
    time.sleep(1.5)
    print("alive:", p.poll())

if __name__ == "__main__":
    main()
