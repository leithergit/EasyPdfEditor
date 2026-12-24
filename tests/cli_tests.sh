#!/usr/bin/env bash
# End-to-end tests for easypdf-cli.  usage: tests/cli_tests.sh BUILD_DIR
# Builds its own test documents with the CLI, works in a temp dir and removes it afterwards.
set -eu

[ $# -ge 1 ] || { echo "usage: $0 BUILD_DIR" >&2; exit 2; }
B="$(cd "$1" && pwd)/easypdf-cli"
SIGNDATA="$(cd "$(dirname "$0")" && pwd)/data/sign"
SEAL="$(cd "$(dirname "$0")" && pwd)/data/seal"
[ -x "$B" ] || { echo "no easypdf-cli in $1" >&2; exit 2; }
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cd "$T"

pass=0
fails=0
bad() { echo "FAIL: $1"; [ -s out.log ] && sed 's/^/    /' out.log | head -20; fails=$((fails + 1)); }

# A crash (exit >= 128) with EASYPDF_CRASH_BT=1 and lldb present: print where it happened.
bt() { [ "$1" -ge 128 ] && [ -n "${EASYPDF_CRASH_BT:-}" ] && command -v lldb >/dev/null &&
  { shift; lldb --batch -o run -o "bt 30" -- "$B" "$@" 2>&1 | tail -45; } || true; }
# ok DESC ARGS...         easypdf-cli ARGS must exit 0
ok() { local d=$1 got=0; shift; "$B" "$@" >out.log 2>&1 || got=$?
  if [ "$got" = 0 ]; then pass=$((pass + 1)); else bad "$d (exit $got)"; bt "$got" "$@"; fi; }
# rc DESC CODE ARGS...    easypdf-cli ARGS must exit with CODE
rc() {
  local d=$1 want=$2 got=0; shift 2
  "$B" "$@" >out.log 2>&1 || got=$?
  if [ "$got" = "$want" ]; then pass=$((pass + 1)); else bad "$d (exit $got, want $want)"; bt "$got" "$@"; fi
}
# has DESC TEXT ARGS...   output of easypdf-cli ARGS must contain TEXT
has() {
  local d=$1 t=$2; shift 2
  "$B" "$@" >out.log 2>&1 || true
  if grep -qF -- "$t" out.log; then pass=$((pass + 1)); else bad "$d: missing '$t'"; fi
}
# hasnt DESC TEXT ARGS... output must not contain TEXT (and the command must succeed)
hasnt() {
  local d=$1 t=$2 got=0; shift 2
  "$B" "$@" >out.log 2>&1 || got=$?
  if [ "$got" = 0 ] && ! grep -qF -- "$t" out.log; then pass=$((pass + 1)); else bad "$d: found '$t'"; fi
}
# same DESC FILE1 FILE2   files must be byte-identical
same() { if cmp -s "$2" "$3"; then pass=$((pass + 1)); else : >out.log; bad "$1"; fi; }

# ---- test documents ---------------------------------------------------------------------
# A minimal one-page PDF without xref (PDFium repairs it); the first save writes a clean file.
printf '%%PDF-1.7\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]>>endobj\ntrailer<</Root 1 0 R>>\n%%%%EOF\n' >seed.pdf
ok "insert-blank" insert-blank seed.pdf 0 d.pdf
ok "add-text heading 1" add-text d.pdf 1 72 760 "Chapter One" d.pdf --size 24
ok "add-text body 1" add-text d.pdf 1 72 720 "Body text alpha beta gamma secretword here" d.pdf
ok "add-text heading 2" add-text d.pdf 2 72 760 "Chapter Two" d.pdf --size 24
ok "add-text body 2" add-text d.pdf 2 72 720 "More body text on the second page" d.pdf
ok "add-text body 2b" add-text d.pdf 2 72 700 "And another body line here" d.pdf
has "base text" "secretword" text d.pdf
rc "bad number is an error" 1 add-text d.pdf one 72 700 "x" bad.pdf
rc "page out of range" 1 stamp d.pdf 9 100 100 TEST bad.pdf

# ---- structure: autotag / tags ------------------------------------------------------------
ok "render for image" render d.pdf 1 small.png --scale 0.2
ok "add-image" add-image d.pdf 1 300 300 100 140 small.png img.pdf
has "autotag report" "2 heading(s)" autotag img.pdf tagged.pdf --title "Sample Title" --lang en-US
has "autotag figure" "1 figure(s)" autotag img.pdf tagged.pdf --title "Sample Title"
has "tags H1" "H1" tags tagged.pdf
has "tags P" "  P  p1 mcids 1" tags tagged.pdf
has "tags Figure" "Figure" tags tagged.pdf
has "autotag title" "Title: Sample Title" meta tagged.pdf
rc "autotag refuses tagged input" 1 autotag tagged.pdf t2.pdf
ok "autotag --retag" autotag tagged.pdf t2.pdf --retag --ratio 1.5
has "untagged document" "no structure tree" tags d.pdf

# ---- bookmarks ----------------------------------------------------------------------------
has "bookmarks-auto prints outline" "Chapter Two  -> p2" bookmarks-auto d.pdf bm.pdf --levels 2
has "info shows detected outline" "Chapter One  -> p1" info bm.pdf
printf '1\t1\tPart A\n2\t2\tSection A.1\r\n\n1\t2\tPart B\n' >bm.txt
ok "bookmarks-set" bookmarks-set d.pdf bm2.pdf bm.txt
has "info shows nested bookmark" "    Section A.1  -> p2" info bm2.pdf
has "info shows last bookmark" "  Part B  -> p2" info bm2.pdf
printf 'no tabs here\n' >bad.txt
rc "bookmarks-set rejects bad file" 1 bookmarks-set d.pdf bad.pdf bad.txt
: >empty.txt
ok "bookmarks-set empty file removes outline" bookmarks-set bm2.pdf bm3.pdf empty.txt
hasnt "outline removed" "outline:" info bm3.pdf

# ---- metadata -----------------------------------------------------------------------------
ok "meta --set" meta d.pdf m.pdf --set Title=Report --set "Author=Test Author" --set "Keywords=k1 k2"
has "meta Title" "Title: Report" meta m.pdf
has "meta Keywords" "Keywords: k1 k2" meta m.pdf
has "info shows Author" "Author: Test Author" info m.pdf
ok "meta remove key" meta m.pdf m2.pdf --set Author=
hasnt "Author removed" "Test Author" info m2.pdf
has "Title kept" "Title: Report" info m2.pdf
rc "meta rejects unknown key" 1 meta d.pdf bad.pdf --set Colour=red
rc "meta needs --set" 1 meta d.pdf bad.pdf

# ---- page labels --------------------------------------------------------------------------
ok "insert-blank 3" insert-blank d.pdf 0 four.pdf
ok "insert-blank 4" insert-blank four.pdf 0 four.pdf
ok "page-labels" page-labels four.pdf pl.pdf "1:r,3:D:A-"
has "label roman" "label ii" info pl.pdf
has "label prefix" "label A-2" info pl.pdf
rc "page-labels bad spec" 1 page-labels four.pdf bad.pdf "1:Q"

# ---- attachments --------------------------------------------------------------------------
echo "attachment payload 0123456789" >payload.txt
ok "attach" attach d.pdf payload.txt at.pdf
ok "attach --name" attach at.pdf bm.txt at.pdf --name list.txt
has "attachments lists file" "payload.txt (30 bytes)" attachments at.pdf
has "attachments lists renamed" "list.txt" attachments at.pdf
has "info counts attachments" "attachments: 2" info at.pdf
ok "detach" detach at.pdf payload.txt out.txt
same "detach round trip" payload.txt out.txt
rc "attach duplicate name" 1 attach at.pdf payload.txt bad.pdf
ok "unattach" unattach at.pdf payload.txt at2.pdf
hasnt "unattach removed file" "payload.txt" attachments at2.pdf
rc "detach missing" 1 detach at2.pdf payload.txt bad.txt

# ---- sanitize -----------------------------------------------------------------------------
ok "note for sanitize" note m.pdf 1 300 300 "a comment" s.pdf
ok "attach for sanitize" attach s.pdf payload.txt s.pdf
has "sanitize report" "attachments 1" sanitize s.pdf san.pdf
has "sanitize keeps comments by default" "Text" annots san.pdf
has "sanitize removed attachment" "0 attachment(s)" attachments san.pdf
hasnt "sanitize removed metadata" "Report" meta san.pdf
has "sanitize --comments" "comments 1" sanitize s.pdf san2.pdf --comments --keep-metadata --keep-attachments --keep-js
has "keep-metadata" "Title: Report" meta san2.pdf
has "keep-attachments" "1 attachment(s)" attachments san2.pdf
hasnt "comments removed" "Text" annots san2.pdf
has "sanitize --bookmarks" "bookmarks 2" sanitize bm.pdf san3.pdf --bookmarks
hasnt "bookmarks removed" "outline:" info san3.pdf

# ---- annotations ----------------------------------------------------------------------------
ok "link" link d.pdf 1 72 700 300 730 https://example.com/ a.pdf
ok "line --arrow" line a.pdf 1 100 100 300 200 a.pdf --arrow --color "#0000ff" --width 3
ok "textbox" textbox a.pdf 1 100 400 300 460 "Box text here" a.pdf --size 14
ok "textbox --no-border" textbox a.pdf 2 100 400 300 460 "Plain box" a.pdf --no-border
ok "stamp" stamp a.pdf 1 400 600 APPROVED a.pdf --size 20
has "annots link" "Link [72,700,300,730]" annots a.pdf
has "annots line" "#1 Ink" annots a.pdf
has "annots textbox" "\"Box text here\"" annots a.pdf
has "annots stamp" "\"APPROVED\"" annots a.pdf
has "annots page 2" "page 2 #0" annots a.pdf
rc "textbox non-Latin without font" 1 textbox d.pdf 1 100 100 300 200 "中文" bad.pdf
# 0.5 properties: shapes, ring text, line styles and ends; read and set as key=value
ok "stamp --shape --ring" stamp d.pdf 1 300 400 OK p.pdf --shape circle --ring "HELLO WORLD" --sub 2026 --rotate 15
has "annot-props stamp" "ring=HELLO WORLD" annot-props p.pdf 1 0
has "annot-props shape" "shape=circle" annot-props p.pdf 1 0
has "annot-props rotation" "rotation=15" annot-props p.pdf 1 0
ok "rect --style --fill" rect p.pdf 1 100 100 200 200 p.pdf --style dashed --fill "#ffff00" --opacity 0.5
has "rect style" "style=dashed" annot-props p.pdf 1 1
has "rect fill" "fill=ffff00ff" annot-props p.pdf 1 1
ok "line --ends" line p.pdf 1 100 300 300 300 p.pdf --ends circle,closed --style dotted
has "line ends" "ends=circle,closed" annot-props p.pdf 1 2
ok "set-annot" set-annot p.pdf 1 0 p2.pdf "color=#0000ff" shape=triangle "text=Hello World"
has "set-annot color" "color=0000ffff" annot-props p2.pdf 1 0
has "set-annot text" "text=Hello World" annot-props p2.pdf 1 0
has "set-annot keeps ring" "ring=HELLO WORLD" annot-props p2.pdf 1 0
has "set-annot keeps index" "page 1 #2 Ink" annots p2.pdf
rc "set-annot bad key" 1 set-annot p.pdf 1 0 bad.pdf colour=red
rc "stamp bad shape" 1 stamp d.pdf 1 300 400 OK bad.pdf --shape hexagon
rc "annot-props not editable" 1 annot-props a.pdf 1 0

# ---- page geometry ------------------------------------------------------------------------
ok "crop" crop d.pdf 1-2 50 50 545 792 c.pdf
has "crop size" "page 2: 495 x 742 pt" info c.pdf
ok "crop reset" crop c.pdf all 0 0 0 0 c2.pdf
has "crop reset size" "page 1: 595 x 842 pt" info c2.pdf
ok "background" background d.pdf "#ffeecc" bg.pdf --range 2
has "background path on page 2" "#0 path [0,0,595,842]" objects bg.pdf 2
hasnt "background not on page 1" "path" objects bg.pdf 1
rc "background bad colour" 1 background d.pdf red bad.pdf
ok "reverse" reverse d.pdf rv.pdf
has "reverse first page" "Chapter Two" text rv.pdf 1
hasnt "reverse first page only" "Chapter One" text rv.pdf 1

# ---- header / footer / Bates --------------------------------------------------------------
ok "header-footer" header-footer d.pdf hf.pdf --header-left "{file}" --footer-center "Page {n}" --start 5 --range 2
has "header file token" "d.pdf" text hf.pdf 2
has "footer page token" "Page 6" text hf.pdf 2
hasnt "range respected" "Page 5" text hf.pdf 1
ok "bates" bates d.pdf bt.pdf --prefix ABC --start 7 --digits 4
has "bates page 1" "ABC0007" text bt.pdf 1
has "bates page 2" "ABC0008" text bt.pdf 2
ok "bates --pos" bates d.pdf bt2.pdf --pos header-left --suffix -X
has "bates suffix" "000001-X" text bt2.pdf
rc "bates bad --pos" 1 bates d.pdf bad.pdf --pos middle
ok "header-footer {bates}" header-footer d.pdf hb.pdf --footer-right "{bates}" --prefix Q --bates-start 3
has "bates token" "Q000004" text hb.pdf 2

# ---- redaction ----------------------------------------------------------------------------
has "redact query" "redacted 1 area(s)" redact d.pdf r.pdf --query secretword
hasnt "redacted word gone" "secretword" text r.pdf
has "redact keeps other text" "gamma" text r.pdf
has "redact rects" "redacted 2 area(s) on 2 page(s)" redact d.pdf r2.pdf --rect 1 60 750 300 790 --rect 2 60 750 300 790 --color "#ff0000"
hasnt "rect redaction removed headings" "Chapter" text r2.pdf
has "rect redaction keeps body" "More body text" text r2.pdf
rc "redact needs a target" 1 redact d.pdf bad.pdf
rc "redact rect page out of range" 1 redact d.pdf bad.pdf --rect 9 0 0 10 10

# ---- page objects -------------------------------------------------------------------------
has "objects lists text" "#1 text" objects d.pdf 1
ok "edit-text" edit-text d.pdf 1 1 "Changed line text" o.pdf
has "edit-text result" "Changed line text" text o.pdf 1
hasnt "edit-text replaced" "secretword" text o.pdf 1
ok "move-object" move-object d.pdf 1 0 10 -20 o2.pdf
# moved by (10,-20) from where it was (the exact bounds depend on the platform's fonts)
"$B" objects d.pdf 1 >out.log 2>&1
want=$(sed -n 's/^ *#0 text \[\([0-9.]*\),\([0-9.]*\),.*/\1 \2/p' out.log | awk '{ printf "[%g,%g", $1 + 10, $2 - 20 }')
has "move-object bounds" "${want:-none}" objects o2.pdf 1
ok "delete-object" delete-object d.pdf 1 0 o3.pdf
hasnt "delete-object result" "Chapter One" text o3.pdf 1
rc "delete-object bad index" 1 delete-object d.pdf 1 99 bad.pdf

# ---- forms --------------------------------------------------------------------------------
ok "add-field text" add-field d.pdf 1 72 600 300 620 name f.pdf --value "initial value"
ok "add-field checkbox" add-field f.pdf 1 72 560 90 578 agree f.pdf --type checkbox
ok "add-field multiline" add-field f.pdf 2 72 400 300 500 notes f.pdf --type multiline --size 10
rc "add-field duplicate name" 1 add-field f.pdf 1 72 600 300 620 name bad.pdf
rc "add-field bad type" 1 add-field f.pdf 1 72 600 300 620 x bad.pdf --type radio
has "fields initial value" "name = \"initial value\"" fields f.pdf
has "info shows form" "form:      yes" info f.pdf
ok "fill" fill f.pdf f2.pdf "name=filled value" "notes=some notes"
ok "form-export" form-export f2.pdf f.xfdf
if grep -q "filled value" f.xfdf; then pass=$((pass + 1)); else : >out.log; bad "xfdf contains value"; fi
has "form-reset" "cleared" form-reset f2.pdf f3.pdf
hasnt "form-reset cleared" "filled value" fields f3.pdf
has "form-import" "set 3 field(s)" form-import f3.pdf f.xfdf f4.pdf
has "form round trip text" "name = \"filled value\"" fields f4.pdf
has "form round trip multiline" "notes = \"some notes\"" fields f4.pdf
echo "not xml" >bad.xfdf
rc "form-import bad xfdf" 1 form-import f3.pdf bad.xfdf bad.pdf

# ---- OCR (only when the OCR plugin was built next to the CLI) ------------------------------
if [ -d "$(dirname "$B")/plugins/ocr" ]; then
  ok "ocr page" insert-blank seed.pdf 0 o0.pdf
  ok "ocr text 1" add-text o0.pdf 1 72 760 "Hello World from a scan" o0.pdf --size 20
  ok "ocr text 2" add-text o0.pdf 1 72 720 "Alice 123 bought 7 pears" o0.pdf --size 20
  ok "ocr render" render o0.pdf 1 scan.png --scale 2.78
  ok "ocr img2pdf" img2pdf scan.pdf scan.png --a4
  has "ocr report" "recognised 1 page(s)" ocr scan.pdf ocr.pdf --lang en --dpi 200
  has "ocr text layer" "Alice 123" text ocr.pdf
  has "ocr search" "Hello World" search ocr.pdf "Hello World"
  rc "ocr skips pages with text" 1 ocr ocr.pdf again.pdf
  has "ocr skip message" "already has text" ocr ocr.pdf again.pdf
  has "ocr --force" "recognised 1 page(s)" ocr ocr.pdf again.pdf --force --pages 1
  has "ocr to stdout" "Hello World" ocr scan.pdf - --lang zh+en
  ok "ocr to txt" ocr scan.pdf scan.txt
  if grep -q "Alice 123" scan.txt; then pass=$((pass + 1)); else : >out.log; bad "ocr txt content"; fi
  rc "ocr bad pages" 1 ocr scan.pdf bad.pdf --pages 5
  rc "ocr bad lang" 1 ocr scan.pdf bad.pdf --lang xx
  rc "ocr bad dpi" 1 ocr scan.pdf bad.pdf --dpi abc
else
  echo "cli_tests: OCR plugin not built, OCR checks skipped"
fi

# ---- compare ------------------------------------------------------------------------------
rc "compare identical" 0 compare d.pdf d.pdf
rc "compare different" 1 compare d.pdf o.pdf
has "compare shows added line" "+ p1: Changed line text" compare d.pdf o.pdf
has "compare shows removed line" "- p1: Body text alpha" compare d.pdf o.pdf
rc "compare missing file" 2 compare d.pdf missing.pdf

# ---- password-protected input to structure commands -----------------------------------------
ok "encrypt" encrypt d.pdf enc.pdf --user pw1
ok "meta on encrypted" meta enc.pdf menc.pdf --set Title=Locked --password pw1
has "meta encrypted result" "Title: Locked" meta menc.pdf --password pw1
has "still encrypted" "encrypted: yes" info menc.pdf --password pw1
rc "wrong password" 1 meta enc.pdf bad.pdf --set Title=x --password nope

# ---- digital signatures (only when the sign plugin was built) -------------------------------
if ls "$(dirname "$B")"/plugins/sign/*easypdf-sign* >/dev/null 2>&1; then
  export EASYPDF_SIGN_TRUST="$SIGNDATA/ca.pem"
  ok "sign certs" certs
  ok "sign pfx" sign d.pdf sg1.pdf --pfx "$SIGNDATA/alice.p12" --password test123 --reason "Hello World" --location Here
  rc "verify signed" 0 verify sg1.pdf
  has "verify signer" "signer:    CN=Alice 123" verify sg1.pdf
  has "verify reason" "reason:    Hello World" verify sg1.pdf
  ok "sign twice visible" sign sg1.pdf sg2.pdf --pfx "$SIGNDATA/bob-ec.p12" --password test123 --visible 1,72,650,200,60
  rc "verify two" 0 verify sg2.pdf
  has "first signature kept" "later:     only signatures were added" verify sg2.pdf
  if cmp -s sg1.pdf <(head -c "$(wc -c <sg1.pdf)" sg2.pdf); then pass=$((pass + 1)); else : >out.log; bad "incremental: original bytes kept"; fi
  # flip one byte inside the first signed range
  cp sg1.pdf sgbad.pdf
  printf 'X' | dd of=sgbad.pdf bs=1 seek=200 conv=notrunc 2>/dev/null
  rc "verify tampered" 3 verify sgbad.pdf
  has "tampered is invalid" ": invalid" verify sgbad.pdf
  # a comment added after signing (incremental update) is not a signature
  ok "note after signing" note sg1.pdf 1 300 300 "Hello World" sgnote.pdf --incremental
  rc "verify note added" 3 verify sgnote.pdf
  has "note added is a modification" ": modified after signing" verify sgnote.pdf
  rc "sign wrong password" 1 sign d.pdf x.pdf --pfx "$SIGNDATA/alice.p12" --password nope
  has "wrong password message" "wrong password" sign d.pdf x.pdf --pfx "$SIGNDATA/alice.p12" --password nope
  ok "sign self-signed" sign d.pdf sg3.pdf --pfx "$SIGNDATA/self.p12" --password test123
  has "self-signed is unknown signer" "unknown signer" verify sg3.pdf
  ok "encrypt for sign" encrypt d.pdf encs.pdf --user pw1
  has "sign refuses encrypted" "encrypted" sign encs.pdf x.pdf --pfx "$SIGNDATA/alice.p12" --password test123
  if command -v qpdf >/dev/null; then
    if qpdf --check sg2.pdf >out.log 2>&1; then pass=$((pass + 1)); else bad "qpdf --check signed"; fi
  fi
else
  echo "cli_tests: sign plugin not built, signature checks skipped"
fi

# ---- XFA forms (core, no XFA engine) --------------------------------------------------------
# Small neutral XFA forms written by hand: a static one (XFA + AcroForm fields) and a dynamic one.
xobj() { printf '%s 0 obj\n%s\nendobj\n' "$1" "$2"; }
xsobj() { printf '%s 0 obj\n<</Length %d>>stream\n%s\nendstream\nendobj\n' "$1" "${#2}" "$2"; }
TPL='<template xmlns="http://www.xfa.org/schema/xfa-template/3.3/"><subform name="form1" layout="tb" locale="en_US"><pageSet><pageArea name="Page1" id="Page1"><contentArea x="0.25in" y="0.25in" w="8in" h="10.5in"/><medium stock="letter" short="8.5in" long="11in"/></pageArea></pageSet><subform w="8in" h="10in"><draw name="Title" x="1in" y="0.5in" w="5in" h="0.5in"><value><text>Hello World</text></value><font typeface="Arial" size="18pt"/></draw><field name="Name" x="1in" y="1.5in" w="4in" h="0.4in"><ui><textEdit/></ui><font typeface="Arial" size="12pt"/><caption reserve="1in"><value><text>Name</text></value></caption></field><field name="Agree" x="1in" y="2.5in" w="2in" h="0.3in"><ui><checkButton/></ui><items><integer>1</integer><integer>0</integer></items><caption reserve="1in"><value><text>Agree</text></value></caption></field></subform></subform></template>'
DS='<xfa:datasets xmlns:xfa="http://www.xfa.org/schema/xfa-data/1.0/"><xfa:data><form1><Name>Alice 123</Name><Agree>0</Agree></form1></xfa:data></xfa:datasets>'
{
  printf '%%PDF-1.7\n'
  xobj 1 '<</Type/Catalog/Pages 2 0 R/AcroForm 4 0 R>>'
  xobj 2 '<</Type/Pages/Kids[3 0 R]/Count 1>>'
  xobj 3 '<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]/Annots[7 0 R 8 0 R]/Contents 12 0 R/Resources<</Font<</F1 13 0 R>>>>>>'
  xobj 4 '<</Fields[5 0 R]/DA(/Helv 0 Tf 0 g)/DR<</Font<</Helv 13 0 R>>>>/XFA[(template)10 0 R(datasets)11 0 R]>>'
  xobj 5 '<</T(form1[0])/Kids[6 0 R]>>'
  xobj 6 '<</T(#subform[0])/Parent 5 0 R/Kids[7 0 R 8 0 R]>>'
  xobj 7 '<</Type/Annot/Subtype/Widget/FT/Tx/T(Name[0])/Parent 6 0 R/Rect[144 630 432 660]/P 3 0 R/F 4/DA(/Helv 12 Tf 0 g)/V(Alice 123)>>'
  xobj 8 '<</Type/Annot/Subtype/Widget/FT/Btn/T(Agree[0])/Parent 6 0 R/Rect[144 560 164 580]/P 3 0 R/F 4/V/Off/AS/Off/AP<</N<</1 14 0 R/Off 15 0 R>>>>>>'
  xsobj 10 "$TPL"
  xsobj 11 "$DS"
  xsobj 12 'BT /F1 18 Tf 72 720 Td (Hello World) Tj ET'
  xobj 13 '<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding/WinAnsiEncoding>>'
  xsobj 14 '0 g 4 4 12 12 re f 0 0 20 20 re S'
  xsobj 15 '0 0 20 20 re S'
  printf 'trailer\n<</Root 1 0 R>>\n%%%%EOF\n'
} >xs.pdf
XDP="<?xml version=\"1.0\" encoding=\"UTF-8\"?><xdp:xdp xmlns:xdp=\"http://ns.adobe.com/xdp/\"><config xmlns=\"http://www.xfa.org/schema/xci/3.0/\"><acrobat><acrobat7><dynamicRender>required</dynamicRender></acrobat7></acrobat></config>$TPL$DS</xdp:xdp>"
{
  printf '%%PDF-1.7\n'
  xobj 1 '<</Type/Catalog/Pages 2 0 R/AcroForm 4 0 R/NeedsRendering true>>'
  xobj 2 '<</Type/Pages/Kids[3 0 R]/Count 1>>'
  xobj 3 '<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]/Contents 5 0 R/Resources<</Font<</F1 6 0 R>>>>>>'
  xobj 4 '<</Fields[]/XFA 7 0 R>>'
  xsobj 5 'BT /F1 18 Tf 72 720 Td (Please wait) Tj ET'
  xobj 6 '<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>'
  xsobj 7 "$XDP"
  printf 'trailer\n<</Root 1 0 R>>\n%%%%EOF\n'
} >xd.pdf
has "xfa-info static" "static" xfa-info xs.pdf
has "xfa-info static fields" "acroform fields: 2" xfa-info xs.pdf
has "xfa-info dynamic" "dynamic" xfa-info xd.pdf
has "xfa-info none" "xfa:       none" xfa-info d.pdf
ok "xfa-export-data" xfa-export-data xs.pdf xs.xml
if grep -q "Alice 123" xs.xml; then pass=$((pass + 1)); else : >out.log; bad "xfa data exported"; fi
printf '<form1><Name>Carol &amp; 789</Name><Agree>1</Agree></form1>' >new.xml
has "xfa-import-data static" "filled 2 AcroForm field(s)" xfa-import-data xs.pdf new.xml xs2.pdf
has "xfa-import fills text field" 'Carol & 789' fields xs2.pdf
ok "xfa-export after import" xfa-export-data xs2.pdf xs2.xml
if grep -q "Carol &amp; 789" xs2.xml && ! grep -q "Alice" xs2.xml; then pass=$((pass + 1)); else : >out.log; bad "xfa data replaced"; fi
ok "fill static xfa" fill xs.pdf xs3.pdf "form1[0].#subform[0].Name[0]=Bob 456"
has "xfa-sync" "wrote 2 value(s)" xfa-sync xs3.pdf xs4.pdf
ok "xfa-export after sync" xfa-export-data xs4.pdf xs4.xml
if grep -q "Bob 456" xs4.xml; then pass=$((pass + 1)); else : >out.log; bad "xfa sync wrote the value"; fi
has "xfa-import-data dynamic" "filled 0 AcroForm field(s)" xfa-import-data xd.pdf new.xml xd2.pdf
ok "xfa-export dynamic" xfa-export-data xd2.pdf xd2.xml
if grep -q "Carol" xd2.xml; then pass=$((pass + 1)); else : >out.log; bad "dynamic xfa data replaced"; fi
ok "xfa-drop static" xfa-drop xs2.pdf xs5.pdf
has "xfa-drop removed xfa" "xfa:       none" xfa-info xs5.pdf
rc "xfa-drop refuses dynamic" 1 xfa-drop xd.pdf bad.pdf
echo "<form1><Name>x</Nam" >badx.xml
rc "xfa-import bad xml" 1 xfa-import-data xs.pdf badx.xml bad.pdf

# ---- optional plugins (built into BUILD/plugins/<id>) --------------------------------------------
PLUG="$(dirname "$B")/plugins"
if [ -d "$PLUG/office" ]; then
  export EASYPDF_PLUGIN_PATH="$PLUG"
  ok "o: seed" insert-blank seed.pdf 0 o1.pdf
  ok "o: title" add-text o1.pdf 1 72 760 "Hello World" o1.pdf --size 24
  ok "o: body" add-text o1.pdf 1 72 720 "Alice 123 has a first body line." o1.pdf
  y=640
  for row in "Name Qty Price" "Apple 3 1.50" "Banana 12 0.25" "Cherry 100 9.99"; do
    read -r c1 c2 c3 <<<"$row"
    ok "o: cell $c1" add-text o1.pdf 1 72 $y "$c1" o1.pdf
    ok "o: cell $c2" add-text o1.pdf 1 250 $y "$c2" o1.pdf
    ok "o: cell $c3" add-text o1.pdf 1 400 $y "$c3" o1.pdf
    y=$((y - 20))
  done
  has "formats lists pdf>docx" "pdf>docx" formats
  for f in docx xlsx pptx rtf html txt; do ok "convert pdf>$f" convert o1.pdf o1.$f; done
  if grep -q "Hello World" o1.txt && grep -q "$(printf 'Banana\t12\t0.25')" o1.txt; then pass=$((pass + 1)); else : >out.log; bad "txt export has text and table rows"; fi
  if grep -q "Alice 123" o1.html && grep -q "{\\\\rtf1" o1.rtf; then pass=$((pass + 1)); else : >out.log; bad "html/rtf export"; fi
  rc "convert unknown target" 1 convert o1.pdf o1.xyz
  # Structural checks with python-docx/openpyxl/python-pptx when they are importable.
  PY=${EASYPDF_TEST_PYTHON:-python3}
  if "$PY" -I -c "import docx, openpyxl, pptx" 2>/dev/null; then
    "$PY" -I - o1.docx o1.xlsx o1.pptx >py.log 2>&1 <<'EOF' || true
import sys, docx, openpyxl, pptx
d = docx.Document(sys.argv[1])
assert any("Hello World" in p.text for p in d.paragraphs), "docx paragraph"
assert d.tables and [c.text for c in d.tables[0].rows[2].cells] == ["Banana", "12", "0.25"], "docx table"
ws = openpyxl.load_workbook(sys.argv[2]).worksheets[0]
rows = [[c for c in r if c is not None] for r in ws.iter_rows(values_only=True)]
assert ["Cherry", 100, 9.99] in rows, rows
s = pptx.Presentation(sys.argv[3]).slides[0]
assert any(sh.has_text_frame and "Hello World" in sh.text_frame.text for sh in s.shapes), "pptx text"
print("python checks ok")
EOF
    if grep -q "python checks ok" py.log; then pass=$((pass + 1)); else cp py.log out.log; bad "python-docx/openpyxl/python-pptx checks"; fi
  else
    echo "skip: python-docx/openpyxl/python-pptx not importable (set EASYPDF_TEST_PYTHON)"
  fi
  # (On Linux there is no Microsoft Office, so engine "ms" finds no program.)
  # Office -> PDF needs LibreOffice here (no Office on Linux).
  if command -v soffice >/dev/null || command -v libreoffice >/dev/null; then
    # LibreOffice's profile and output folder live in a private per-user cache folder.
    export XDG_CACHE_HOME="$T/xdg"
    has "convert docx>pdf with LibreOffice" "converted with LibreOffice" convert o1.docx o2.pdf
    if [ "$(stat -c %a "$T/xdg/easypdf-office")" = 700 ] && [ -d "$T/xdg/easypdf-office/profile" ] &&
       [ -z "$(ls -d "$T"/xdg/easypdf-office/job-* 2>/dev/null)" ]; then pass=$((pass + 1)); else
      ls -la "$T/xdg/easypdf-office" >out.log 2>&1; bad "office work folder is private, job folder removed"; fi
    mkdir -p "$T/xdg2/easypdf-office" && chmod 755 "$T/xdg2/easypdf-office"
    XDG_CACHE_HOME="$T/xdg2" has "office refuses a folder open to others" "is not a private folder" convert o1.docx bad.pdf
    mkdir -p "$T/xdg3" && ln -s "$T" "$T/xdg3/easypdf-office"
    XDG_CACHE_HOME="$T/xdg3" has "office refuses a linked folder" "is not a private folder" convert o1.docx bad.pdf
    XDG_CACHE_HOME="$T/none/deeper" has "office folder that cannot be made" "cannot create the folder" convert o1.docx bad.pdf
    has "docx>pdf text" "Hello World" text o2.pdf
    has "convert xlsx>pdf" "saved" convert o1.xlsx o3.pdf
    has "xlsx>pdf text" "Cherry" text o3.pdf
  else
    echo "skip: no LibreOffice for Office -> PDF"
  fi
  EASYPDF_OFFICE_ENGINE=ms "$B" convert o1.docx bad.pdf >out.log 2>&1 || true
  if grep -q "no program for this conversion" out.log; then pass=$((pass + 1)); else bad "office->pdf without a program explains"; fi
fi
if [ -d "$PLUG/xfa" ]; then
  export EASYPDF_PLUGIN_PATH="$PLUG"
  if [ -n "${EASYPDF_XFA_PDFIUM:-}" ] || [ -f "$PLUG/xfa/libpdfium.so" ]; then
    has "xfa engine present" "engine present" xfa-info xd.pdf
    ok "xfa-flatten dynamic" xfa-flatten xd2.pdf xf.pdf --dpi 100
    has "flattened has 1 page" "pages:     1" info xf.pdf
    has "flattened has no xfa" "xfa:       none" xfa-info xf.pdf
    ok "xfa-flatten static" xfa-flatten xs.pdf xf2.pdf --dpi 72
  else
    has "xfa engine missing reported" "engine missing" xfa-info xd.pdf
    rc "xfa-flatten without engine" 1 xfa-flatten xd.pdf bad.pdf
    echo "skip: no XFA engine (set EASYPDF_XFA_PDFIUM or run scripts/fetch-pdfium-xfa.sh $PLUG/xfa)"
  fi
fi

# protected seal (0.7): the clear part of a seal file, and whether its administrator is trusted
has "seal-info name" "seal:        Sample seal" seal-info "$SEAL/Sample seal.stamp"
has "seal-info validity" "until 2028-01-15" seal-info "$SEAL/Sample seal.stamp"
has "seal-info people" "authorised:  CN=Alice 123, O=Example" seal-info "$SEAL/Sample seal.stamp"
has "seal-info admin" "admin:       CN=Alice 123, O=Example" seal-info "$SEAL/Sample seal.stamp"
has "seal-info signature" "signature:   valid" seal-info "$SEAL/Sample seal.stamp"
has "seal-info trusted" "trusted:     yes" seal-info "$SEAL/Sample seal.stamp"
mkdir -p noadmins
has "seal-info untrusted" "trusted:     no" seal-info "$SEAL/Sample seal.stamp" --admins noadmins
rc "seal-info untrusted exit" 3 seal-info "$SEAL/Sample seal.stamp" --admins noadmins
if "$B" seal-info "$SEAL/Sample seal.stamp" | grep -qF "not checked"; then
  rc "seal-info trusted exit" 0 seal-info "$SEAL/Sample seal.stamp"
fi  # else: a plugin with key functions checks the fixture's signature (regenerate it with the real plugin)
cp "$SEAL/Sample seal.stamp" plain.stamp
printf 'x' >> plain.stamp
rc "seal-info damaged" 1 seal-info plain.stamp
rc "seal-info not a seal" 1 seal-info out.log

echo "cli_tests: $pass passed, $fails failed"
[ "$fails" = 0 ]
