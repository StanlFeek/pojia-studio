import ctypes, ctypes.wintypes as wt, sys, time, subprocess
sys.stdout.reconfigure(encoding="utf-8", errors="replace")
u = ctypes.windll.user32

def find(sub):
    res = []
    def cb(h, _):
        n = u.GetWindowTextLengthW(h)
        if n:
            b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(h, b, n + 1)
            if sub in b.value and u.IsWindowVisible(h): res.append(h)
        return True
    u.EnumWindows(ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)(cb), 0)
    return res

def kids(h):
    out = []
    def cb(c, _):
        n = u.GetWindowTextLengthW(c); b = ctypes.create_unicode_buffer(n + 1); u.GetWindowTextW(c, b, n + 1)
        k = ctypes.create_unicode_buffer(64); u.GetClassNameW(c, k, 64)
        out.append((c, k.value, b.value)); return True
    u.EnumChildWindows(h, ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)(cb), 0)
    return out

def dump(h, tag):
    print("==", tag)
    for c, k, t in kids(h):
        if t.strip(): print(f"   {k:12} | {t.replace(chr(13),'').replace(chr(10),' / ')}")

def click(h, needle):
    for c, k, t in kids(h):
        if k == "Button" and t.strip().startswith(needle):
            u.SendMessageW(c, 0x00F5, 0, 0)
            return True
    return False

def shot(name):
    subprocess.run([sys.executable, r"C:\Users\惠普\Documents\deepseek-harness\杂\pojia-studio\c\shot-window.py",
                    "POJIA STUDIO", rf"C:\Users\惠普\Documents\deepseek-harness\杂\pojia-studio\.shots\{name}"],
                   capture_output=True)

cmd = sys.argv[1] if len(sys.argv) > 1 else "next"
hs = [h for h in find("POJIA STUDIO") if u.GetClassNameW(h, ctypes.create_unicode_buffer(64), 64) is not None]
hs = find("POJIA STUDIO")
# 只挑向导窗口（尺寸 505x372）
cand = []
for h in hs:
    r = wt.RECT(); u.GetWindowRect(h, ctypes.byref(r))
    w, hh = r.right - r.left, r.bottom - r.top
    if w < 700: cand.append((h, w, hh))
print("candidates:", cand)
if not cand: sys.exit(1)
h = cand[0][0]
print("rect", cand[0])
if cmd == "dump":
    dump(h, "dump")
elif cmd == "next":
    print("click 下一步:", click(h, "下一步"))
    time.sleep(0.8); shot("wiz-2.png"); dump(h, "page1")
elif cmd == "install":
    print("click 安装:", click(h, "安装"))
    time.sleep(1.5); shot("wiz-3.png"); dump(h, "page2")
elif cmd == "wait":
    for i in range(60):
        time.sleep(1)
        alive = [x for x in find("POJIA STUDIO")]
        if not alive: print("window gone"); break
        if i % 5 == 0: print("  waiting", i)
    shot("wiz-4.png"); 
elif cmd == "details":
    print("click 显示详细信息:", click(h, "显示详细信息"))
    time.sleep(0.6); shot("wiz-3b.png")
elif cmd == "finish":
    print("click 完成:", click(h, "完成"))
    time.sleep(0.5)
