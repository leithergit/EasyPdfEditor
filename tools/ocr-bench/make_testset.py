#!/usr/bin/env python3
"""Generates the OCR test set: A4 pages of Chinese and English text rendered at
300 and 150 dpi, plus a scan-like variant (noise, blur, 0.8 degree rotation,
JPEG). Writes <out>/<name>.png (8-bit grey) and <out>/<name>.txt (ground truth,
one line per text line). Text is public domain (Gettysburg Address) or written
for this test. Needs Pillow and numpy; fonts: Noto CJK and Liberation."""
import io, os, random, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ZH = """在城市的东边有一座安静的公园，早上常有人在湖边散步、打太极拳。
公园里种着许多银杏树，到了秋天，金黄的叶子落满小路，景色十分美丽。
图书馆每天上午九点开门，晚上八点关门，周一闭馆进行图书整理。
读者可以凭借阅证借阅图书，每次最多借十本，借期为三十天。
如果需要续借，可以在网站上办理，也可以到服务台请工作人员帮忙。
今天的天气预报说，下午有小雨，气温在十二度到十八度之间。
请大家出门时带好雨伞，注意交通安全，开车时保持车距。
这份文件介绍了软件的基本功能，包括打开、编辑、保存和打印文档。
用户可以在页面上添加文字、图片和批注，也可以调整页面的顺序。
为了保护重要信息，软件支持设置密码，并且可以对敏感内容进行涂黑。
第一章讲述了数据的收集方法，第二章分析了实验结果和误差来源。
实验共进行了五组，每组重复三次，平均用时为二十七分钟。
研究表明，充足的睡眠和适量的运动有助于提高学习和工作效率。
学校将于下周三举办科技展览，欢迎同学们带着自己的作品参加。
展览地点在教学楼一楼大厅，时间是上午十点到下午四点。
厨房里准备了新鲜的蔬菜、鸡蛋和面粉，可以做一顿简单的午饭。
先把西红柿切成小块，再把鸡蛋打散，用中火炒两分钟即可。
火车站离这里大约三公里，步行需要四十分钟，坐公交车只要十分钟。
春天来了，河边的柳树发出了新芽，小鸟在枝头唱着欢快的歌。
我们应当珍惜时间，认真完成每一项任务，不断学习新的知识。
会议通知：本周五下午两点在三楼会议室召开项目进度讨论会。
请各小组提前准备好工作总结，并把材料发送到项目邮箱。
这台机器的重量是四十五公斤，长一百二十厘米，宽六十厘米。
山顶上的空气格外清新，远处的群山在云雾中若隐若现。"""

TC = """臺灣的夏天很長，午後常有雷陣雨，傍晚的街道總是濕漉漉的。
這座圖書館收藏了許多舊報紙與地圖，讀者可以預約閱覽室使用。
請於週三以前繳交報告，並在檔案名稱註明學號與姓名。
鐵路局宣布，颱風過後部分列車將延後發車，旅客請留意廣播。
醫院門診時間為上午八點至十二點，下午兩點至五點，週日休診。
這本書描述了一個家族三代人的故事，語言樸實，結構嚴謹。
我們準備了麵包、牛奶與蘋果，大家可以在會議開始前用餐。
戶外活動因天氣不佳而取消，報名費用將於七個工作天內退還。"""

EN = """Four score and seven years ago our fathers brought forth on this continent,
a new nation, conceived in Liberty, and dedicated to the proposition that all
men are created equal. Now we are engaged in a great civil war, testing whether
that nation, or any nation so conceived and so dedicated, can long endure. We are
met on a great battle-field of that war. We have come to dedicate a portion of
that field, as a final resting place for those who here gave their lives that
that nation might live. It is altogether fitting and proper that we should do this.
But, in a larger sense, we can not dedicate, we can not consecrate, we can not
hallow this ground. The brave men, living and dead, who struggled here, have
consecrated it, far above our poor power to add or detract.
Hello World. Alice 123 ordered 42 apples at $3.50 each on 2026-12-16.
The quick brown fox jumps over the lazy dog; pack my box with five dozen jugs.
Invoice No. 7781-B: total amount 1,284.75 (tax included), due within 30 days."""

MIX = """用户手册第3版：请先安装 USB 驱动，然后打开 Settings 页面。
订单号 A-20261216 的金额为 ¥1,280.00，预计 3 到 5 个工作日送达。
Hello World 是很多编程教程的第一个例子，Alice 123 也常用作测试数据。
本软件支持 PDF、PNG 和 JPEG 格式，最大文件大小为 200 MB。
会议时间改为 14:30，地点在 Room 305，请带上笔记本电脑。
温度传感器的测量范围是 -40°C 到 125°C，精度为 ±0.5°C。"""


def wrap(draw, text, font, width):
    lines = []
    for para in text.split("\n"):
        para = para.strip()
        if not para:
            continue
        if " " in para:  # Latin: wrap at spaces
            cur = ""
            for w in para.split(" "):
                t = (cur + " " + w).strip()
                if draw.textlength(t, font=font) > width and cur:
                    lines.append(cur)
                    cur = w
                else:
                    cur = t
            if cur:
                lines.append(cur)
        else:  # CJK: wrap at any character
            cur = ""
            for ch in para:
                if draw.textlength(cur + ch, font=font) > width and cur:
                    lines.append(cur)
                    cur = ch
                else:
                    cur += ch
            if cur:
                lines.append(cur)
    return lines


def render(text, fontfile, index, dpi, pt=11.0):
    w, h = int(8.27 * dpi), int(11.69 * dpi)
    img = Image.new("L", (w, h), 255)
    d = ImageDraw.Draw(img)
    font = ImageFont.truetype(fontfile, int(round(pt / 72 * dpi)), index=index)
    margin = int(dpi)
    lines = wrap(d, text, font, w - 2 * margin)
    y = margin
    step = int(pt / 72 * dpi * 1.6)
    for ln in lines:
        d.text((margin, y), ln, font=font, fill=0)
        y += step
    return img, lines


def scanify(img, seed, hard=False):
    angle, blur, noise, quality = {"poor": (2.0, 1.3, 30, 25), "hard": (1.5, 1.0, 20, 40)}.get(
        hard, (0.8, 0.8, 12, 60))
    img = img.rotate(angle, resample=Image.BICUBIC, fillcolor=255, expand=False)
    img = img.filter(ImageFilter.GaussianBlur(blur))
    a = np.asarray(img).astype(np.float32)
    a = a * 0.85 + 25  # grey paper, lighter ink
    rng = np.random.default_rng(seed)
    a += rng.normal(0, noise, a.shape)
    speck = rng.random(a.shape) < 0.0008
    a[speck] = 40
    img = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
    buf = io.BytesIO()
    img.save(buf, "JPEG", quality=quality)
    return Image.open(io.BytesIO(buf.getvalue())).convert("L")


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "testset"
    os.makedirs(out, exist_ok=True)
    zh_font = ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", 2)  # SC face
    en_font = ("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf", 0)
    zh_sans = ("/usr/share/fonts/truetype/wqy/wqy-microhei.ttc", 0)
    tc_font = ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", 3)  # TC face
    mix_font = ("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", 2)
    pages = [
        ("zh_300", ZH, zh_font, 300, False),
        ("zh_150", ZH, zh_font, 150, False),
        ("zh_scan", ZH, zh_sans, 300, True),
        ("en_300", EN, en_font, 300, False),
        ("en_150", EN, en_font, 150, False),
        ("en_scan", EN, en_font, 300, True),
        # harder cases: small type at low resolution, a poor 200 dpi scan, mixed text
        ("zh_small", ZH, zh_font, 150, False, 9.0),
        ("en_small", EN, en_font, 150, False, 9.0),
        ("zh_hard", ZH, zh_sans, 200, "hard", 10.0),
        ("en_hard", EN, en_font, 200, "hard", 10.0),
        ("mix_300", MIX, mix_font, 300, False),
        # used to tell the model sizes apart: a very poor 150 dpi scan, traditional Chinese
        ("zh_poor", ZH, zh_sans, 150, "poor", 9.0),
        ("en_poor", EN, en_font, 150, "poor", 9.0),
        ("tc_300", TC, tc_font, 300, False),
        ("tc_scan", TC, tc_font, 200, "hard", 10.0),
    ]
    for name, text, (ff, idx), dpi, scan, *pt in pages:
        img, lines = render(text, ff, idx, dpi, pt[0] if pt else 11.0)
        if scan:
            img = scanify(img, 7, scan if isinstance(scan, str) else False)
        img.save(os.path.join(out, name + ".png"))
        with open(os.path.join(out, name + ".txt"), "w", encoding="utf-8") as f:
            f.write("\n".join(lines) + "\n")
        print(name, img.size, len(lines), "lines")


if __name__ == "__main__":
    main()
