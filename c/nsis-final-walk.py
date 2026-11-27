import ctypes, time, subprocess, sys, os
from ctypes import wintypes
from PIL import Image
u = ctypes.windll.user32; g = ctypes.windll.gdi32

def pid_of(h):
    p = wintypes.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p)); return p.value

def top_for(pid):
    res=[]
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(h,l):
        if u.IsWindowVisible(h) and u.GetWindowTextLengthW(h) and pid_of(h)==pid:
            b = ctypes.create_unicode_buffer(120); u.GetWindowTextW(h,b,120)
            if "POJIA" in b.value: res.append(h)
        return True
    u.EnumWindows(cb,0); return res[0] if res else None

def shot(h, path):
    r = wintypes.RECT(); u.GetWindowRect(h, ctypes.byref(r))
    w, ht = r.right-r.left, r.bottom-r.top
    hdc = u.GetWindowDC(h); mdc = g.CreateCompatibleDC(hdc)
    bmp = g.CreateCompatibleBitmap(hdc, w, ht); g.SelectObject(mdc, bmp)
    u.PrintWindow(h, mdc, 2)
    class BIH(ctypes.Structure):
        _fields_=[("biSize",wintypes.DWORD),("biWidth",wintypes.LONG),("biHeight",wintypes.LONG),
                  ("biPlanes",wintypes.WORD),("biBitCount",wintypes.WORD),("biCompression",wintypes.DWORD),
                  ("biSizeImage",wintypes.DWORD),("biXPelsPerMeter",wintypes.LONG),("biYPelsPerMeter",wintypes.LONG),
                  ("biClrUsed",wintypes.DWORD),("biClrImportant",wintypes.DWORD)]
    bih = BIH(); bih.biSize=ctypes.sizeof(BIH); bih.biWidth=w; bih.biHeight=-ht; bih.biPlanes=1; bih.biBitCount=32
    buf = ctypes.create_string_buffer(w*ht*4)
    g.GetDIBits(mdc, bmp, 0, ht, buf, ctypes.byref(bih), 0)
    Image.frombuffer("RGBA",(w,ht),buf,"raw","BGRA",0,1).convert("RGB").save(path)
    g.DeleteObject(bmp); g.DeleteDC(mdc); u.ReleaseDC(h, hdc)

def buttons(h):
    out=[]
    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def cb(c,l):
        cls = ctypes.create_unicode_buffer(80); u.GetClassNameW(c, cls, 80)
        if cls.value=="Button":
            n=u.GetWindowTextLengthW(c); b=ctypes.create_unicode_buffer(n+1); u.GetWindowTextW(c,b,n+1)
            out.append((c, b.value, u.IsWindowEnabled(c) and u.IsWindowVisible(c)))
        return True
    u.EnumChildWindows(h, cb, 0); return out

def click_enabled(h, prefix):
    for c,t,en in buttons(h):
        if en and t.startswith(prefix):
            u.PostMessageW(c, 0x00F5, 0, 0); return t
    return None

exe, outdir = sys.argv[1], sys.argv[2]
os.makedirs(outdir, exist_ok=True)
p = subprocess.Popen([exe]); time.sleep(3.5)
h = top_for(p.pid)
shot(h, f"{outdir}/v12-1-options.png"); print("shot options")
print("next:", click_enabled(h, "\u4e0b\u4e00\u6b65")); time.sleep(1.5)
shot(h, f"{outdir}/v12-2-dir.png"); print("shot dir")
print("install:", click_enabled(h, "\u5b89\u88c5"))
# 等安装完成：轮询「下一步」可用
done=False
for i in range(60):
    time.sleep(0.4)
    if i==3: shot(h, f"{outdir}/v12-3-progress.png"); print("shot progress")
    if click_enabled(h, "\u4e0b\u4e00\u6b65"): done=True; print("install finished after %.1fs" % (i*0.4)); break
time.sleep(1.2)
shot(h, f"{outdir}/v12-4-finish.png"); print("shot finish; buttons:", [(t,en) for c,t,en in buttons(h)])
print("alive:", top_for(p.pid), "exit:", p.poll())