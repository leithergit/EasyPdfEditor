#!/usr/bin/env python3
"""Generate docs/FUNCTION_INDEX.md, the class / function index of EasyPdf Editor.

Rule (docs/DEV_RULES.md): before writing a new class or function, look it up in the index and
reuse or extend an existing one; afterwards re-run this script.

    python3 scripts/gen-function-index.py           # (re)write docs/FUNCTION_INDEX.md
    python3 scripts/gen-function-index.py --check   # exit 1 when the index is out of date (CI)
    python3 scripts/gen-function-index.py --stdout  # print instead of writing

Python 3 standard library only. The parser is a small hand-written scanner for the header
style used in this repository (see "Known limits" at the end of this docstring); it is not a
full C++ parser.

What it reads
  * src/core/easypdf/*.h and src/app/*.h: classes, structs, unions, enums, `using`/`typedef`
    aliases and every function / method declaration (free functions, members, constructors,
    destructors, operators, static, const, override, inline bodies, multi-line declarations,
    default arguments). Private members are skipped (public:/protected:/private:, Qt
    signals:/slots: labels, class = private and struct = public by default). Public data
    members are listed as the fields of their class / struct.
  * The comment lines directly above a declaration (no blank line in between) and the
    comments at the end of its lines. A function without a comment of its own that directly
    follows a commented declaration (no blank line) shares that comment ("（同上）").
  * `// Name -----` and `// ---- Name ----` comment lines start a section; entries are grouped
    by section inside each header.
  * src/cli/main.cpp: commands found as `cmd == "..."`, with the usage line and description
    from the usage() text when present.

Known limits
  * Macros are not expanded. A line holding only an ALL_CAPS macro (Q_OBJECT, Q_PROPERTY(...),
    EXPORT_MACRO) is ignored; a macro in the middle of a declaration is kept as text.
  * Raw string literals and digit separators (1'000) in headers are not understood.
  * Out-of-class definitions (`void A::f() {}`) are listed under the enclosing namespace with
    the qualified name.
  * Templates are shown as written; no instantiation analysis.
"""

import argparse
import difflib
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUTPUT = "docs/FUNCTION_INDEX.md"
HEADER_GLOBS = ["src/core/easypdf/*.h", "src/app/*.h"]
CLI_MAIN = "src/cli/main.cpp"
CLI_OWNER = "easypdf-cli"

NO_SECTION = "未分节"

# --------------------------------------------------------------------------------------------
# Feature categories for "按功能查找". Rules are tried in PRIORITY order; the first that matches
# wins. A rule matches when a word of the name (camelCase / snake_case / kebab-case split,
# lower case) is in `words`, or a fragment of `subs` occurs in the lower-case name, or (only
# when no rule matched the name) `text` matches the comment.
# --------------------------------------------------------------------------------------------
CATEGORY_DISPLAY = ["页面操作", "批注", "文字", "表单", "结构/标签/书签", "安全/加密", "渲染",
                    "导出/转换", "其他"]

CATEGORY_RULES = [
    ("安全/加密", {
        "words": {"encrypt", "encrypted", "decrypt", "password", "protect", "qpdf", "sanitize",
                  "redact", "redaction", "permission", "permissions", "security", "secure",
                  "certificate", "sign", "signature"},
        "subs": ["encrypt", "sanitiz", "redact", "password"],
        "text": r"encrypt|password|qpdf|sanitis|sanitiz|redact|加密|密码|涂黑|权限",
    }),
    ("表单", {
        "words": {"form", "forms", "field", "fields", "xfdf", "fill", "widget"},
        "subs": ["formfield", "xfdf"],
        "text": r"\bform\b|form field|xfdf|表单",
    }),
    ("结构/标签/书签", {
        "words": {"outline", "outlines", "tag", "tags", "autotag", "bookmark", "bookmarks",
                  "metadata", "label", "labels", "heading", "headings", "structure",
                  "attachment", "attachments", "properties", "toc", "lang", "xmp"},
        "subs": ["autotag", "outline", "bookmark", "metadata", "pagelabel"],
        "text": r"outline|bookmark|structure tree|tagged|metadata|page label|attachment|书签|标签|元数据",
    }),
    ("渲染", {
        "words": {"render", "thumbnail", "thumbnails", "pixmap", "paint", "zoom", "device",
                  "viewport", "invalidate", "relayout", "layout", "fit", "scroll", "cache"},
        "subs": ["render", "thumbnail", "viewport"],
        "text": r"\brender|thumbnail|渲染|缩略图",
    }),
    ("批注", {
        "words": {"annot", "annots", "annotation", "annotations", "markup", "ink", "note",
                  "notes", "stamp", "link", "links", "comment", "comments", "highlight",
                  "underline", "strike", "strikeout", "squiggly", "popup", "eraser", "shape",
                  "stroke", "arrow"},
        "subs": ["annot", "textbox", "addline", "addshape"],
        "text": r"annotation|markup|批注|注释",
    }),
    ("文字", {
        "words": {"text", "texts", "search", "find", "char", "chars", "utf", "font", "fonts",
                  "selection", "hit", "hits", "diff", "compare", "query", "word", "words",
                  "ocr", "cjk"},
        "subs": ["utf8", "utf16"],
        "text": r"\btext\b|search|\bfont|文字|文本|搜索|字体",
    }),
    ("导出/转换", {
        "words": {"save", "export", "clone", "memory", "transform", "convert", "write",
                  "compress", "optimize", "optimized", "linearize", "images", "print",
                  "snapshot", "png", "docx", "html", "office"},
        "subs": ["img2pdf", "saveto", "export"],
        "text": r"export|convert|导出|转换|另存",
    }),
    ("页面操作", {
        "words": {"page", "pages", "rotate", "rotation", "delete", "insert", "move", "import",
                  "reverse", "crop", "media", "box", "background", "blank", "watermark",
                  "header", "footer", "numbers", "number", "flatten", "object", "objects",
                  "rect", "image", "jpeg", "extract", "split", "merge", "range", "size"},
        "subs": ["nup", "headerfooter", "pagenumber"],
        "text": r"\bpages?\b|页面",
    }),
]

# Basic value types and helpers that belong to no feature.
BASIC_NAMES = {"PointF", "SizeF", "RectF", "Color", "Image", "Bytes"}

# Explicit corrections where the keyword rules guess wrong: (owner, name) -> category.
OVERRIDES = {
    (CLI_OWNER, "rect"): "批注",      # rect / ellipse annotation
    (CLI_OWNER, "info"): "其他",
    (CLI_OWNER, "help"): "其他",
    ("easypdf", "parsePageLabelSpec"): "结构/标签/书签",
    ("(全局)", "PageView"): "渲染",       # the page canvas widget
    ("(全局)", "Sidebar"): "其他",
    ("(全局)", "MainWindow"): "其他",
}

# Owners too general to say anything about their members' feature.
GENERIC_OWNERS = {"Document", "MainWindow", "PageView", "Sidebar", "History", "easypdf",
                  "(全局)", CLI_OWNER}


# --------------------------------------------------------------------------------------------
# Line splitting: code / comment per line, string-aware.
# --------------------------------------------------------------------------------------------
class Line:
    __slots__ = ("no", "code", "comment", "has_comment", "kind")

    def __init__(self, no, code, comment, has_comment, kind):
        self.no = no
        self.code = code
        self.comment = comment
        self.has_comment = has_comment
        # kind: 'blank', 'comment' (comment only), 'code', 'pp' (preprocessor / macro line)
        self.kind = kind


MACRO_LINE = re.compile(r"^\s*[A-Z][A-Z0-9_]+(\s*\([^;]*\))?\s*$")


def clean_comment(parts):
    out = []
    for p in parts:
        p = p.strip()
        p = re.sub(r"^[/!*<]+", "", p).strip()  # ///, //!, //<, leading * of block comments
        p = re.sub(r"\*+$", "", p).strip()
        if p:
            out.append(p)
    return " ".join(out)


def split_lines(text):
    lines = []
    in_block = False
    pp_cont = False
    for no, raw in enumerate(text.split("\n"), 1):
        raw = raw.rstrip("\r")
        stripped = raw.strip()
        if not in_block and (pp_cont or stripped.startswith("#")):
            pp_cont = stripped.endswith("\\")
            lines.append(Line(no, stripped, "", False, "pp"))  # code kept for reference only
            continue
        code, comment = [], []
        has_comment = False
        i, n = 0, len(raw)
        while i < n:
            if in_block:
                j = raw.find("*/", i)
                has_comment = True
                if j < 0:
                    comment.append(raw[i:])
                    i = n
                else:
                    comment.append(raw[i:j])
                    i = j + 2
                    in_block = False
                continue
            c = raw[i]
            if raw.startswith("//", i):
                comment.append(raw[i + 2:])
                has_comment = True
                break
            if raw.startswith("/*", i):
                in_block = True
                has_comment = True
                i += 2
                continue
            if c in "\"'":
                j = i + 1
                while j < n and raw[j] != c:
                    if raw[j] == "\\":
                        j += 1
                    j += 1
                code.append(raw[i:j + 1])
                i = j + 1
                continue
            code.append(c)
            i += 1
        code_s = "".join(code)
        if code_s.strip() and MACRO_LINE.match(code_s):
            lines.append(Line(no, "", clean_comment(comment), has_comment, "pp"))
            continue
        if code_s.strip():
            kind = "code"
        elif has_comment:
            kind = "comment"
        else:
            kind = "blank"
        lines.append(Line(no, code_s, clean_comment(comment), has_comment, kind))
    return lines


SECTION_RE = re.compile(r"^-*\s*(.*?\S)\s*-{4,}$")


def section_of(comment):
    """Returns (is_section_line, name). Dash-only lines are separators without a name."""
    t = comment.strip()
    if re.fullmatch(r"-{4,}", t) or re.fullmatch(r"={4,}", t):
        return True, None
    m = SECTION_RE.match(t)
    if not m:
        return False, None
    name = m.group(1).strip(" -")
    if not re.search(r"\w", name):
        return True, None
    return True, name


# --------------------------------------------------------------------------------------------
# Small text helpers
# --------------------------------------------------------------------------------------------
def match_close(s, i, open_ch="(", close_ch=")"):
    """Index of the bracket closing s[i] (which must be open_ch), or len(s)-1."""
    depth = 0
    j = i
    n = len(s)
    while j < n:
        c = s[j]
        if c in "\"'":
            k = j + 1
            while k < n and s[k] != c:
                if s[k] == "\\":
                    k += 1
                k += 1
            j = k + 1
            continue
        if c == open_ch:
            depth += 1
        elif c == close_ch:
            depth -= 1
            if depth == 0:
                return j
        j += 1
    return n - 1


def split_top(s, sep=",", angle=True):
    """Split at `sep` outside (), [], {}, string literals and (with `angle`) <>."""
    parts, cur, depth = [], [], 0
    i, n = 0, len(s)
    while i < n:
        c = s[i]
        if c in "\"'":
            k = i + 1
            while k < n and s[k] != c:
                if s[k] == "\\":
                    k += 1
                k += 1
            cur.append(s[i:k + 1])
            i = k + 1
            continue
        if c in "([{" or (angle and c == "<"):
            depth += 1
        elif c in ")]}" or (angle and c == ">"):
            depth = max(0, depth - 1)
        if c == sep and depth == 0:
            parts.append("".join(cur))
            cur = []
        else:
            cur.append(c)
        i += 1
    parts.append("".join(cur))
    return parts


def normalize(s):
    s = re.sub(r"\s+", " ", s).strip()
    s = re.sub(r"\(\s+", "(", s)
    s = re.sub(r"\s+\)", ")", s)
    s = re.sub(r"\s+,", ",", s)
    s = re.sub(r"<\s+", "<", s)
    return s


PAREN_KEYWORDS = {"decltype", "alignas", "alignof", "sizeof", "noexcept", "throw",
                  "__attribute__", "__declspec", "static_assert", "requires"}


def find_function(s):
    """If statement `s` declares a function, return (name, open_idx, close_idx), else None."""
    angle = 0
    j, n = 0, len(s)
    while j < n:
        c = s[j]
        if c in "\"'":
            k = j + 1
            while k < n and s[k] != c:
                if s[k] == "\\":
                    k += 1
                k += 1
            j = k + 1
            continue
        if c == "<":
            angle += 1
        elif c == ">":
            if j > 0 and s[j - 1] == "-":
                pass
            elif angle > 0:
                angle -= 1
        elif angle == 0 and s.startswith("operator", j) and (j == 0 or not (s[j - 1].isalnum() or s[j - 1] == "_")) \
                and (j + 8 >= n or not (s[j + 8].isalnum() or s[j + 8] == "_")):
            prefix = s[:j]
            if re.search(r"(?<![=!<>])=(?!=)", prefix):
                return None
            k = j + 8
            while k < n and s[k] == " ":
                k += 1
            if s.startswith("()", k):
                sym, k = "()", k + 2
            else:
                p = s.find("(", k)
                if p < 0:
                    return None
                sym, k = s[k:p].strip(), p
            p = s.find("(", k)
            if p < 0:
                return None
            name = "operator" + (sym if not re.match(r"\w", sym) else " " + sym)
            qual = re.search(r"((?:[A-Za-z_]\w*::)*)$", prefix.rstrip())
            return ((qual.group(1) if qual else "") + name, p, match_close(s, p))
        elif c == "(" and angle == 0:
            prefix = s[:j].rstrip()
            m = re.search(r"((?:[A-Za-z_]\w*::)*)(~\s*)?([A-Za-z_]\w*)$", prefix)
            if not m or s[j + 1:].lstrip().startswith(("*", "^")):
                return None  # function pointer / member, cast, ...
            name = m.group(3)
            if name in PAREN_KEYWORDS or name.startswith("__"):
                j = match_close(s, j) + 1
                continue
            before = prefix[:m.start()].rstrip()
            if before.endswith(".") or before.endswith("->"):
                return None
            if re.search(r"(?<![=!<>])=(?!=)", before):
                return None  # variable initialised by a call
            if not before and not m.group(1) and re.fullmatch(r"[A-Z][A-Z0-9_]+", name):
                return None  # macro invocation
            full = m.group(1) + ("~" if m.group(2) else "") + name
            return (full, j, match_close(s, j))
        j += 1
    return None


def declarator_names(s):
    """Names declared by a data-member statement like `float a = 0, b = 0` or `T x{1}`."""
    names = []
    for i, part in enumerate(split_top(s)):
        part = part.strip()
        if not part:
            continue
        fp = re.search(r"\(\s*[*&^]\s*([A-Za-z_]\w*)\s*\)\s*\(", part)
        if fp:  # function pointer member: void (*cb)(int)
            names.append(fp.group(1))
            continue
        # cut the initialiser / bit-field / array suffix
        m = re.search(r"(?<!:)(=|\{|\[|:(?!:))", part)
        if m:
            part = part[:m.start()]
        m = re.search(r"([A-Za-z_]\w*)\s*$", part.strip())
        if m:
            names.append(m.group(1))
    return names


# Words that say nothing about what a function is about; two neighbouring declarations only
# share a comment ("（同上）") when their names have another word in common.
COMMON_WORDS = {"add", "set", "get", "remove", "delete", "is", "has", "can", "to", "from", "of",
                "the", "a", "an", "in", "on", "at", "by", "for", "with", "and", "or", "new",
                "page", "pages", "make", "create", "do", "all", "current", "count", "info"}


def stem(w):
    return w[:-1] if len(w) > 3 and w.endswith("s") else w


def shares_word(a, b):
    wa = {stem(w) for w in name_words(a)} - COMMON_WORDS
    wb = {stem(w) for w in name_words(b)} - COMMON_WORDS
    return bool(wa & wb)


# --------------------------------------------------------------------------------------------
# Header scanner
# --------------------------------------------------------------------------------------------
class Entry:
    def __init__(self, **kw):
        self.file = ""
        self.kind = ""         # class struct union enum alias function command
        self.name = ""
        self.owner = ""
        self.signature = ""
        self.doc = ""
        self.inherited = False
        self.section = None
        self.access = "public"  # public protected signal
        self.fields = []
        self.enumerators = []
        self.ctor = False
        self.dtor = False
        self.override = False
        self.above = ""        # comment directly above (for "同上" sharing)
        self.start = 0
        self.end = 0           # last line including body
        self.__dict__.update(kw)


class Scope:
    def __init__(self, kind, name, parent, access="public", visible=True, entry=None):
        self.kind = kind        # 'file' 'ns' 'extern' 'class'
        self.name = name
        self.parent = parent
        self.access = access
        self.visible = visible
        self.entry = entry
        self.section = parent.section if parent else None
        self.last = None        # last Entry (or field placeholder) declared in this scope

    def member_visible(self):
        if not self.visible:
            return False
        return not (self.kind == "class" and self.access == "private")

    def owner(self):
        """Owner shown for members of this scope: the class chain (Document::WriteOptions)
        inside classes, otherwise the namespace path or (全局)."""
        names, sc = [], self
        if self.kind == "class":
            while sc is not None and sc.kind == "class":
                names.append(sc.name or "(匿名)")
                sc = sc.parent
        else:
            while sc is not None:
                if sc.kind == "ns" and sc.name:
                    names.append(sc.name)
                sc = sc.parent
        names.reverse()
        return "::".join(names) if names else "(全局)"


LABEL_RE = re.compile(r"^(?:(public|protected|private)(?:\s+(?:slots|Q_SLOTS))?|(signals|Q_SIGNALS))\s*$")


class HeaderScanner:
    def __init__(self, relpath, text):
        self.rel = relpath
        self.lines = split_lines(text)
        self.by_no = {ln.no: ln for ln in self.lines}
        self.entries = []
        self.description = self._file_description()

    def _file_description(self):
        """First comment block of the file (before or after #pragma once / #include)."""
        parts = []
        for ln in self.lines:
            if ln.kind == "comment":
                parts.append(ln.comment)
            elif not parts and (ln.kind == "blank" or ln.code.startswith("#pragma")):
                continue
            else:
                break
        return " ".join(p for p in parts if p)

    # -- comments -------------------------------------------------------------------------
    def above_comment(self, start):
        parts = []
        no = start - 1
        while no in self.by_no and self.by_no[no].kind == "comment":
            is_sec, _ = section_of(self.by_no[no].comment)
            if is_sec:
                break
            parts.append(self.by_no[no].comment)
            no -= 1
        parts.reverse()
        return " ".join(p for p in parts if p)

    def inline_comment(self, start, end):
        parts = []
        for no in range(start, end + 1):
            ln = self.by_no.get(no)
            if ln is None or not ln.comment:
                continue
            if ln.kind == "comment" and section_of(ln.comment)[0]:
                continue
            if ln.kind in ("code", "comment", "pp"):
                parts.append(ln.comment)
        return " ".join(parts)

    # -- scanning -------------------------------------------------------------------------
    def scan(self):
        self.scope = Scope("file", "", None)
        self.buf = []
        self.start = None
        self.nest = 0
        self.mode = "normal"   # normal skip enum discard
        self.skip_depth = 0
        self.skip_entry = None
        self.enum_entry = None
        self.enum_buf = []
        self.discard_buf = []
        self.discard_target = None
        self.claimed = set()

        for ln in self.lines:
            if ln.kind == "comment" and self.mode == "normal" and not "".join(self.buf).strip():
                is_sec, name = section_of(ln.comment)
                if is_sec and name:
                    self.scope.section = name
                continue
            if ln.kind != "code":
                continue
            self.cur_line = ln.no
            code = ln.code
            i, n = 0, len(code)
            while i < n:
                c = code[i]
                if c in "\"'":
                    k = i + 1
                    while k < n and code[k] != c:
                        if code[k] == "\\":
                            k += 1
                        k += 1
                    lit = code[i:k + 1]
                    i = k + 1
                    if self.mode == "normal":
                        self._append(lit)
                    elif self.mode == "enum":
                        self.enum_buf.append(lit)
                    elif self.mode == "discard":
                        self.discard_buf.append(lit)
                    continue
                if self.mode == "skip":
                    if c == "{":
                        self.skip_depth += 1
                    elif c == "}":
                        self.skip_depth -= 1
                        if self.skip_depth == 0:
                            self.mode = "normal"
                            if self.skip_entry is not None:
                                self.skip_entry.end = ln.no
                            self.skip_entry = None
                            # an inline body may be followed by ';' (ignored by _end_statement)
                    i += 1
                    continue
                if self.mode == "enum":
                    if c == "{":
                        self.skip_depth += 1
                        self.enum_buf.append(c)
                    elif c == "}":
                        self.skip_depth -= 1
                        if self.skip_depth == 0:
                            self._finish_enum(ln.no)
                        else:
                            self.enum_buf.append(c)
                    else:
                        self.enum_buf.append(c)
                    i += 1
                    continue
                if self.mode == "discard":
                    if c == ";":
                        self._finish_discard()
                    else:
                        self.discard_buf.append(c)
                    i += 1
                    continue
                # normal mode
                if c in "([":
                    self.nest += 1
                    self._append(c)
                elif c in ")]":
                    self.nest = max(0, self.nest - 1)
                    self._append(c)
                elif c == "{":
                    if self.nest == 0:
                        self._open_brace()
                    else:
                        self.nest += 1
                        self._append(c)
                elif c == "}":
                    if self.nest == 0:
                        self._close_brace()
                    else:
                        self.nest -= 1
                        self._append(c)
                elif c == ";" and self.nest == 0:
                    self._end_statement()
                elif c == ":" and self.nest == 0 and not code.startswith("::", i) and \
                        not (i > 0 and code[i - 1] == ":") and LABEL_RE.match("".join(self.buf).strip()):
                    m = LABEL_RE.match("".join(self.buf).strip())
                    self.scope.access = m.group(1) or "signal"
                    self._reset()
                else:
                    self._append(c)
                i += 1
            if self.mode == "normal" and self.buf:
                self.buf.append(" ")
            elif self.mode == "enum":
                self.enum_buf.append(" ")
        return self.entries

    def _append(self, s):
        if self.start is None:
            if not s.strip():
                return
            self.start = self.cur_line
        self.buf.append(s)

    def _reset(self):
        self.buf = []
        self.start = None
        self.nest = 0

    def _new_entry(self, kind, name, signature, start, end, **kw):
        sc = self.scope
        above = "" if start in self.claimed else self.above_comment(start)
        inline = self.inline_comment(start, end)
        self.claimed.add(start)
        doc = " ".join(p for p in (above, inline) if p)
        e = Entry(file=self.rel, kind=kind, name=name, owner=sc.owner(), signature=signature,
                  doc=doc, above=above, section=sc.section, start=start, end=end,
                  access=sc.access if sc.kind == "class" else "public", **kw)
        prev = sc.last
        if not doc and kind == "function" and prev is not None and prev.above and \
                prev.end == start - 1 and shares_word(prev.name, name):
            e.doc = prev.above
            e.above = prev.above
            e.inherited = True
        sc.last = e
        if sc.member_visible():
            self.entries.append(e)
        return e

    def _note_field(self, start, end):
        """A data member / variable: breaks the '同上' chain and is listed as a field."""
        placeholder = Entry(above="", end=end)
        self.scope.last = placeholder
        self.claimed.add(start)

    def _strip_template(self, s):
        m = re.match(r"template\s*<", s)
        if not m:
            return s
        j = m.end() - 1
        depth = 0
        while j < len(s):
            if s[j] == "<":
                depth += 1
            elif s[j] == ">":
                depth -= 1
                if depth == 0:
                    return s[j + 1:].strip()
            j += 1
        return s

    def _open_brace(self):
        s = normalize("".join(self.buf))
        start = self.start if self.start is not None else self.cur_line
        end = self.cur_line
        core = self._strip_template(s)
        core = re.sub(r"^\[\[.*?\]\]\s*", "", core)
        self._reset()
        if re.match(r"(inline\s+)?namespace\b", core):
            name = re.sub(r"^(inline\s+)?namespace\s*", "", core).strip()
            # anonymous and implementation-detail namespaces are not part of the API
            hidden = name in ("", "detail", "internal", "impl", "priv")
            self.scope = Scope("ns", name, self.scope,
                               visible=self.scope.member_visible() and not hidden)
            self.claimed.add(start)
            return
        if re.match(r'extern\s+"C(\+\+)?"', core):
            self.scope = Scope("extern", "", self.scope)
            return
        if re.match(r"enum\b", core):
            m = re.match(r"enum\s+(?:class\s+|struct\s+)?([A-Za-z_]\w*)?", core)
            name = (m.group(1) if m else None) or "(匿名枚举)"
            e = self._new_entry("enum", name, core, start, end)
            self.mode = "enum"
            self.skip_depth = 1
            self.enum_buf = []
            self.enum_entry = e
            return
        m = re.match(r"(?:typedef\s+)?(class|struct|union)\b(.*)$", core)
        if m and not find_function(core):
            kw, rest = m.group(1), m.group(2)
            head = re.split(r"(?<!:):(?!:)", rest, maxsplit=1)[0]
            head = re.sub(r"\[\[.*?\]\]|alignas\s*\([^)]*\)", " ", head)
            toks = [t for t in re.findall(r"[A-Za-z_][\w:]*", head) if t != "final"]
            name = toks[-1] if toks else ""
            sig = core
            e = self._new_entry(kw, name or "(匿名)", sig, start, end)
            visible = self.scope.member_visible()
            self.scope = Scope("class", name, self.scope,
                               access="private" if kw == "class" else "public",
                               visible=visible, entry=e)
            return
        f = find_function(core)
        if f:
            e = self._function(core, f, start, end)
            self.mode = "skip"
            self.skip_depth = 1
            self.skip_entry = e
            return
        if not core:
            self.mode = "skip"
            self.skip_depth = 1
            self.skip_entry = None
            return
        # brace initialiser of a variable: keep reading the statement
        self.start = start
        self.buf = [s, " {"]
        self.nest = 1

    def _close_brace(self):
        if self.buf and "".join(self.buf).strip():
            self._end_statement()  # tolerate a missing ';' before '}'
        self._reset()
        sc = self.scope
        if sc.parent is None:
            return  # unbalanced; ignore
        self.scope = sc.parent
        if sc.kind == "class":
            if sc.entry is not None:
                sc.entry.end = self.cur_line
            self.mode = "discard"
            self.discard_buf = []
            self.discard_target = sc.entry
        elif sc.kind == "ns":
            pass

    def _finish_enum(self, line_no):
        e = self.enum_entry
        body = "".join(self.enum_buf)
        names = []
        for part in split_top(body, angle=False):
            part = part.strip()
            if not part:
                continue
            part = re.split(r"=", part, maxsplit=1)[0].strip()
            m = re.match(r"([A-Za-z_]\w*)", part)
            if m:
                names.append(m.group(1))
        e.enumerators = names
        e.end = line_no
        self.mode = "discard"
        self.discard_buf = []
        self.discard_target = e

    def _finish_discard(self):
        rest = normalize("".join(self.discard_buf))
        self.mode = "normal"
        self.discard_buf = []
        if rest and self.scope.kind == "class" and self.scope.entry is not None \
                and self.scope.member_visible():
            self.scope.entry.fields.extend(declarator_names(rest))
        self._reset()

    def _function(self, s, f, start, end):
        name, op, cl = f
        head = s[:cl + 1]
        tail = s[cl + 1:]
        # constructor initialiser list
        m = re.search(r"(?<!:):(?!:)", tail)
        if m:
            tail = tail[:m.start()]
        sig = normalize(head + tail)
        sc = self.scope
        base = name.split("::")[-1]
        ctor = sc.kind == "class" and base == sc.name
        dtor = base.startswith("~")
        ovr = bool(re.search(r"\boverride\b", tail))
        return self._new_entry("function", name, sig, start, end, ctor=ctor, dtor=dtor,
                               override=ovr)

    def _end_statement(self):
        s = normalize("".join(self.buf))
        start = self.start if self.start is not None else self.cur_line
        end = self.cur_line
        self._reset()
        if not s:
            return
        core = self._strip_template(s)
        if re.match(r"(using\s+namespace\b|static_assert\b|friend\b|Q_[A-Z_]+\b)", core):
            return
        m = re.match(r"using\s+([A-Za-z_]\w*)\s*=", core)
        if m:
            self._new_entry("alias", m.group(1), core, start, end)
            return
        if re.match(r"using\b", core):
            return  # using-declaration (using Base::f;)
        if re.match(r"typedef\b", core):
            m = re.search(r"\(\s*\*\s*([A-Za-z_]\w*)\s*\)", core) or \
                re.search(r"([A-Za-z_]\w*)\s*(\[[^\]]*\])?\s*$", core)
            self._new_entry("alias", m.group(1) if m else core, core, start, end)
            return
        if re.fullmatch(r"(class|struct|union|enum(\s+(class|struct))?)\s+[\w:]+(\s*:\s*[\w:]+)?", core):
            self.claimed.add(start)
            return  # forward declaration
        f = find_function(core)
        if f:
            if re.search(r"=\s*delete$", core):
                self.claimed.add(start)
                self.scope.last = Entry(above="", end=end)
                return
            self._function(core, f, start, end)
            return
        # data member / variable
        if self.scope.kind == "class" and self.scope.entry is not None and self.scope.member_visible() \
                and not re.match(r"static_assert", core):
            self.scope.entry.fields.extend(declarator_names(core))
        self._note_field(start, end)


# --------------------------------------------------------------------------------------------
# CLI commands
# --------------------------------------------------------------------------------------------
def scan_cli(text, rel):
    usage = {}
    m = re.search(r'R"\((.*?)\)"', text, re.S)
    if m:
        for ln in m.group(1).split("\n"):
            um = re.match(r"^\s{1,4}([a-z0-9][a-z0-9-]*)(.*?)(?:\s{2,}(\S.*))?$", ln)
            if um and um.group(1) not in usage:
                usage[um.group(1)] = (normalize(um.group(1) + um.group(2)),
                                      (um.group(3) or "").strip())
    entries, seen = [], set()
    for no, ln in enumerate(text.split("\n"), 1):
        if "cmd" not in ln:
            continue
        for name in re.findall(r'\bcmd\s*==\s*"([^"]+)"', ln):
            if name.startswith("-") or name in seen:
                continue
            seen.add(name)
            sig, doc = usage.get(name, (name, ""))
            entries.append(Entry(file=rel, kind="command", name=name, owner=CLI_OWNER,
                                 signature=sig, doc=doc, start=no))
    return entries


# --------------------------------------------------------------------------------------------
# Categories
# --------------------------------------------------------------------------------------------
def name_words(name):
    words = []
    for chunk in re.split(r"[-_~:\s]+", name):
        words += re.findall(r"[A-Z]+(?=[A-Z][a-z])|[A-Z]?[a-z]+|[A-Z]+|\d+", chunk)
    return [w.lower() for w in words]


def category_of(e):
    key = (e.owner, e.name)
    if key in OVERRIDES:
        return OVERRIDES[key]
    owner_base = e.owner.split("::")[-1]
    if e.name in BASIC_NAMES or owner_base in BASIC_NAMES:
        return "其他"
    names = [e.name]
    if owner_base not in GENERIC_OWNERS:
        names.append(owner_base)  # e.g. FieldSpec::Kind -> 表单, SanitizeReport::total -> 安全
    for nm in names:
        words = set(name_words(nm))
        low = nm.lower().replace("-", "").replace("_", "")
        for cat, rule in CATEGORY_RULES:
            if words & rule["words"] or any(sub in low for sub in rule["subs"]):
                return cat
    doc = e.doc.lower()
    for cat, rule in CATEGORY_RULES:
        if rule["text"] and re.search(rule["text"], doc):
            return cat
    return "其他"


# --------------------------------------------------------------------------------------------
# Markdown output
# --------------------------------------------------------------------------------------------
def cell(s):
    s = re.sub(r"\s+", " ", s or "").strip()
    return s.replace("\\|", "|").replace("|", "\\|")


def code(s):
    s = re.sub(r"\s+", " ", s or "").strip()
    if not s:
        return ""
    tick = "``" if "`" in s else "`"
    pad = " " if tick == "``" else ""
    return tick + pad + s.replace("|", "\\|") + pad + tick


def short(s, limit=70):
    """First sentence (a '.' followed by a capital letter, not 'e.g.'), cut to `limit` chars."""
    s = re.sub(r"\s+", " ", s or "").strip()
    for m in re.finditer(r"[.。](?=\s+[A-Z\u4e00-\u9fff]|$)|。", s):
        head = s[:m.end()]
        if len(head) >= 12 and not re.search(r"\b(e\.g|i\.e|etc|vs)\.$", head):
            s = head
            break
    if len(s) > limit:
        s = s[:limit - 1].rstrip() + "…"
    return s


def type_signature(e, limit=24):
    if e.kind == "enum":
        items = e.enumerators
        more = "" if len(items) <= limit else ", …"
        return "%s { %s%s }" % (e.signature, ", ".join(items[:limit]), more)
    if e.kind in ("class", "struct", "union") and e.fields:
        items = e.fields
        more = "" if len(items) <= limit else ", …"
        return "%s { %s%s }" % (e.signature, ", ".join(items[:limit]), more)
    return e.signature


def describe(e, full=True):
    marks = []
    if e.access == "protected":
        marks.append("[受保护]")
    elif e.access == "signal":
        marks.append("[信号]")
    if e.ctor:
        marks.append("[构造]")
    if e.dtor:
        marks.append("[析构]")
    doc = e.doc
    if e.inherited and not full:
        doc = "（同上）"
    return " ".join(marks + ([doc] if doc else []))


def table(rows, header=("名称", "所属", "签名", "说明")):
    out = ["| " + " | ".join(header) + " |", "|" + "---|" * len(header)]
    for r in rows:
        out.append("| " + " | ".join(r) + " |")
    return out


def entry_row(e):
    sig = type_signature(e) if e.kind != "function" else e.signature
    return [code(e.name), cell(e.owner), code(sig), cell(describe(e, full=False))]


def short_path(rel):
    return rel[4:] if rel.startswith("src/") else rel


def render(headers, cli_entries):
    out = []
    w = out.append
    w("# 类 / 函数功能索引表（FUNCTION_INDEX）")
    w("")
    w("> 本文件由 `scripts/gen-function-index.py` 从头文件自动生成，**不要手工编辑**。")
    w("")
    w("## 用途")
    w("")
    w("这是 EasyPdf Editor 的类 / 函数功能索引表（规则见 [DEV_RULES.md](DEV_RULES.md) 第 2 条：")
    w("功能相似的函数或类通过调整参数用同一个实现，提高复用率，防止代码膨胀）。")
    w("表中列出公共头文件 `src/core/easypdf/*.h`、界面头文件 `src/app/*.h` 里的类、结构体、枚举和")
    w("全部公有 / 受保护的函数声明（私有成员不列），以及 `src/cli/main.cpp` 中的命令行命令。")
    w("“说明”取自声明上方和行尾的注释；“（同上）”表示与上一行紧挨着、名称相近的声明共用同一段注释。")
    w("")
    w("**规则：写新函数前先查此表，写完后重新运行 `python3 scripts/gen-function-index.py`。**")
    w("")
    w("- 先看末尾的“按功能查找”，找到同类功能后到对应头文件的表里看签名，能加参数复用就不要另写一个。")
    w("- CI 可运行 `python3 scripts/gen-function-index.py --check`，索引过期时返回 1。")
    w("")
    w("## 概览")
    w("")
    rows = []
    total_t = total_f = 0
    for rel, desc, entries in headers:
        nt = sum(1 for e in entries if e.kind != "function")
        nf = sum(1 for e in entries if e.kind == "function")
        total_t += nt
        total_f += nf
        rows.append([code(rel), str(nt), str(nf), cell(short(desc, 80))])
    rows.append([code(CLI_MAIN), "—", "%d 个命令" % len(cli_entries), "easypdf-cli 命令行命令"])
    out += table(rows, ("文件", "类型", "函数", "简介"))
    w("")
    w("合计：%d 个类型，%d 个函数，%d 个命令行命令。" % (total_t, total_f, len(cli_entries)))

    for rel, desc, entries in headers:
        w("")
        w("## %s" % rel)
        w("")
        if desc:
            w("> " + cell(desc))
            w("")
        if not entries:
            w("（无公共声明）")
            continue
        groups, order = {}, []
        for e in entries:
            key = e.section or NO_SECTION
            if key not in groups:
                groups[key] = []
                order.append(key)
            groups[key].append(e)
        sectioned = any(k != NO_SECTION for k in order)
        for key in order:
            if sectioned:
                w("### %s" % key)
                w("")
            out += table([entry_row(e) for e in groups[key]])
            w("")
        out.pop()  # trailing blank, re-added by the next section

    w("")
    w("## CLI 命令（%s）" % CLI_MAIN)
    w("")
    if cli_entries:
        out += table([[code(e.name), cell(e.owner), code(e.signature), cell(e.doc)]
                      for e in cli_entries], ("名称", "所属", "用法", "说明"))
    else:
        w("（未找到命令）")

    w("")
    w("## 按功能查找")
    w("")
    w("按名称和注释里的关键词自动归类（规则在 `scripts/gen-function-index.py` 的 `CATEGORY_RULES`、")
    w("`OVERRIDES` 中，可按需调整）。构造 / 析构函数、运算符和受保护的重写函数不在此列出。")
    by_cat = {c: [] for c in CATEGORY_DISPLAY}
    for rel, desc, entries in headers:
        for e in entries:
            if e.ctor or e.dtor or e.name.startswith("operator") or \
                    (e.access == "protected" and e.override):
                continue
            by_cat[category_of(e)].append(e)
    for e in cli_entries:
        by_cat[category_of(e)].append(e)
    for cat in CATEGORY_DISPLAY:
        items = sorted(by_cat[cat], key=lambda e: (e.name.lower(), e.name, e.owner, e.file,
                                                    e.signature))
        w("")
        w("### %s（%d）" % (cat, len(items)))
        w("")
        if not items:
            w("（无）")
            continue
        out += table([[code(e.name), cell(e.owner), code(short_path(e.file)),
                       cell(short(describe(e)))] for e in items],
                     ("名称", "所属", "文件", "说明"))
    w("")
    return "\n".join(out)


def generate(root):
    headers = []
    for pattern in HEADER_GLOBS:
        for path in sorted(glob.glob(os.path.join(root, pattern))):
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            with open(path, encoding="utf-8") as f:
                sc = HeaderScanner(rel, f.read())
            entries = sc.scan()
            headers.append((rel, sc.description, entries))
    cli = []
    cli_path = os.path.join(root, CLI_MAIN)
    if os.path.exists(cli_path):
        with open(cli_path, encoding="utf-8") as f:
            cli = scan_cli(f.read(), CLI_MAIN)
    return render(headers, cli)


def main():
    ap = argparse.ArgumentParser(description="Generate docs/FUNCTION_INDEX.md from the headers.")
    ap.add_argument("--check", action="store_true",
                    help="do not write; exit 1 if the index file is missing or out of date")
    ap.add_argument("--stdout", action="store_true", help="print the index instead of writing")
    ap.add_argument("--root", default=ROOT, help="repository root (default: parent of scripts/)")
    args = ap.parse_args()

    text = generate(args.root)
    out_path = os.path.join(args.root, OUTPUT)
    if args.stdout:
        sys.stdout.write(text)
        return 0
    if args.check:
        try:
            with open(out_path, encoding="utf-8") as f:
                old = f.read()
        except OSError:
            print("%s is missing; run: python3 scripts/gen-function-index.py" % OUTPUT,
                  file=sys.stderr)
            return 1
        if old != text:
            diff = list(difflib.unified_diff(old.splitlines(), text.splitlines(), OUTPUT,
                                             "(generated)", lineterm="", n=0))
            print("%s is out of date; run: python3 scripts/gen-function-index.py" % OUTPUT,
                  file=sys.stderr)
            for ln in diff[:40]:
                print(ln, file=sys.stderr)
            if len(diff) > 40:
                print("... (%d more diff lines)" % (len(diff) - 40), file=sys.stderr)
            return 1
        print("%s is up to date" % OUTPUT)
        return 0
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("wrote %s (%d lines)" % (OUTPUT, text.count("\n")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
