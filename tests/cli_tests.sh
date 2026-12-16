#!/usr/bin/env bash
# End-to-end tests for easypdf-cli.  usage: tests/cli_tests.sh BUILD_DIR
# Builds its own test documents with the CLI, works in a temp dir and removes it afterwards.
set -eu

[ $# -ge 1 ] || { echo "usage: $0 BUILD_DIR" >&2; exit 2; }
B="$(cd "$1" && pwd)/easypdf-cli"
SIGNDATA="$(cd "$(dirname "$0")" && pwd)/data/sign"
[ -x "$B" ] || { echo "no easypdf-cli in $1" >&2; exit 2; }
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cd "$T"

pass=0
fails=0
bad() { echo "FAIL: $1"; [ -s out.log ] && sed 's/^/    /' out.log | head -20; fails=$((fails + 1)); }

# ok DESC ARGS...         easypdf-cli ARGS must exit 0
ok() { local d=$1; shift; if "$B" "$@" >out.log 2>&1; then pass=$((pass + 1)); else bad "$d"; fi; }
# rc DESC CODE ARGS...    easypdf-cli ARGS must exit with CODE
rc() {
  local d=$1 want=$2 got=0; shift 2
  "$B" "$@" >out.log 2>&1 || got=$?
  if [ "$got" = "$want" ]; then pass=$((pass + 1)); else bad "$d (exit $got, want $want)"; fi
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
has "move-object bounds" "[83.056,735.056" objects o2.pdf 1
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

echo "cli_tests: $pass passed, $fails failed"
[ "$fails" = 0 ]
