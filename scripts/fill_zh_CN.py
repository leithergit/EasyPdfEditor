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
 'Split &Horizontally': '水平拆分(&H)', 'Split &Vertically': '垂直拆分(&V)', 'Re&move Split': '取消拆分(&M)',
 'Show the document twice, one pane above the other': '把文档分成上下两个窗格同时查看',
 'Show the document twice, the panes side by side': '把文档分成左右两个窗格同时查看',
 '&Rulers': '标尺(&R)', 'Ruler &Units': '标尺单位(&U)', 'Ruler unit': '标尺单位',
 'Points': '点 (pt)', 'Millimetres': '毫米', 'Centimetres': '厘米', 'Inches': '英寸',
 'Tabs': '标签页', 'All &Tools': '所有工具(&T)', 'Show or hide the tools pane': '显示或隐藏工具窗格',
 'All Tools': '所有工具', 'Collapse': '收起', 'Hide the tools pane': '隐藏工具窗格',
 'Export PDF': '导出 PDF', 'Fill & Sign': '填写与签名', 'Edit PDF': '编辑 PDF', 'Create PDF': '创建 PDF',
 'Combine Files': '合并文件', 'Organize Pages': '组织页面', 'Add Comments': '添加注释', 'Scan & OCR': '扫描和 OCR',
 'Protect PDF': '保护 PDF', 'Redact PDF': '密文 PDF', 'Compress PDF': '压缩 PDF', 'Prepare Form': '准备表单',
 'Add Stamp': '添加图章', 'Use Certificate': '使用证书', 'Measure Objects': '测量对象', 'Compare Files': '比较文件',
 'Prepare for Accessibility': '无障碍准备',
 'Highlight with Note...': '高亮并添加批注...', 'Search for “%1”': '搜索“%1”',
 'Edit Comment...': '编辑批注...', 'Copy Comment': '复制批注内容', 'Delete Annotation': '删除批注',
 'Open Link': '打开链接', 'Copy Link Address': '复制链接地址', 'Delete Link': '删除链接',
 'Copy Image': '复制图片', 'Save Image As...': '图片另存为...', 'Save Image As': '图片另存为',
 'PNG images (*.png)': 'PNG 图片 (*.png)', 'Edit Text...': '编辑文字...',
 'Add Note Here...': '在此添加便签...', 'Add Text Box Here...': '在此添加文本框...',
 'Add Stamp Here...': '在此添加图章...', 'Add Bookmark...': '添加书签...',
 '%1 has %n digital signature(s). Saving after redaction rewrites the whole file, and the signatures will no longer be valid. Save anyway?': '%1 有 %n 个数字签名。涂黑（删除内容）后保存会重写整个文件，签名将不再有效。仍要保存吗？',
 'Reloaded %1': '已重新载入 %1',
 'The digital signature plugin is not installed.': '未安装数字签名插件。',
 'Con&vert Office File to PDF...': '将 Office 文件转为 PDF(&V)...',
 'Export to O&ffice (Word, Excel, PowerPoint)...': '导出为 Office（Word、Excel、PowerPoint）(&F)...',
 'Recognise Te&xt (OCR)...': '识别文字 (OCR)(&X)...',
 'Show Recognised Text (OC&R)...': '查看识别出的文字 (OCR)(&R)...',
 'Sign &Digitally...': '数字签名(&D)...',
 'Show Si&gnatures...': '查看签名(&G)...',
 'Export XFA &Data...': '导出 XFA 数据(&D)...',
 'Import XFA D&ata...': '导入 XFA 数据(&A)...',
 '&Lay Out XFA Form...': '排版 XFA 表单(&L)...',
 '%1 works on the saved file. Save %2 first?': '“%1”需要使用已保存的文件。先保存 %2 吗？',
 'Export to Office': '导出为 Office',
 'Import XFA Data': '导入 XFA 数据',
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
 # v0.3: new tools, Document menu, sidebar panels
 'Show or hide the sidebar (F4)': '显示或隐藏侧边栏（F4）', '&Two Pages': '双页显示(&T)',
 '&Night Mode': '夜间模式(&N)', '&Full Screen': '全屏(&F)', 'Re&verse Pages': '倒序排列页面(&V)',
 'Squiggly Underline': '波浪线', 'Line': '直线', 'Arrow': '箭头', 'Text Box': '文本框', 'Stamp': '图章',
 'Link': '链接', 'Edit Object': '编辑对象', 'Mark for Redaction': '标记涂黑', 'Measure': '测量',
 'Colour and line width': '颜色和线宽', 'Red': '红色', 'Orange': '橙色', 'Yellow': '黄色', 'Green': '绿色',
 'Blue': '蓝色', 'Purple': '紫色', 'Black': '黑色', 'Other Colour...': '其他颜色...', 'Line Width': '线宽',
 '&Header && Footer / Bates...': '页眉页脚 / Bates 编号(&H)...', 'Back&ground Colour...': '背景颜色(&G)...',
 'Auto&tag (Tagged PDF)...': '自动添加标签（Tagged PDF）(&T)...',
 'Auto &Bookmarks from Headings': '根据标题自动生成书签(&B)', 'Page &Labels...': '页码标签(&L)...',
 'Apply &Redactions...': '执行涂黑(&R)...', '&Search && Redact...': '查找并涂黑(&S)...',
 'Remove &Hidden Information...': '清除隐藏信息(&H)...', 'F&orms': '表单(&O)',
 'Add Form &Field...': '添加表单域(&F)...', '&Export Data (XFDF)...': '导出数据 (XFDF)(&E)...',
 '&Import Data (XFDF)...': '导入数据 (XFDF)(&I)...', '&Reset Form': '重置表单(&R)',
 '&Compare with Another PDF...': '与另一个 PDF 比较(&C)...', 'Zoom': '缩放',
 'The operation failed.': '操作失败。', 'Title:': '标题：', 'Author:': '作者：', 'Subject:': '主题：',
 'Keywords:': '关键词：', 'Creator:': '创建程序：', 'Producer:': '生成程序：',
 'Document properties updated': '文档属性已更新', 'Background Colour': '背景颜色',
 'Header & Footer': '页眉和页脚', 'Left': '左', 'Centre': '中', 'Right': '右', 'Header:': '页眉：',
 'Footer:': '页脚：', 'First page number:': '起始页码：', 'Bates prefix:': 'Bates 前缀：',
 'Bates start:': 'Bates 起始号：', 'Bates digits:': 'Bates 位数：',
 'Tokens: {n} page number, {N} page count, {date} today, {file} file name, {bates} Bates number (prefix + zero-padded counter).':
   '可用占位符：{n} 页码，{N} 总页数，{date} 今天日期，{file} 文件名，{bates} Bates 编号（前缀 + 补零的序号）。',
 'Autotag (Tagged PDF)': '自动添加标签（Tagged PDF）',
 'Adds a structure tree (headings, paragraphs, figures) so screen readers and reflow can follow the reading order.':
   '为文档添加结构树（标题、段落、图片），让屏幕阅读器和重排版能按阅读顺序处理。',
 'Language:': '语言：', 'Heading size ratio:': '标题字号倍数：', 'Replace the existing tags': '替换已有的标签',
 'Tagged %1 page(s): %2 heading(s), %3 paragraph(s), %4 figure(s).':
   '已为 %1 页添加标签：%2 个标题，%3 个段落，%4 张图片。',
 'Auto Bookmarks': '自动生成书签', 'No headings were found (all text has the same size).':
   '没有找到标题（所有文字字号相同）。', 'Replace the existing bookmarks?': '是否替换已有的书签？',
 'Created %n bookmark(s)': '已生成 %n 个书签', 'Page Labels': '页码标签', 'Ranges:': '范围：',
 'page:style[:prefix[:first number]], separated by commas. Styles: D 1 2 3, R I II III, r i ii iii, A A B C, a a b c, 0 prefix only.\nExample: 1:r,5:D numbers pages 1-4 i-iv and restarts at 1 on page 5. Leave empty to remove the labels.':
   '格式：页:样式[:前缀[:起始数字]]，多段用逗号分隔。样式：D 1 2 3，R I II III，r i ii iii，A A B C，a a b c，0 仅前缀。\n例如 1:r,5:D 表示第 1-4 页编为 i-iv，第 5 页起重新从 1 开始。留空则删除页码标签。',
 'Invalid page label ranges.': '页码标签范围无效。', 'Remove Hidden Information': '清除隐藏信息',
 'Metadata (author, title, XMP)': '元数据（作者、标题、XMP）', 'Attached files': '附件',
 'JavaScript': 'JavaScript 脚本', 'Hidden layers': '隐藏图层', 'Private application data': '应用程序私有数据',
 'Comments and markup': '批注和标记', 'Form fields': '表单域',
 'Nothing to remove - the document was already clean.': '没有需要清除的内容，文档已经是干净的。',
 'Removed %1 item(s): metadata %2, attachments %3, scripts %4, layers %5, private data %6, comments %7, bookmarks %8, form fields %9.':
   '共清除 %1 项：元数据 %2，附件 %3，脚本 %4，图层 %5，私有数据 %6，批注 %7，书签 %8，表单域 %9。',
 "%n hidden item(s) could not be removed safely; they stay hidden by the document's layer settings.":
   '有 %n 项隐藏内容无法安全删除，仍由文档的图层设置保持隐藏。',
 'Redact': '涂黑', 'Mark areas with the Redact tool (or use Search & Redact) first.':
   '请先用涂黑工具标记区域（或使用“查找并涂黑”）。',
 'Permanently remove the text, images and drawings under %n marked area(s)?':
   '永久删除 %n 个标记区域下的文字、图片和图形？',
 'Once the document is saved this cannot be undone.': '保存文档后将无法恢复。', 'Remove Marks': '清除标记',
 'Some areas could not be redacted.': '部分区域无法涂黑。', 'Redacted %n object(s)': '已涂黑 %n 个对象',
 'Search & Redact': '查找并涂黑', 'Text to redact everywhere:': '要在全文涂黑的文字：', 'No matches.': '没有找到匹配项。',
 'Compare with': '比较对象', 'Compare Text': '比较文字', 'p. %1': '第 %1 页',
 'The text of both documents is the same.': '两个文档的文字相同。',
 '%1 line(s) only in the other document (+), %2 line(s) only in this one (-).':
   '另一个文档独有 %1 行（+），本文档独有 %2 行（-）。',
 'Export Form Data': '导出表单数据', 'XFDF files (*.xfdf)': 'XFDF 文件 (*.xfdf)',
 'Saved form data to %1': '表单数据已保存到 %1', 'Import Form Data': '导入表单数据',
 'XFDF files (*.xfdf);;All files (*)': 'XFDF 文件 (*.xfdf);;所有文件 (*)',
 'The file is not valid XFDF.': '该文件不是有效的 XFDF。', 'Filled %n field(s)': '已填写 %n 个表单域',
 'Reset Form': '重置表单', 'Clear all form fields?': '清空所有表单域？', 'Cleared %n field(s)': '已清空 %n 个表单域',
 'Text field': '单行文本', 'Check box': '复选框', 'Multi-line text': '多行文本', 'Add Form Field': '添加表单域',
 'Field type:': '表单域类型：', 'Drag a rectangle on the page for the new field': '在页面上拖出新表单域的位置',
 'Crop': '裁剪', 'Crop to the selected area?': '裁剪到选中的区域？', 'This Page': '当前页', 'All Pages': '所有页面',
 'Field name:': '表单域名称：', 'Edit Text': '编辑文字', 'No object here': '这里没有对象',
 'Drag to move, Delete to remove, double-click to edit text': '拖动可移动，按 Delete 删除，双击编辑文字',
 'Drag to move, Delete to remove': '拖动可移动，按 Delete 删除', 'Distance: %1': '距离：%1',
 '%n area(s) marked - choose Document > Apply Redactions to remove the content':
   '已标记 %n 个区域，选择“文档 > 执行涂黑”即可删除其中的内容',
 'Drag a rectangle over the area that should open the link': '在要打开链接的区域上拖出一个矩形',
 'Add Link': '添加链接', 'Web address (URL):': '网址（URL）：', 'APPROVED': '已批准', 'DRAFT': '草稿',
 'FINAL': '定稿', 'REVIEWED': '已审阅', 'Stamp text:': '图章文字：', 'Tag': '标签', 'Tags': '标签',
 'Attachments': '附件', 'Not tagged - use Document > Autotag': '没有标签，可使用“文档 > 自动添加标签”',
 'Add attachment...': '添加附件...', 'Add Attachment': '添加附件', 'Remove attachment': '删除附件',
 'Save attachment as...': '附件另存为...', 'Save Attachment': '保存附件',
 'Add Bookmark for Page %1...': '为第 %1 页添加书签...', 'Add Bookmark': '添加书签', 'Page %1': '第 %1 页',
 'Rename...': '重命名...', 'Rename Bookmark': '重命名书签', 'Delete': '删除',
 '%1: working...': '%1：正在处理...',
 'Form fields: the pages with fields are flattened first, so filled-in values stay visible as '
 'page content. Links, and comments that are kept, on those pages become part of the page as well.':
   '表单域：先拼合含有表单域的页面，填写的内容会作为页面内容保留下来。这些页面上的链接以及保留的注释也会一起并入页面。',
 'The documents could not be compared:\n%1': '无法比较这两个文档：\n%1',
 'An attachment named "%1" already exists. Attach it as:': '已有名为“%1”的附件。改用以下名称附加：',
 'Could not attach "%1".': '无法附加“%1”。',
 # Tabs (several documents in one window)
 '&Close': '关闭(&C)', 'Close Tab': '关闭标签页', 'Show &Next Tab': '显示下一个标签页(&N)',
 'Show Pre&vious Tab': '显示上一个标签页(&V)', 'Save All': '全部保存', "Don't Save": '不保存',
 'Do you want to save the changes you made to \u201c%1\u201d?': '要保存对\u201c%1\u201d所做的更改吗？',
 'Do you want to save the changes to %n documents?': '要保存对 %n 个文档所做的更改吗？',
 "Your changes will be lost if you don't save them.": '如果不保存，所做的更改将会丢失。',
 # digital signatures (src/app/signdialogs.cpp)
 'Digital signatures need the signature plugin: copy the plugins/sign folder next to the program.':
   '数字签名需要签名插件：把 plugins/sign 文件夹复制到程序所在目录即可。',
 'Wrong password.': '密码错误。', 'Wrong PIN.': 'PIN 码错误。', 'Signing was cancelled.': '签名已取消。',
 'The certificate file cannot be read.': '无法读取证书文件。',
 'This is not a .pfx / .p12 certificate file.': '这不是 .pfx / .p12 证书文件。',
 'The certificate was not found (was the card removed?).': '找不到该证书（智能卡是否已拔出？）。',
 'Password-protected documents cannot be signed. Remove the password first, then sign.':
   '无法对加密文档签名。请先移除密码，再签名。',
 'Valid': '有效', 'Invalid: the signed content does not match': '无效：签名内容不一致',
 'Intact, but the signer is not trusted': '内容完整，但签名人不受信任',
 'Signed, but the document was changed afterwards': '已签名，但签名后文档被修改过',
 'Cannot be checked': '无法验证', 'Not checked': '未验证', 'Status:': '状态：', 'Signer:': '签名人：',
 'Signed on:': '签名时间：', 'Reason:': '原因：', 'Location:': '地点：', 'Contact:': '联系方式：',
 'Field:': '签名域：', '%1, visible on page %2': '%1，显示在第 %2 页', '%1, not visible (page %2)': '%1，不可见（第 %2 页）',
 'Covers:': '覆盖范围：', 'the whole document': '整个文档', 'revision %1 of %2': '第 %1 版（共 %2 版）',
 'Later:': '之后：', 'only signatures were added': '只添加了签名', 'Certificate:': '证书：', 'expired': '已过期',
 'Format:': '格式：', 'Details:': '详情：', 'Choose...': '选择...', 'Sign Document': '数字签名',
 ' (issued by %1)': '（颁发者 %1）', ', until %1': '，有效期至 %1', ', smart card': '，智能卡',
 'Certificate file (.pfx, .p12)': '证书文件 (.pfx, .p12)', 'File:': '文件：', 'Certificate File': '证书文件',
 'Certificate files (*.pfx *.p12);;All files (*)': '证书文件 (*.pfx *.p12);;所有文件 (*)',
 'Show the signature on the page': '在页面上显示签名', 'Bottom left': '左下角', 'Top left': '左上角',
 'Picture:': '图片：', 'Signature Picture': '签名图片', 'optional, e.g. a handwritten signature': '可选，例如手写签名',
 'Unsaved changes are added to the signed copy; the existing signatures then show that the document changed after they were made.':
   '未保存的修改会一并写入签名副本；已有的签名会显示文档在签名后被修改过。',
 'Unsaved changes are saved into the signed copy.': '未保存的修改会一并写入签名副本。',
 'The signed copy keeps the original bytes and adds the signature at the end, so earlier signatures stay valid.':
   '签名副本保留原文件内容，只在末尾追加签名，因此原有签名仍然有效。',
 'PIN:': 'PIN 码：', 'leave empty to be asked by the card': '留空则由智能卡弹窗询问',
 'Choose a certificate file (.pfx or .p12).': '请选择证书文件（.pfx 或 .p12）。',
 'The picture file was not found.': '找不到图片文件。', 'Date: ': '日期：', 'Reason: ': '原因：', 'Location: ': '地点：',
 'Choose a font for Chinese text first (Tools > Text Font for CJK).': '请先在“工具 > 中文字体”中选择中文字体。',
 '-signed': '-已签名', 'Save Signed Copy': '保存签名副本', 'The document was not signed: %1': '未能签名：%1',
 'Cannot write %1.': '无法写入 %1。', 'Signatures': '签名', 'This document has no digital signatures.': '此文档没有数字签名。',
 'Shows the saved file; unsaved changes are not included.': '显示的是已保存的文件，不包含未保存的修改。',
 'Chinese (Simplified)': '简体中文',
 'English': '英文',
 'The OCR plugin could not be loaded:\n%1': '无法加载 OCR 插件：\n%1',
 'Pages:': '页面：',
 'e.g. 1-3,7': '例如 1-3,7',
 'Resolution:': '分辨率：',
 'Also pages that already have text': '已有文字的页面也重新识别',
 'Recognises scanned pages and adds invisible text, so they can be searched and the text copied. The pages look exactly as before.': '识别扫描页面并添加不可见的文字层，之后即可搜索和复制文字。页面外观保持不变。',
 'Current Page': '当前页',
 'Recognising text...': '正在识别文字...',
 'Cancel': '取消',
 'Recognising text: page %1 of %2...': '正在识别文字：第 %1 页，共 %2 页...',
 'OCR': 'OCR',
 'The OCR plugin is not installed.': '未安装 OCR 插件。',
 '%1\n\nTo add it, unpack %2 into the program folder %3 (it adds the folder %4), then try again.':
     '%1\n\n添加方法：把 %2 解压到程序文件夹 %3（会添加文件夹 %4），然后重试。',
 'Recognise Text (OCR)': '识别文字 (OCR)',
 'OCR: %1 page(s) recognised, %2 word(s); %3 page(s) with text skipped': 'OCR：已识别 %1 页，%2 个词；跳过 %3 个已有文字的页面',
 'OCR to Text': 'OCR 识别为文本',
 'Copy': '复制',
 'Save...': '保存...',
 'Save Text': '保存文本',
 'Text files (*.txt)': '文本文件 (*.txt)',
 'Cannot write %1': '无法写入 %1',
 'Cancel': '取消',
 'Convert to PDF': '转换为 PDF',
 'The Office conversion plugin is not installed.': '未安装 Office 转换插件。',
 'Documents (*.doc *.docx *.docm *.dot *.dotx *.rtf *.odt *.wps *.wpt *.xls *.xlsx *.xlsm *.ods *.csv *.et *.ppt *.pptx *.pps *.ppsx *.odp *.dps *.txt);;All files (*)': '文档 (*.doc *.docx *.docm *.dot *.dotx *.rtf *.odt *.wps *.wpt *.xls *.xlsx *.xlsm *.ods *.csv *.et *.ppt *.pptx *.pps *.ppsx *.odp *.dps *.txt);;所有文件 (*)',
 'Converting %1...': '正在转换 %1...',
 'No program to convert this file was found. Microsoft Office, WPS Office or LibreOffice is needed; EasyPdf does not install anything.\n\nIf you have a portable LibreOffice, choose its folder.': '没有找到能转换此文件的程序。需要 Microsoft Office、WPS Office 或 LibreOffice；EasyPdf 不会安装任何软件。\n\n如果你有绿色版 LibreOffice，请选择它所在的文件夹。',
 'Choose LibreOffice Folder...': '选择 LibreOffice 文件夹...',
 'LibreOffice folder': 'LibreOffice 文件夹',
 'Export to Office': '导出为 Office 文档',
 'Save the document first.': '请先保存文档。',
 'Word document (*.docx)': 'Word 文档 (*.docx)',
 'Excel workbook (*.xlsx)': 'Excel 工作簿 (*.xlsx)',
 'PowerPoint presentation (*.pptx)': 'PowerPoint 演示文稿 (*.pptx)',
 'Rich Text (*.rtf)': 'RTF 格式文本 (*.rtf)',
 'Web page (*.html)': '网页 (*.html)',
 'Plain text (*.txt)': '纯文本 (*.txt)',
 'Exporting %1...': '正在导出 %1...',
 'This is an XFA form. Its standard form fields are shown and can be filled; XFA data can be exported and imported.': '这是 XFA 表单。这里显示并可填写它的标准表单域；XFA 数据可以导出和导入。',
 'This is a dynamic XFA form: only its placeholder page is shown. Use "Lay Out XFA Form" to see it, or exchange its data.': '这是动态 XFA 表单：这里只显示占位页。可用“排版 XFA 表单”查看，或导出、导入它的数据。',
 'This is a dynamic XFA form: only its placeholder page is shown. Its data can be exported and imported; to see the form, add the XFA plugin.': '这是动态 XFA 表单：这里只显示占位页。它的数据可以导出和导入；要查看表单，请添加 XFA 插件。',
 'Export XFA Data': '导出 XFA 数据',
 'Cannot read %1.': '无法读取 %1。',
 'XML files (*.xml)': 'XML 文件 (*.xml)',
 'Cannot write %1.': '无法写入 %1。',
 'Import XFA Data': '导入 XFA 数据',
 'Cannot read the files.': '无法读取这些文件。',
 'Lay Out XFA Form': '排版 XFA 表单',
 'The XFA engine is missing. Run fetch-pdfium-xfa in the plugins/xfa folder to download it (about 30 MB, nothing is installed).': '缺少 XFA 引擎。请运行 plugins/xfa 文件夹里的 fetch-pdfium-xfa 下载（约 30 MB，不会安装任何东西）。',
 'Dynamic XFA forms need the XFA plugin and its engine. Without them, the form data can still be exported and imported.': '动态 XFA 表单需要 XFA 插件及其引擎。没有它们时，仍可导出和导入表单数据。',
 'Laying out %1...': '正在排版 %1...',
}
# Shortcuts and formats that must stay as they are.
KEEP = {'Ctrl+R', 'Ctrl+D', 'Ctrl+2', 'Ctrl+1', 'Ctrl+0', 'Ctrl+G', 'F4', 'Ctrl+Shift+-', 'Ctrl+Shift++',
        'Ctrl+Shift+I', 'Ctrl+Shift+D', 'V', 'H', 'Ctrl+Shift+H', 'P', 'N', 'E', 'T',
        'Page {n} of {N}', 'L', 'O', 'C', 'M', 'Ctrl+Shift+N'}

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
