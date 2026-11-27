import io
p = 'wizard.inc'
s = io.open(p, encoding='utf-8').read()
s = s.replace("static char g_dirBuf[MAX_PATH];", "static char g_dirBuf[MAX_PATH];\nstatic char g_errBuf[1024];")
s = s.replace("    SendMessageW(g_hDetail, EM_SCROLLCARET, 0, 0);\n", "")
io.open(p, 'w', encoding='utf-8').write(s)

h = 'host.cpp'
t = io.open(h, encoding='utf-8').read()
start = t.index('static HWND g_iprog = NULL;')
end = t.index('/* ---------------- 入口 ---------------- */')
t = t[:start] + io.open(p, encoding='utf-8').read() + "\n" + t[end:]
io.open(h, 'w', encoding='utf-8').write(t)
print("spliced, lines:", t.count("\n") + 1)
