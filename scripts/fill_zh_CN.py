#!/usr/bin/env python3
"""Fill translations/easypdf_zh_CN.ts with the Simplified Chinese strings below.

Usage (after changing UI strings):
  lupdate src/app -ts translations/easypdf_zh_CN.ts -no-obsolete
  python3 scripts/fill_zh_CN.py
"""
import html
import re
import sys

ZH = {
 'Main': '主工具栏', 'Tools': '工具', '&File': '文件(&F)', '&Open...': '打开(&O)...',
 'New from &Images...': '从图片新建(&I)...', '&Save': '保存(&S)', 'Save &As...': '另存为(&A)...',
 'Save &Optimized Copy...': '压缩另存为(&O)...', '&Protect with Password...': '加密(&P)...',
 '&Remove Password...': '移除密码(&R)...', '&Export Pages...': '导出页面(&E)...',
 'Propert&ies...': '文档属性(&I)...', '&Print...': '打印(&P)...', '&Quit': '退出(&Q)',
 '&Edit': '编辑(&E)', '&Undo': '撤销(&U)', '&Redo': '重做(&R)', '&Copy Text': '复制文字(&C)',
 'Delete Selected &Annotation': '删除选中的批注(&A)', '&Find...': '查找(&F)...',
 'Find &Next': '查找下一个(&N)', 'Find &Previous': '查找上一个(&P)', '&View': '视图(&V)',
 'Zoom &In': '放大(&I)', 'Zoom &Out': '缩小(&O)', 'Fit &Width': '适合宽度(&W)',
 'Fit &Page': '适合页面(&P)', '&Actual Size': '实际大小(&A)', '&Go to Page...': '跳转到页(&G)...',
 'Go to Page': '跳转到页', 'Page:': '页码：', '&Sidebar': '侧边栏(&S)', '&Pages': '页面(&P)',
 'Rotate &Left': '向左旋转(&L)', 'Rotate &Right': '向右旋转(&R)', 'Insert &Blank Page': '插入空白页(&B)',
 'Insert Pages from &File...': '从文件插入页面(&F)...', '&Delete Pages': '删除页面(&D)',
 'Move Page &Up': '页面上移(&U)', 'Move Page Do&wn': '页面下移(&W)', 'E&xtract Pages...': '提取页面(&X)...',
 '&Tools': '工具(&T)', 'Select / Fill Forms': '选择 / 填写表单', 'Hand': '抓手', 'Highlight': '高亮',
 'Underline': '下划线', 'Strikeout': '删除线', 'Pen': '画笔', 'Rectangle': '矩形', 'Ellipse': '椭圆',
 'Sticky Note': '便签注释', 'Eraser (delete annotation)': '橡皮擦（删除批注）', 'Add Text': '添加文字',
 'Add Image': '添加图片', 'Place Signature...': '放置签名...',
 'Signature image (transparent PNG recommended)': '签名图片（建议用透明背景 PNG）',
 'Images (*.png *.jpg *.jpeg)': '图片 (*.png *.jpg *.jpeg)',
 'Click on the page to place the signature, or drag to size it': '在页面上单击放置签名，或拖动以调整大小',
 'Colour': '颜色', 'Line width': '线宽', '&Colour...': '颜色(&C)...',
 'Text &Font for CJK...': '中文字体(&F)...', '&Document': '文档(&D)', 'Add &Watermark...': '添加水印(&W)...',
 'Add Page &Numbers...': '添加页码(&N)...', '&Flatten Annotations and Forms': '拼合批注和表单(&F)',
 '&Help': '帮助(&H)', '&About EasyPdf Editor': '关于 EasyPdf Editor(&A)', 'Find in document': '在文档中查找',
 'Ready': '就绪', 'Password': '密码', '%1 is protected. Password:': '%1 已加密。请输入密码：', 'Open': '打开',
 'Cannot open %1:\n%2': '无法打开 %1：\n%2', 'Opened %1 (%2 pages)': '已打开 %1（%2 页）', 'Untitled': '未命名',
 'Unsaved changes': '未保存的修改', 'Save changes to %1?': '是否保存对 %1 的修改？', 'Open PDF': '打开 PDF',
 'PDF files (*.pdf);;All files (*)': 'PDF 文件 (*.pdf);;所有文件 (*)', 'Save': '保存', 'Saved %1': '已保存 %1',
 'Save As': '另存为', 'PDF files (*.pdf)': 'PDF 文件 (*.pdf)', 'Save Optimized Copy': '压缩另存为',
 'Saved optimized copy: %1 KB -> %2 KB': '已压缩另存：%1 KB -> %2 KB', 'Saved optimized copy: %1 KB': '已压缩另存：%1 KB',
 'Protect with Password': '加密', 'Allow printing': '允许打印', 'Allow copying text': '允许复制文字',
 'Allow editing': '允许编辑', 'Open password:': '打开密码：', 'Confirm:': '确认密码：',
 'Permissions password:': '权限密码：', 'Encryption: AES-256': '加密方式：AES-256',
 'The passwords do not match.': '两次输入的密码不一致。', 'Save Protected Copy': '保存加密副本',
 'Saved protected copy %1': '已保存加密副本 %1', 'Remove Password': '移除密码',
 'This document is not encrypted.': '此文档没有加密。', 'Save Unprotected Copy': '保存未加密副本',
 'Saved unprotected copy %1': '已保存未加密副本 %1', 'Images to PDF': '图片转 PDF',
 'Images (*.png *.jpg *.jpeg *.bmp *.gif *.tga)': '图片 (*.png *.jpg *.jpeg *.bmp *.gif *.tga)',
 'Fit images onto A4 pages?': '是否把图片放到 A4 页面上？', 'Export Pages': '导出页面',
 'Pages (e.g. 1-3,7):': '页码（例如 1-3,7）：', 'Invalid page range.': '页码范围无效。',
 'Exported %1 page(s) to %2': '已导出 %1 页到 %2', 'File: %1\n': '文件：%1\n', '(unsaved)': '（未保存）',
 'Size: %1 KB\n': '大小：%1 KB\n', 'PDF version: %1.%2\n': 'PDF 版本：%1.%2\n', 'Pages: %1\n': '页数：%1\n',
 'Encrypted: %1\n': '已加密：%1\n', 'yes': '是', 'no': '否', 'Form: %1\n': '含表单：%1\n',
 'Page size: %1 x %2 mm': '页面尺寸：%1 x %2 毫米', 'Document Properties': '文档属性', 'Delete Pages': '删除页面',
 'A document must keep at least one page.': '文档至少要保留一页。', 'Delete %n page(s)?': '删除 %n 页？',
 'Insert Pages from File': '从文件插入页面', 'Password:': '密码：', 'Insert': '插入',
 'After current page': '当前页之后', 'Before current page': '当前页之前', 'At the end': '文档末尾',
 'At the beginning': '文档开头', 'Insert %n page(s)': '插入 %n 页', 'Position:': '位置：',
 'Add Watermark': '添加水印', 'CONFIDENTIAL': '机密', 'Colour...': '颜色...', 'Text:': '文字：',
 'Font size:': '字号：', 'Angle:': '角度：', 'Opacity:': '不透明度：',
 'Choose a CJK TrueType font first (Tools > Text Font for CJK).': '请先选择一个中文 TrueType 字体（工具 > 中文字体）。',
 'Could not add the watermark.': '无法添加水印。', 'Add Page Numbers': '添加页码',
 'Format ({n} = page, {N} = total):': '格式（{n} = 页码，{N} = 总页数）：', 'Bottom centre': '底部居中',
 'Bottom right': '底部右侧', 'Top right': '顶部右侧', 'Page numbers support Latin text only.': '页码格式目前只支持英文字符。',
 'Flatten': '拼合',
 'Merge all annotations and form fields into the page content? They will no longer be editable.':
   '把所有批注和表单域合并到页面内容中？合并后将不能再编辑。',
 'TrueType font for Chinese/Japanese/Korean text': '用于中日韩文字的 TrueType 字体',
 'TrueType fonts (*.ttf *.ttc)': 'TrueType 字体 (*.ttf *.ttc)', 'CJK text font: %1': '中文字体：%1',
 ' No matches ': ' 没有找到 ', 'About EasyPdf Editor': '关于 EasyPdf Editor',
 '<h3>EasyPdf Editor %1</h3><p>A small, fast PDF editor.</p><p>Built on PDFium (BSD/Apache-2.0), '
 'Qt %2 (LGPL-3.0), qpdf (Apache-2.0), HarfBuzz (MIT) and stb (public domain).</p>':
   '<h3>EasyPdf Editor %1</h3><p>小巧、快速的 PDF 编辑器。</p><p>基于 PDFium (BSD/Apache-2.0)、'
   'Qt %2 (LGPL-3.0)、qpdf (Apache-2.0)、HarfBuzz (MIT) 和 stb（公有领域）构建。</p>',
 'Open a PDF (Ctrl+O) or drop a file here': '打开一个 PDF（Ctrl+O），或把文件拖到这里',
 'Drag across text to mark it up': '在文字上拖动以添加标记',
 'Annotation selected - press Delete to remove, double-click to edit': '已选中批注：按 Delete 删除，双击编辑',
 'Add Note': '添加便签', 'Comment:': '批注内容：', 'Font size (pt):': '字号（磅）：',
 'No TrueType CJK font was found on this system. Choose one in Tools > Text Font.':
   '系统中没有找到中文 TrueType 字体，请在“工具 > 中文字体”中选择。',
 'Choose image or signature': '选择图片或签名',
 'Images (*.png *.jpg *.jpeg *.bmp *.gif)': '图片 (*.png *.jpg *.jpeg *.bmp *.gif)',
 'Insert Image': '插入图片', 'No annotation here': '这里没有批注', 'Edit Comment': '编辑批注',
 'Pages': '页面', 'Bookmarks': '书签', 'Page': '页', 'Type': '类型', 'Comment': '内容', 'Comments': '批注',
}
# Shortcuts and formats that must stay as they are.
KEEP = {'Ctrl+D', 'Ctrl+2', 'Ctrl+1', 'Ctrl+0', 'Ctrl+G', 'F4', 'Ctrl+Shift+-', 'Ctrl+Shift++',
        'Ctrl+Shift+I', 'Ctrl+Shift+D', 'V', 'H', 'Ctrl+Shift+H', 'P', 'N', 'E', 'T',
        'Page {n} of {N}'}

path = sys.argv[1] if len(sys.argv) > 1 else 'translations/easypdf_zh_CN.ts'
ts = open(path, encoding='utf-8').read()
missing = []


def fill(m):
    block = m.group(0)
    src = html.unescape(re.search(r'<source>(.*?)</source>', block, re.S).group(1))
    tr = ZH.get(src, src if src in KEEP else None)
    if tr is None:
        missing.append(src)
        return block
    esc = html.escape(tr, quote=False)
    if 'numerus="yes"' in block:
        new = f'<translation>\n            <numerusform>{esc}</numerusform>\n        </translation>'
    else:
        new = f'<translation>{esc}</translation>'
    return re.sub(r'<translation[^>]*?(/>|>.*?</translation>)', lambda _: new, block, count=1, flags=re.S)


ts = re.sub(r'<message[^>]*>.*?</message>', fill, ts, flags=re.S)
open(path, 'w', encoding='utf-8').write(ts)
print('untranslated:', missing)
