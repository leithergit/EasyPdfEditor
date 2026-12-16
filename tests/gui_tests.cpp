// Drives the real PageView widget with synthetic mouse and keyboard input and
// checks what lands in the PDF. Runs headless (QT_QPA_PLATFORM=offscreen).
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QInputDialog>
#include <QPointer>
#include <memory>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include "../src/app/convertdialogs.h"
#include "../src/app/dialogs.h"
#include "../src/app/pageview.h"
#include "../src/app/sidebar.h"
#include "easypdf/structure.h"
#include "test_support.h"

namespace {

QApplication* g_app = nullptr;

struct Fixture {
  std::unique_ptr<Document> doc;
  PageView view;
  Fixture(std::unique_ptr<Document> d) : doc(std::move(d)) {
    view.resize(900, 1100);
    view.show();
    view.setDocument(doc.get());
    view.setZoom(1.0f);
    QTest::qWait(50);
  }
  QWidget* vp() { return view.viewport(); }
  QPoint at(int page, float x, float y) { return view.toViewport(page, PointF{x, y}).toPoint(); }
  void drag(int page, PointF a, PointF b, int steps = 8) {
    QPoint pa = at(page, a.x, a.y), pb = at(page, b.x, b.y);
    QTest::mousePress(vp(), Qt::LeftButton, {}, pa);
    for (int i = 1; i <= steps; ++i) {
      QPoint p = pa + (pb - pa) * i / steps;
      QMouseEvent mv(QEvent::MouseMove, p, vp()->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {});
      QApplication::sendEvent(vp(), &mv);
    }
    QTest::mouseRelease(vp(), Qt::LeftButton, {}, pb);
  }
  void click(int page, float x, float y) {
    QPoint p = at(page, x, y);
    QTest::mousePress(vp(), Qt::LeftButton, {}, p);
    QTest::mouseRelease(vp(), Qt::LeftButton, {}, p);
  }
};

// Answers the next modal QInputDialogs with the given values, in order.
void answerDialogs(QStringList answers) {
  auto* t = new QTimer;
  // The dialog last answered can still be the modal widget for a moment
  // after accept() (seen under Wine), so never answer the same one twice.
  auto last = std::make_shared<QPointer<QInputDialog>>();
  QObject::connect(t, &QTimer::timeout, [t, answers, last]() mutable {
    // activeModalWidget() is not always set (e.g. offscreen platform under
    // Wine), so fall back to any visible input dialog.
    auto* d = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
    if (!d)
      for (QWidget* w : QApplication::topLevelWidgets())
        if (auto* id = qobject_cast<QInputDialog*>(w); id && id->isVisible()) d = id;
    if (!d || d == last->data()) return;
    *last = d;
    QString a = answers.takeFirst();
    if (d->inputMode() == QInputDialog::IntInput)
      d->setIntValue(a.toInt());
    else
      d->setTextValue(a);
    d->accept();
    if (answers.isEmpty()) t->deleteLater();
  });
  t->start(20);
}

}  // namespace

TEST(gui_highlight_text_drag) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Highlight);
  QSignalSpy before(&f.view, &PageView::aboutToModify), after(&f.view, &PageView::modified);
  auto hits = f.doc->search("quick");
  CHECK(hits.size() == 1);
  RectF r = hits[0].rects[0];
  // Drag from the left of "quick" to the right of "brown".
  auto brown = f.doc->search("brown");
  RectF rb = brown[0].rects[0];
  f.drag(0, {r.left + 1, (r.top + r.bottom) / 2}, {rb.right - 1, (rb.top + rb.bottom) / 2});
  auto an = f.doc->annotations(0);
  CHECK(an.size() == 1);
  CHECK(!an.empty() && an[0].type == AnnotType::Highlight);
  CHECK(before.count() == 1);
  CHECK(after.count() == 1);
}

TEST(gui_select_and_copy_text) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Select);
  auto hits = f.doc->search("Hello");
  RectF r = hits[0].rects[0];
  auto w = f.doc->search("World");
  RectF rw = w[0].rects[0];
  f.drag(0, {r.left + 0.5f, (r.top + r.bottom) / 2}, {rw.right - 0.5f, (rw.top + rw.bottom) / 2});
  CHECK(f.view.hasSelection());
  QString sel = f.view.selectedText();
  CHECK(sel.contains("Hello"));
  CHECK(sel.contains("World"));
  CHECK(f.doc->annotations(0).empty());
}

TEST(gui_ink_rect_ellipse_eraser) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Ink);
  f.drag(0, {100, 400}, {300, 300}, 20);
  f.view.setTool(PageView::Tool::Rect);
  f.drag(0, {100, 250}, {250, 150});
  f.view.setTool(PageView::Tool::Ellipse);
  f.drag(0, {350, 250}, {500, 150});
  auto an = f.doc->annotations(0);
  CHECK(an.size() == 3);
  if (an.size() == 3) {
    CHECK(an[0].type == AnnotType::Ink);
    CHECK(an[1].type == AnnotType::Square);
    CHECK(an[2].type == AnnotType::Circle);
    CHECK(std::abs(an[1].rect.left - 100) < 4 && std::abs(an[1].rect.right - 250) < 4);
  }
  // Eraser: click on the rectangle's border removes it.
  f.view.setTool(PageView::Tool::Eraser);
  f.click(0, 100, 200);
  an = f.doc->annotations(0);
  CHECK(an.size() == 2);
  // Select tool: click the ellipse, press Delete.
  f.view.setTool(PageView::Tool::Select);
  f.click(0, 425, 250);
  CHECK(f.view.hasSelectedAnnotation());
  QTest::keyClick(f.vp(), Qt::Key_Delete);
  CHECK(f.doc->annotations(0).size() == 1);
}

TEST(gui_add_text_and_note_via_dialogs) {
  Fixture f(makeTextDoc(1));
  int objs = f.doc->pageObjectCount(0);
  f.view.setTool(PageView::Tool::Text);
  answerDialogs({"Added from GUI", "18"});
  f.click(0, 100, 500);
  CHECK(f.doc->pageObjectCount(0) == objs + 1);
  CHECK(QString::fromStdString(f.doc->pageText(0)).contains("Added from GUI"));
  f.view.setTool(PageView::Tool::Note);
  answerDialogs({"Please check this"});
  f.click(0, 500, 700);
  auto an = f.doc->annotations(0);
  CHECK(an.size() == 1);
  CHECK(!an.empty() && an[0].type == AnnotType::Text && an[0].contents == "Please check this");
}

TEST(gui_place_image) {
  Fixture f(makeTextDoc(1));
  QImage img(40, 20, QImage::Format_RGB32);
  img.fill(Qt::blue);
  QString path = QDir::temp().filePath("easypdf_gui_sig.png");
  CHECK(img.save(path));
  int objs = f.doc->pageObjectCount(0);
  f.view.setTool(PageView::Tool::Image);
  f.view.setPendingImage(path);
  f.drag(0, {300, 300}, {400, 250});
  CHECK(f.doc->pageObjectCount(0) == objs + 1);
  // The placed image is blue in the rendered page.
  Image page = f.doc->renderPage(0, 1.0f);
  const uint8_t* p = page.pixels.data() + size_t(792 - 290) * page.stride + 350 * 4;
  CHECK(p[0] > 200 && p[1] < 60 && p[2] < 60);  // BGRA
}

TEST(gui_form_typing) {
  Fixture f(makeFormDoc());
  f.view.setTool(PageView::Tool::Select);
  f.click(0, 150, 710);  // text field "name"
  QTest::keyClicks(f.vp(), "Alice 123");
  f.click(0, 107, 657);  // checkbox "agree"
  f.click(0, 400, 400);  // click elsewhere to commit
  std::string name, agree;
  for (auto& fi : f.doc->formFields()) {
    if (fi.name == "name") name = fi.value;
    if (fi.name == "agree") agree = fi.value;
  }
  CHECK(name == "Alice 123");
  CHECK(agree != "Off" && !agree.empty());
}

TEST(gui_squiggly_line_arrow) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Squiggly);
  RectF q = f.doc->search("quick")[0].rects[0];
  RectF b = f.doc->search("brown")[0].rects[0];
  f.drag(0, {q.left + 1, (q.top + q.bottom) / 2}, {b.right - 1, (b.top + b.bottom) / 2});
  auto an = f.doc->annotations(0);
  CHECK(an.size() == 1 && an[0].type == AnnotType::Squiggly);
  f.view.setTool(PageView::Tool::Line);
  f.drag(0, {100, 400}, {300, 400});
  f.view.setTool(PageView::Tool::Arrow);
  f.drag(0, {100, 300}, {300, 200});
  f.click(0, 400, 300);  // a click draws nothing
  an = f.doc->annotations(0);
  CHECK(an.size() == 3);
  if (an.size() == 3) {
    CHECK(an[1].rect.normalized().left < 102 && an[1].rect.normalized().right > 298);
    CHECK(an[2].rect.normalized().top > 298 && an[2].rect.normalized().bottom < 202);
  }
}

TEST(gui_measure_changes_nothing) {
  Fixture f(makeTextDoc(1));
  QSignalSpy mod(&f.view, &PageView::modified), msg(&f.view, &PageView::statusMessage);
  f.view.setTool(PageView::Tool::Measure);
  f.drag(0, {100, 400}, {400, 400});
  CHECK(std::abs(f.view.lastMeasurement() - 300) < 2);
  CHECK(mod.count() == 0);
  CHECK(f.doc->annotations(0).empty());
  CHECK(msg.count() == 1 && msg.last().at(0).toString().contains("mm"));
  QString l = PageView::measureLabel(72);
  CHECK(l.contains("72.0 pt") && l.contains("25.4 mm") && l.contains("1.00 in"));
}

TEST(gui_crop_drag_and_apply) {
  Fixture f(makeTextDoc(2));
  RectF got{};
  int calls = 0;
  QObject::connect(&f.view, &PageView::rectDrawn, [&](PageView::Tool t, int page, RectF r) {
    CHECK(t == PageView::Tool::Crop && page == 0);
    got = r;
    ++calls;
  });
  f.view.setTool(PageView::Tool::Crop);
  f.drag(0, {100, 700}, {500, 300});
  CHECK(calls == 1);
  CHECK(std::abs(got.left - 100) < 2 && std::abs(got.top - 700) < 2);
  CHECK(std::abs(got.right - 500) < 2 && std::abs(got.bottom - 300) < 2);
  CHECK(f.view.cropPages(0, got, false));
  CHECK(std::abs(f.doc->pageSize(0).width - 400) < 3);
  CHECK(std::abs(f.doc->pageSize(1).width - 612) < 1);
  CHECK(f.view.cropPages(0, got, true));
  CHECK(std::abs(f.doc->pageSize(1).height - 400) < 3);
  // The view lays out the new size.
  CHECK(std::abs(f.view.pageRectInViewport(0).width() - 400) < 4);
}

TEST(gui_redact_marks_and_apply) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Redact);
  f.drag(0, {60, 668}, {580, 640});
  CHECK(f.view.redactionCount() == 1);
  CHECK(f.doc->search("quick").size() == 1);  // marks change nothing yet
  QSignalSpy before(&f.view, &PageView::aboutToModify);
  int n = f.view.applyRedactions();
  CHECK(n >= 1);
  CHECK(before.count() == 1);
  CHECK(f.view.redactionCount() == 0);
  CHECK(f.doc->search("quick").empty());
  CHECK(f.doc->search("Hello").size() == 1);
  f.view.addRedactMark(0, {0, 10, 10, 0});
  f.view.clearRedactions();
  CHECK(f.view.redactionCount() == 0 && f.view.applyRedactions() == 0);
}

TEST(gui_edit_object_move_delete_text) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::EditObject);
  const int objs = f.doc->pageObjectCount(0);
  RectF h = f.doc->search("Hello")[0].rects[0];
  float cx = h.left + 2, cy = (h.top + h.bottom) / 2;
  f.click(0, cx, cy);
  CHECK(f.view.hasSelectedObject());
  RectF b0 = f.view.selectedObjectBounds();
  CHECK(b0.left <= cx && b0.right >= cx);
  f.drag(0, {cx, cy}, {cx + 50, cy - 100});
  RectF b1 = f.view.selectedObjectBounds();
  CHECK(std::abs(b1.left - b0.left - 50) < 2 && std::abs(b1.top - b0.top + 100) < 2);
  CHECK(f.doc->search("Hello")[0].rects[0].left > h.left + 45);
  QTest::keyClick(f.vp(), Qt::Key_Delete);
  CHECK(f.doc->pageObjectCount(0) == objs - 1);
  CHECK(f.doc->search("Hello").empty() && !f.view.hasSelectedObject());
  // Edit the text of the other line.
  RectF q = f.doc->search("quick")[0].rects[0];
  CHECK(f.view.selectObjectAt(0, {q.left, (q.top + q.bottom) / 2}));
  CHECK(f.view.setSelectedObjectText("The lazy dog"));
  CHECK(f.doc->search("quick").empty() && f.doc->search("lazy dog").size() == 1);
}

TEST(gui_textbox_stamp_link_formfield) {
  Fixture f(makeTextDoc(1));
  CHECK(f.view.addTextBox(0, {100, 500, 300, 450}, "Boxed text"));
  CHECK(f.view.addStamp(0, {400, 300}, "APPROVED"));
  CHECK(f.view.addLink(0, {72, 720, 300, 690}, "https://example.com"));
  CHECK(!f.view.addLink(0, {72, 720, 300, 690}, "  "));
  int link = 0, stamps = 0;
  for (const auto& a : f.doc->annotations(0)) {
    link += a.type == AnnotType::Link;
    stamps += a.type == AnnotType::Stamp;
  }
  CHECK(link == 1 && stamps == 2);  // the text box is a stamp that draws its text
  // FormField tool: a click emits a default-sized field rectangle.
  RectF got{};
  QObject::connect(&f.view, &PageView::rectDrawn, [&](PageView::Tool t, int, RectF r) {
    if (t == PageView::Tool::FormField) got = r;
  });
  f.view.setTool(PageView::Tool::FormField);
  f.click(0, 100, 400);
  CHECK(std::abs(got.left - 100) < 2 && std::abs(got.top - 400) < 2 && std::abs(got.width() - 150) < 2);
  if (hasStructureSupport()) {
    FieldSpec spec;
    spec.name = "email";
    spec.rect = got;
    auto d = applyTransform(*f.doc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
      return addFormField(in, pw, spec, out, e);
    });
    CHECK(d && d->formFields().size() == 1 && d->formFields()[0].name == "email");
  }
}

TEST(gui_night_mode_inverts_pages) {
  Image white;
  white.width = white.height = 2;
  white.stride = 8;
  white.pixels.assign(16, 255);
  QImage inv = PageView::toQImage(white, true);
  CHECK(inv.pixel(0, 0) == qRgb(0, 0, 0));
  CHECK(PageView::toQImage(white, false).pixel(1, 1) == qRgb(255, 255, 255));
  Fixture f(makeTextDoc(1));
  QPoint p = f.at(0, 300, 200);  // blank part of the page
  CHECK(qGray(f.vp()->grab().toImage().pixel(p)) > 200);
  f.view.setNightMode(true);
  CHECK(qGray(f.vp()->grab().toImage().pixel(p)) < 60);
  f.view.setNightMode(false);
  CHECK(qGray(f.vp()->grab().toImage().pixel(p)) > 200);
}

TEST(gui_facing_pages_layout) {
  Fixture f(makeTextDoc(3));
  QRect a = f.view.pageRectInViewport(0), b = f.view.pageRectInViewport(1);
  CHECK(b.top() > a.bottom());
  f.view.setFacingPages(true);
  a = f.view.pageRectInViewport(0);
  b = f.view.pageRectInViewport(1);
  QRect c = f.view.pageRectInViewport(2);
  CHECK(a.top() == b.top() && a.right() < b.left());
  CHECK(c.top() > a.bottom() && c.left() == a.left());
  f.view.setFacingPages(false);
  CHECK(f.view.pageRectInViewport(1).top() > f.view.pageRectInViewport(0).bottom());
}

TEST(gui_sidebar_bookmark_editing) {
  auto doc = makeTextDoc(3);
  Sidebar sb;
  sb.setDocument(doc.get());
  QSignalSpy edited(&sb, &Sidebar::outlineEdited);
  sb.addBookmark("Intro", 0);
  sb.addBookmark("Details", 2);
  auto items = sb.outlineItems();
  CHECK(items.size() == 2 && items[1].title == "Details" && items[1].page == 2);
  sb.renameBookmark(sb.bookmarkTree()->topLevelItem(0), "Start");
  sb.deleteBookmark(sb.bookmarkTree()->topLevelItem(1));
  items = sb.outlineItems();
  CHECK(edited.count() == 4);
  // The window applies these in place (one per edit, paths from the top level).
  auto edits = sb.takeBookmarkEdits();
  CHECK(edits.size() == 4);
  if (edits.size() == 4) {
    CHECK(edits[0].op == OutlineEdit::Op::Insert && edits[0].path == std::vector<int>{0} &&
          edits[0].title == "Intro" && edits[0].page == 0);
    CHECK(edits[1].op == OutlineEdit::Op::Insert && edits[1].path == std::vector<int>{1} && edits[1].page == 2);
    CHECK(edits[2].op == OutlineEdit::Op::Rename && edits[2].path == std::vector<int>{0} &&
          edits[2].title == "Start");
    CHECK(edits[3].op == OutlineEdit::Op::Remove && edits[3].path == std::vector<int>{1});
  }
  CHECK(sb.takeBookmarkEdits().empty());
  const auto applied = edits;
  // A child bookmark records its full path.
  QTreeWidgetItem* child = new QTreeWidgetItem(sb.bookmarkTree()->topLevelItem(0), {"Child"});
  sb.addBookmark("Second child", 1, child);
  edits = sb.takeBookmarkEdits();
  CHECK(edits.size() == 1 && edits[0].path == (std::vector<int>{0, 1}));
  delete sb.bookmarkTree()->topLevelItem(0)->takeChild(1);
  delete child;
  CHECK(items.size() == 1 && items[0].title == "Start" && items[0].page == 0);
  if (hasStructureSupport()) {  // the same chain MainWindow::writeBookmarks runs
    auto d = applyTransform(*doc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
      Bytes cur = in, next;
      for (const auto& ed : applied) {
        if (!editOutline(cur, pw, ed, &next, e)) return false;
        cur.swap(next);
      }
      *out = std::move(cur);
      return true;
    });
    CHECK(d && d->outline().size() == 1 && d->outline()[0].title == "Start" &&
          d->outline()[0].page == 0);
    if (d) {
      sb.setDocument(d.get());
      CHECK(sb.outlineItems().size() == 1);
      sb.setDocument(nullptr);
    }
  }
  sb.setDocument(nullptr);
}

// Find bar: after the document is replaced (undo, transforms) the same query searches again.
TEST(gui_search_state_reset_with_document) {
  auto a = makeTextDoc(2);
  TextSearch s;
  CHECK(s.step(*a, "quick", true, 1) == 1);  // starts on the current page
  CHECK(s.step(*a, "quick", true, 1) == 0);  // then cycles
  CHECK(s.step(*a, "quick", false, 1) == 1);
  auto b = makeTextDoc(3);
  s.reset();  // what MainWindow::setDocument does
  CHECK(s.step(*b, "quick", true, 0) == 0 && s.hits.size() == 3);
  CHECK(s.step(*b, "no such words", true, 0) == -1);
}

// Attachments: a duplicate name changes nothing (no undo step, no "modified").
TEST(gui_sidebar_attachment_duplicate_name) {
  auto doc = makeTextDoc(1);
  Sidebar sb;
  sb.setDocument(doc.get());
  QSignalSpy before(&sb, &Sidebar::aboutToModify), after(&sb, &Sidebar::modified);
  CHECK(sb.addAttachment("notes.txt", "hello"));
  CHECK(before.count() == 1 && after.count() == 1);
  CHECK(!sb.addAttachment("notes.txt", "again"));
  CHECK(!sb.addAttachment(QString(), "x"));
  CHECK(before.count() == 1 && after.count() == 1 && doc->attachments().size() == 1);
  CHECK(sb.freeAttachmentName("notes.txt") == "notes (2).txt");
  CHECK(sb.freeAttachmentName("other.txt") == "other.txt");
  CHECK(sb.addAttachment(sb.freeAttachmentName("notes.txt"), "again"));
  CHECK(sb.freeAttachmentName("notes.txt") == "notes (3).txt");
  CHECK(sb.freeAttachmentName("README") == "README");
  CHECK(doc->attachments().size() == 2 && before.count() == 2 && after.count() == 2);
  sb.setDocument(nullptr);
}

// Search & Redact cancelled: exactly the marks of that search go, earlier marks stay.
TEST(gui_search_redact_cancel_keeps_other_marks) {
  Fixture f(makeTextDoc(2));
  auto hits = f.doc->search("quick");
  CHECK(hits.size() == 2);
  f.view.addRedactMark(0, {60, 668, 580, 640});
  f.view.addRedactMark(0, hits[0].rects[0]);  // the user also marked one of the words
  f.view.addRedactMarks(hits);
  CHECK(f.view.redactionCount() == 2 + 2);
  f.view.removeRedactMarks(hits);
  CHECK(f.view.redactionCount() == 2);
  f.view.removeRedactMarks(hits);  // the user's own mark of that word goes only now
  CHECK(f.view.redactionCount() == 1);
  f.view.clearRedactions();
}

// Removing form fields keeps their filled-in values: the pages are flattened first.
TEST(gui_sanitize_flattens_form_fields_first) {
  auto doc = makeFormDoc();
  CHECK(doc->setFormFieldValue("name", "Alice 123"));
  CHECK(doc->addNote(0, {400, 400}, "a comment"));
  Bytes in = doc->saveToMemory(), flat, flatNoComments;
  std::string err;
  CHECK(flattenFormPages(in, {}, false, &flat, &err));
  auto f = Document::openMemory(flat);
  CHECK(f && f->formFields().empty() && f->annotations(0).empty());
  CHECK(f && QString::fromStdString(f->pageText(0)).contains("Alice 123"));
  CHECK(flattenFormPages(in, {}, true, &flatNoComments, &err));
  auto g = Document::openMemory(flatNoComments);
  CHECK(g && g->annotations(0).empty() && QString::fromStdString(g->pageText(0)).contains("Alice 123"));
  // A page without fields is left alone.
  auto plain = makeTextDoc(1);
  CHECK(plain->addNote(0, {400, 400}, "keep me"));
  Bytes pin = plain->saveToMemory(), pout;
  CHECK(flattenFormPages(pin, {}, true, &pout, &err));
  auto p = Document::openMemory(pout);
  CHECK(p && p->annotations(0).size() == 1);
  if (hasStructureSupport()) {
    SanitizeOptions o;
    o.formFields = true;
    Bytes out;
    CHECK(sanitize(flat, {}, o, &out, nullptr, &err));
    auto s = Document::openMemory(out);
    CHECK(s && s->formFields().empty() && QString::fromStdString(s->pageText(0)).contains("Alice 123"));
    CHECK(sanitize(in, {}, o, &out, nullptr, &err));  // without flattening the value is lost
    auto lost = Document::openMemory(out);
    CHECK(lost && !QString::fromStdString(lost->pageText(0)).contains("Alice 123"));
  }
}

// Tags panel: loads when shown; an untagged document needs no walk over its pages.
TEST(gui_sidebar_tags_panel) {
  auto doc = makeTextDoc(2);
  Sidebar sb;
  sb.setDocument(doc.get());
  auto* tags = qobject_cast<QTreeWidget*>(sb.widget(3));
  CHECK(tags);
  if (!tags) return;
  sb.setCurrentWidget(tags);
  CHECK(!doc->isTagged() && tags->topLevelItemCount() == 1 && tags->topLevelItem(0)->childCount() == 0);
  if (hasStructureSupport()) {
    auto d = applyTransform(*doc, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
      return autotag(in, pw, AutotagOptions{}, out, nullptr, e);
    });
    CHECK(d && d->isTagged());
    if (d) {
      sb.setDocument(d.get());  // panel is showing: refreshed at once
      CHECK(tags->topLevelItemCount() >= 1 && tags->topLevelItem(0)->text(0).startsWith("Document"));
      sb.setDocument(nullptr);
    }
  }
  sb.setDocument(nullptr);
}

TEST(gui_xfa_notice) {
  auto plain = makeTextDoc(1);
  CHECK(xfaNotice(*plain).isEmpty());
  // A dynamic XFA form (NeedsRendering + XDP stream, no AcroForm fields).
  const std::string xdp =
      "<xdp:xdp xmlns:xdp=\"http://ns.adobe.com/xdp/\"><template xmlns=\"http://www.xfa.org/schema/xfa-template/3.3/\">"
      "<subform name=\"form1\"><field name=\"Name\"/></subform></template></xdp:xdp>";
  const std::string pdf = buildPdf({"<</Type/Catalog/Pages 2 0 R/AcroForm 4 0 R/NeedsRendering true>>",
                                    "<</Type/Pages/Kids[3 0 R]/Count 1>>",
                                    "<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]>>",
                                    "<</Fields[]/XFA 5 0 R>>",
                                    "<</Length " + std::to_string(xdp.size()) + ">>stream\n" + xdp + "\nendstream"});
  auto d = Document::openMemory(std::vector<uint8_t>(pdf.begin(), pdf.end()));
  CHECK(d);
  if (d) CHECK(xfaNotice(*d).contains("dynamic XFA"));
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  g_app = &app;
  initLibrary();
  int rc = runAllTests();
  shutdownLibrary();
  return rc;
}
