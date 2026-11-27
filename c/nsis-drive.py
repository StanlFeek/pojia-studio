# -*- coding: utf-8 -*-
"""驱动 NSIS 安装包走完向导并逐页截图：python nsis-drive.py <installer.exe> <shots_dir>"""
import ctypes, ctypes.wintypes as w, sys, time, os, subprocess
from ctypes import windll, byref, sizeof

u = windll.user32
gdi = windll.gdi32
TITLE = "POJIA STUDIO"

def find_hwnd(pred):
    res = []
    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def cb(h, l):
        n = u.GetWindowTextLengthW(h)
        if n:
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
    hdc = u.GetDC(hwnd)
    mdc = gdi.CreateCompatibleDC(hdc)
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
    from PIL import Image
    Image.frombuffer("RGBA", (ww, hh), buf, "raw", "BGRA", 0, 1).convert("RGB").save(path)

def click_btn(hwnd, needle):
    for c in children(hwnd):
        if cls_of(c) == "Button" and text_of(c).strip().startswith(needle):
            u.SendMessageW(c, 0x00F5, 0, 0)
            return text_of(c)
    return None

def main():
    exe, shots = sys.argv[1], sys.argv[2]
    os.makedirs(shots, exist_ok=True)
    p = subprocess.Popen([exe])
    time.sleep(2.5)
    wins = find_hwnd(lambda t, c: t.startswith(TITLE) and c == "#32770")
    if not wins:
        print("NO WINDOW"); return
    h = wins[0]
    print("title:", text_of(h))
    time.sleep(0.6)
    shot(h, os.path.join(shots, "nsis-1-options.png"))
    print("btn1:", click_btn(h, "下一步") or click_btn(h, "Next"))
    time.sleep(1.2)
    shot(h, os.path.join(shots, "nsis-2-dir.png"))
    print("btn2:", click_btn(h, "安装") or click_btn(h, "Install"))
    for i in range(6):
        time.sleep(0.35)
        shot(h, os.path.join(shots, "nsis-3-prog-%d.png" % i))
    time.sleep(4)
    shot(h, os.path.join(shots, "nsis-4-done.png"))
    print("btn3:", click_btn(h, "完成") or click_btn(h, "Finish"))
    time.sleep(1.0)
    print("alive:", p.poll())

if __name__ == "__main__":
    main()
