// Drives the real PageView widget with synthetic mouse and keyboard input and
// checks what lands in the PDF. Runs headless (QT_QPA_PLATFORM=offscreen).
#include <QAction>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QLineEdit>
#include <QMenu>
#include <QListWidget>
#include <QToolButton>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QTabBar>
#include <atomic>
#include <memory>
#include <thread>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTest>
#include <QTemporaryDir>
#include <QTimer>
#include <map>

#include "../src/app/convertdialogs.h"
#include "../src/app/dialogs.h"
#include "../src/app/instance.h"
#include "../src/app/mainwindow.h"
#include "../src/app/pageview.h"
#include "../src/app/propertypanel.h"
#include "easypdf/annotprops.h"
#include "../src/app/sidebar.h"
#include "easypdf/signature.h"
#include "easypdf/structure.h"
#include "test_support.h"

#ifdef Q_OS_LINUX
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstddef>
#include <cstring>
#endif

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

// Presses `button` on the next message boxes, one press per box; *count says how many were
// answered. Stops after `times` boxes.
void answerMessageBoxes(QMessageBox::StandardButton button, int times = 1,
                        std::shared_ptr<int> count = std::make_shared<int>(0)) {
  auto* t = new QTimer;
  auto last = std::make_shared<QPointer<QMessageBox>>();
  QObject::connect(t, &QTimer::timeout, [t, button, times, count, last] {
    QMessageBox* box = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets())
      if (auto* b = qobject_cast<QMessageBox*>(w); b && b->isVisible()) box = b;
    if (!box || box == last->data() || !box->button(button)) return;
    *last = box;
    ++*count;
    if (*count >= times) {  // stop now: deleteLater waits for the outer event loop
      t->stop();
      t->deleteLater();
    }
    box->button(button)->click();
  });
  t->start(20);
}

// Answers the next file dialog with `path`.
void answerFileDialog(const QString& path) {
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, path] {
    for (QWidget* w : QApplication::topLevelWidgets())
      if (auto* d = qobject_cast<QFileDialog*>(w)) {
        t->stop();
        t->deleteLater();
        d->setDirectory(QFileInfo(path).absolutePath());
        if (auto* name = d->findChild<QLineEdit*>("fileNameEdit")) name->setText(QFileInfo(path).fileName());
        static_cast<QDialog*>(d)->accept();  // protected in QFileDialog, public in QDialog
        return;
      }
  });
  t->start(20);
}

// Real files for the window to open: "<dir>/<name>.pdf" with `pages` text pages each.
QString writeDoc(const QDir& dir, const QString& name, int pages = 2) {
  const QString path = dir.filePath(name + ".pdf");
  auto d = makeTextDoc(pages);
  d->save(path.toStdString(), false);
  return path;
}

QAction* findAction(QWidget& w, const QString& text) {
  for (QAction* a : w.findChildren<QAction*>())
    if (a->text() == text) return a;
  return nullptr;
}

QString tabsDir() {
  QDir d(QDir::temp().filePath("easypdf_gui_tabs"));
  d.mkpath(".");
  return d.path();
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
  // A note asks nothing (0.5): it is placed, selected, and its text is typed in the panel.
  f.view.setTool(PageView::Tool::Note);
  QSignalSpy placed(&f.view, &PageView::annotationSelected);
  f.click(0, 500, 700);
  auto an = f.doc->annotations(0);
  CHECK(an.size() == 1);
  CHECK(!an.empty() && an[0].type == AnnotType::Text && an[0].contents.empty());
  CHECK(!an.empty() && f.view.selectedAnnotIndex() == an[0].index && f.view.selectedAnnotPage() == 0);
  CHECK(placed.count() == 1 && placed.count() && placed.last()[2].toBool());
  CHECK(!QApplication::activeModalWidget());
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

// "Save attachment as" over the PDF the document streams from: the document keeps reading
// its pages (the file is replaced, not rewritten under it).
TEST(gui_sidebar_save_attachment_over_open_pdf) {
  const QString path = QDir(tabsDir()).filePath("att_self.pdf");
  {
    auto src = makeTextDoc(20);  // over 4 KB: read past the block cache below
    CHECK(src->addAttachment("notes.txt", {'H', 'e', 'l', 'l', 'o'}));
    CHECK(src->save(path.toStdString()));
  }
  QByteArray original;
  {
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly));
    original = f.readAll();
  }
  qputenv("EASYPDF_STREAM_MIN_MB", "0");
  auto doc = Document::open(path.toStdString());
  qunsetenv("EASYPDF_STREAM_MIN_MB");
  CHECK(doc && doc->isStreamed() && doc->attachments().size() == 1);
  if (!doc) return;
  doc->closePages();
  Sidebar sb;
  sb.setDocument(doc.get());
  QListWidget* files = nullptr;
  for (auto* l : sb.findChildren<QListWidget*>())
    if (l->count() == 1 && l->item(0)->text().contains("notes.txt")) files = l;
  QToolButton* save = nullptr;
  for (auto* b : sb.findChildren<QToolButton*>())
    if (b->toolTip() == "Save attachment as...") save = b;
  CHECK(files && save);
  if (!files || !save) return;
  files->setCurrentRow(0);
  // The file dialog gets the PDF's own name; its "replace?" question gets Yes.
  QTimer answer;
  bool named = false;
  QObject::connect(&answer, &QTimer::timeout, [&] {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      if (auto* b = qobject_cast<QMessageBox*>(w); b && b->isVisible() && b->button(QMessageBox::Yes))
        return b->button(QMessageBox::Yes)->click();
      if (auto* d = qobject_cast<QFileDialog*>(w); d && d->isVisible() && !named) {
        named = true;
        d->setDirectory(QFileInfo(path).absolutePath());
        if (auto* name = d->findChild<QLineEdit*>("fileNameEdit")) name->setText(QFileInfo(path).fileName());
        // Queued: accept() asks "replace?" in a nested loop, which this timer must answer.
        QMetaObject::invokeMethod(d, [d] { static_cast<QDialog*>(d)->accept(); }, Qt::QueuedConnection);
        return;
      }
    }
  });
  answer.start(20);
  save->click();
  answer.stop();
  QFile f(path);
  CHECK(f.open(QIODevice::ReadOnly) && f.readAll() == "Hello");
  CHECK(doc->pageCount() == 20 && doc->pageText(2).find("Hello World page 3") != std::string::npos);
  // Every byte of the file it was opened from is still there (an incremental save needs them).
  const std::vector<uint8_t> src = doc->sourceBytes();
  CHECK(QByteArray(reinterpret_cast<const char*>(src.data()), qsizetype(src.size())) == original);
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

// Bookmarks load one level at a time: children appear when their parent is expanded, and
// outlineItems() reads the whole tree first.
TEST(gui_sidebar_lazy_bookmarks) {
  if (!hasStructureSupport()) return;
  auto base = makeTextDoc(3);
  auto withOutline = [&](const std::vector<OutlineItem>& items) {
    return applyTransform(*base, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
      return writeOutline(in, pw, items, out, e);
    });
  };
  OutlineItem grandchild{"Section 1.1.1", 2, -1, {}};
  OutlineItem first{"Chapter 1", 0, -1, {{"Section 1.1", 1, -1, {grandchild}}, {"Section 1.2", 2, -1, {}}}};
  std::vector<OutlineItem> many{first};
  for (int i = 2; i <= 40; ++i) many.push_back({"Chapter " + std::to_string(i), i % 3, -1, {}});
  auto d = withOutline(many);
  CHECK(d);
  if (!d) return;
  Sidebar sb;
  sb.setDocument(d.get());
  QTreeWidget* tree = sb.bookmarkTree();
  CHECK(tree->topLevelItemCount() == 40);  // a long top level is not opened by itself
  QTreeWidgetItem* ch1 = tree->topLevelItem(0);
  CHECK(ch1->childCount() == 0 && ch1->childIndicatorPolicy() == QTreeWidgetItem::ShowIndicator);
  CHECK(tree->topLevelItem(1)->childIndicatorPolicy() != QTreeWidgetItem::ShowIndicator);
  ch1->setExpanded(true);
  CHECK(ch1->childCount() == 2 && ch1->child(1)->text(0) == "Section 1.2");
  CHECK(ch1->child(0)->childCount() == 0);  // the third level waits for its own expansion
  ch1->setExpanded(false);
  ch1->setExpanded(true);
  CHECK(ch1->childCount() == 2);  // read once
  // Editing a loaded level records the document's path.
  sb.renameBookmark(ch1->child(1), "Part 1.2");
  auto edits = sb.takeBookmarkEdits();
  CHECK(edits.size() == 1 && edits[0].path == (std::vector<int>{0, 1}));
  auto items = sb.outlineItems();  // everything, unexpanded levels included
  CHECK(items.size() == 40 && items[0].children.size() == 2 &&
        items[0].children[0].children.size() == 1 &&
        items[0].children[0].children[0].title == "Section 1.1.1" &&
        items[0].children[0].children[0].page == 2 && items[0].children[1].title == "Part 1.2");
  // A short top level opens its first level, as before.
  auto s = withOutline({first, {"Chapter 2", 1, -1, {}}});
  CHECK(s);
  if (s) {
    sb.setDocument(s.get());
    tree = sb.bookmarkTree();
    CHECK(tree->topLevelItemCount() == 2 && tree->topLevelItem(0)->isExpanded() &&
          tree->topLevelItem(0)->childCount() == 2 && tree->topLevelItem(0)->child(0)->childCount() == 0);
  }
  sb.setDocument(nullptr);
}

// Comments: listed when the tab shows, in page order; one page is updated after an edit, and
// pages the scan loaded are released again.
TEST(gui_sidebar_comments_on_demand) {
  auto doc = makeTextDoc(4);
  CHECK(doc->addNote(2, {300, 300}, "third page"));
  CHECK(doc->addNote(0, {300, 300}, "first page"));
  doc->closePages();
  Sidebar sb;
  sb.setDocument(doc.get());
  auto* list = qobject_cast<QTreeWidget*>(sb.widget(2));
  CHECK(list && list->topLevelItemCount() == 0 && sb.commentsPending());
  if (!list) return;
  auto pagesShown = [&] {
    QStringList p;
    for (int i = 0; i < list->topLevelItemCount(); ++i) p << list->topLevelItem(i)->text(0);
    return p.join(',');
  };
  sb.setCurrentWidget(list);
  CHECK(QTest::qWaitFor([&] { return !sb.commentsPending(); }, 5000));
  CHECK(pagesShown() == "1,3" && list->topLevelItem(1)->text(2) == "third page");
  CHECK(doc->loadedPageCount() == 0);  // the scan kept nothing loaded
  CHECK(doc->addNote(1, {300, 300}, "second page"));
  sb.refreshComments(1);  // what the window does after an edit on page 2
  CHECK(pagesShown() == "1,2,3" && list->topLevelItem(1)->text(2) == "second page");
  // Hidden: only noted, brought up to date when shown again.
  sb.setCurrentIndex(0);
  CHECK(doc->addNote(3, {300, 300}, "last page"));
  CHECK(doc->addNote(0, {200, 200}, "another"));
  sb.refreshComments(3);
  sb.refreshComments(0);
  CHECK(pagesShown() == "1,2,3" && sb.commentsPending());
  sb.setCurrentWidget(list);
  CHECK(!sb.commentsPending() && pagesShown() == "1,1,2,3,4");
  sb.setDocument(nullptr);
}

// Thumbnails: only rows near the view are rendered, at most 200 are kept, and none while the
// Pages tab is hidden. Far rows share one placeholder icon.
TEST(gui_sidebar_thumbnails_near_view) {
  auto doc = makeTextDoc(260);
  doc->closePages();
  Sidebar sb;
  sb.setDocument(doc.get());
  sb.resize(220, 600);
  sb.setCurrentIndex(1);  // Bookmarks: thumbnails wait
  sb.show();
  QTest::qWait(150);
  CHECK(sb.renderedThumbnailCount() == 0);
  auto* list = qobject_cast<QListWidget*>(sb.widget(0));
  CHECK(list && list->count() == 260);
  if (!list) return;
  auto settle = [&] {  // the debounce, then until no more rows get rendered
    QTest::qWait(50);
    for (int n = -1; n != sb.renderedThumbnailCount();) {
      n = sb.renderedThumbnailCount();
      QTest::qWait(30);
    }
  };
  sb.setCurrentIndex(0);
  settle();
  const int near = sb.renderedThumbnailCount();
  CHECK(near > 0 && near < 30);
  CHECK(doc->loadedPageCount() == 0);  // rendered pages were released
  const qint64 placeholder = list->item(200)->icon().cacheKey();
  CHECK(list->item(150)->icon().cacheKey() == placeholder && list->item(0)->icon().cacheKey() != placeholder);
  sb.setCurrentPage(230);
  settle();
  CHECK(list->item(230)->icon().cacheKey() != placeholder);
  for (int p = 0; p < 260; p += 16) {  // scroll through everything
    sb.setCurrentPage(p);
    settle();
  }
  CHECK(sb.renderedThumbnailCount() <= 200 && sb.renderedThumbnailCount() > near);
  CHECK(list->item(0)->icon().cacheKey() == list->item(1)->icon().cacheKey());  // dropped again
  sb.setNightMode(true);  // re-rendered near the view
  const qint64 before = list->item(256)->icon().cacheKey();
  settle();
  CHECK(list->item(256)->icon().cacheKey() != before);
  sb.setDocument(nullptr);
}

// ---------------------------------------------------------------- tabs (MainWindow)
// Three documents, one tab each; switching shows each one's own view, sidebar and title.
TEST(gui_tabs_open_three_and_switch) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "tab_a", 1), b = writeDoc(dir, "tab_b", 2), c = writeDoc(dir, "tab_c", 3);
  MainWindow w;
  w.resize(1000, 800);
  w.show();
  CHECK(w.tabCount() == 0 && !w.currentDoc() && w.windowTitle() == "EasyPdf Editor");
  auto* bar = w.findChild<QTabBar*>("docTabs");
  CHECK(bar && !bar->isVisible());  // no tab bar without documents
  w.openFiles({a});
  CHECK(w.tabCount() == 1 && bar && !bar->isVisible());  // nor with one
  w.openFiles({b, c});
  QTest::qWait(50);
  CHECK(w.tabCount() == 3 && w.currentIndex() == 2 && bar && bar->isVisible());
  CHECK(w.currentDoc() && w.currentDoc()->pageCount() == 3);
  CHECK(w.windowTitle().startsWith("tab_c.pdf"));
  CHECK(bar && bar->tabText(0) == "tab_a.pdf" && bar->tabToolTip(1) == QDir::toNativeSeparators(b));
  w.setCurrentIndex(0);
  QTest::qWait(50);
  CHECK(w.currentTab() == w.tabAt(0) && w.currentDoc()->pageCount() == 1);
  CHECK(w.tabAt(0)->view->isVisible() && !w.tabAt(2)->view->isVisible());
  CHECK(w.windowTitle().startsWith("tab_a.pdf"));
  // Each tab keeps its own view; a hidden one keeps only the pages it showed.
  CHECK(w.tabAt(0)->view != w.tabAt(1)->view && w.tabAt(1)->view != w.tabAt(2)->view);
  CHECK(w.tabAt(2)->view->cachedPages() <= 2);
  // Ctrl+Tab / Ctrl+Shift+Tab and Ctrl+PgDown / Ctrl+PgUp. Shortcuts need an active window;
  // where the platform gives none (offscreen under Wine) the action with that shortcut runs.
  w.activateWindow();
  const bool active = QTest::qWaitForWindowActive(&w, 500);
  auto press = [&](Qt::Key key, Qt::KeyboardModifiers mods) {
    if (active) {
      QTest::keyClick(&w, key, mods);
      return;
    }
    const QKeySequence seq(QKeyCombination(mods, key));
    for (QAction* a : w.findChildren<QAction*>())
      if (a->isEnabled() && a->shortcuts().contains(seq)) return a->trigger();
  };
  press(Qt::Key_Tab, Qt::ControlModifier);
  CHECK(w.currentIndex() == 1);
  press(Qt::Key_PageDown, Qt::ControlModifier);
  CHECK(w.currentIndex() == 2);
  press(Qt::Key_PageDown, Qt::ControlModifier);  // wraps around
  CHECK(w.currentIndex() == 0);
  press(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
  CHECK(w.currentIndex() == 2);
  press(Qt::Key_PageUp, Qt::ControlModifier);
  CHECK(w.currentIndex() == 1 && w.currentDoc()->pageCount() == 2);
  // Tabs can be reordered; the mapping follows.
  if (bar) bar->moveTab(0, 2);
  CHECK(w.tabAt(2)->path == a && w.currentTab()->path == b);
  // A middle click closes a tab (unmodified: no question).
  if (bar) QTest::mouseClick(bar, Qt::MiddleButton, {}, bar->tabRect(2).center());
  CHECK(w.tabCount() == 2 && w.currentTab()->path == b);
}

// Opening a file that is already open shows its tab instead of a second copy.
TEST(gui_tabs_reopen_switches_to_tab) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "re_a"), b = writeDoc(dir, "re_b");
  MainWindow w;
  w.show();
  w.openFiles({a, b});
  CHECK(w.tabCount() == 2 && w.currentIndex() == 1);
  CHECK(w.openFile(dir.path() + "/./re_a.pdf"));  // another spelling of the same file
  CHECK(w.tabCount() == 2 && w.currentIndex() == 0);
  w.openFiles({b, a, b});
  CHECK(w.tabCount() == 2 && w.currentIndex() == 1);
}

// An edit in one tab: its own undo history and modified mark; the other tab is untouched.
TEST(gui_tabs_undo_isolation_and_action_state) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "un_a"), b = writeDoc(dir, "un_b");
  MainWindow w;
  w.show();
  QAction* undo = findAction(w, "&Undo");
  QAction* save = findAction(w, "&Save");
  QAction* next = findAction(w, "Show &Next Tab");
  CHECK(undo && save && next);
  if (!undo || !save || !next) return;
  CHECK(!save->isEnabled() && !undo->isEnabled() && !next->isEnabled());  // empty window
  w.openFiles({a});
  CHECK(save->isEnabled() && !undo->isEnabled() && !next->isEnabled());
  w.openFiles({b});
  CHECK(next->isEnabled());
  w.setCurrentIndex(0);
  DocumentTab* ta = w.tabAt(0);
  DocumentTab* tb = w.tabAt(1);
  CHECK(ta->view->addStamp(0, {300, 400}, "APPROVED"));
  CHECK(ta->dirty && ta->history.canUndo() && ta->doc->annotations(0).size() == 1);
  CHECK(!tb->dirty && !tb->history.canUndo());
  CHECK(undo->isEnabled());
  auto* bar = w.findChild<QTabBar*>("docTabs");
  CHECK(bar && bar->tabText(0).startsWith(QString::fromUtf8("\u2022 ")) && bar->tabText(1) == "un_b.pdf");
  CHECK(w.windowTitle().startsWith("un_a.pdf *"));
  w.setCurrentIndex(1);
  CHECK(!undo->isEnabled() && w.windowTitle() == "un_b.pdf - EasyPdf Editor");
  undo->trigger();  // disabled: nothing happens
  CHECK(ta->doc->annotations(0).size() == 1 && tb->doc->annotations(0).empty());
  // Edit b too, then undo in a: only a's stamp goes.
  CHECK(tb->view->addStamp(0, {200, 300}, "DRAFT"));
  w.setCurrentIndex(0);
  CHECK(undo->isEnabled());
  undo->trigger();
  CHECK(w.currentDoc()->annotations(0).empty() && !w.currentTab()->history.canUndo());
  CHECK(tb->doc->annotations(0).size() == 1 && tb->history.canUndo());
  // Closing the last tab leaves the empty window with every document action off.
  w.setCurrentIndex(1);
  answerMessageBoxes(QMessageBox::Discard, 2);
  CHECK(w.closeTab(1) && w.closeTab(0));
  CHECK(w.tabCount() == 0 && !w.currentDoc() && !save->isEnabled() && !undo->isEnabled());
  CHECK(w.windowTitle() == "EasyPdf Editor");
  w.openFiles({b});  // the window still works afterwards
  CHECK(w.tabCount() == 1 && w.currentDoc() && w.currentDoc()->annotations(0).empty());
}

// Closing a modified tab asks first: Cancel keeps it, Don't Save drops the edit, Save writes it.
TEST(gui_tabs_close_modified_asks) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "cl_a"), b = writeDoc(dir, "cl_b");
  MainWindow w;
  w.show();
  w.openFiles({a, b});
  CHECK(w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED"));
  CHECK(w.tabAt(1)->view->addStamp(0, {300, 400}, "DRAFT"));
  auto asked = std::make_shared<int>(0);
  answerMessageBoxes(QMessageBox::Cancel, 1, asked);
  CHECK(!w.closeTab(0));
  CHECK(*asked == 1 && w.tabCount() == 2 && w.currentIndex() == 0);  // shown while asking
  answerMessageBoxes(QMessageBox::Discard);
  CHECK(w.closeTab(0));
  CHECK(w.tabCount() == 1 && w.currentTab()->path == b);
  answerMessageBoxes(QMessageBox::Save);
  CHECK(w.closeTab(0));
  CHECK(w.tabCount() == 0);
  auto da = Document::open(a.toStdString()), db = Document::open(b.toStdString());
  CHECK(da && da->annotations(0).empty());       // not saved
  CHECK(db && db->annotations(0).size() == 1);   // saved
}

// Closing a tab while a form field has focus: closing the document's pages repaints the field,
// which must not reach the tab's view (deleted first).
TEST(gui_tabs_close_with_focused_field) {
  QDir dir(tabsDir());
  const QString form = dir.filePath("cl_form.pdf");
  CHECK(makeFormDoc()->save(form.toStdString()));
  const QString other = writeDoc(dir, "cl_other");
  MainWindow w;
  w.resize(900, 700);
  w.show();
  w.openFiles({other, form});
  QTest::qWait(50);
  CHECK(w.tabCount() == 2 && w.currentIndex() == 1);
  PageView* v = w.currentTab()->view;
  const QPoint p = v->toViewport(0, PointF{150, 710}).toPoint();  // text field "name"
  QTest::mousePress(v->viewport(), Qt::LeftButton, {}, p);
  QTest::mouseRelease(v->viewport(), Qt::LeftButton, {}, p);
  int repaints = 0;
  w.currentDoc()->onFormInvalidate = [&](int) { ++repaints; };
  w.currentDoc()->releasePage(0);  // as the page cache does: the field loses focus
  CHECK(repaints > 0);
  w.currentDoc()->onFormInvalidate = [v](int page) { v->invalidatePage(page); };
  QTest::mousePress(v->viewport(), Qt::LeftButton, {}, p);  // focus it again
  QTest::mouseRelease(v->viewport(), Qt::LeftButton, {}, p);
  w.currentTab()->dirty = false;  // nothing typed: no question
  CHECK(w.closeTab(1));
  CHECK(w.tabCount() == 1 && w.currentTab()->path == other);
}

// Closing the window asks once for all modified documents.
TEST(gui_tabs_close_window_asks_once) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "cw_a"), b = writeDoc(dir, "cw_b"), c = writeDoc(dir, "cw_c");
  auto w = std::make_unique<MainWindow>();
  w->show();
  w->openFiles({a, b, c});
  CHECK(w->tabAt(0)->view->addStamp(0, {300, 400}, "ONE"));
  CHECK(w->tabAt(2)->view->addStamp(0, {300, 400}, "TWO"));
  auto asked = std::make_shared<int>(0);
  answerMessageBoxes(QMessageBox::Cancel, 1, asked);
  QCloseEvent cancelled;
  QApplication::sendEvent(w.get(), &cancelled);
  CHECK(!cancelled.isAccepted() && *asked == 1);
  QTest::qWait(100);  // a second question would be answered (and counted) here
  CHECK(*asked == 1 && w->tabCount() == 3);
  answerMessageBoxes(QMessageBox::Save, 1, asked);
  QCloseEvent saved;
  QApplication::sendEvent(w.get(), &saved);
  CHECK(saved.isAccepted() && *asked == 2);
  auto da = Document::open(a.toStdString()), dc = Document::open(c.toStdString());
  CHECK(da && da->annotations(0).size() == 1 && dc && dc->annotations(0).size() == 1);
}

// Another launch hands its files over; only absolute paths of existing files get through.
TEST(gui_instance_forwards_files) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "in_a");
  const QString key = QString("EasyPdfTest%1").arg(QCoreApplication::applicationPid());
  CHECK(!instance::forwardOrListen({}, key));  // the first one listens
  QStringList got;
  int calls = 0;
  instance::setReceiver([&](const QStringList& f) {
    got += f;
    ++calls;
  });
  auto sendFromAnotherThread = [&](const QStringList& files) {
    std::atomic<int> result{-1};
    std::thread th([&] { result = instance::forwardOrListen(files, key) ? 1 : 0; });
    for (int i = 0; i < 500 && result < 0; ++i) QTest::qWait(10);
    th.join();
    QTest::qWait(30);  // delivery is queued
    return result == 1;
  };
  CHECK(sendFromAnotherThread({a, "relative.pdf", dir.filePath("missing.pdf"), dir.path()}));
  CHECK(calls == 1 && got == QStringList{QFileInfo(a).absoluteFilePath()});
  CHECK(sendFromAnotherThread({"relative.pdf"}));  // taken, but nothing to open
  CHECK(calls == 1);
  // The window opens what it receives, once.
  MainWindow w;
  w.show();
  instance::setReceiver([&w](const QStringList& f) { w.openFiles(f); });
  CHECK(sendFromAnotherThread({a}));
  CHECK(sendFromAnotherThread({a}));
  CHECK(w.tabCount() == 1 && w.currentTab() && w.currentTab()->path == QFileInfo(a).absoluteFilePath());
  instance::setReceiver(nullptr);
}

#ifdef Q_OS_LINUX
// Another local user bound our abstract socket name first: no path goes to it, its "1" does
// not make this launch quit. Needs root (to run the squatter as another uid).
TEST(gui_instance_ignores_other_users_socket) {
  if (geteuid() != 0) {
    std::printf("  skip: needs root to run a listener as another user\n");
    return;
  }
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "in_squat");
  const QString key = QString("EasyPdfSquat%1").arg(QCoreApplication::applicationPid());
  const QByteArray name = (key + ".Instance." + QString::number(getuid())).toUtf8();
  int report[2], ready[2];
  CHECK(pipe(report) == 0 && pipe(ready) == 0);
  const pid_t pid = fork();
  if (pid == 0) {  // raw system calls only
    char got = 0;
    if (setgid(65534) == 0 && setuid(65534) == 0) {
      sockaddr_un sa{};
      sa.sun_family = AF_UNIX;
      memcpy(sa.sun_path + 1, name.constData(), size_t(name.size()));
      const int l = socket(AF_UNIX, SOCK_STREAM, 0);
      if (bind(l, reinterpret_cast<sockaddr*>(&sa), socklen_t(offsetof(sockaddr_un, sun_path) + 1 + name.size())) == 0 &&
          listen(l, 4) == 0) {
        (void)!write(ready[1], "r", 1);
        pollfd p{l, POLLIN, 0};
        if (poll(&p, 1, 5000) > 0) {
          const int c = accept(l, nullptr, nullptr);
          pollfd q{c, POLLIN, 0};
          char buf[64];
          got = poll(&q, 1, 1000) > 0 && read(c, buf, sizeof buf) > 0 ? 'd' : 'n';  // data / none
          (void)!send(c, "1", 1, MSG_NOSIGNAL);  // the old client waited for this "taken"
        }
      }
    }
    (void)!write(report[1], &got, 1);
    _exit(0);
  }
  close(report[1]);
  close(ready[1]);
  char r = 0;
  CHECK(read(ready[0], &r, 1) == 1);
  QElapsedTimer t;
  t.start();
  CHECK(!instance::forwardOrListen({a}, key));  // not taken: this launch opens the file itself
  CHECK(t.elapsed() < 1000);
  char got = 0;
  CHECK(read(report[0], &got, 1) == 1 && got == 'n');  // it saw our connection, but no data
  waitpid(pid, nullptr, 0);
  close(report[0]);
  close(ready[0]);
}
#endif

// Memory with five documents: hidden tabs keep about one screenful of rendered pages.
TEST(gui_tabs_memory_five_docs) {
  QDir dir(tabsDir());
  QStringList files;
  for (int i = 0; i < 5; ++i) files << writeDoc(dir, QString("mem_%1").arg(i), 30);
  auto rssKb = [] {
    QFile f("/proc/self/statm");
    if (!f.open(QIODevice::ReadOnly)) return -1L;
    return f.readAll().split(' ').value(1).toLong() * 4;
  };
  MainWindow w;
  w.resize(1200, 900);
  w.show();
  QTest::qWait(50);
  const long before = rssKb();
  w.openFiles(files);
  for (int i = 0; i < w.tabCount(); ++i) {  // read through each document a bit
    w.setCurrentIndex(i);
    for (int p = 0; p < 30; p += 2) {
      w.currentTab()->view->goToPage(p);
      QTest::qWait(5);
    }
  }
  QTest::qWait(50);
  int hidden = 0;
  for (int i = 0; i < w.tabCount(); ++i)
    if (i != w.currentIndex()) hidden += w.tabAt(i)->view->cachedPages();
  const int shown = w.currentTab()->view->cachedPages();
  std::printf("  5 tabs: rendered pages kept: current %d, hidden %d; RSS %ld KB -> %ld KB\n", shown, hidden,
              before, rssKb());
  CHECK(shown > 4 || shown == 0);  // the current tab keeps its cache (0: nothing painted, Wine)
  CHECK(hidden <= 2 * 4);           // the others about a screenful each
}

// The plugin features are in the menus, need an open document (except converting to PDF), and
// none of them loads a plugin until it is used.
// A missing plugin's message names the archive to unpack and where.
TEST(gui_plugin_missing_text) {
  const QString t = pluginMissingText("The OCR plugin is not installed.", "ocr");
  CHECK(t.startsWith("The OCR plugin is not installed.") && t.contains("EasyPdfEditor-") &&
        t.contains("-plugin-ocr-") && t.contains(QDir::toNativeSeparators(QCoreApplication::applicationDirPath())) &&
        t.contains("plugins"));
}

TEST(gui_plugin_menu_actions) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "pl_a");
  MainWindow w;
  const char* docOnly[] = {"Sign &Digitally...", "Show Si&gnatures...", "Recognise Te&xt (OCR)...",
                           "Show Recognised Text (OC&R)...", "Export to O&ffice (Word, Excel, PowerPoint)...",
                           "Export XFA &Data...", "Import XFA D&ata...", "&Lay Out XFA Form..."};
  for (const char* t : docOnly) {
    QAction* x = findAction(w, t);
    CHECK(x && !x->isEnabled());
  }
  QAction* conv = findAction(w, "Con&vert Office File to PDF...");
  CHECK(conv && conv->isEnabled());
  w.openFiles({a});
  for (const char* t : docOnly) {
    QAction* x = findAction(w, t);
    CHECK(x && x->isEnabled());
  }
}

// Saving a signed file appends an incremental update: the signed bytes stay as they were,
// so the signature still checks (as changed after signing, not as broken).
TEST(gui_save_keeps_signatures) {
  if (!signPluginAvailable()) return;  // the sign plugin is optional
  QDir dir(tabsDir());
  const QString plain = writeDoc(dir, "sig_plain"), path = dir.filePath("sig_signed.pdf");
  QFile in(plain);
  CHECK(in.open(QIODevice::ReadOnly));
  const QByteArray raw = in.readAll();
  SignOptions o;
  o.pfxPath = std::string(EASYPDF_SIGN_TEST_DATA) + "/alice.p12";
  o.password = "test123";
  std::vector<uint8_t> sig;
  std::string err;
  CHECK(signPdf(std::vector<uint8_t>(raw.begin(), raw.end()), o, &sig, &err));
  QFile out(path);
  CHECK(out.open(QIODevice::WriteOnly) && out.write(reinterpret_cast<const char*>(sig.data()), qint64(sig.size())) == qint64(sig.size()));
  out.close();
  MainWindow w;
  w.openFiles({path});
  CHECK(w.tabCount() == 1 && w.tabAt(0)->doc->signatureCount() == 1);
  CHECK(w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED"));
  QAction* save = findAction(w, "&Save");
  CHECK(save);
  if (!save) return;
  save->trigger();
  QFile back(path);
  CHECK(back.open(QIODevice::ReadOnly));
  const QByteArray now = back.readAll();
  CHECK(now.size() > qint64(sig.size()) && now.left(qint64(sig.size())) == QByteArray(reinterpret_cast<const char*>(sig.data()), qint64(sig.size())));
  std::vector<SignatureInfo> sigs;
  CHECK(verifySignatures(std::vector<uint8_t>(now.begin(), now.end()), &sigs));
  CHECK(sigs.size() == 1 && sigs[0].status != SignatureStatus::Invalid);
  CHECK(!w.tabAt(0)->dirty);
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

// A long streamed document: scrolling through it keeps only a few pages parsed (the visible
// ones and the one with the current search hit); saving over the open file works.
TEST(gui_streamed_page_cache_bounded) {
  QDir dir(tabsDir());
  const QString path = writeDoc(dir, "long_streamed", 150);
  qputenv("EASYPDF_STREAM_MIN_MB", "0");
  MainWindow w;
  w.resize(900, 700);
  w.show();
  w.openFiles({path});
  qunsetenv("EASYPDF_STREAM_MIN_MB");
  Document* doc = w.currentDoc();
  CHECK(doc && doc->isStreamed());
  if (!doc) return;
  PageView* view = w.currentTab()->view;
  std::vector<SearchHit> hits;  // "page 3" on the third page (not "page 30" or "page 130")
  for (const SearchHit& h : doc->search("Hello World page 3"))
    if (h.page == 2) hits.push_back(h);
  CHECK(hits.size() == 1);
  view->setSearchHits(hits, 0);
  view->viewport()->repaint();
  QApplication::processEvents();  // the first trim: opening (the comments list) parsed every page
  int most = 0;
  for (int p = 0; p < doc->pageCount(); p += 2) {
    view->goToPage(p);
    view->viewport()->repaint();
    QApplication::processEvents();
    most = std::max(most, doc->loadedPageCount());
  }
  QTest::qWait(20);
  std::printf("  150 pages scrolled: at most %d parsed, %d now\n", most, doc->loadedPageCount());
  CHECK(most <= PageView::kMaxLoadedPages + 4);
  CHECK(doc->isPageLoaded(2));                     // the current search hit
  CHECK(doc->isPageLoaded(view->currentPage()));  // what is shown
  // Edit and save over the file the document is streamed from.
  const int page = view->currentPage();
  CHECK(view->addStamp(page, {300, 400}, "APPROVED"));
  QAction* save = findAction(w, "&Save");
  CHECK(save);
  if (!save) return;
  save->trigger();
  CHECK(!w.tabAt(0)->dirty);
  view->viewport()->repaint();
  CHECK(doc->pageText(0).find("Hello World page 1") != std::string::npos);
  auto back = Document::open(path.toStdString());
  CHECK(back && back->pageCount() == 150 && back->annotations(page).size() == 1);
}

// ---------------------------------------------------------------- context menu
namespace {
// The menu entry with this text, also inside submenus; nullptr when missing.
QAction* menuAction(QMenu* m, const QString& text) {
  for (QAction* a : m->actions()) {
    if (a->text() == text) return a;
    if (a->menu())
      if (QAction* s = menuAction(a->menu(), text)) return s;
  }
  return nullptr;
}
bool allEnabled(QMenu* m, const QStringList& texts) {
  bool ok = true;
  for (const QString& t : texts) {
    QAction* a = menuAction(m, t);
    if (!a || !a->isEnabled()) {
      std::cerr << "  missing or disabled menu entry: " << t.toStdString() << "\n";
      ok = false;
    }
  }
  return ok;
}
int entries(QMenu* m) {  // top level, separators not counted
  int n = 0;
  for (QAction* a : m->actions()) n += !a->isSeparator();
  return n;
}
// A window showing `path`; returns its view.
PageView* showDoc(MainWindow& w, const QString& path) {
  w.resize(1000, 900);
  w.show();
  w.openFile(path);
  QTest::qWait(50);
  return w.currentTab() ? w.currentTab()->view : nullptr;
}
QPoint centre(PageView* v, int page, const RectF& r) {
  return v->toViewport(page, r).center().toPoint();
}
void dragSelect(PageView* v, int page, const RectF& a, const RectF& b) {
  QWidget* vp = v->viewport();
  QPoint pa = v->toViewport(page, PointF{a.left + 0.5f, (a.top + a.bottom) / 2}).toPoint();
  QPoint pb = v->toViewport(page, PointF{b.right - 0.5f, (b.top + b.bottom) / 2}).toPoint();
  QTest::mousePress(vp, Qt::LeftButton, {}, pa);
  for (int i = 1; i <= 6; ++i) {
    QPoint p = pa + (pb - pa) * i / 6;
    QMouseEvent mv(QEvent::MouseMove, p, vp->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {});
    QApplication::sendEvent(vp, &mv);
  }
  QTest::mouseRelease(vp, Qt::LeftButton, {}, pb);
}
}  // namespace

// Selected text: copy, the four markups, note, redaction mark, search and bookmark.
TEST(gui_context_menu_selection) {
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "ctx_sel", 1));
  CHECK(v);
  if (!v) return;
  Document* d = w.currentDoc();
  const RectF hello = d->search("Hello")[0].rects[0], world = d->search("World")[0].rects[0];
  auto select = [&] { dragSelect(v, 0, hello, world); };
  select();
  CHECK(v->hasSelection() && v->selectedText().contains("Hello World"));
  std::unique_ptr<QMenu> m(w.contextMenu(centre(v, 0, hello)));
  CHECK(allEnabled(m.get(), {"&Copy Text", "Highlight", "Underline", "Strikeout", "Squiggly Underline",
                             "Highlight with Note...", "Mark for Redaction", "Add Bookmark"}));
  CHECK(entries(m.get()) <= 12);
  QAction* search = nullptr;
  for (QAction* a : m->actions())
    if (a->text().startsWith("Search for")) search = a;
  CHECK(search && search->text().contains("Hello World"));
  CHECK(v->hasSelection());  // building the menu keeps the selection
  menuAction(m.get(), "Highlight")->trigger();
  m.reset();
  auto an = w.currentDoc()->annotations(0);
  CHECK(an.size() == 1 && an[0].type == AnnotType::Highlight);
  CHECK(!an.empty() && an[0].rect.left <= hello.left + 1 && an[0].rect.right >= world.right - 1);
  CHECK(w.currentTab()->dirty && w.currentTab()->history.canUndo() && !v->hasSelection());
  // Search for the selection: the find field gets it and the hits show.
  select();
  m.reset(w.contextMenu(centre(v, 0, hello)));
  for (QAction* a : m->actions())
    if (a->text().startsWith("Search for")) a->trigger();
  m.reset();
  CHECK(w.currentTab()->search.query.contains("Hello World") && w.currentTab()->search.hits.size() == 1);
  QLineEdit* find = nullptr;
  for (QLineEdit* e : w.findChildren<QLineEdit*>())
    if (e->placeholderText() == "Find in document") find = e;
  CHECK(find && find->text().contains("Hello World"));
  // Mark for redaction: one mark per selected line, nothing removed yet.
  select();
  m.reset(w.contextMenu(centre(v, 0, hello)));
  menuAction(m.get(), "Mark for Redaction")->trigger();
  m.reset();
  CHECK(v->redactionCount() >= 1 && QString::fromStdString(w.currentDoc()->pageText(0)).contains("Hello"));
  v->clearRedactions();
  // Add Bookmark: titled with the selected text, applied to the document (queued).
  if (hasStructureSupport()) {
    select();
    m.reset(w.contextMenu(centre(v, 0, hello)));
    menuAction(m.get(), "Add Bookmark")->trigger();
    m.reset();
    QTest::qWait(50);
    auto ol = w.currentDoc()->outline();
    CHECK(ol.size() == 1 && QString::fromStdString(ol[0].title).startsWith("Hello World") && ol[0].page == 0);
  }
  w.currentTab()->dirty = false;
}

// An annotation: edit, copy its comment, delete. A link: copy its address, delete.
TEST(gui_context_menu_annotation_and_link) {
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "ctx_annot", 1));
  CHECK(v);
  if (!v) return;
  CHECK(v->addStamp(0, {300, 400}, "APPROVED"));
  CHECK(v->addLink(0, {100, 300, 250, 280}, "https://example.com/hello"));
  w.currentDoc()->addNote(0, {450, 500}, "Hello World");
  auto count = [&](AnnotType t) {
    int n = 0;
    for (const auto& a : w.currentDoc()->annotations(0)) n += a.type == t;
    return n;
  };
  std::unique_ptr<QMenu> m(w.contextMenu(v->toViewport(0, PointF{300, 400}).toPoint()));
  CHECK(allEnabled(m.get(), {"Edit Comment...", "Delete Annotation"}));
  CHECK(v->hasSelectedAnnotation());
  menuAction(m.get(), "Delete Annotation")->trigger();
  m.reset();
  CHECK(count(AnnotType::Stamp) == 0 && count(AnnotType::Text) == 1 && w.currentTab()->dirty);
  // The note's comment goes to the clipboard.
  RectF note;
  for (const auto& a : w.currentDoc()->annotations(0))
    if (a.type == AnnotType::Text) note = a.rect;
  m.reset(w.contextMenu(centre(v, 0, note)));
  CHECK(allEnabled(m.get(), {"Edit Comment...", "Copy Comment", "Delete Annotation"}));
  QApplication::clipboard()->clear();
  menuAction(m.get(), "Copy Comment")->trigger();
  CHECK(QApplication::clipboard()->text() == "Hello World");
  // Edit Comment asks for the new text.
  answerDialogs({"Hello again"});
  menuAction(m.get(), "Edit Comment...")->trigger();
  m.reset();
  bool edited = false;
  for (const auto& a : w.currentDoc()->annotations(0)) edited |= a.contents == "Hello again";
  CHECK(edited);
  // The link.
  m.reset(w.contextMenu(v->toViewport(0, PointF{175, 290}).toPoint()));
  CHECK(allEnabled(m.get(), {"Open Link", "Copy Link Address", "Delete Link"}));
  menuAction(m.get(), "Copy Link Address")->trigger();
  CHECK(QApplication::clipboard()->text() == "https://example.com/hello");
  menuAction(m.get(), "Delete Link")->trigger();
  m.reset();
  CHECK(count(AnnotType::Link) == 0 && count(AnnotType::Text) == 1);
  CHECK(w.currentDoc()->linkAt(0, {175, 290}) == -1);
  // Only web and mail addresses open: a file or script address is shown, not opened.
  for (const char* uri : {"file:///C:/Windows/notepad.exe", "javascript:app.alert(1)", "notepad.exe"}) {
    CHECK(v->addLink(0, {100, 300, 250, 280}, uri));
    m.reset(w.contextMenu(v->toViewport(0, PointF{175, 290}).toPoint()));
    QAction* open = menuAction(m.get(), "Open Link");
    CHECK(open && !open->isEnabled() && allEnabled(m.get(), {"Copy Link Address", "Delete Link"}));
    menuAction(m.get(), "Delete Link")->trigger();
    m.reset();
  }
  CHECK(v->addLink(0, {100, 300, 250, 280}, "mailto:someone@example.com"));
  m.reset(w.contextMenu(v->toViewport(0, PointF{175, 290}).toPoint()));
  CHECK(allEnabled(m.get(), {"Open Link"}));
  m.reset();
  w.currentTab()->dirty = false;
}

// An image: copy, save as PNG, delete; Edit Object switches to that tool on the image.
TEST(gui_context_menu_image) {
  QDir dir(tabsDir());
  QImage qi(40, 20, QImage::Format_RGB32);
  qi.fill(Qt::blue);
  const QString png = dir.filePath("ctx_blue.png");
  CHECK(qi.save(png));
  auto doc = makeTextDoc(1);
  doc->addImage(0, {300, 300, 400, 250}, Image::fromFile(png.toStdString()));
  const QString path = dir.filePath("ctx_image.pdf");
  CHECK(doc->save(path.toStdString()));
  MainWindow w;
  PageView* v = showDoc(w, path);
  CHECK(v);
  if (!v) return;
  const int objs = w.currentDoc()->pageObjectCount(0);
  const QPoint at = v->toViewport(0, PointF{350, 275}).toPoint();
  std::unique_ptr<QMenu> m(w.contextMenu(at));
  CHECK(allEnabled(m.get(), {"Copy Image", "Save Image As...", "Edit Object", "Delete"}));
  QApplication::clipboard()->clear();
  menuAction(m.get(), "Copy Image")->trigger();
  QImage got = QApplication::clipboard()->image();
  CHECK(got.width() >= 40 && got.height() >= 20);
  if (!got.isNull()) {
    QRgb c = got.pixel(got.width() / 2, got.height() / 2);
    CHECK(qBlue(c) > 200 && qRed(c) < 60 && qGreen(c) < 60);
  }
  const QString out = dir.filePath("ctx_saved.png");
  QFile::remove(out);
  answerFileDialog(out);
  menuAction(m.get(), "Save Image As...")->trigger();
  CHECK(QImage(out).width() >= 40);
  menuAction(m.get(), "Delete")->trigger();
  m.reset();
  CHECK(w.currentDoc()->pageObjectCount(0) == objs - 1);
  // Text under the pointer is no object with the Select tool: the page menu shows.
  const RectF hello = w.currentDoc()->search("Hello")[0].rects[0];
  m.reset(w.contextMenu(centre(v, 0, hello)));
  CHECK(menuAction(m.get(), "Add Note Here...") && !menuAction(m.get(), "Delete"));
  w.currentTab()->dirty = false;
}

// A page: add items at the point, bookmark, page actions on the clicked page, view and tools.
TEST(gui_context_menu_page_and_gray_area) {
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "ctx_page", 2));
  CHECK(v);
  if (!v) return;
  std::unique_ptr<QMenu> m(w.contextMenu(v->toViewport(0, PointF{450, 200}).toPoint()));
  CHECK(allEnabled(m.get(), {"Add Note Here...", "Add Text Box Here...", "Add Stamp Here...", "Add Bookmark...",
                             "Rotate &Left", "Rotate &Right", "Insert &Blank Page", "&Delete Pages",
                             "E&xtract Pages...", "Zoom &In", "Zoom &Out", "Fit &Width", "Fit &Page",
                             "Select / Fill Forms", "Hand", "Propert&ies..."}));
  CHECK(entries(m.get()) <= 12);
  CHECK(!menuAction(m.get(), "Highlight") && !menuAction(m.get(), "Delete Annotation"));
  menuAction(m.get(), "Add Note Here...")->trigger();  // no dialog: selected for the panel
  m.reset();
  auto an = w.currentDoc()->annotations(0);
  CHECK(an.size() == 1 && an[0].type == AnnotType::Text && v->selectedAnnotIndex() == an[0].index);
  if (!an.empty()) {  // the note's icon starts at the clicked point
    const RectF r = an[0].rect.normalized();
    CHECK(std::abs(r.left - 450) < 4 && std::abs(r.top - 200) < 4);
  }
  // Page actions work on the page that was clicked, not the one in view.
  CHECK(v->currentPage() == 0);
  m.reset(w.contextMenu(v->toViewport(1, PointF{300, 100}).toPoint()));
  QAction* rotate = menuAction(m.get(), "Rotate &Right");
  CHECK(rotate && menuAction(m.get(), "Page 2"));
  if (rotate) rotate->trigger();
  CHECK(w.currentDoc()->pageRotation(1) == 1 && w.currentDoc()->pageRotation(0) == 0);
  m.reset();
  // Gray area: view items only.
  m.reset(w.contextMenu(QPoint(3, 3)));
  CHECK(allEnabled(m.get(), {"Zoom &In", "Zoom &Out", "Fit &Width", "Fit &Page", "&Actual Size", "&Two Pages",
                             "&Night Mode"}));
  CHECK(!menuAction(m.get(), "Add Note Here...") && !menuAction(m.get(), "Rotate &Right"));
  const float z = v->zoom();
  menuAction(m.get(), "Zoom &In")->trigger();
  CHECK(v->zoom() > z);
  m.reset();
  w.currentTab()->dirty = false;
  // The empty window: open a file, night mode.
  MainWindow empty;
  m.reset(empty.contextMenu(QPoint(10, 10)));
  CHECK(allEnabled(m.get(), {"&Open...", "&Night Mode"}) && entries(m.get()) == 2);
  m.reset();  // before its window, which would delete it too
}

// A right click never draws, selects or ends a drag; the keyboard opens the menu at the selection.
TEST(gui_context_menu_right_click_and_keyboard) {
  Fixture f(makeTextDoc(1));
  QSignalSpy menus(&f.view, &PageView::contextMenuRequested);
  f.view.setTool(PageView::Tool::Ink);
  QPoint a = f.at(0, 100, 400), b = f.at(0, 300, 300);
  QTest::mousePress(f.vp(), Qt::RightButton, {}, a);
  QMouseEvent mv(QEvent::MouseMove, b, f.vp()->mapToGlobal(b), Qt::NoButton, Qt::RightButton, {});
  QApplication::sendEvent(f.vp(), &mv);
  QTest::mouseRelease(f.vp(), Qt::RightButton, {}, b);
  CHECK(f.doc->annotations(0).empty());
  // A right click during a pen stroke leaves the stroke alone.
  QTest::mousePress(f.vp(), Qt::LeftButton, {}, a);
  QMouseEvent m1(QEvent::MouseMove, (a + b) / 2, f.vp()->mapToGlobal((a + b) / 2), Qt::NoButton, Qt::LeftButton, {});
  QApplication::sendEvent(f.vp(), &m1);
  QTest::mousePress(f.vp(), Qt::RightButton, Qt::NoModifier, f.at(0, 500, 100));
  QTest::mouseRelease(f.vp(), Qt::RightButton, Qt::NoModifier, f.at(0, 500, 100));
  QMouseEvent m2(QEvent::MouseMove, b, f.vp()->mapToGlobal(b), Qt::NoButton, Qt::LeftButton, {});
  QApplication::sendEvent(f.vp(), &m2);
  QTest::mouseRelease(f.vp(), Qt::LeftButton, {}, b);
  auto an = f.doc->annotations(0);
  CHECK(an.size() == 1 && !an.empty() && an[0].type == AnnotType::Ink &&
        std::abs(an[0].rect.normalized().left - 100) < 6);
  CHECK(menus.isEmpty());
  // The mouse's context menu event (sent by the platform on press or release) reaches the window.
  QContextMenuEvent mouse(QContextMenuEvent::Mouse, b, f.vp()->mapToGlobal(b));
  QApplication::sendEvent(f.vp(), &mouse);
  CHECK(menus.count() == 1 && menus[0][0].toPoint() == b && f.doc->annotations(0).size() == 1);
  // Select tool: a right click on the selection keeps it.
  f.view.setTool(PageView::Tool::Select);
  const RectF hello = f.doc->search("Hello")[0].rects[0], world = f.doc->search("World")[0].rects[0];
  dragSelect(&f.view, 0, hello, world);
  CHECK(f.view.hasSelection());
  QTest::mouseClick(f.vp(), Qt::RightButton, {}, centre(&f.view, 0, hello));
  CHECK(f.view.hasSelection() && f.view.selectedText().contains("Hello World"));
  // Menu key / Shift+F10: at the selection.
  menus.clear();
  QContextMenuEvent key(QContextMenuEvent::Keyboard, QPoint(0, 0), f.view.mapToGlobal(QPoint(0, 0)));
  QApplication::sendEvent(&f.view, &key);
  CHECK(menus.count() == 1);
  if (menus.count() == 1) {
    const QPoint p = menus[0][0].toPoint();
    CHECK(f.view.pageAt(p) == 0 && f.view.toViewport(0, hello.united(world)).adjusted(-1, -1, 1, 1).contains(p));
  }
  // Without a selection: the middle of the view.
  f.view.clearSelection();
  menus.clear();
  QApplication::sendEvent(&f.view, &key);
  CHECK(menus.count() == 1 && menus[0][0].toPoint() == f.vp()->rect().center());
  QTest::keyClick(&f.view, Qt::Key_F10, Qt::ShiftModifier);
  CHECK(menus.count() == 2);
}

// ---------------------------------------------------------------- Properties panel (0.5)
namespace {
// A fake annotation store for the panel's hooks: counts reads, writes and undo snapshots.
struct FakeAnnots {
  std::map<std::pair<int, int>, AnnotProps> props;
  int sets = 0, snapshots = 0, changed = 0, defaults = 0;
  AnnotProps last;
  PropertyPanel::Hooks hooks() {
    PropertyPanel::Hooks h;
    h.get = [this](int pg, int i, AnnotProps* out) {
      auto it = props.find({pg, i});
      if (it == props.end()) return false;
      *out = it->second;
      return true;
    };
    h.set = [this](int pg, int i, const AnnotProps& p, QString*) {
      ++sets;
      last = p;
      props[{pg, i}] = p;
      return true;
    };
    h.snapshot = [this] { ++snapshots; };
    h.changed = [this](int) { ++changed; };
    h.defaultsChanged = [this](PageView::Tool, const AnnotProps&) { ++defaults; };
    return h;
  }
};
AnnotProps shapeProps(uint32_t fields) {
  AnnotProps p;
  p.type = AnnotType::Square;
  p.fields = fields;
  p.rect = {100, 500, 200, 400};
  p.width = 2;
  return p;
}
template <class W>
W* field(PropertyPanel& p, const char* name) {
  return p.findChild<W*>(QLatin1String(name));
}
void clearToolDefaults() { QSettings().remove("annotDefaults"); }
}  // namespace

// The panel shows exactly the rows AnnotProps.fields asks for.
TEST(gui_panel_fields_per_kind) {
  PropertyPanel panel;
  panel.resize(300, 700);
  panel.show();
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  const std::pair<uint32_t, std::vector<const char*>> rows[] = {
      {kFieldColor, {"color"}},       {kFieldFill, {"fill"}},
      {kFieldOpacity, {"opacity"}},   {kFieldWidth, {"width"}},
      {kFieldLineStyle, {"lineStyle"}}, {kFieldLineEnds, {"startEnd", "endEnd"}},
      {kFieldText, {"text"}},         {kFieldFont, {"font", "fontSize"}},
      {kFieldRotation, {"rotation", "dial"}}, {kFieldStamp, {"shape", "ringText", "subText", "templates"}}};
  std::vector<uint32_t> combos = {0, ~0u & 0x3ff};
  for (PageView::Tool t : {PageView::Tool::Highlight, PageView::Tool::Squiggly, PageView::Tool::Ink,
                           PageView::Tool::Rect, PageView::Tool::Arrow, PageView::Tool::TextBox,
                           PageView::Tool::Stamp, PageView::Tool::Note})
    combos.push_back(PropertyPanel::toolFields(t));
  for (uint32_t bits = 1; bits < 0x400; bits <<= 1) combos.push_back(bits);
  for (uint32_t f : combos) {
    fake.props[std::make_pair(0, 1)] = shapeProps(f);
    panel.showAnnotation(0, 1);
    CHECK(panel.mode() == (f ? PropertyPanel::Mode::Annotation : PropertyPanel::Mode::NotEditable));
    for (const auto& [bit, names] : rows) {
      CHECK(panel.fieldShown(bit) == bool(f & bit));
      for (const char* n : names) {
        QWidget* w = field<QWidget>(panel, n);
        CHECK(w && w->isVisible() == bool(f & bit));
      }
    }
  }
  CHECK(fake.sets == 0 && fake.snapshots == 0);  // showing writes nothing
  // Tools without defaults (Select, Hand, Link...) have none.
  CHECK(PropertyPanel::toolFields(PageView::Tool::Select) == 0 &&
        PropertyPanel::toolFields(PageView::Tool::Link) == 0);
  CHECK(PropertyPanel::toolFields(PageView::Tool::Arrow) & kFieldLineEnds);
  CHECK(PropertyPanel::toolFields(PageView::Tool::Stamp) & kFieldStamp);
}

// Each change calls setAnnotProps once; one undo snapshot per editing burst of one field.
TEST(gui_panel_edits_and_undo_bursts) {
  PropertyPanel panel;
  panel.resize(300, 700);
  panel.show();
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  QSignalSpy applied(&panel, &PropertyPanel::applied);
  fake.props[std::make_pair(2, 5)] = shapeProps(~0u & 0x3ff);
  panel.showAnnotation(2, 5);
  auto* width = field<QDoubleSpinBox>(panel, "width");
  auto* opacity = field<QSpinBox>(panel, "opacity");
  CHECK(width && opacity);
  if (!width || !opacity) return;
  width->setValue(3);
  CHECK(fake.sets == 1 && fake.snapshots == 1 && fake.last.width == 3.f && fake.changed == 1);
  width->setValue(4);  // same field, same burst: no second snapshot
  CHECK(fake.sets == 2 && fake.snapshots == 1 && fake.props[std::make_pair(2, 5)].width == 4.f);
  opacity->setValue(50);  // another field: a new undo step
  CHECK(fake.sets == 3 && fake.snapshots == 2 && std::abs(fake.last.opacity - 0.5f) < 1e-3);
  opacity->setValue(60);
  CHECK(fake.sets == 4 && fake.snapshots == 2);
  QTest::qWait(PropertyPanel::kBurstMs + 150);  // a pause ends the burst
  opacity->setValue(70);
  CHECK(fake.sets == 5 && fake.snapshots == 3);
  // Typing: one write per key, one undo step for the word.
  auto* text = field<QPlainTextEdit>(panel, "text");
  CHECK(text);
  if (text) {
    text->setFocus();
    text->selectAll();
    QTest::keyClicks(text, "Hi!");
    CHECK(fake.sets == 8 && fake.snapshots == 4 && fake.last.text == "Hi!");
  }
  // Line start and end are separate steps; the colour swatches write once per click.
  auto* start = field<QComboBox>(panel, "startEnd");
  auto* end = field<QComboBox>(panel, "endEnd");
  CHECK(start && end);
  if (start && end) {
    start->setCurrentIndex(start->findData(int(LineEnd::Circle)));
    end->setCurrentIndex(end->findData(int(LineEnd::ClosedArrow)));
    CHECK(fake.sets == 10 && fake.snapshots == 6 && fake.last.startEnd == LineEnd::Circle &&
          fake.last.endEnd == LineEnd::ClosedArrow);
  }
  QWidget* color = field<QWidget>(panel, "color");
  QTest::mouseClick(color, Qt::LeftButton, {}, QPoint(4 * 20 + 10, 10));  // the blue swatch
  CHECK(fake.sets == 11 && fake.last.color.b == 255 && fake.last.color.r == 0);
  auto* rotation = field<QSpinBox>(panel, "rotation");
  if (rotation) rotation->setValue(-30);
  CHECK(fake.sets == 12 && fake.last.rotation == -30.f);
  CHECK(applied.count() == fake.sets);
  // Another annotation starts a new step even for the same field within the burst time.
  fake.props[std::make_pair(2, 6)] = shapeProps(kFieldRotation);
  panel.showAnnotation(2, 6);
  const int snaps = fake.snapshots;
  rotation->setValue(10);
  CHECK(fake.snapshots == snaps + 1 && fake.last.rotation == 10.f);
  // Not editable: rows hidden, edits go nowhere.
  panel.showAnnotation(2, 99);
  CHECK(panel.mode() == PropertyPanel::Mode::NotEditable && !panel.fieldShown(kFieldWidth));
  const int sets = fake.sets;
  width->setValue(9);
  CHECK(fake.sets == sets);
}

// With a creation tool and nothing selected the panel edits the tool's saved defaults.
TEST(gui_panel_tool_defaults_persist) {
  clearToolDefaults();
  PropertyPanel panel;
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  using T = PageView::Tool;
  CHECK(PropertyPanel::toolDefaults(T::Arrow).endEnd != LineEnd::None);
  CHECK(PropertyPanel::toolDefaults(T::Stamp).text == PropertyPanel::tr("APPROVED").toStdString());
  panel.showToolDefaults(T::Rect);
  CHECK(panel.mode() == PropertyPanel::Mode::Defaults && panel.fieldShown(kFieldFill) &&
        !panel.fieldShown(kFieldText));
  field<QDoubleSpinBox>(panel, "width")->setValue(6.5);
  auto* style = field<QComboBox>(panel, "lineStyle");
  style->setCurrentIndex(style->findData(int(LineStyle::Dashed)));
  CHECK(fake.sets == 0 && fake.snapshots == 0 && fake.defaults == 2);  // no document change
  AnnotProps d = PropertyPanel::toolDefaults(T::Rect);
  CHECK(d.width == 6.5f && d.lineStyle == LineStyle::Dashed);
  CHECK(PropertyPanel::toolDefaults(T::Ellipse).width == 2.f);  // per tool
  // A stamp text equal to the built-in default is not stored, so it follows the language.
  panel.showToolDefaults(T::Stamp);
  field<QDoubleSpinBox>(panel, "fontSize")->setValue(30);
  CHECK(!QSettings().contains("annotDefaults/Stamp/text") &&
        PropertyPanel::toolDefaults(T::Stamp).fontSize == 30.f);
  // mergeStyle copies only what both sides take.
  AnnotProps to = shapeProps(kFieldColor | kFieldWidth), from;
  from.color = {1, 2, 3, 255};
  from.width = 9;
  from.lineStyle = LineStyle::Dotted;
  CHECK(PropertyPanel::mergeStyle(&to, from, ~0u));
  CHECK(to.color.b == 3 && to.width == 9.f && to.lineStyle == LineStyle::Solid);
  CHECK(!PropertyPanel::mergeStyle(&to, from, ~0u));  // nothing left to change
  clearToolDefaults();
}

// Start-up stays lean: no panel until there is something to edit; the View menu toggles it.
TEST(gui_panel_lazy_and_toggle) {
  clearToolDefaults();
  QDir dir(tabsDir());
  MainWindow w;
  w.resize(1000, 900);
  w.show();
  QTest::qWait(30);
  CHECK(!w.findChild<PropertyPanel*>() && !w.findChild<QDockWidget*>("properties"));
  QAction* toggle = findAction(w, "P&roperties");
  CHECK(toggle && !toggle->isChecked());
  w.openFile(writeDoc(dir, "panel_lazy", 1));
  QTest::qWait(30);
  CHECK(!w.findChild<PropertyPanel*>());  // a document alone does not build it
  findAction(w, "Rectangle")->trigger();
  auto* panel = w.findChild<PropertyPanel*>();
  auto* dock = w.findChild<QDockWidget*>("properties");
  CHECK(panel && dock && dock->isVisible() && toggle->isChecked());
  if (!panel) return;
  CHECK(panel->mode() == PropertyPanel::Mode::Defaults && panel->targetTool() == PageView::Tool::Rect);
  // The panel's width is the view's line width for the next rectangle.
  field<QDoubleSpinBox>(*panel, "width")->setValue(5);
  PageView* v = w.currentTab()->view;
  CHECK(v->newProps(PageView::Tool::Rect).width == 5.f);
  findAction(w, "Select / Fill Forms")->trigger();
  CHECK(panel->mode() == PropertyPanel::Mode::None && dock->isVisible());
  // Hidden by the user: it stays hidden when a tool is chosen.
  toggle->trigger();
  CHECK(!dock->isVisible() && !toggle->isChecked());
  findAction(w, "Ellipse")->trigger();
  CHECK(!dock->isVisible());
  toggle->trigger();
  CHECK(dock->isVisible() && panel->targetTool() == PageView::Tool::Ellipse);
  clearToolDefaults();
}

// Select tool: a click selects an annotation (also over text); Esc and Delete; trimming and
// tab switches keep the selection.
TEST(gui_panel_click_selects_annotation) {
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "panel_select", 1));
  CHECK(v);
  if (!v) return;
  Document* d = w.currentDoc();
  CHECK(v->addStamp(0, {400, 300}, "APPROVED"));
  const auto hello = d->search("Hello");
  CHECK(!hello.empty() && d->addMarkup(0, AnnotType::Highlight, hello[0].rects, {255, 204, 0, 255}));
  const auto list = d->annotations(0);
  CHECK(list.size() == 2);
  if (list.size() != 2) return;
  QSignalSpy sel(v, &PageView::annotationSelected);
  QWidget* vp = v->viewport();
  QTest::mouseClick(vp, Qt::LeftButton, {}, centre(v, 0, list[0].rect));
  CHECK(v->selectedAnnotPage() == 0 && v->selectedAnnotIndex() == list[0].index && sel.count() == 1);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel && panel->targetIndex() == list[0].index && w.findChild<QDockWidget*>("properties")->isVisible());
  // Over text: a click selects the highlight, a drag still selects the text.
  QTest::mouseClick(vp, Qt::LeftButton, {}, centre(v, 0, hello[0].rects[0]));
  CHECK(v->selectedAnnotIndex() == list[1].index && !v->hasSelection());
  QTest::keyClick(v, Qt::Key_Escape);
  CHECK(!v->hasSelectedAnnotation() && panel && panel->mode() == PropertyPanel::Mode::None);
  const RectF world = d->search("World")[0].rects[0];
  dragSelect(v, 0, hello[0].rects[0], world);
  CHECK(v->hasSelection() && !v->hasSelectedAnnotation());
  // Kept as page + index: dropping parsed pages does not lose it.
  QTest::mouseClick(vp, Qt::LeftButton, {}, centre(v, 0, list[0].rect));
  CHECK(v->selectedAnnotIndex() == list[0].index);
  d->releasePagesExcept({});
  v->viewport()->repaint();
  CHECK(v->selectedAnnotIndex() == list[0].index && v->selectedAnnotRect().width() > 10);
  // Another tab and back: each view keeps its selection, and the panel follows.
  w.openFile(writeDoc(dir, "panel_select2", 1));
  CHECK(w.tabCount() == 2 && panel->mode() != PropertyPanel::Mode::Annotation);
  w.setCurrentIndex(w.currentIndex() == 0 ? 1 : 0);
  CHECK(w.currentTab()->view == v && v->selectedAnnotIndex() == list[0].index &&
        panel->targetIndex() == list[0].index);
  // A press on the selection without moving changes nothing; Delete removes it.
  const int steps = int(w.currentTab()->history.undoSteps());
  QTest::mouseClick(vp, Qt::LeftButton, {}, centre(v, 0, list[0].rect));
  CHECK(int(w.currentTab()->history.undoSteps()) == steps);
  QTest::keyClick(v, Qt::Key_Delete);
  CHECK(d->annotations(0).size() == 1 && !v->hasSelectedAnnotation());
  for (int i = 0; i < w.tabCount(); ++i) w.tabAt(i)->dirty = false;
}

// Stamp, text box and note tools place at once (no dialog) and select the new object.
TEST(gui_panel_place_without_dialogs) {
  clearToolDefaults();
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "panel_place", 1));
  CHECK(v);
  if (!v) return;
  Document* d = w.currentDoc();
  using T = PageView::Tool;
  const QPoint at = v->toViewport(0, PointF{300, 300}).toPoint();
  for (T t : {T::Stamp, T::TextBox, T::Note}) {
    const size_t before = d->annotations(0).size();
    v->placeAt(t, 0, at, at);
    const auto list = d->annotations(0);
    CHECK(list.size() == before + 1 && !QApplication::activeModalWidget());
    if (list.size() != before + 1) continue;
    CHECK(v->selectedAnnotIndex() == list.back().index);
    CHECK(list.back().type == (t == T::Note ? AnnotType::Text : AnnotType::Stamp));
  }
  // The stamp's text and colour come from the panel defaults.
  const AnnotProps sd = PropertyPanel::toolDefaults(T::Stamp);
  CHECK(sd.color.r == 255 && sd.color.g == 59);
  w.currentTab()->dirty = false;
}

// Templates: save from the panel, apply to the target, delete (needs the core's templates).
TEST(gui_panel_stamp_templates) {
  QTemporaryDir tmp;
  const std::string dir = tmp.path().toStdString();
  AnnotProps probe;
  probe.type = AnnotType::Stamp;
  if (!saveStampTemplate(dir, "probe", probe) || !removeStampTemplate(dir, "probe")) {
    std::cerr << "  (skipped: stamp templates need the 0.5 core)\n";
    PropertyPanel panel;
    panel.setTemplateDir(tmp.path());
    FakeAnnots fake;
    panel.setHooks(fake.hooks());
    fake.props[std::make_pair(0, 0)] = shapeProps(kFieldStamp | kFieldColor);
    panel.showAnnotation(0, 0);
    auto* list = field<QComboBox>(panel, "templates");
    CHECK(list && list->count() == 1 && !field<QToolButton>(panel, "deleteTemplate")->isEnabled());
    return;
  }
  PropertyPanel panel;
  panel.resize(300, 700);
  panel.show();
  panel.setTemplateDir(tmp.path() + "/stamps");  // made on first save
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  AnnotProps a = shapeProps(PropertyPanel::toolFields(PageView::Tool::Stamp));
  a.type = AnnotType::Stamp;
  a.text = "PAID";
  a.color = {0, 122, 255, 255};
  a.shape = StampShape::Circle;
  a.ringText = "ACCOUNTS";
  fake.props[std::make_pair(0, 0)] = a;
  panel.showAnnotation(0, 0);
  answerDialogs({"Blue paid"});
  field<QToolButton>(panel, "saveTemplate")->click();
  auto* list = field<QComboBox>(panel, "templates");
  CHECK(list->count() == 2 && list->findData("Blue paid") == 1);
  CHECK(QFileInfo(tmp.path() + "/stamps").isDir());
  // Another stamp takes the template's look but keeps its place.
  AnnotProps b = a;
  b.text = "DRAFT";
  b.color = {255, 0, 0, 255};
  b.shape = StampShape::Rect;
  b.ringText.clear();
  b.rect = {10, 60, 90, 20};
  fake.props[std::make_pair(0, 1)] = b;
  panel.showAnnotation(0, 1);
  const int sets = fake.sets, snaps = fake.snapshots;
  list->setCurrentIndex(1);
  CHECK(fake.sets == sets + 1 && fake.snapshots == snaps + 1);
  const AnnotProps got = fake.props[std::make_pair(0, 1)];
  CHECK(got.text == "PAID" && got.color.b == 255 && got.shape == StampShape::Circle &&
        got.ringText == "ACCOUNTS" && got.rect.left == 10.f);
  // Delete asks first.
  answerMessageBoxes(QMessageBox::Yes);
  field<QToolButton>(panel, "deleteTemplate")->click();
  CHECK(list->count() == 1 && stampTemplateNames(tmp.path().toStdString() + "/stamps").empty());
}

// End to end with the real core: edits reach the PDF, one undo step per burst, drag to move.
// Skipped while Document::annotProps is the 0.5 stub.
TEST(gui_panel_end_to_end_real_core) {
  clearToolDefaults();
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "panel_e2e", 1));
  CHECK(v);
  if (!v) return;
  Document* d = w.currentDoc();
  findAction(w, "Stamp")->trigger();
  const QPoint at = v->toViewport(0, PointF{300, 400}).toPoint();
  QTest::mouseClick(v->viewport(), Qt::LeftButton, {}, at);
  const int idx = v->selectedAnnotIndex();
  AnnotProps p;
  CHECK(idx >= 0);
  if (idx < 0 || !d->annotProps(0, idx, &p)) {
    std::cerr << "  (skipped: needs the 0.5 core's annotProps)\n";
    w.currentTab()->dirty = false;
    return;
  }
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel && panel->mode() == PropertyPanel::Mode::Annotation && panel->targetIndex() == idx);
  CHECK(p.text == PropertyPanel::toolDefaults(PageView::Tool::Stamp).text && p.shape == StampShape::RoundRect);
  // Typing replaces the default text (the panel has the focus and the text selected).
  const size_t steps = w.currentTab()->history.undoSteps();
  auto* text = field<QPlainTextEdit>(*panel, "text");
  QTest::keyClicks(text, "OK");
  CHECK(d->annotProps(0, idx, &p) && p.text == "OK");
  auto* rotation = field<QSpinBox>(*panel, "rotation");
  rotation->setValue(20);
  rotation->setValue(25);
  CHECK(d->annotProps(0, idx, &p) && std::abs(p.rotation - 25) < 0.5f);
  CHECK(w.currentTab()->history.undoSteps() == steps + 2);  // text burst + rotation burst
  findAction(w, "&Undo")->trigger();  // the rotation burst
  CHECK(w.currentDoc()->annotProps(0, idx, &p) && std::abs(p.rotation) < 0.5f && p.text == "OK");
  // Select tool: drag the stamp by its body.
  findAction(w, "Select / Fill Forms")->trigger();
  v = w.currentTab()->view;
  d = w.currentDoc();
  RectF r0;
  for (const auto& a : d->annotations(0))
    if (a.index == idx) r0 = a.rect.normalized();
  QWidget* vp = v->viewport();
  const QPoint c = centre(v, 0, r0);
  QTest::mouseClick(vp, Qt::LeftButton, {}, c);
  CHECK(v->selectedAnnotIndex() == idx);
  QTest::mousePress(vp, Qt::LeftButton, {}, c);
  for (int i = 1; i <= 5; ++i) {
    const QPoint q = c + QPoint(10 * i, 0);
    QMouseEvent mv(QEvent::MouseMove, q, vp->mapToGlobal(q), Qt::NoButton, Qt::LeftButton, {});
    QApplication::sendEvent(vp, &mv);
  }
  QTest::mouseRelease(vp, Qt::LeftButton, {}, c + QPoint(50, 0));
  CHECK(d->annotProps(0, idx, &p) && p.rect.normalized().left > r0.left + 20 / v->zoom());
  // A rectangle drawn after the panel set a dashed default comes out dashed.
  findAction(w, "Rectangle")->trigger();
  auto* style = field<QComboBox>(*panel, "lineStyle");
  style->setCurrentIndex(style->findData(int(LineStyle::Dashed)));
  const QPoint a1 = v->toViewport(0, PointF{100, 200}).toPoint(), a2 = v->toViewport(0, PointF{200, 120}).toPoint();
  QTest::mousePress(vp, Qt::LeftButton, {}, a1);
  QMouseEvent mv(QEvent::MouseMove, a2, vp->mapToGlobal(a2), Qt::NoButton, Qt::LeftButton, {});
  QApplication::sendEvent(vp, &mv);
  QTest::mouseRelease(vp, Qt::LeftButton, {}, a2);
  const auto list = d->annotations(0);
  CHECK(!list.empty() && list.back().type == AnnotType::Square &&
        d->annotProps(0, list.back().index, &p) && p.lineStyle == LineStyle::Dashed);
  w.currentTab()->dirty = false;
  clearToolDefaults();
}

int main(int argc, char** argv) {
  QStandardPaths::setTestModeEnabled(true);  // the window's QSettings stay out of the user's
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QApplication app(argc, argv);
  QCoreApplication::setOrganizationName("EasyPdfTests");
  g_app = &app;
  initLibrary();
  int rc = runAllTests();
  shutdownLibrary();
  return rc;
}
