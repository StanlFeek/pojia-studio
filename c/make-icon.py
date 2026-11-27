from PIL import Image, ImageDraw
import os

OUT = r"C:\Users\惠普\Documents\deepseek-harness\杂\pojia-studio\c"
os.makedirs(OUT, exist_ok=True)

S = 1024
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
pad = int(S * 0.06)
r = int(S * 0.235)
# 黑色圆角方块（品牌底）
d.rounded_rectangle([pad, pad, S - pad, S - pad], radius=r, fill=(17, 17, 20, 255))
# 白色圆环
cx = cy = S // 2
ring_r = int(S * 0.255)
w = int(S * 0.075)
d.ellipse([cx - ring_r, cy - ring_r, cx + ring_r, cy + ring_r], outline=(255, 255, 255, 255), width=w)
# 中心圆点
dot = int(S * 0.075)
d.ellipse([cx - dot, cy - dot, cx + dot, cy + dot], fill=(255, 255, 255, 255))

ico = os.path.join(OUT, "pojia.ico")
img.save(ico, sizes=[(256, 256), (128, 128), (64, 64), (48, 48), (32, 32), (16, 16)])
print("icon:", ico, os.path.getsize(ico), "bytes")

# 第一张 256 预览，方便确认
img.resize((256, 256), Image.LANCZOS).save(os.path.join(OUT, "icon-preview.png"))
