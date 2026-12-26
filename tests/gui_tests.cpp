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
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QMenu>
#include <QListWidget>
#include <QToolButton>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QAbstractItemView>
#include <QPainter>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QHash>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtCore/private/qzipwriter_p.h>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QCheckBox>
#include <QLabel>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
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
#include <QTranslator>
#include <map>

#include "easypdf/pluginstore.h"
#include "../src/app/pluginmanager.h"
#include "../src/app/convertdialogs.h"
#include "../src/app/dialogs.h"
#include "../src/app/doctabs.h"
#include "../src/app/engineguard.h"
#include "../src/app/toolspanel.h"
#include "easypdf/convert.h"
#include "easypdf/ocr.h"
#include "easypdf/plugins.h"
#include "easypdf/xfa.h"
#include "../src/app/instance.h"
#include "../src/app/mainwindow.h"
#include "../src/app/pageview.h"
#include "../src/app/ruler.h"
#include <QSplitter>
#include "../src/app/splitview.h"
#include "../src/app/theme.h"
#include "../src/app/propertypanel.h"
#include "easypdf/annotprops.h"
#include "stampvault.h"  // not fileio.h: <windows.h> defines near
#include "../src/app/sidebar.h"
#include "../src/app/signdialogs.h"
#include "../src/app/sealdialogs.h"
#include "easypdf/sealauth.h"
#include "easypdf/seallog.h"
#include "easypdf/signature.h"
#include "easypdf/structure.h"
#include "easypdf/perflog.h"
#include "test_support.h"
#include <QProgressDialog>
#include <QThread>
#ifdef _WIN32
#define EXE_SUFFIX ".exe"
#else
#define EXE_SUFFIX ""
#endif
#include "mock_sign.h"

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

TEST(gui_zoom_keeps_view_centre_on_the_page) {
  Fixture f(makeTextDoc(3));
  PageView& v = f.view;
  const QPointF c(v.viewport()->width() / 2.0, v.viewport()->height() / 2.0);
  v.setZoom(2.0f);  // wider than the view
  v.horizontalScrollBar()->setValue(v.horizontalScrollBar()->maximum() / 3);
  v.verticalScrollBar()->setValue(v.pageRectInViewport(1).top() + v.verticalScrollBar()->value() + 300);
  const int page = v.pageAt(c.toPoint());
  CHECK(page == 1);
  const PointF p0 = v.toPage(page, c);
  auto same = [&](bool x) {
    const PointF p = v.toPage(page, c);
    return std::abs(p.y - p0.y) < 2 && (!x || std::abs(p.x - p0.x) < 2);
  };
  v.zoomIn();
  CHECK(same(true));
  v.zoomIn();
  CHECK(same(true));
  v.zoomOut();
  CHECK(same(true));
  QWheelEvent wheel(c, v.viewport()->mapToGlobal(c), {}, {0, -120}, Qt::NoButton, Qt::ControlModifier,
                    Qt::NoScrollPhase, false);
  QCoreApplication::sendEvent(v.viewport(), &wheel);
  CHECK(v.zoom() < 2.4f && same(true));
  v.setZoom(0.5f);  // narrower than the view: centred across, same line down
  CHECK(same(false));
}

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
// Auto bookmarks run on a worker thread behind a progress dialog; the view keeps painting.
TEST(gui_auto_bookmarks_in_background) {
  QDir dir(tabsDir());
  const QString path = dir.filePath("headings.pdf");
  {
    auto d = makeHeadingDoc(40);
    QFile f(path);
    const auto bytes = d->saveToMemory();
    CHECK(f.open(QIODevice::WriteOnly) && f.write(reinterpret_cast<const char*>(bytes.data()), qint64(bytes.size())) > 0);
  }
  MainWindow w;
  w.resize(1000, 800);
  w.show();
  w.openFiles({path});
  QTest::qWait(50);
  CHECK(w.currentDoc() && w.currentDoc()->outlineChildren().empty());
  int painted = 0;
  QTimer repaint;  // paint and render pages all through the scan
  QObject::connect(&repaint, &QTimer::timeout, [&] {
    w.currentTab()->view->viewport()->repaint();
    ++painted;
  });
  repaint.start(1);
  QAction* a = findAction(w, "Auto &Bookmarks from Headings");
  CHECK(a);
  if (a) a->trigger();
  repaint.stop();
  CHECK(engineJobs() == 0);
  CHECK(w.currentDoc() && w.currentDoc()->outlineChildren().size() == 40);
  std::printf("  auto bookmarks: %d repaints during the scan\n", painted);
}

// 0.7.7: a big file (over 1000 pages) is scanned by easypdf-cli processes, each a block of
// pages: the same bookmarks as one scan here; Cancel stops the processes.
TEST(gui_auto_bookmarks_in_processes) {
  const QString path = QDir(tabsDir()).filePath("headings_big.pdf");
  std::string expect;
  {
    auto d = makeHeadingDoc(50), part = makeHeadingDoc(50);  // copies: one page at a time is slow
    for (int i = 1; i < 34; ++i) d->importPages(*part);
    CHECK(d->pageCount() == 1700 && d->save(path.toStdString(), false));
    auto back = Document::open(path.toStdString());
    for (const auto& o : detectHeadings(*back, 3, 1.2f)) expect += std::to_string(o.page) + o.title + ";";
  }
  const bool processes = QThread::idealThreadCount() >= 3 &&
                         QFileInfo::exists(QApplication::applicationDirPath() + "/easypdf-cli" + EXE_SUFFIX);
  perf::setEnabled(true);
  QFile::remove(QString::fromStdString(perf::logPath()));
  MainWindow w;
  w.resize(1000, 800);
  w.show();
  qputenv("EASYPDF_STREAM_MIN_MB", "0");  // Windows reads files under 32 MB into memory
  w.openFiles({path});
  qunsetenv("EASYPDF_STREAM_MIN_MB");
  QTest::qWait(50);
  QAction* a = findAction(w, "Auto &Bookmarks from Headings");
  CHECK(a && w.currentDoc() && w.currentDoc()->lazyPageSizes());
  if (!a || !w.currentDoc()) return;
  QTimer cancel;  // first run: Cancel while the processes run (before the dialog even shows)
  QObject::connect(&cancel, &QTimer::timeout, [&] {
    for (QWidget* t : QApplication::topLevelWidgets())
      if (auto* pd = qobject_cast<QProgressDialog*>(t)) emit pd->canceled(), cancel.stop();
  });
  cancel.start(5);
  a->trigger();
  cancel.stop();
  CHECK(w.currentDoc()->outlineChildren().empty() && engineJobs() == 0);
  a->trigger();
  CHECK(engineJobs() == 0);
  std::string got;
  for (const auto& o : w.currentDoc()->outline()) got += std::to_string(o.page) + o.title + ";";
  CHECK(!expect.empty() && got == expect);
  QFile log(QString::fromStdString(perf::logPath()));
  const QByteArray text = log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
  perf::setEnabled(false);
  if (processes) CHECK(text.contains("headings: scanned by processes"));
  std::printf("  auto bookmarks in %s\n", processes ? "processes" : "this process (no easypdf-cli or few cores)");
}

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
#if defined(Q_OS_MACOS)
  return;  // macOS itself keeps one instance and hands it files as FileOpen events
#endif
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
  // Once the event loop has ended nothing is handed over any more: a new launch opens its
  // files itself, at once, even if the old process is slow to exit.
  instance::stopListening();
  QElapsedTimer t;
  t.start();
  CHECK(!instance::forwardOrListen({a}, key));
  CHECK(t.elapsed() < 1000);
  instance::stopListening();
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

namespace {
void saveShot(const QImage& img, const char* name);
}

// The Plugins window gets a plugin from a release (a local server stands in for GitHub): the
// list, the download, the SHA-256 check and unpacking into the plugins folder; a damaged
// download is refused and leaves the plugin as it was.
TEST(gui_plugin_download) {
  QTemporaryDir tmp;
  const QByteArray oldPath = qgetenv("EASYPDF_PLUGIN_PATH"), oldUrl = qgetenv("EASYPDF_PLUGIN_URL");
  qputenv("EASYPDF_PLUGIN_PATH", QDir::toNativeSeparators(tmp.path() + "/plugins").toLocal8Bit());
  QDir().mkpath(tmp.path() + "/plugins");
  qputenv("EASYPDF_PLUGIN_PATH_ONLY", "1");  // never the build's own plugins folder
  QTranslator tr;  // EASYPDF_SHOT_QM=<easypdf_zh_CN.qm>: the shots in Chinese
  const QString qm = qEnvironmentVariable("EASYPDF_SHOT_QM");
  if (!qm.isEmpty() && tr.load(qm)) QCoreApplication::installTranslator(&tr);
  const QString damaged = QCoreApplication::translate(
      "Plugins", "The download is damaged (its checksum does not match). Please try again.").left(8);
#if defined(Q_OS_WIN)
  const QString lib = "easypdf-office.dll";
#elif defined(Q_OS_MACOS)
  const QString lib = "libeasypdf-office.dylib";
#else
  const QString lib = "libeasypdf-office.so";
#endif
  QByteArray zipData;
  {
    const QString z = tmp.path() + "/p.zip";
    QZipWriter w(z);
    w.addDirectory("plugins/office");
    w.addFile("plugins/office/" + lib, QByteArray("not a real library"));
    w.addFile("plugins/office/note.txt", QByteArray("note"));
    w.close();
    QFile f(z);
    CHECK(f.open(QIODevice::ReadOnly));
    zipData = f.readAll();
  }
  const QByteArray sha = QCryptographicHash::hash(zipData, QCryptographicHash::Sha256).toHex();
  QHash<QByteArray, QByteArray> files;
  files["/" + QByteArray::fromStdString(easypdf::store::manifestName())] =
      "# test\noffice p.zip " + QByteArray::number(zipData.size()) + " " + sha + "\n";
  files["/p.zip"] = zipData;
  QTcpServer server;
  CHECK(server.listen(QHostAddress::LocalHost));
  QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
    QTcpSocket* c = server.nextPendingConnection();
    QObject::connect(c, &QTcpSocket::readyRead, c, [c, &files] {
      const QByteArray req = c->peek(8192);
      if (!req.contains("\r\n\r\n")) return;
      const QByteArray path = req.split(' ').value(1);
      const auto it = files.constFind(path);
      const QByteArray body = it == files.constEnd() ? QByteArray() : *it;
      c->write((it == files.constEnd() ? "HTTP/1.1 404 Not Found\r\n" : "HTTP/1.1 200 OK\r\n") +
               QByteArray("Content-Length: ") + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" +
               body);
      c->disconnectFromHost();
    });
    QObject::connect(c, &QTcpSocket::disconnected, c, &QObject::deleteLater);
  });
  qputenv("EASYPDF_PLUGIN_URL", "http://127.0.0.1:" + QByteArray::number(server.serverPort()) + "/");
  // Closes the window when it shows `text` (or after 30 s).
  auto runWindow = [](const QString& text, bool* seen) {
    QElapsedTimer clock;
    clock.start();
    QTimer t;
    QObject::connect(&t, &QTimer::timeout, [&] {
      QWidget* m = QApplication::activeModalWidget();
      if (!m) return;
      for (QLabel* l : m->findChildren<QLabel*>())
        if (!text.isEmpty() && l->text().contains(text)) *seen = true;
      if (*seen || clock.elapsed() > 30000) {
        saveShot(m->grab().toImage(), text.isEmpty() ? "plugins-installed" : "plugins-damaged");
        m->close();
      }
    });
    t.start(100);
    return pluginManagerDialog(nullptr, "office");
  };
  bool seen = false;
  CHECK(runWindow({}, &seen));
  const QString dir = tmp.path() + "/plugins/office";
  CHECK(QFile::exists(dir + "/" + lib) && QFile::exists(dir + "/note.txt"));
  {
    QFile rec(dir + "/.package");  // closed again: Windows cannot delete an open file
    CHECK(rec.open(QIODevice::ReadOnly) && rec.readAll().contains(sha));
  }
  // The release now has a damaged copy: not used, the installed one stays.
  files["/p.zip"] = zipData + "x";
  seen = false;
  CHECK(!runWindow(damaged, &seen) && seen);
  CHECK(QFile::exists(dir + "/note.txt"));
#ifndef Q_OS_WIN
  // Linux and macOS packages are .tar.xz with the plugin under bin/plugins/<id>/: an update.
  {
    const QString src = tmp.path() + "/tarsrc/bin/plugins/office";
    QDir().mkpath(src);
    QFile n(src + "/note2.txt");
    CHECK(n.open(QIODevice::WriteOnly) && n.write("two") == 3);
    n.close();
    QFile::copy(dir + "/" + lib, src + "/" + lib);
    CHECK(QProcess::execute("tar", {"-cJf", tmp.path() + "/p.tar.xz", "-C", tmp.path() + "/tarsrc", "bin"}) == 0);
    QFile f(tmp.path() + "/p.tar.xz");
    CHECK(f.open(QIODevice::ReadOnly));
    const QByteArray tarData = f.readAll();
    files["/" + QByteArray::fromStdString(easypdf::store::manifestName())] =
        "office p.tar.xz " + QByteArray::number(tarData.size()) + " " +
        QCryptographicHash::hash(tarData, QCryptographicHash::Sha256).toHex() + "\n";
    files["/p.tar.xz"] = tarData;
    seen = false;
    CHECK(runWindow({}, &seen));
    CHECK(QFile::exists(dir + "/note2.txt") && !QFile::exists(dir + "/note.txt"));
  }
#endif
  bool later = true;
  std::string err;
  CHECK(easypdf::store::remove("office", &later, &err) && !later && !QFile::exists(dir + "/note.txt"));
  qputenv("EASYPDF_PLUGIN_PATH", oldPath);
  if (oldPath.isEmpty()) qunsetenv("EASYPDF_PLUGIN_PATH");
  qputenv("EASYPDF_PLUGIN_URL", oldUrl);
  if (oldUrl.isEmpty()) qunsetenv("EASYPDF_PLUGIN_URL");
  qunsetenv("EASYPDF_PLUGIN_PATH_ONLY");
  QCoreApplication::removeTranslator(&tr);
}

// Release check with the real packages: EASYPDF_TEST_PLUGIN_URL=<folder served over http with the
// packages and the plugin list>. Downloads every plugin into a scratch folder; skipped otherwise.
TEST(gui_plugin_real_packages) {
  const QByteArray url = qgetenv("EASYPDF_TEST_PLUGIN_URL");
  if (url.isEmpty()) return;
  QTemporaryDir tmp;
  qputenv("EASYPDF_PLUGIN_PATH", QDir::toNativeSeparators(tmp.path()).toLocal8Bit());
  qputenv("EASYPDF_PLUGIN_PATH_ONLY", "1");
  qputenv("EASYPDF_PLUGIN_URL", url);
  for (const char* id : {"ocr", "ocr-small", "sign", "office", "xfa"}) {
    QTimer t;
    QElapsedTimer clock;
    clock.start();
    QObject::connect(&t, &QTimer::timeout, [&] {
      if (QWidget* m = QApplication::activeModalWidget(); m && clock.elapsed() > 120000) m->close();
    });
    t.start(500);
    CHECK(pluginManagerDialog(nullptr, id));
    CHECK(std::strncmp(id, "ocr-", 4) ? easypdf::pluginAvailable(id) : !easypdf::ocrModelDir(id + 4).empty());
  }
  CHECK(easypdf::xfaEngineInstalled());
  qunsetenv("EASYPDF_PLUGIN_PATH");
  qunsetenv("EASYPDF_PLUGIN_PATH_ONLY");
  qunsetenv("EASYPDF_PLUGIN_URL");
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

// ---------------------------------------------------------------- memory (0.5)
// The sidebar's bookmark tree keeps working after the document is reopened (Document::reload):
// read levels get their new handles, unread levels open with the right children.
TEST(gui_reload_keeps_bookmark_tree) {
  if (!hasStructureSupport()) return;
  auto base = makeTextDoc(3);
  OutlineItem deep{"Section 1.1.1", 2, -1, {}};
  std::vector<OutlineItem> many{
      {"Chapter 1", 0, -1, {{"Section 1.1", 1, -1, {deep}}, {"Section 1.2", 2, -1, {}}}}};
  for (int i = 2; i <= 40; ++i)
    many.push_back({"Chapter " + std::to_string(i), i % 3, -1, {{"Part " + std::to_string(i), 1, -1, {}}}});
  auto made = applyTransform(*base, [&](const Bytes& in, const std::string& pw, Bytes* out, std::string* e) {
    return writeOutline(in, pw, many, out, e);
  });
  CHECK(made);
  if (!made) return;
  const QString path = QDir(tabsDir()).filePath("reload_outline.pdf");
  CHECK(made->save(path.toStdString()));
  qputenv("EASYPDF_STREAM_MIN_MB", "0");
  auto doc = Document::open(path.toStdString());
  qunsetenv("EASYPDF_STREAM_MIN_MB");
  CHECK(doc && doc->isStreamed());
  if (!doc) return;
  Sidebar sb;
  sb.setDocument(doc.get());
  QTreeWidget* tree = sb.bookmarkTree();
  CHECK(tree->topLevelItemCount() == 40);
  QTreeWidgetItem* ch1 = tree->topLevelItem(0);
  ch1->setExpanded(true);  // reads level 2 of chapter 1 only
  CHECK(ch1->childCount() == 2);
  CHECK(doc->reload() && doc->reloadCount() == 1);
  ch1->child(0)->setExpanded(true);  // a handle read before the reload
  CHECK(ch1->child(0)->childCount() == 1 && ch1->child(0)->child(0)->text(0) == "Section 1.1.1");
  QTreeWidgetItem* ch7 = tree->topLevelItem(6);
  ch7->setExpanded(true);
  CHECK(ch7->childCount() == 1 && ch7->child(0)->text(0) == "Part 7");
  CHECK(doc->reload());
  auto items = sb.outlineItems();  // every level, after a second reload
  CHECK(items.size() == 40 && items[0].children[0].children.size() == 1 &&
        items[39].children.size() == 1 && items[39].children[0].title == "Part 40");
  // An edit in the tree: the document is not reloaded any more (the tree would not match it).
  sb.renameBookmark(ch7->child(0), "Part seven");
  CHECK(!doc->canReload());
  sb.setDocument(nullptr);
}

// With a parse budget, a window reopens an untouched document while it lists the comments of
// every page (and while scrolling); the list is complete, the view still shows its page.
// After an edit nothing is reopened.
TEST(gui_reload_on_parse_budget) {
  QDir dir(tabsDir());
  const QString path = dir.filePath("budget.pdf");
  {
    auto d = makeTextDoc(60);
    for (int p = 0; p < 60; p += 6) CHECK(d->addNote(p, {300, 300}, "note " + std::to_string(p + 1)));
    CHECK(d->save(path.toStdString()));
  }
  const uint64_t budget = Document::parseBudget();
  qputenv("EASYPDF_STREAM_MIN_MB", "0");
  MainWindow w;
  w.resize(900, 700);
  w.show();
  w.openFiles({path});
  qunsetenv("EASYPDF_STREAM_MIN_MB");
  Document* doc = w.currentDoc();
  CHECK(doc && doc->isStreamed() && doc->canReload());
  if (!doc) return;
  PageView* view = w.currentTab()->view;
  QTest::qWait(30);  // let the first layout (tools pane, fit width) settle before jumping
  view->goToPage(20);
  QTest::qWait(30);
  CHECK(view->currentPage() == 20);
  Document::setParseBudget(1);  // every check reloads
  auto* side = w.findChild<Sidebar*>();
  auto* list = qobject_cast<QTreeWidget*>(side->widget(2));
  side->setCurrentWidget(list);
  CHECK(QTest::qWaitFor([&] { return !side->commentsPending(); }, 5000));
  CHECK(list->topLevelItemCount() == 10 && list->topLevelItem(9)->text(2) == "note 55");
  CHECK(doc->reloadCount() > 0);
  CHECK(view->currentPage() == 20);
  view->viewport()->repaint();
  CHECK(doc->pageText(20).find("Hello World page 21") != std::string::npos);
  const int afterList = doc->reloadCount();
  for (int p = 21; p < 40; ++p) {
    view->goToPage(p);
    view->viewport()->repaint();
    QApplication::processEvents();
  }
  CHECK(doc->reloadCount() > afterList);  // the paint's check
  // An edit (undo snapshot first): never reopened again, the edit stays.
  CHECK(view->addStamp(30, {300, 400}, "APPROVED"));
  CHECK(!doc->canReload());
  const int n = doc->reloadCount();
  for (int p = 0; p < 60; p += 3) {
    view->goToPage(p);
    view->viewport()->repaint();
    QApplication::processEvents();
  }
  CHECK(doc->reloadCount() == n && doc->annotations(30).size() == 2);  // its note and the stamp
  // The first snapshot was the file itself (a copy, not a rewrite): undo gives it back as is.
  QFile file(path);
  CHECK(file.open(QIODevice::ReadOnly));
  const QByteArray original = file.readAll();
  QAction* undo = findAction(w, "&Undo");
  CHECK(undo && undo->isEnabled());
  if (undo) undo->trigger();
  Document* back = w.currentDoc();
  CHECK(back && back->annotations(30).size() == 1);
  const std::vector<uint8_t> bytes = back ? back->sourceBytes() : std::vector<uint8_t>();
  CHECK(QByteArray(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())) ==
        original);
  Document::setParseBudget(budget);
}

// Rendered pages are bounded by bytes as well as by count; the pages on screen always stay.
TEST(gui_page_cache_bytes_bounded) {
  Fixture f(makeTextDoc(30));
  f.view.setZoom(3.0f);  // about 17 MB a page
  qint64 most = 0;
  for (int p = 0; p < 30; ++p) {
    f.view.goToPage(p);
    f.view.viewport()->repaint();
    most = std::max(most, f.view.cachedBytes());
  }
  const qint64 page = qint64(612 * 3) * (792 * 3) * 4;
  std::printf("  zoom 300%%: at most %.1f MB of rendered pages (%d pages)\n", most / 1048576.0,
              f.view.cachedPages());
  CHECK(most <= (qint64(64) << 20) + 2 * page && f.view.cachedPages() >= 1);
  CHECK(f.view.cachedPages() < 24);
  // Scrolling back to the page before: still cached (recent), shown without rendering again.
  f.view.goToPage(28);
  f.view.viewport()->repaint();
  CHECK(f.view.cachedPages() >= 2);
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

// ---------------------------------------------------------------- split view and rulers
namespace {
// A window showing `path` (fit width), and the view of its tab.
struct SplitWin {
  MainWindow w;
  explicit SplitWin(const QString& path, QSize size = {1100, 900}) {
    w.resize(size);
    w.show();
    w.openFile(path);
    QTest::qWait(30);
  }
  DocumentTab* tab() { return w.currentTab(); }
  QSplitter* split() { return tab() ? split::of(tab()->view) : nullptr; }
  bool trigger(const QString& text) {
    QAction* a = findAction(w, text);
    if (!a || !a->isEnabled()) return false;
    a->trigger();
    QTest::qWait(10);
    return true;
  }
  int pageBox() {
    for (QSpinBox* b : w.findChildren<QSpinBox*>())
      if (b->toolTip() == "Page") return b->value();
    return -1;
  }
};
PageView* pane(QSplitter* s, int i) { return static_cast<PageView*>(s->widget(i)); }
void pressIn(PageView* v, QPoint p = {5, 5}) {  // a click in the gray margin: activates the pane
  QTest::mousePress(v->viewport(), Qt::LeftButton, {}, p);
  QTest::mouseRelease(v->viewport(), Qt::LeftButton, {}, p);
}
std::vector<int> visiblePages(PageView* v) {
  std::vector<int> out;
  for (int i = 0; i < v->document()->pageCount(); ++i)
    if (v->pageRectInViewport(i).intersects(v->viewport()->rect())) out.push_back(i);
  return out;
}
// A long PDF from scripts/make-big-pdf.py (falls back to text pages without Python).
QString bigPdf(int pages) {
  const QString out = QDir::temp().filePath(QString("easypdf_split_%1.pdf").arg(pages));
  if (QFileInfo::exists(out)) return out;
  const QString script = QString(EASYPDF_SIGN_TEST_DATA) + "/../../../scripts/make-big-pdf.py";
  QProcess::execute("python3", {"-I", script, out, "--pages", QString::number(pages), "--kb", "2",
                                "--every", "10", "--kids", "1"});
  if (!QFileInfo::exists(out)) makeTextDoc(pages)->save(out.toStdString(), false);
  return out;
}
}  // namespace

TEST(gui_split_orientations_and_independent_panes) {
  SplitWin s(writeDoc(QDir(tabsDir()), "split_six", 6));
  CHECK(s.tab() && !s.split() && !s.tab()->view->peer());
  QAction* un = findAction(s.w, "Re&move Split");
  CHECK(un && !un->isEnabled());
  CHECK(s.trigger("Split &Vertically"));  // side by side
  QSplitter* sv = s.split();
  CHECK(sv && sv->orientation() == Qt::Horizontal && sv->count() == 2);
  if (!sv) return;
  PageView* a = pane(sv, 0);
  PageView* b = pane(sv, 1);
  CHECK(a == s.tab()->view && b->peer() == a && a->peer() == b && split::host(a) == sv);
  CHECK(a->isVisible() && b->isVisible() && b->document() == a->document());
  CHECK(std::abs(a->width() - b->width()) <= 2 && a->height() == b->height());
  CHECK(un->isEnabled());
  CHECK(s.trigger("Split &Horizontally"));  // the same split turned: one above the other
  CHECK(s.split() == sv && sv->orientation() == Qt::Vertical && sv->count() == 2);
  CHECK(std::abs(a->height() - b->height()) <= 2 && a->width() == b->width());
  // Each pane keeps its own page and zoom; the pane last clicked drives the page box.
  a->goToPage(0);
  b->goToPage(4);
  b->setZoom(2.0f);
  QApplication::processEvents();
  CHECK(a->currentPage() == 0 && b->currentPage() == 4);
  CHECK(std::abs(b->zoom() - 2.0f) < 0.01f && std::abs(a->zoom() - 2.0f) > 0.05f);
  pressIn(b);
  QApplication::processEvents();
  CHECK(s.tab()->view == b && s.pageBox() == 5);  // the tab's view is its active pane
  // Tools follow the active pane.
  QAction* hand = findAction(s.w, "Hand");
  CHECK(hand);
  if (hand) hand->trigger();
  CHECK(b->tool() == PageView::Tool::Hand);
  pressIn(a);
  QApplication::processEvents();
  CHECK(s.tab()->view == a && a->tool() == PageView::Tool::Hand && s.pageBox() == 1);
  QSpinBox* box = nullptr;  // the page box moves the active pane only
  for (QSpinBox* sb : s.w.findChildren<QSpinBox*>())
    if (sb->toolTip() == "Page") box = sb;
  if (box) box->setValue(3);
  CHECK(a->currentPage() == 2 && b->currentPage() == 4);
}

TEST(gui_split_edit_shows_in_both_and_undo) {
  SplitWin s(writeDoc(QDir(tabsDir()), "split_edit", 2));
  CHECK(s.trigger("Split &Vertically"));
  QSplitter* sv = s.split();
  if (!sv) return;
  PageView* a = pane(sv, 0);
  PageView* b = pane(sv, 1);
  a->goToPage(0);
  b->goToPage(0);
  a->viewport()->repaint();
  b->viewport()->repaint();
  const QImage before = a->viewport()->grab().toImage();
  pressIn(b);
  CHECK(b->addStamp(0, {300, 500}, "APPROVED"));  // edited in the right pane
  QApplication::processEvents();
  a->viewport()->repaint();
  const QImage after = a->viewport()->grab().toImage();
  CHECK(before != after);  // ... shows in the left one
  CHECK(s.tab()->dirty && s.tab()->history.canUndo());
  Document* old = s.w.currentDoc();
  CHECK(s.trigger("&Undo"));  // a new document: both panes move to it
  Document* now = s.w.currentDoc();
  CHECK(now && now != old && a->document() == now && b->document() == now);
  CHECK(now && now->annotations(0).empty());
  a->viewport()->repaint();
  CHECK(a->viewport()->grab().toImage() == before);  // and both kept their position
  CHECK(s.trigger("&Redo"));
  CHECK(s.w.currentDoc()->annotations(0).size() == 1 && b->document() == s.w.currentDoc());
  // Form repaints reach both panes, whichever installed the callback.
  CHECK(s.w.currentDoc()->onFormInvalidate != nullptr);
  // A structure change (rotate) relays out both.
  const QRect r0 = b->pageRectInViewport(0);
  CHECK(s.trigger("Rotate &Left"));
  CHECK(a->document() == s.w.currentDoc() && b->document() == s.w.currentDoc());
  CHECK(b->pageRectInViewport(0).size() != r0.size());
  // Save with a split.
  QAction* save = findAction(s.w, "&Save");
  if (save) save->trigger();
  CHECK(!s.tab()->dirty);
}

// Undo replaces the document; the view stays on its page (it used to jump to the top).
TEST(gui_undo_keeps_position) {
  SplitWin s(writeDoc(QDir(tabsDir()), "undo_pos", 12));
  PageView* v = s.tab()->view;
  v->goToPage(7);
  QApplication::processEvents();
  const int y = v->verticalScrollBar()->value();
  CHECK(v->currentPage() == 7 && v->addStamp(7, {300, 400}, "OK"));
  CHECK(s.trigger("&Undo"));
  CHECK(v->verticalScrollBar()->value() == y && v->currentPage() == 7);
}

TEST(gui_split_trim_keeps_both_panes_pages) {
  SplitWin s(bigPdf(300), {1000, 700});
  Document* doc = s.w.currentDoc();
  CHECK(doc && doc->pageCount() == 300);
  if (!doc || !s.trigger("Split &Horizontally")) return;
  QSplitter* sv = s.split();
  PageView* a = pane(sv, 0);
  PageView* b = pane(sv, 1);
  a->goToPage(120);
  a->viewport()->repaint();
  QApplication::processEvents();
  const std::vector<int> shown = visiblePages(a);
  CHECK(!shown.empty());
  int most = 0;
  bool kept = true;
  for (int p = 0; p < 300; p += 3) {  // the other pane reads through the whole document
    b->goToPage(p);
    b->viewport()->repaint();
    QApplication::processEvents();
    most = std::max(most, doc->loadedPageCount());
    for (int q : shown) kept &= doc->isPageLoaded(q);
    for (int q : visiblePages(b)) kept &= doc->isPageLoaded(q);
  }
  std::printf("  300 pages, two panes: at most %d parsed\n", most);
  CHECK(kept);
  CHECK(most <= PageView::kMaxLoadedPages + 8);
  // Trimming from the first pane keeps the second pane's pages as well.
  a->trimLoadedPages();
  for (int q : visiblePages(b)) CHECK(doc->isPageLoaded(q));
}

TEST(gui_split_remove_close_and_tabs) {
  QDir dir(tabsDir());
  const QString form = dir.filePath("split_form.pdf");
  CHECK(makeFormDoc()->save(form.toStdString()));
  const QString other = writeDoc(dir, "split_other", 3);
  auto w = std::make_unique<MainWindow>();
  w->resize(1000, 800);
  w->show();
  w->openFiles({other, form});
  QTest::qWait(30);
  CHECK(w->tabCount() == 2 && w->currentIndex() == 1);
  findAction(*w, "Split &Vertically")->trigger();
  QSplitter* sv = split::of(w->currentTab()->view);
  CHECK(sv);
  if (!sv) return;
  PageView* b = pane(sv, 1);
  // Focus the form field in the second pane.
  const QPoint p = b->toViewport(0, PointF{150, 710}).toPoint();
  QTest::mousePress(b->viewport(), Qt::LeftButton, {}, p);
  QTest::mouseRelease(b->viewport(), Qt::LeftButton, {}, p);
  CHECK(w->currentTab()->view == b);
  // Switching tabs away and back shows the split with its active pane.
  w->setCurrentIndex(0);
  QTest::qWait(10);
  CHECK(!sv->isVisible() && w->currentTab()->view->isVisible());
  w->setCurrentIndex(1);
  QTest::qWait(10);
  CHECK(sv->isVisible() && w->currentTab()->view == b);
  // Remove the split: the active pane (b) stays as the tab's view.
  QPointer<PageView> gone = pane(sv, 0);
  QPointer<QSplitter> gsv = sv;
  findAction(*w, "Re&move Split")->trigger();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(!gone && !gsv);
  CHECK(w->currentTab()->view == b && !b->peer() && b->isVisible());
  CHECK(!findAction(*w, "Re&move Split")->isEnabled());
  w->currentDoc()->onFormInvalidate(0);  // the remaining pane's callback
  w->currentDoc()->releasePage(0);       // the field loses focus: repaint callback, no crash
  // Close a tab while it is split (field focused in the second pane).
  findAction(*w, "Split &Horizontally")->trigger();
  sv = split::of(w->currentTab()->view);
  CHECK(sv);
  if (!sv) return;
  PageView* c = pane(sv, 1);
  const QPoint q = c->toViewport(0, PointF{150, 710}).toPoint();
  QTest::mousePress(c->viewport(), Qt::LeftButton, {}, q);
  QTest::mouseRelease(c->viewport(), Qt::LeftButton, {}, q);
  w->currentTab()->dirty = false;
  CHECK(w->closeTab(1));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(w->tabCount() == 1 && w->currentTab()->path == other);
  // The last tab with a split: its view becomes the empty window's view.
  findAction(*w, "Split &Vertically")->trigger();
  CHECK(split::of(w->currentTab()->view));
  CHECK(w->closeTab(0));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  CHECK(w->tabCount() == 0 && w->findChildren<PageView*>().size() == 1);
  // Reopen, split, and destroy the window with the split in place.
  w->openFile(other);
  findAction(*w, "Split &Vertically")->trigger();
  CHECK(split::of(w->currentTab()->view));
  w.reset();
}

TEST(gui_ruler_ticks) {
  using ruler::Unit;
  auto majors = [](const std::vector<ruler::Tick>& t) {
    QStringList l;
    for (const auto& k : t)
      if (k.level == 0) l << k.label;
    return l;
  };
  auto step = [](const std::vector<ruler::Tick>& t) {  // px between the first two majors
    double a = -1;
    for (const auto& k : t)
      if (k.level == 0) {
        if (a >= 0) return k.pos - a;
        a = k.pos;
      }
    return -1.0;
  };
  auto pt = ruler::ticks(10, 500, 1.0, Unit::Points);
  CHECK(majors(pt).mid(0, 3) == QStringList({"0", "50", "100"}));
  CHECK(std::abs(step(pt) - 50) < 1e-6 && pt.front().pos >= 0 && pt.front().pos < 10.5);
  for (const auto& k : pt)
    if (k.level == 0) {
      CHECK(std::abs(k.pos - 10) < 1e-6);  // the first major is the origin
      break;
    }
  auto mm = ruler::ticks(10, 500, 1.0, Unit::Millimetres);
  CHECK(majors(mm).mid(0, 3) == QStringList({"0", "20", "40"}));
  CHECK(std::abs(step(mm) - 20 * 72 / 25.4) < 1e-6);
  auto cm = ruler::ticks(10, 500, 1.0, Unit::Centimetres);
  CHECK(majors(cm).mid(0, 3) == QStringList({"0", "2", "4"}));
  auto in = ruler::ticks(0, 500, 1.0, Unit::Inches);
  CHECK(majors(in).mid(0, 3) == QStringList({"0", "1", "2"}));
  int eighths = 0;  // 1 in = 72 px: eighths, the half inch longer
  for (const auto& k : in) eighths += k.pos > 0 && k.pos < 72;
  CHECK(eighths == 7 && in[4].level == 1 && in[1].level == 2);
  // Zoom: 4x makes 10 pt majors 40 px apart; fine inch fractions get decimals.
  auto z4 = ruler::ticks(0, 400, 4.0, Unit::Points);
  CHECK(majors(z4).mid(0, 3) == QStringList({"0", "10", "20"}) && std::abs(step(z4) - 40) < 1e-6);
  auto zin = ruler::ticks(0, 400, 4.0, Unit::Inches);
  CHECK(majors(zin).mid(0, 3) == QStringList({"0", "0.25", "0.5"}));
  // Left of the page: negative positions; only what lies in [0, length].
  auto neg = ruler::ticks(100, 300, 1.0, Unit::Points);
  CHECK(majors(neg).mid(0, 3) == QStringList({"-100", "-50", "0"}));
  for (const auto& k : neg) CHECK(k.pos >= -1e-6 && k.pos <= 300 + 1e-6);
  CHECK(ruler::ticks(0, 0, 1, Unit::Points).empty() && ruler::ticks(0, 100, 0, Unit::Points).empty());
  // Far zoomed in or out the tick count stays bounded by the length.
  CHECK(ruler::ticks(-1e6, 2000, 0.1, Unit::Millimetres).size() < 500);
  CHECK(ruler::ticks(0, 2000, 8.0, Unit::Inches).size() < 500);
}

TEST(gui_rulers_toggle_marker_zoom_and_units) {
  QSettings().remove("rulers");
  QSettings().remove("rulerUnit");
  SplitWin s(writeDoc(QDir(tabsDir()), "rulers_doc", 3));
  PageView* v = s.tab()->view;
  CHECK(!ruler::of(v, Qt::Horizontal));  // off by default: nothing built
  const QRect vp0 = v->viewport()->geometry();
  CHECK(s.trigger("&Rulers"));
  ruler::Ruler* top = ruler::of(v, Qt::Horizontal);
  ruler::Ruler* left = ruler::of(v, Qt::Vertical);
  CHECK(top && left && QSettings().value("rulers").toBool());
  if (!top || !left) return;
  const QRect vp = v->viewport()->geometry();
  CHECK(vp.top() == vp0.top() + ruler::kThickness && vp.left() == vp0.left() + ruler::kThickness);
  // The top strip also covers the corner square (the unit).
  CHECK(top->geometry() == QRect(vp.left() - ruler::kThickness, vp.top() - ruler::kThickness,
                                 vp.width() + ruler::kThickness, ruler::kThickness));
  CHECK(left->geometry() == QRect(vp.left() - ruler::kThickness, vp.top(), ruler::kThickness, vp.height()));
  CHECK(top->isVisible() && left->isVisible());
  // The origin is the page's top-left corner; the cursor marker follows the mouse.
  v->setZoom(1.0f);
  v->goToPage(1);
  QApplication::processEvents();
  const QPoint m = v->pageRectInViewport(1).topLeft() + QPoint(144, 72);
  QMouseEvent mv(QEvent::MouseMove, m, v->viewport()->mapToGlobal(m), Qt::NoButton, Qt::NoButton, {});
  QApplication::sendEvent(v->viewport(), &mv);
  CHECK(top->marker() == m.x() && left->marker() == m.y());
  CHECK(top->originPage() == 1 && left->originPage() == 1);
  CHECK(top->origin() == v->pageRectInViewport(1).left() && left->origin() == v->pageRectInViewport(1).top());
  // 144 pt to the right of the origin is 2 in / 50.8 mm: the marker sits between those ticks.
  ruler::setUnit(ruler::Unit::Inches);
  bool atTwo = false;
  for (const auto& t : top->currentTicks()) atTwo |= t.label == "2" && std::abs(t.pos - m.x()) < 1.5;
  CHECK(atTwo);
  QEvent leave(QEvent::Leave);
  QApplication::sendEvent(v->viewport(), &leave);
  CHECK(top->marker() == -1 && left->marker() == -1);
  // Geometry follows zoom and scrolling.
  auto spacing = [](ruler::Ruler* r) {
    std::vector<double> at;
    for (const auto& t : r->currentTicks()) if (t.label == "1" || t.label == "2") at.push_back(t.pos);
    return at.size() == 2 ? at[1] - at[0] : -1.0;
  };
  CHECK(std::abs(spacing(top) - 72) < 0.01);
  v->setZoom(2.0f);  // zooms about the view centre: bring the page's top-left corner back
  v->horizontalScrollBar()->setValue(0);
  v->goToPage(1);
  QApplication::processEvents();
  CHECK(std::abs(spacing(top) - 144) < 0.01 && std::abs(spacing(left) - 144) < 0.01);
  v->horizontalScrollBar()->setValue(v->horizontalScrollBar()->maximum() / 2);
  QApplication::processEvents();
  CHECK(top->origin() == v->pageRectInViewport(top->originPage()).left());
  // Unit change: labels and the Measure readout.
  v->horizontalScrollBar()->setValue(0);
  QApplication::processEvents();
  QStringList inches;
  for (const auto& t : top->currentTicks()) if (t.level == 0) inches << t.label;
  ruler::setUnit(ruler::Unit::Centimetres);
  QStringList labels;
  for (const auto& t : top->currentTicks()) if (t.level == 0) labels << t.label;
  CHECK(labels != inches && labels.contains("3") && !labels.contains("0.5"));
  CHECK(std::abs(spacing(top) - 2 * 72 / 2.54) < 0.01);  // 1 cm majors at 200%
  CHECK(PageView::measureLabel(72).startsWith("2.54 cm") && PageView::measureLabel(72).contains("72.0 pt"));
  CHECK(QSettings().value("rulerUnit").toString() == "cm");
  // The unit menu (View > Ruler Units) marks the current unit.
  QAction* cmAct = findAction(s.w, "Centimetres");
  QMenu* units = nullptr;
  for (QMenu* mm : s.w.findChildren<QMenu*>()) if (mm->title() == "Ruler &Units") units = mm;
  CHECK(units);
  if (units) {
    emit units->aboutToShow();
    cmAct = findAction(s.w, "Centimetres");
    QAction* inAct = findAction(s.w, "Inches");
    CHECK(cmAct && cmAct->isChecked() && inAct && !inAct->isChecked());
    if (inAct) inAct->trigger();
    CHECK(ruler::unit() == ruler::Unit::Inches);
  }
  // A split gets rulers in each pane; turning them off removes every one.
  CHECK(s.trigger("Split &Vertically"));
  QSplitter* sv = s.split();
  CHECK(sv && ruler::of(pane(sv, 0), Qt::Horizontal) && ruler::of(pane(sv, 1), Qt::Horizontal));
  CHECK(sv && ruler::of(pane(sv, 0), Qt::Horizontal) != ruler::of(pane(sv, 1), Qt::Horizontal));
  CHECK(s.trigger("&Rulers"));
  CHECK(sv && !ruler::of(pane(sv, 0), Qt::Horizontal) && !ruler::of(pane(sv, 1), Qt::Vertical));
  CHECK(sv && pane(sv, 0)->viewport()->geometry().top() == vp0.top());
  CHECK(!QSettings().value("rulers").toBool());
  {  // Rulers on at start-up; the window closes with rulers and a split in place.
    ruler::setEnabled(true);
    auto w2 = std::make_unique<MainWindow>();
    w2->show();
    CHECK(ruler::of(w2->findChild<PageView*>(), Qt::Horizontal));  // the empty window's view
    w2->openFile(s.tab()->path);
    findAction(*w2, "Split &Vertically")->trigger();
    QSplitter* sp = split::of(w2->currentTab()->view);
    CHECK(sp && ruler::of(pane(sp, 0), Qt::Vertical) && ruler::of(pane(sp, 1), Qt::Vertical));
    w2.reset();
    ruler::setEnabled(false);
  }
  ruler::setUnit(ruler::Unit::Millimetres);
  QSettings().remove("rulerUnit");
}

// EASYPDF_SPLIT_SHOT=<png>: a light-theme screenshot of a vertical split with rulers.
TEST(gui_split_screenshot) {
  const QString out = qEnvironmentVariable("EASYPDF_SPLIT_SHOT");
  if (out.isEmpty()) return;
  theme::apply(*g_app, false);
  {
    // A few pages of plain text, so the picture shows the rulers against real lines.
    const QStringList para = {
        "Split viewing shows two parts of one document at the same time.",
        "Each pane scrolls and zooms on its own; an edit in one appears in both.",
        "The rulers measure from the top-left corner of the page under the mouse,",
        "in points, millimetres, centimetres or inches (right-click a ruler).",
        "Nothing of this is built at start-up unless it is switched on."};
    auto d = Document::createNew();
    for (int i = 0; i < 8; ++i) {
      d->insertBlankPage(i, 612, 792);
      d->addText(i, {72, 712}, "Chapter " + std::to_string(i + 1), 26, {0, 0, 0, 255});
      d->addText(i, {72, 684}, "EasyPdf Editor 0.5 - split view and rulers", 13, {110, 110, 115, 255});
      for (int l = 0; l < 30; ++l)
        d->addText(i, {72, float(640 - l * 18)}, para[(l + i) % para.size()].toStdString(), 11,
                   {30, 30, 30, 255});
    }
    const QString path = QDir::temp().filePath("easypdf_split_shot.pdf");
    d->save(path.toStdString(), false);
    SplitWin s(path, {1280, 800});
    s.trigger("&Rulers");
    s.trigger("Split &Vertically");
    QSplitter* sv = s.split();
    if (!sv) return;
    pane(sv, 1)->goToPage(3);
    PageView* a = pane(sv, 0);
    const QPoint m = a->pageRectInViewport(a->currentPage()).topLeft() + QPoint(200, 160);
    QMouseEvent mv(QEvent::MouseMove, m, a->viewport()->mapToGlobal(m), Qt::NoButton, Qt::NoButton, {});
    QApplication::sendEvent(a->viewport(), &mv);
    QTest::qWait(100);
    CHECK(s.w.grab().save(out));
    s.trigger("&Rulers");
  }
  QSettings().remove("rulers");
}

// ---------------------------------------------------------------- document tab strip
namespace {
// Saves `img` as <EASYPDF_TEST_SHOTS>/<name>.png when that folder is given (for the docs).
void saveShot(const QImage& img, const char* name) {
  const QString dir = qEnvironmentVariable("EASYPDF_TEST_SHOTS");
  if (!dir.isEmpty()) img.save(QDir(dir).filePath(QString::fromLatin1(name) + ".png"));
}
bool isRed(QRgb c) { return qRed(c) > 200 && qGreen(c) < 110 && qBlue(c) < 110; }
}  // namespace

// The strip paints with 1, 5 and 30 tabs; tabs shrink towards a minimum width, then scroll.
TEST(gui_tabs_strip_paints_and_shrinks) {
  QDir dir(tabsDir());
  MainWindow w;
  w.resize(1000, 700);
  w.show();
  auto* bar = dynamic_cast<DocTabBar*>(w.findChild<QTabBar*>("docTabs"));
  CHECK(bar != nullptr);
  if (!bar) return;
  QStringList files;
  for (int i = 0; i < 30; ++i) files << writeDoc(dir, QString("strip_%1").arg(i, 2, 10, QChar('0')), 1);
  w.openFiles(files.mid(0, 1));
  CHECK(w.tabCount() == 1 && !bar->isVisible());  // one document: no strip
  CHECK(!bar->grab().isNull());
  w.openFiles(files.mid(1, 1));
  QTest::qWait(30);
  CHECK(bar->isVisible() && bar->tabRect(0).width() == DocTabBar::kMaxWidth);  // room: full width
  w.openFiles(files.mid(2, 3));
  QTest::qWait(30);
  CHECK(w.tabCount() == 5);
  const int w5 = bar->tabRect(0).width();
  CHECK(w5 < DocTabBar::kMaxWidth && w5 > DocTabBar::kMinWidth);  // 5 x 232 px do not fit in 1000
  QImage five = bar->grab().toImage();
  CHECK(!five.isNull());
  // The current tab is in the toolbar's colour, the strip around it darker.
  const QRect cur = bar->tabRect(bar->currentIndex());
  const QRgb inTab = five.pixel(cur.left() + 4, cur.bottom() - 2), strip = five.pixel(cur.left() + 4, 2);
  CHECK(inTab == qRgb(0xf5, 0xf5, 0xf7) && strip == qRgb(0xdf, 0xdf, 0xe4));
  // A separator between two tabs that are neither current nor hovered.
  const QRect t0 = bar->tabRect(0);
  CHECK(five.pixel(t0.right(), t0.center().y() + 3) != strip);
  // Dragging a tab moves it (Qt draws the dragged tab with the bar's style).
  const QString first = w.tabAt(0)->path;
  const QPoint from = t0.center(), to = bar->tabRect(2).center() + QPoint(20, 0);
  QTest::mousePress(bar, Qt::LeftButton, {}, from);
  for (int i = 1; i <= 10; ++i) {
    const QPoint p = from + (to - from) * i / 10;
    QMouseEvent mv(QEvent::MouseMove, p, bar->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {});
    QApplication::sendEvent(bar, &mv);
    if (i == 5) CHECK(!bar->grab().isNull());  // mid-drag
  }
  QTest::mouseRelease(bar, Qt::LeftButton, {}, to);
  QTest::qWait(400);  // the drop animation
  CHECK(w.tabAt(0)->path != first && (w.tabAt(1)->path == first || w.tabAt(2)->path == first));
  w.openFiles(files.mid(5));
  QTest::qWait(30);
  CHECK(w.tabCount() == 30 && bar->tabRect(0).width() == DocTabBar::kMinWidth);
  bool scrolls = false;
  for (QToolButton* b : bar->findChildren<QToolButton*>()) scrolls |= b->isVisible();
  CHECK(scrolls);  // past the minimum width the strip scrolls
  CHECK(!bar->grab().isNull());
  // Titles and tooltip paths stay as they were.
  int last = -1;
  for (int i = 0; i < bar->count(); ++i)
    if (bar->tabText(i) == "strip_29.pdf") last = i;
  CHECK(last >= 0 && bar->tabToolTip(last) == QDir::toNativeSeparators(files[29]));
  for (int i = w.tabCount() - 1; i >= 0; --i) w.closeTab(i);
  CHECK(w.tabCount() == 0 && !bar->isVisible());
}

// Under the mouse the close button is a red disc with a white cross; a middle click closes.
TEST(gui_tabs_close_button_hover_red) {
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "hov_a"), b = writeDoc(dir, "hov_b"), c = writeDoc(dir, "hov_c");
  MainWindow w;
  w.resize(1000, 700);
  w.show();
  w.openFiles({a, b, c});
  QTest::qWait(50);
  auto* bar = dynamic_cast<DocTabBar*>(w.findChild<QTabBar*>("docTabs"));
  CHECK(bar && bar->isVisible() && w.tabCount() == 3);
  if (!bar) return;
  QWidget* close = bar->tabButton(1, QTabBar::RightSide);
  CHECK(close && close->isVisible());
  if (!close) return;
  const QPoint inDisc(close->width() / 2, 3);  // inside the disc, off the cross
  CHECK(!bar->closeButtonHovered(1) && !isRed(close->grab().toImage().pixel(inDisc)));
  QTest::mouseMove(bar, bar->tabRect(0).center());
  QTest::qWait(20);
  CHECK(bar->hoveredTab() == 0);
  QTest::mouseMove(close, close->rect().center());
  QTest::qWait(20);
  CHECK(bar->closeButtonHovered(1));
  const QImage img = close->grab().toImage();
  CHECK(isRed(img.pixel(inDisc)));
  const QRgb mid = img.pixel(close->width() / 2, close->height() / 2);  // the cross
  CHECK(qRed(mid) > 230 && qGreen(mid) > 200 && qBlue(mid) > 200);
  saveShot(bar->grab().toImage(), "tabs-hover");
  QTest::mouseMove(bar, bar->tabRect(2).center());
  QTest::qWait(20);
  CHECK(!bar->closeButtonHovered(1) && bar->hoveredTab() == 2);
  // Clicking the button closes that tab; a middle click on a tab closes it too.
  QTest::mouseClick(close, Qt::LeftButton);
  CHECK(w.tabCount() == 2 && w.tabAt(0)->path == a && w.tabAt(1)->path == c);
  QTest::mouseClick(bar, Qt::MiddleButton, {}, bar->tabRect(0).center());
  CHECK(w.tabCount() == 1 && w.tabAt(0)->path == c);
}

// ---------------------------------------------------------------- tools pane
namespace {
ToolsPanel* toolsPanel(MainWindow& w) { return w.findChild<ToolsPanel*>("toolsPanel"); }
int toolRow(ToolsPanel* p, const QString& text) {
  for (int i = 0; i < p->rowCount(); ++i)
    if (p->rowText(i) == text) return i;
  return -1;
}
void clickRow(ToolsPanel* p, int row) { QTest::mouseClick(p, Qt::LeftButton, {}, p->rowRect(row).center()); }
}  // namespace

// Shown at start; one row per tool the editor has, each with all of its actions.
TEST(gui_tools_panel_rows) {
  QSettings().setValue("toolsPanel", true);
  MainWindow w;
  w.show();
  ToolsPanel* p = toolsPanel(w);
  CHECK(p && p->isVisible() && p->openTool() == -1);
  if (!p) return;
  // label -> number of actions it offers; tools that need a plugin are listed without it too
  // (using one offers the download)
  const std::vector<std::pair<QString, size_t>> expect = {
      {"Export PDF", 2}, {"Fill & Sign", 4}, {"Edit PDF", 9}, {"Create PDF", 2},
      {"Combine Files", 1}, {"Organize Pages", 11}, {"Add Comments", 12}, {"Scan & OCR", 2},
      {"Protect PDF", 3}, {"Redact PDF", 3}, {"Compress PDF", 1}, {"Prepare Form", 7},
      {"Add Stamp", 1}, {"Use Certificate", 2}, {"Measure Objects", 1}, {"Compare Files", 1},
      {"Prepare for Accessibility", 2}};
  size_t rows = 0;
  for (const auto& [label, n] : expect) {
    const int r = toolRow(p, label);
    CHECK((r >= 0) == (n > 0));
    if (r < 0) continue;
    ++rows;
    CHECK(p->tools()[r].actions.size() == n);
    for (QAction* a : p->tools()[r].actions) CHECK(a != nullptr);
    CHECK(!p->rowRect(r).isEmpty() || r * 36 > p->height() - 80);
  }
  CHECK(size_t(p->rowCount()) == rows);
  for (const char* none : {"Print Production", "Use JavaScript", "Apply PDF Standards", "AI Assistant"})
    CHECK(toolRow(p, none) < 0);
  saveShot(w.grab().toImage(), "tools-start");
}

// A one-action row runs it (opening a file first when none is open); a group shows its
// actions and runs the one clicked; the header goes back.
TEST(gui_tools_panel_runs_actions) {
  QSettings().setValue("toolsPanel", true);
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "tools_a", 2);
  MainWindow w;
  w.resize(1100, 800);
  w.show();
  ToolsPanel* p = toolsPanel(w);
  CHECK(p != nullptr);
  if (!p) return;
  QAction* measure = findAction(w, "Measure");
  CHECK(measure && !measure->isEnabled() && !measure->isChecked());
  // No document: the row asks for a file, then runs the tool on it.
  answerFileDialog(a);
  clickRow(p, toolRow(p, "Measure Objects"));
  CHECK(w.tabCount() == 1 && measure && measure->isChecked());
  // A group: its list, then one of its actions.
  const int org = toolRow(p, "Organize Pages");
  clickRow(p, org);
  CHECK(p->openTool() == org && p->rowCount() == 11 && p->rowText(1) == "Rotate Right");
  saveShot(w.grab().toImage(), "tools-group");
  CHECK(!w.currentTab()->dirty);
  clickRow(p, 1);
  CHECK(w.currentTab()->dirty && w.currentDoc()->pageRotation(0) == 1);
  // The header goes back to all tools.
  QTest::mouseClick(p, Qt::LeftButton, {}, p->headerButtonRect().center());
  CHECK(p->openTool() == -1 && p->rowCount() > 10);
  // The keyboard works the list too.
  p->setFocus();
  QTest::keyClick(p, Qt::Key_Return);  // the row last opened keeps the keyboard focus
  CHECK(p->openTool() == org);
  QTest::keyClick(p, Qt::Key_Escape);
  CHECK(p->openTool() == -1);
  QTest::keyClick(p, Qt::Key_Down);
  QTest::keyClick(p, Qt::Key_Return);
  CHECK(p->openTool() == org + 1);  // Add Comments
  QTest::keyClick(p, Qt::Key_Left);
  CHECK(p->openTool() == -1);
}

// "Collapse" hides the pane and the window remembers it; View > All Tools brings it back.
TEST(gui_tools_panel_collapse_persists) {
  QSettings().setValue("toolsPanel", true);
  {
    MainWindow w;
    w.show();
    ToolsPanel* p = toolsPanel(w);
    QAction* toggle = findAction(w, "All &Tools");
    CHECK(p && p->isVisible() && toggle && toggle->isChecked());
    if (!p || !toggle) return;
    QTest::mouseClick(p, Qt::LeftButton, {}, p->collapseRect().topLeft() + QPoint(14, p->collapseRect().height() / 2));
    CHECK(!p->isVisible() && !toggle->isChecked() && !QSettings().value("toolsPanel").toBool());
  }
  {
    MainWindow w;
    w.show();
    ToolsPanel* p = toolsPanel(w);
    QAction* toggle = findAction(w, "All &Tools");
    CHECK(p && !p->isVisible() && toggle && !toggle->isChecked());
    if (!p || !toggle) return;
    toggle->trigger();
    CHECK(p->isVisible() && QSettings().value("toolsPanel").toBool());
    // The header's collapse button hides it too.
    QTest::mouseClick(p, Qt::LeftButton, {}, p->headerButtonRect().center());
    CHECK(!p->isVisible() && !QSettings().value("toolsPanel").toBool());
  }
  QSettings().setValue("toolsPanel", true);  // as the other tests expect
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

// Fills the next template dialog (save / change password) by field name and presses OK, or
// Cancel when OK is disabled; *okEnabled says whether OK could be pressed.
void answerTemplateDialog(std::map<QString, QString> values,
                          std::shared_ptr<bool> okEnabled = std::make_shared<bool>(false)) {
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, values, okEnabled] {
    QDialog* d = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets())
      if (auto* x = qobject_cast<QDialog*>(w); x && x->isVisible() && x->objectName() == "templateDialog") d = x;
    if (!d) return;
    t->stop();
    t->deleteLater();
    for (const auto& [name, value] : values)
      if (auto* e = d->findChild<QLineEdit*>(name)) e->setText(value);
    auto* box = d->findChild<QDialogButtonBox*>();
    *okEnabled = box && box->button(QDialogButtonBox::Ok)->isEnabled();
    if (*okEnabled) box->button(QDialogButtonBox::Ok)->click();
    else d->reject();
  });
  t->start(20);
}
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
  answerTemplateDialog({{"templateName", "Blue paid"}});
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

// Encrypted templates (0.6): a password is asked once per session; "Lock Templates" asks again.
TEST(gui_panel_template_password_once_and_lock) {
  QTemporaryDir tmp;
  easypdf::vault::setTestHooks("", 2000);
  lockStampTemplates();
  PropertyPanel panel;
  panel.resize(300, 700);
  panel.show();
  panel.setTemplateDir(tmp.path() + "/stamps");
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  AnnotProps a = shapeProps(PropertyPanel::toolFields(PageView::Tool::Stamp));
  a.type = AnnotType::Stamp;
  a.text = "SEAL";
  a.shape = StampShape::Circle;
  a.ringText = "EXAMPLE OFFICE";
  fake.props[std::make_pair(0, 0)] = a;
  panel.showAnnotation(0, 0);
  // The two passwords must match before OK can be pressed.
  auto ok = std::make_shared<bool>(true);
  answerTemplateDialog({{"templateName", "Office seal"}, {"templatePassword", "pw1"}, {"templatePasswordAgain", "pw2"}}, ok);
  field<QToolButton>(panel, "saveTemplate")->click();
  auto* list = field<QComboBox>(panel, "templates");
  CHECK(!*ok && list->count() == 1);
  answerTemplateDialog({{"templateName", "Office seal"}, {"templatePassword", "pw1"}, {"templatePasswordAgain", "pw1"}}, ok);
  field<QToolButton>(panel, "saveTemplate")->click();
  CHECK(*ok && list->count() == 2 && list->findData("Office seal") == 1);
  const std::string dir = (tmp.path() + "/stamps").toStdString();
  CHECK(stampTemplateInfo(dir, "Office seal").hasPassword);
  CHECK(!list->itemIcon(1).isNull() && list->itemData(1, Qt::ToolTipRole).toString().contains("password"));
  auto* lock = panel.findChild<QAction*>("lockTemplates");
  CHECK(lock && lock->isEnabled());  // saving unlocks it for this session
  lock->trigger();
  CHECK(!lock->isEnabled() && unlockedStampTemplateCount() == 0);

  // Another stamp: picking the template asks for the password (a wrong one asks again).
  AnnotProps b = a;
  b.text = "DRAFT";
  b.shape = StampShape::Rect;
  b.ringText.clear();
  fake.props[std::make_pair(0, 1)] = b;
  panel.showAnnotation(0, 1);
  int prompts = 0;
  QTimer counter;
  QObject::connect(&counter, &QTimer::timeout, [&] {
    for (QWidget* w : QApplication::topLevelWidgets())
      if (auto* d = qobject_cast<QInputDialog*>(w); d && d->isVisible() && d->textEchoMode() == QLineEdit::Password &&
                                                    !d->property("counted").toBool())
        ++prompts, d->setProperty("counted", true);
  });
  counter.start(5);
  answerDialogs({"wrong", "pw1"});
  list->setCurrentIndex(1);
  CHECK(prompts == 2);
  AnnotProps got = fake.props[std::make_pair(0, 1)];
  CHECK(got.text == "SEAL" && got.ringText == "EXAMPLE OFFICE" && got.templateId == stampTemplateInfo(dir, "Office seal").id);
  CHECK(stampTemplateInfo(dir, "Office seal").unlocked && lock->isEnabled());
  // A third stamp: no prompt this session.
  fake.props[std::make_pair(0, 2)] = b;
  panel.showAnnotation(0, 2);
  list->setCurrentIndex(1);
  CHECK(prompts == 2 && fake.props[std::make_pair(0, 2)].text == "SEAL");
  // Locked again: asked again; cancelling leaves the stamp as it was.
  lock->trigger();
  fake.props[std::make_pair(0, 3)] = b;
  panel.showAnnotation(0, 3);
  auto* cancel = new QTimer;
  QObject::connect(cancel, &QTimer::timeout, [cancel] {
    for (QWidget* w : QApplication::topLevelWidgets())
      if (auto* d = qobject_cast<QInputDialog*>(w); d && d->isVisible()) {
        cancel->stop();
        cancel->deleteLater();
        d->reject();
        return;
      }
  });
  cancel->start(20);
  list->setCurrentIndex(1);
  CHECK(prompts == 3 && fake.props[std::make_pair(0, 3)].text == "DRAFT" && list->currentIndex() == 0);
  CHECK(field<QLabel>(panel, "status")->text().contains("password"));
  counter.stop();
  // Change the password (needs the current one), then remove it. Selecting without applying:
  // as if the list was opened and closed again on the same entry.
  auto select = [list](int i) {
    const bool was = list->blockSignals(true);
    list->setCurrentIndex(i);
    list->blockSignals(was);
  };
  QMenu* more = field<QToolButton>(panel, "templateMenu")->menu();
  auto* change = panel.findChild<QAction*>("changeTemplatePassword");
  select(1);
  emit more->aboutToShow();  // the menu updates what it offers
  CHECK(change->isEnabled() && !lock->isEnabled());
  answerTemplateDialog({{"templateOldPassword", "nope"}, {"templatePassword", "pw2"}, {"templatePasswordAgain", "pw2"}});
  change->trigger();
  CHECK(field<QLabel>(panel, "status")->text().contains("Wrong password"));
  select(1);
  emit more->aboutToShow();
  answerTemplateDialog({{"templateOldPassword", "pw1"}, {"templatePassword", ""}, {"templatePasswordAgain", ""}});
  change->trigger();
  CHECK(!stampTemplateInfo(dir, "Office seal").hasPassword && list->itemIcon(1).isNull());
  AnnotProps plain;
  CHECK(loadStampTemplate(dir, "Office seal", &plain, "") == TemplateStatus::Ok);
  easypdf::vault::setTestHooks("", 0);
  lockStampTemplates();
}

// A template from another computer, or a changed file, says so in words.
TEST(gui_panel_template_wrong_machine_and_damaged) {
  QTemporaryDir tmp;
  easypdf::vault::setTestHooks("", 2000);
  PropertyPanel panel;
  panel.setTemplateDir(tmp.path());
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  AnnotProps a = shapeProps(PropertyPanel::toolFields(PageView::Tool::Stamp));
  a.type = AnnotType::Stamp;
  a.text = "PAID";
  const std::string dir = tmp.path().toStdString();
  CHECK(saveStampTemplate(dir, "copied", a) && saveStampTemplate(dir, "broken", a));
  QFile broken(tmp.path() + "/broken.stamp");
  CHECK(broken.open(QIODevice::ReadWrite));
  QByteArray f = broken.readAll();
  f[f.size() - 40] = char(f[f.size() - 40] ^ 1);
  broken.seek(0);
  CHECK(broken.write(f) == f.size());
  broken.close();
  a.text = "DRAFT";
  fake.props[std::make_pair(0, 0)] = a;
  panel.showAnnotation(0, 0);
  auto* list = field<QComboBox>(panel, "templates");
  auto* status = field<QLabel>(panel, "status");
  easypdf::vault::setTestHooks("another computer", 2000);
  list->setCurrentIndex(list->findData("copied"));
  CHECK(status->text().contains("another computer") && fake.props[std::make_pair(0, 0)].text == "DRAFT");
  easypdf::vault::setTestHooks("", 2000);
  list->setCurrentIndex(list->findData("broken"));
  CHECK(status->text().contains("damaged") && fake.props[std::make_pair(0, 0)].text == "DRAFT");
  list->setCurrentIndex(list->findData("copied"));
  CHECK(fake.props[std::make_pair(0, 0)].text == "PAID");
  easypdf::vault::setTestHooks("", 0);
}

// Tool defaults taken from a template are not written to the (plain text) settings file, and
// locking the templates drops them.
TEST(gui_panel_template_defaults_stay_in_memory) {
  clearToolDefaults();
  QTemporaryDir tmp;
  easypdf::vault::setTestHooks("", 2000);
  PropertyPanel panel;
  panel.setTemplateDir(tmp.path());
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  AnnotProps a = PropertyPanel::toolDefaults(PageView::Tool::Stamp);
  a.text = "CONFIDENTIAL SEAL";
  a.ringText = "EXAMPLE RING";
  const std::string dir = tmp.path().toStdString();
  CHECK(saveStampTemplate(dir, "seal", a, "pw"));
  panel.showToolDefaults(PageView::Tool::Stamp);
  auto* list = field<QComboBox>(panel, "templates");
  list->setCurrentIndex(list->findData("seal"));  // unlocked: just saved
  CHECK(PropertyPanel::toolDefaults(PageView::Tool::Stamp).text == "CONFIDENTIAL SEAL");
  QSettings().sync();
  QFile ini(QSettings().fileName());
  CHECK(ini.open(QIODevice::ReadOnly));
  CHECK(!ini.readAll().contains("CONFIDENTIAL"));
  panel.findChild<QAction*>("lockTemplates")->trigger();
  CHECK(PropertyPanel::toolDefaults(PageView::Tool::Stamp).text != "CONFIDENTIAL SEAL");
  CHECK(panel.props().text != "CONFIDENTIAL SEAL");
  easypdf::vault::setTestHooks("", 0);
  clearToolDefaults();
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

// ---------------------------------------------------------------- 0.5 review: interactions
// Split view + panel: the panel follows the active pane; a pane that is left drops its
// annotation selection, so it cannot later delete or edit by an index the other pane shifted.
TEST(gui_review_split_selection_follows_active_pane) {
  clearToolDefaults();
  SplitWin s(writeDoc(QDir(tabsDir()), "rev_split_sel", 1));
  CHECK(s.trigger("Split &Vertically"));
  QSplitter* sv = s.split();
  if (!sv) return;
  PageView* a = pane(sv, 0);
  PageView* b = pane(sv, 1);
  Document* d = s.w.currentDoc();
  pressIn(a);
  for (float y : {650.f, 450.f, 250.f}) CHECK(a->addStamp(0, {300, y}, "OK"));
  CHECK(d->annotations(0).size() == 3);
  a->selectAnnotation(0, 1);
  auto* panel = s.w.findChild<PropertyPanel*>();
  CHECK(panel && panel->mode() == PropertyPanel::Mode::Annotation && panel->targetIndex() == 1);
  if (!panel) return;
  pressIn(b);
  CHECK(s.tab()->view == b && !a->hasSelectedAnnotation());
  CHECK(panel->mode() != PropertyPanel::Mode::Annotation);
  b->selectAnnotation(0, 0);
  CHECK(panel->mode() == PropertyPanel::Mode::Annotation && panel->targetIndex() == 0);
  QTest::keyClick(b, Qt::Key_Delete);
  CHECK(d->annotations(0).size() == 2 && panel->mode() != PropertyPanel::Mode::Annotation);
  pressIn(a);
  QTest::keyClick(a, Qt::Key_Delete);  // nothing is selected there: nothing goes
  CHECK(d->annotations(0).size() == 2);
  s.tab()->dirty = false;
}

// An annotation removed behind the view's back (another pane, the sidebar): the selection is
// dropped on the next repaint of its page and the panel stops writing to the old index.
TEST(gui_review_selection_revalidated_after_index_shift) {
  clearToolDefaults();
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "rev_shift", 1));
  if (!v) return;
  Document* d = w.currentDoc();
  for (float y : {650.f, 450.f, 250.f}) CHECK(v->addStamp(0, {300, y}, "OK"));
  v->selectAnnotation(0, 1);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel && panel->targetIndex() == 1);
  if (!panel) return;
  CHECK(d->removeAnnotation(0, 0));  // e.g. the comment list's Delete
  v->invalidatePage(0);
  CHECK(!v->hasSelectedAnnotation() && panel->mode() != PropertyPanel::Mode::Annotation);
  w.currentTab()->dirty = false;
}

// Split view: a panel edit and a drag repaint both panes.
TEST(gui_review_split_panel_edit_repaints_both) {
  clearToolDefaults();
  SplitWin s(writeDoc(QDir(tabsDir()), "rev_split_paint", 1));
  CHECK(s.trigger("Split &Vertically"));
  QSplitter* sv = s.split();
  if (!sv) return;
  PageView* a = pane(sv, 0);
  PageView* b = pane(sv, 1);
  pressIn(a);
  CHECK(a->addStamp(0, {300, 600}, "OK"));
  a->selectAnnotation(0, 0);
  auto* panel = s.w.findChild<PropertyPanel*>();
  if (!panel) return;
  b->viewport()->repaint();
  const QImage before = b->viewport()->grab().toImage();
  auto* rotation = field<QSpinBox>(*panel, "rotation");
  CHECK(rotation && rotation->isVisible());
  if (rotation) rotation->setValue(45);
  b->viewport()->repaint();
  const QImage after = b->viewport()->grab().toImage();
  CHECK(before != after);
  RectF r = a->selectedAnnotRect();
  r.left += 40, r.right += 40;
  CHECK(a->setSelectedAnnotationRect(r));
  b->viewport()->repaint();
  CHECK(b->viewport()->grab().toImage() != after);
  s.tab()->dirty = false;
}

// Undo replaces the document: the selection and the panel's target go; the next panel edit
// is an undo step of its own; an edit by other means inside a burst ends the burst.
TEST(gui_review_undo_with_panel_open) {
  clearToolDefaults();
  QDir dir(tabsDir());
  MainWindow w;
  PageView* v = showDoc(w, writeDoc(dir, "rev_undo_panel", 1));
  if (!v) return;
  CHECK(v->addStamp(0, {300, 400}, "OK"));
  v->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  if (!panel) return;
  auto* rotation = field<QSpinBox>(*panel, "rotation");
  auto* width = field<QDoubleSpinBox>(*panel, "width");
  if (!rotation || !width) return;
  DocumentTab* t = w.currentTab();
  const size_t s0 = t->history.undoSteps();
  rotation->setValue(10);
  CHECK(t->history.undoSteps() == s0 + 1);
  findAction(w, "&Undo")->trigger();
  CHECK(!v->hasSelectedAnnotation() && panel->mode() != PropertyPanel::Mode::Annotation);
  rotation->setValue(20);  // goes nowhere now
  AnnotProps p;
  CHECK(w.currentDoc()->annotProps(0, 0, &p) && std::abs(p.rotation) < 0.5f);
  v->selectAnnotation(0, 0);
  const size_t s1 = t->history.undoSteps();
  rotation->setValue(30);  // within the burst time of the edit before the undo
  CHECK(t->history.undoSteps() == s1 + 1);
  // A move between two width edits: three undo steps, not two.
  const size_t s2 = t->history.undoSteps();
  width->setValue(3);
  RectF r = v->selectedAnnotRect();
  r.left += 30, r.right += 30;
  CHECK(v->setSelectedAnnotationRect(r));
  width->setValue(4);
  CHECK(t->history.undoSteps() == s2 + 3);
  findAction(w, "&Undo")->trigger();  // only the second width edit
  CHECK(w.currentDoc()->annotProps(0, 0, &p) && std::abs(p.width - 3) < 0.01f &&
        std::abs(p.rect.normalized().left - r.left) < 1);
  t->dirty = false;
}

// A streamed, untouched file: a panel edit stops reloads, and the first undo step is the
// file itself.
TEST(gui_review_panel_edit_stops_reload) {
  clearToolDefaults();
  QDir dir(tabsDir());
  const QString path = dir.filePath("rev_reload_panel.pdf");
  {
    auto d = makeTextDoc(2);
    AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Rect);
    p.rect = {100, 500, 200, 400};
    CHECK(d->addAnnot(0, p) >= 0);
    CHECK(d->save(path.toStdString()));
  }
  QFile f(path);
  CHECK(f.open(QIODevice::ReadOnly));
  const QByteArray original = f.readAll();
  f.close();
  qputenv("EASYPDF_STREAM_MIN_MB", "0");
  MainWindow w;
  PageView* v = showDoc(w, path);
  qunsetenv("EASYPDF_STREAM_MIN_MB");
  if (!v) return;
  Document* d = w.currentDoc();
  CHECK(d->isStreamed() && d->canReload());
  v->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel && panel->mode() == PropertyPanel::Mode::Annotation);
  if (!panel) return;
  CHECK(d->canReload());  // showing is not an edit
  CHECK(d->reload());     // indices stay: the panel still edits the same annotation
  auto* width = field<QDoubleSpinBox>(*panel, "width");
  width->setValue(5);
  AnnotProps p;
  CHECK(d->annotProps(0, 0, &p) && std::abs(p.width - 5) < 0.01f);
  CHECK(!d->canReload() && !d->reload());
  findAction(w, "&Undo")->trigger();
  Document* back = w.currentDoc();
  const std::vector<uint8_t> bytes = back ? back->sourceBytes() : std::vector<uint8_t>();
  CHECK(QByteArray(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())) == original);
  w.currentTab()->dirty = false;
}

// Saving a template under a name that is listed differently ("a/b" is the file "a_b") asks
// before it replaces that one; a name that cannot be a file name says so.
TEST(gui_review_template_replace_asks_by_file_name) {
  QTemporaryDir tmp;
  PropertyPanel panel;
  panel.setTemplateDir(tmp.path());
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  AnnotProps a = shapeProps(PropertyPanel::toolFields(PageView::Tool::Stamp));
  a.type = AnnotType::Stamp;
  a.text = "PAID";
  fake.props[std::make_pair(0, 0)] = a;
  panel.showAnnotation(0, 0);
  CHECK(saveStampTemplate(tmp.path().toStdString(), "a_b", a));
  int asked = 0;
  QTimer* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [&] {
    if (auto* m = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
      ++asked;
      m->button(QMessageBox::No) ? m->button(QMessageBox::No)->click() : m->reject();
    }
  });
  t->start(20);
  answerTemplateDialog({{"templateName", "a/b"}});
  field<QToolButton>(panel, "saveTemplate")->click();
  CHECK(asked == 1);
  answerTemplateDialog({{"templateName", " .. "}});
  field<QToolButton>(panel, "saveTemplate")->click();
  CHECK(asked == 1 && !field<QLabel>(panel, "status")->text().isEmpty());
  answerTemplateDialog({{"templateName", "c/d"}});
  field<QToolButton>(panel, "saveTemplate")->click();
  auto* list = field<QComboBox>(panel, "templates");
  CHECK(asked == 1 && list->currentText() == "c_d");
  t->stop();
  delete t;
}

// Marking up selected text: a drag from the left edge of the first CJK character includes it,
// and the colour asked for is the one used (the tool's other defaults still apply).
TEST(gui_review_markup_selection_colour_and_first_char) {
  clearToolDefaults();
  const std::string cjk = "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc";
  if (!QFileInfo::exists(QString::fromStdString(cjk))) return;
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  const char* zh = "\xE4\xB8\xAD\xE6\x96\x87\xE6\x96\x87\xE6\x9C\xAC";  // 中文文本
  CHECK(d->addText(0, {100, 600}, zh, 20, {0, 0, 0, 255}, cjk));
  Fixture f(Document::openMemory(d->saveToMemory()));
  f.view.setZoom(2.0f);
  QApplication::processEvents();
  const auto hits = f.doc->search(zh);
  CHECK(hits.size() == 1);
  if (hits.size() != 1) return;
  dragSelect(&f.view, 0, hits[0].rects.front(), hits[0].rects.back());
  CHECK(f.view.selectedText() == QString::fromUtf8(zh));
  CHECK(f.view.markupSelection(AnnotType::Underline, QColor(0, 122, 255)));
  AnnotProps p;
  CHECK(f.doc->annotProps(0, 0, &p) && p.color.b == 255 && p.color.r == 0 && p.type == AnnotType::Underline);
  // No colour: the tool's default.
  dragSelect(&f.view, 0, hits[0].rects.front(), hits[0].rects.back());
  CHECK(f.view.markupSelection(AnnotType::Highlight, QColor()));
  const Color def = PropertyPanel::toolDefaults(PageView::Tool::Highlight).color;
  CHECK(f.doc->annotProps(0, 1, &p) && p.color.r == def.r && p.color.g == def.g && p.color.b == def.b);
}

// Fit width: when the view gets narrower (the Properties panel opens beside it, a split) the
// zoom box shows the new zoom.
TEST(gui_review_zoom_box_follows_fit) {
  clearToolDefaults();
  SplitWin s(writeDoc(QDir(tabsDir()), "rev_zoom_box", 2));
  PageView* v = s.tab()->view;
  v->setZoom(1, PageView::FitMode::Width);
  QComboBox* box = nullptr;
  for (QComboBox* c : s.w.findChildren<QComboBox*>())
    if (c->isEditable() && c->currentText().endsWith('%')) box = c;
  CHECK(box);
  if (!box) return;
  auto shown = [&] { return box->currentText() == QString("%1%").arg(qRound(v->zoom() * 100)); };
  CHECK(shown());
  const float z0 = v->zoom();
  CHECK(v->addStamp(0, {300, 400}, "OK"));
  v->selectAnnotation(0, 0);  // the panel opens: a narrower view
  QTest::qWait(30);
  CHECK(v->zoom() < z0 - 0.01f && shown());
  CHECK(s.trigger("Split &Vertically"));
  QTest::qWait(30);
  v = s.tab()->view;
  CHECK(shown());
  s.tab()->dirty = false;
}

// An editing burst does not carry over to another tab whose selection has the same page and
// index: the first edit there is an undo step of that tab.
TEST(gui_review_panel_burst_per_tab) {
  clearToolDefaults();
  QDir dir(tabsDir());
  MainWindow w;
  PageView* va = showDoc(w, writeDoc(dir, "rev_burst_a", 1));
  if (!va) return;
  CHECK(va->addStamp(0, {300, 400}, "A"));
  DocumentTab* ta = w.currentTab();
  w.openFile(writeDoc(dir, "rev_burst_b", 1));
  DocumentTab* tb = w.currentTab();
  PageView* vb = tb->view;
  CHECK(tb != ta && vb->addStamp(0, {300, 400}, "B"));
  vb->selectAnnotation(0, 0);  // kept while tab A is shown
  w.setCurrentIndex(w.currentIndex() == 0 ? 1 : 0);
  CHECK(w.currentTab() == ta);
  va->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  if (!panel) return;
  auto* rotation = field<QSpinBox>(*panel, "rotation");
  rotation->setValue(10);
  w.setCurrentIndex(w.currentIndex() == 0 ? 1 : 0);
  CHECK(w.currentTab() == tb && panel->mode() == PropertyPanel::Mode::Annotation);
  const size_t steps = tb->history.undoSteps();
  rotation->setValue(20);
  CHECK(tb->history.undoSteps() == steps + 1);
  ta->dirty = tb->dirty = false;
}

// The Properties panel keeps a stamp's template id through tilt and colour edits and drops it
// once the stamp's wording changes, so a changed seal is not recorded as the template.
TEST(gui_panel_template_id_follows_wording) {
  clearToolDefaults();
  QDir dir(tabsDir());
  const QString path = dir.filePath("tplid.pdf");
  {
    auto d = makeTextDoc(1);
    AnnotProps p;
    p.type = AnnotType::Stamp;
    p.shape = StampShape::Circle;
    p.ringText = "EXAMPLE TRADING CO LTD";
    p.text = "APPROVED";
    p.templateId = "0123456789abcdef0123456789abcdef";
    p.rect = RectF{300, 400, 300, 400};
    CHECK(d->addAnnot(0, p) == 0);
    CHECK(d->save(path.toStdString(), false));
  }
  MainWindow w;
  PageView* v = showDoc(w, path);
  if (!v) return;
  v->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel);
  if (!panel) return;
  auto id = [&] {
    AnnotProps q;
    return w.currentTab()->doc->annotProps(0, 0, &q) ? q.templateId : std::string("?");
  };
  field<QSpinBox>(*panel, "rotation")->setValue(15);
  CHECK(id() == "0123456789abcdef0123456789abcdef");
  auto* ring = field<QLineEdit>(*panel, "ringText");
  CHECK(ring);
  if (!ring) return;
  ring->setText("OTHER CO");
  emit ring->textEdited(ring->text());
  CHECK(id().empty());
  w.currentTab()->dirty = false;
}

// EASYPDF_TEMPLATE_SHOT=<png> (EASYPDF_SHOT_QM=<easypdf_zh_CN.qm> for the Chinese UI): the
// template list with protected templates and the password prompt, for the docs (0.6). Does
// nothing without the variable.
TEST(gui_template_lock_screenshot) {
  const QString out = qEnvironmentVariable("EASYPDF_TEMPLATE_SHOT");
  if (out.isEmpty()) return;
  QTranslator tr;
  const QString qm = qEnvironmentVariable("EASYPDF_SHOT_QM");
  if (!qm.isEmpty() && tr.load(qm)) QCoreApplication::installTranslator(&tr);
  theme::apply(*g_app, false);
  clearToolDefaults();
  QSettings().setValue("toolsPanel", false);
  easypdf::vault::setTestHooks("", 2000);
  lockStampTemplates();
  QTemporaryDir tmp;
  const std::string cjk = "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc";
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  d->addText(0, {72, 712}, "\xE7\x94\xA8\xE5\x8D\xB0\xE7\x94\xB3\xE8\xAF\xB7\xE5\x8D\x95", 24, {0, 0, 0, 255}, cjk);  // 用印申请单
  for (int l = 0; l < 14; ++l)
    d->addText(0, {72, float(660 - l * 20)}, l % 2 ? "Templates open only on the computer that saved them."
                                                   : "A protected template asks for its password once per session.",
               12, {60, 60, 66, 255});
  AnnotProps st = PropertyPanel::toolDefaults(PageView::Tool::Stamp);
  st.shape = StampShape::Circle;
  st.text = "\xE5\xBE\x85\xE7\x9B\x96\xE7\xAB\xA0";  // 待盖章
  st.fontFile = cjk;
  st.color = {120, 120, 128, 255};
  st.rect = {420, 300, 420, 300};
  CHECK(d->addAnnot(0, st) == 0);
  const QString pdf = tmp.filePath("seal.pdf");
  CHECK(d->save(pdf.toUtf8().toStdString(), false));
  const std::string dir = tmp.filePath("stamps").toStdString();
  QDir().mkpath(tmp.filePath("stamps"));
  AnnotProps t = st;
  t.color = {220, 38, 38, 255};
  t.ringText = "EXAMPLE CO. LTD";
  const char* contract = "\xE5\x90\x88\xE5\x90\x8C\xE4\xB8\x93\xE7\x94\xA8\xE7\xAB\xA0";  // 合同专用章
  const char* finance = "\xE8\xB4\xA2\xE5\x8A\xA1\xE4\xB8\x93\xE7\x94\xA8\xE7\xAB\xA0";   // 财务专用章
  const char* paid = "\xE5\xB7\xB2\xE4\xBB\x98\xE6\xAC\xBE";                                // 已付款
  t.text = contract;
  CHECK(saveStampTemplate(dir, contract, t, "example"));
  t.text = finance;
  CHECK(saveStampTemplate(dir, finance, t, "example"));
  t.text = paid, t.shape = StampShape::RoundRect, t.ringText.clear();
  CHECK(saveStampTemplate(dir, paid, t));
  lockStampTemplates();
  AnnotProps probe;
  CHECK(loadStampTemplate(dir, finance, &probe, "example") == TemplateStatus::Ok);  // one unlocked
  MainWindow w;
  w.resize(1080, 700);
  w.show();
  w.openFile(pdf);
  PageView* v = w.currentTab()->view;
  v->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel);
  if (!panel) return;
  panel->setTemplateDir(tmp.filePath("stamps"));
  v->selectAnnotation(0, -1);
  v->selectAnnotation(0, 0);
  QTest::qWait(150);
  auto* list = panel->findChild<QComboBox*>("templates");
  CHECK(list && list->count() == 4);
  QImage img = w.grab().toImage();
  list->showPopup();
  QTest::qWait(200);
  QWidget* popup = list->view()->window();
  const QImage pop = popup->grab().toImage();
  // Under the box, as the desktop shows it (the offscreen platform places popups anywhere).
  const QPoint below = list->mapTo(&w, QPoint(0, list->height() + 2));
  const QPoint popAt(std::min(below.x(), img.width() - pop.width() - 6), below.y());
  list->hidePopup();
  QImage prompt;
  auto* grab = new QTimer;
  QObject::connect(grab, &QTimer::timeout, [&prompt, grab] {
    for (QWidget* x : QApplication::topLevelWidgets())
      if (auto* dlg = qobject_cast<QInputDialog*>(x); dlg && dlg->isVisible()) {
        grab->stop();
        grab->deleteLater();
        dlg->setTextValue("example");
        QTest::qWait(50);
        prompt = dlg->grab().toImage();
        dlg->reject();
        return;
      }
  });
  grab->start(20);
  list->setCurrentIndex(list->findData(QString::fromUtf8(contract)));
  CHECK(!prompt.isNull());
  {
    QPainter p(&img);
    p.drawImage(popAt, pop);
    const QPoint at(int(img.width() * 0.16), int(img.height() * 0.36));
    p.setPen(QColor(0, 0, 0, 40));
    p.drawRect(QRect(at, prompt.size()).adjusted(-1, -1, 0, 0));
    p.drawImage(at, prompt);
  }
  CHECK(img.save(out));
  w.currentTab()->dirty = false;
  QSettings().setValue("toolsPanel", true);
  easypdf::vault::setTestHooks("", 0);
  lockStampTemplates();
}

// Screenshots of the merged 0.5 window for the docs: EASYPDF_REVIEW_SHOTS=<folder>, and
// EASYPDF_SHOT_QM=<easypdf_zh_CN.qm> for the Chinese UI. Does nothing without the folder.
TEST(gui_review_screenshots) {
  const QString out = qEnvironmentVariable("EASYPDF_REVIEW_SHOTS");
  if (out.isEmpty()) return;
  QTranslator tr;
  const QString qm = qEnvironmentVariable("EASYPDF_SHOT_QM");
  if (!qm.isEmpty() && tr.load(qm)) QCoreApplication::installTranslator(&tr);
  theme::apply(*g_app, false);
  clearToolDefaults();
  QSettings().setValue("toolsPanel", true);
  QDir dir(QDir::temp().filePath("easypdf_review_shots"));
  dir.mkpath(".");
  const std::string cjk = "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc";
  const Color ink{30, 30, 34, 255};
  auto textPage = [&](Document* d, int i, const std::string& title) {
    d->insertBlankPage(i, 612, 792);
    d->addText(i, {72, 712}, title, 24, {0, 0, 0, 255}, cjk);
    d->addText(i, {72, 684}, "EasyPdf Editor 0.5", 12, {110, 110, 115, 255});
    const char* lines[] = {
        "Split viewing shows two parts of one document at the same time.",
        "\xE6\x8B\x86\xE5\x88\x86\xE8\xA7\x86\xE5\x9B\xBE\xE5\x8F\xAF\xE4\xBB\xA5\xE5\x90\x8C\xE6\x97\xB6\xE6\x9F\xA5\xE7\x9C\x8B\xE5\x90\x8C\xE4\xB8\x80\xE4\xBB\xBD\xE6\x96\x87\xE6\xA1\xA3\xE7\x9A\x84\xE4\xB8\x8D\xE5\x90\x8C\xE9\xA1\xB5\xE9\x9D\xA2\xE3\x80\x82",
        "Each pane scrolls and zooms on its own; an edit in one appears in both.",
        "\xE6\xA0\x87\xE5\xB0\xBA\xE5\x8D\x95\xE4\xBD\x8D\xE5\x8F\xAF\xE4\xBB\xA5\xE6\x98\xAF\xE7\x82\xB9\xE3\x80\x81\xE6\xAF\xAB\xE7\xB1\xB3\xE3\x80\x81\xE5\x8E\x98\xE7\xB1\xB3\xE6\x88\x96\xE8\x8B\xB1\xE5\xAF\xB8\xE3\x80\x82",
        "The rulers measure from the top-left corner of the page under the mouse."};
    for (int l = 0; l < 28; ++l) {
      const int k = (l + i) % 5;
      d->addText(i, {72, float(640 - l * 19)}, lines[k], 12, ink, k == 1 || k == 3 ? cjk : std::string());
    }
  };
  auto save = [&](std::unique_ptr<Document> d, const char* name) {
    const QString path = dir.filePath(QString::fromUtf8(name) + ".pdf");
    d->save(path.toUtf8().toStdString(), false);
    return path;
  };
  auto shot = [&](QWidget& w, const char* name) {
    QTest::qWait(150);
    CHECK(w.grab().save(QDir(out).filePath(QString::fromLatin1(name) + ".png")));
  };
  // (a) Start-up window, three tabs, the All Tools pane.
  QStringList three;
  for (const char* n : {"\xE5\xB9\xB4\xE5\xBA\xA6\xE6\x8A\xA5\xE5\x91\x8A 2026", "Contract-draft", "Invoice-1042"}) {
    auto d = Document::createNew();
    for (int i = 0; i < 3; ++i) textPage(d.get(), i, n);
    three << save(std::move(d), n);
  }
  {
    MainWindow w;
    w.resize(1280, 840);
    w.show();
    for (const QString& p : three) w.openFile(p);
    w.setCurrentIndex(0);
    shot(w, "tabs-tools");
    for (int i = 0; i < w.tabCount(); ++i) w.tabAt(i)->dirty = false;
  }
  // (b) A round stamp with edge text, centre text and a tilt, selected, with the panel; an
  // arrow and a dashed rectangle.
  QString propsPath;
  {
    auto d = Document::createNew();
    textPage(d.get(), 0, "\xE5\x90\x88\xE5\x90\x8C\xE5\xAE\xA1\xE6\x89\xB9\xE5\x8D\x95");
    AnnotProps st = PropertyPanel::toolDefaults(PageView::Tool::Stamp);
    st.shape = StampShape::Circle;
    st.text = "\xE5\xB7\xB2\xE5\xAE\xA1\xE6\xA0\xB8";              // 已审核
    st.ringText = "\xE6\x98\x93\xE7\xBC\x96\xE7\xA7\x91\xE6\x8A\x80\xE6\x9C\x89\xE9\x99\x90\xE5\x85\xAC\xE5\x8F\xB8 EASYPDF";  // 易编科技有限公司
    st.subText = "2026-12-17";
    st.rotation = 15;
    st.fontFile = cjk;
    st.color = {220, 38, 38, 255};
    st.rect = {400, 360, 400, 360};
    CHECK(d->addAnnot(0, st) == 0);
    AnnotProps ar = PropertyPanel::toolDefaults(PageView::Tool::Arrow);
    ar.strokes = {{{110, 250}, {300, 330}}};
    ar.width = 3;
    ar.endEnd = LineEnd::ClosedArrow;
    ar.color = {0, 122, 255, 255};
    CHECK(d->addAnnot(0, ar) == 1);
    AnnotProps rc = PropertyPanel::toolDefaults(PageView::Tool::Rect);
    rc.rect = {70, 610, 330, 540};
    rc.lineStyle = LineStyle::Dashed;
    rc.color = {52, 199, 89, 255};
    rc.width = 2;
    CHECK(d->addAnnot(0, rc) == 2);
    propsPath = save(std::move(d), "properties");
    QSettings().setValue("toolsPanel", false);  // room for the page beside the panel
    MainWindow w;
    w.resize(1280, 820);
    w.show();
    w.openFile(propsPath);
    PageView* v = w.currentTab()->view;
    v->selectAnnotation(0, 0);  // the panel first: the view's final width
    QTest::qWait(50);
    v->setZoom(1.35f);
    QApplication::processEvents();
    v->goToPage(0, 560);
    v->horizontalScrollBar()->setValue(v->horizontalScrollBar()->maximum());
    v->selectAnnotation(0, 0);
    auto* panel = w.findChild<PropertyPanel*>();
    CHECK(panel && panel->mode() == PropertyPanel::Mode::Annotation);
    shot(w, "properties");
    w.currentTab()->dirty = false;
    QSettings().setValue("toolsPanel", true);
  }
  // (c) Vertical split with rulers.
  {
    auto d = Document::createNew();
    for (int i = 0; i < 6; ++i) textPage(d.get(), i, "\xE7\xAC\xAC " + std::to_string(i + 1) + " \xE7\xAB\xA0");
    SplitWin s(save(std::move(d), "split"), {1280, 800});
    s.trigger(QCoreApplication::translate("MainWindow", "&Rulers"));
    s.trigger(QCoreApplication::translate("MainWindow", "Split &Vertically"));
    QSplitter* sv = s.split();
    CHECK(sv);
    if (sv) {
      pane(sv, 1)->goToPage(3);
      PageView* a = pane(sv, 0);
      const QPoint m = a->pageRectInViewport(a->currentPage()).topLeft() + QPoint(180, 150);
      QMouseEvent mv(QEvent::MouseMove, m, a->viewport()->mapToGlobal(m), Qt::NoButton, Qt::NoButton, {});
      QApplication::sendEvent(a->viewport(), &mv);
      shot(s.w, "split");
    }
    s.trigger(QCoreApplication::translate("MainWindow", "&Rulers"));
    QSettings().remove("rulers");
  }
  // (d) Highlight, underline and strikeout made by selecting text, Latin and CJK, close up.
  {
    auto d = Document::createNew();
    d->insertBlankPage(0, 612, 792);
    const char* zh = "\xE4\xB8\xAD\xE6\x96\x87\xE6\x96\x87\xE6\x9C\xAC\xE6\xA0\x87\xE8\xAE\xB0\xE6\xB5\x8B\xE8\xAF\x95";  // 中文文本标记测试
    const float ys[] = {700, 660, 620};
    for (int k = 0; k < 3; ++k) {
      d->addText(0, {72, ys[k]}, "Quick brown fox jumps", 20, ink);
      d->addText(0, {330, ys[k]}, zh, 20, ink, cjk);
    }
    MainWindow w;
    w.resize(1100, 800);
    w.show();
    w.openFile(save(std::move(d), "markup"));
    PageView* v = w.currentTab()->view;
    v->setZoom(2.0f);
    Document* doc = w.currentDoc();
    const AnnotType types[] = {AnnotType::Highlight, AnnotType::Underline, AnnotType::StrikeOut};
    const QColor colors[] = {QColor(255, 204, 0), QColor(0, 122, 255), QColor(255, 59, 48)};
    v->goToPage(0, 700);
    QApplication::processEvents();
    for (int k = 0; k < 3; ++k)
      for (const char* q : {"Quick brown fox jumps", zh}) {
        std::vector<SearchHit> hits;
        for (const SearchHit& h : doc->search(q))
          if (!h.rects.empty() && std::abs(h.rects[0].bottom - ys[k]) < 8) hits.push_back(h);
        CHECK(hits.size() == 1);
        if (hits.size() != 1) continue;
        dragSelect(v, 0, hits[0].rects.front(), hits[0].rects.back());
        CHECK(v->selectedText() == QString::fromUtf8(q));  // the first character too
        CHECK(v->hasSelection() && v->markupSelection(types[k], colors[k]));
        AnnotProps m;
        const auto list = doc->annotations(0);
        CHECK(!list.empty() && doc->annotProps(0, list.back().index, &m) && m.color.r == colors[k].red() &&
              m.color.b == colors[k].blue());  // the colour asked for, not the tool's default
      }
    v->viewport()->repaint();
    const QRect page = v->pageRectInViewport(0);
    const QRectF area = v->toViewport(0, RectF{60, 730, 520, 600});
    CHECK(v->viewport()->grab(area.toRect().intersected(page)).save(QDir(out).filePath("markup.png")));
    w.currentTab()->dirty = false;
  }
  QCoreApplication::removeTranslator(&tr);
}

// The panel's font list offers only fonts the core can embed (TrueType outlines).
TEST(gui_review_font_list_truetype_only) {
  QTemporaryDir tmp;
  auto write = [&](const char* name, const QByteArray& head) {
    QFile f(tmp.filePath(name));
    if (!f.open(QIODevice::WriteOnly)) return QString();
    f.write(head + QByteArray(64, '\0'));
    return f.fileName();
  };
  const QByteArray ttc = QByteArray("ttcf\0\1\0\0\0\0\0\1\0\0\0\x10", 16);
  CHECK(PropertyPanel::isTrueTypeFont(write("a.ttf", QByteArray("\0\1\0\0", 4))));
  CHECK(PropertyPanel::isTrueTypeFont(write("b.ttf", "true")));
  CHECK(!PropertyPanel::isTrueTypeFont(write("c.otf", "OTTO")));
  CHECK(PropertyPanel::isTrueTypeFont(write("d.ttc", ttc + QByteArray("\0\1\0\0", 4))));
  CHECK(!PropertyPanel::isTrueTypeFont(write("e.ttc", ttc + "OTTO")));
  CHECK(!PropertyPanel::isTrueTypeFont(write("f.ttc", QByteArray("ttcf\0\1\0\0\0\0\0\1\x7f\0\0\0", 16))));
  CHECK(!PropertyPanel::isTrueTypeFont(tmp.filePath("missing.ttf")));
  PropertyPanel panel;
  auto* fonts = field<QComboBox>(panel, "font");
  for (int i = 0; fonts && i < fonts->count(); ++i) {
    const QString f = fonts->itemData(i).toString();
    if (!f.isEmpty() && f != "?") CHECK(PropertyPanel::isTrueTypeFont(f));
  }
  const QString noto = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc";
  if (QFileInfo::exists(noto)) CHECK(fonts && fonts->findData(noto) < 0 && !PropertyPanel::isTrueTypeFont(noto));
}


// ---------------------------------------------------------------- seals (stamp and sign, 0.6)
namespace {
// A one-page file with a round seal (index 0 on page 1).
QString sealSource(const QString& path, const std::string& ring, const std::string& text, const std::string& font = {}) {
  auto d = makeTextDoc(1);
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Circle;
  p.ringText = ring;
  p.text = text;
  p.fontFile = font;
  p.color = Color{208, 0, 0, 255};
  p.width = 2.5f;
  p.fontSize = 18;
  p.rotation = 8;
  p.rect = RectF{420, 300, 420, 300};
  CHECK(d->addAnnot(0, p) == 0);
  d->renderPage(0, 0.25f);  // as shown in the app (annotations as indirect objects)
  CHECK(d->save(path.toStdString(), false));
  return path;
}

// Answers the Stamp and Sign dialog with the test certificate file, then the save dialog.
void answerSealDialog(const QString& out) {
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, out] {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      auto* d = qobject_cast<QDialog*>(w);
      if (!d || !d->isVisible() || d->windowTitle() != QCoreApplication::translate("SignDialogs", "Stamp and Sign")) continue;
      t->stop();
      t->deleteLater();
      for (QComboBox* c : d->findChildren<QComboBox*>())
        if (c->count() > 0 && c->itemData(c->count() - 1).toString().isEmpty() && c->itemText(0) != "Bottom right")
          c->setCurrentIndex(c->count() - 1);
      bool pfxSet = false;
      for (QLineEdit* e : d->findChildren<QLineEdit*>()) {
        if (e->echoMode() == QLineEdit::Password) e->setText("test123");
        else if (!pfxSet && e->parentWidget() != d && e->parentWidget()->findChild<QPushButton*>())
          e->setText(QString(EASYPDF_SIGN_TEST_DATA) + "/alice.p12"), pfxSet = true;
      }
      answerFileDialog(out);
      d->accept();
      return;
    }
  });
  t->start(20);
}
}  // namespace

// Stamp and Sign from the Document menu: the stamp becomes a signature with the same look,
// /EasyPdfSeal records the use, the usage log gets a line, the sealed copy opens.
TEST(gui_stamp_and_sign) {
  if (!signPluginAvailable()) return;
  QDir dir(tabsDir());
  const QString src = sealSource(dir.filePath("seal_src.pdf"), "EXAMPLE TRADING CO LTD", "CONTRACT");
  const QString out = dir.filePath("seal_src-sealed.pdf");
  QFile::remove(out);
  QFile::remove(sealLogPath());
  MainWindow w;
  w.openFiles({src});
  CHECK(w.tabCount() == 1);
  if (w.tabCount() != 1) return;
  PageView* v = w.tabAt(0)->view;
  // nothing selected: a note, no dialog
  answerMessageBoxes(QMessageBox::Ok);
  QAction* a = findAction(w, "Stamp and Sig&n...");
  CHECK(a && a->isEnabled());
  if (!a) return;
  a->trigger();
  CHECK(!QFileInfo::exists(out));
  v->selectAnnotation(0, 0);
  answerSealDialog(out);
  a->trigger();
  CHECK(QFileInfo::exists(out));
  CHECK(w.tabCount() == 2);  // the sealed copy, in a tab of its own
  QFile f(out);
  CHECK(f.open(QIODevice::ReadOnly));
  const QByteArray b = f.readAll();
  std::vector<SignatureInfo> sigs;
  CHECK(verifySignatures(std::vector<uint8_t>(b.begin(), b.end()), &sigs));
  CHECK(sigs.size() == 1);
  if (sigs.size() != 1) return;
  CHECK(sigs[0].signatureValid && sigs[0].visible && sigs[0].seal);
  CHECK(sigs[0].sealText == "EXAMPLE TRADING CO LTD CONTRACT" && sigs[0].sealUser == osUserName());
  CHECK(sigs[0].reason == "Seal: EXAMPLE TRADING CO LTD CONTRACT");
  CHECK(sigs[0].sealHost.empty());  // only when chosen
  std::vector<SealLogEntry> log;
  int bad = 0;
  CHECK(readSealLog(sealLogPath().toStdString(), &log, &bad));
  CHECK(log.size() == 1 && bad == -1);
  if (log.size() == 1) {
    CHECK(log[0].result == "signed" && log[0].page == 1 && log[0].file == "seal_src-sealed.pdf");
    CHECK(log[0].cert.find("CN=Alice 123") == 0 && log[0].text == sigs[0].sealText);
  }
  // the right-click menu offers it on a stamp, not on the seal it became
  const QPoint at = w.tabAt(1)->view->toViewport(0, PointF{420, 300}).toPoint();
  std::unique_ptr<QMenu> m(w.contextMenu(at));
  CHECK(!menuAction(m.get(), "Stamp and Sign..."));
  w.setCurrentIndex(0);
  m.reset(w.contextMenu(v->toViewport(0, PointF{420, 300}).toPoint()));
  CHECK(menuAction(m.get(), "Stamp and Sign..."));
  m.reset();
  w.tabAt(0)->dirty = w.tabAt(1)->dirty = false;
  QFile::remove(sealLogPath());
}

// A stamp placed from a saved (encrypted, password-protected) template keeps the template's
// id, and Stamp and Sign records that id in the signature and in the usage log.
TEST(gui_stamp_and_sign_records_template) {
  if (!signPluginAvailable()) return;
  QDir dir(tabsDir());
  const QString tdir = dir.filePath("seal_tpl");
  QDir(tdir).removeRecursively();
  QDir().mkpath(tdir);
  AnnotProps t;
  t.type = AnnotType::Stamp;
  t.shape = StampShape::Circle;
  t.ringText = "EXAMPLE TRADING CO LTD";
  t.text = "APPROVED";
  t.color = Color{208, 0, 0, 255};
  t.width = 2.5f;
  t.fontSize = 18;
  CHECK(saveStampTemplate(tdir.toStdString(), "Contract seal", t, "pw-123"));
  lockStampTemplates();
  AnnotProps p;
  CHECK(loadStampTemplate(tdir.toStdString(), "Contract seal", &p, "pw-123") == TemplateStatus::Ok);
  const std::string id = p.templateId;
  CHECK(id.size() == 32);
  p.rect = RectF{420, 300, 420, 300};
  const QString src = dir.filePath("seal_tpl_src.pdf"), out = dir.filePath("seal_tpl_src-sealed.pdf");
  {
    auto d = makeTextDoc(1);
    CHECK(d->addAnnot(0, p) == 0);
    AnnotProps back;
    CHECK(d->annotProps(0, 0, &back) && back.templateId == id);
    d->renderPage(0, 0.25f);
    CHECK(d->save(src.toStdString(), false));
  }
  QFile::remove(out);
  QFile::remove(sealLogPath());
  MainWindow w;
  w.openFiles({src});
  CHECK(w.tabCount() == 1);
  if (w.tabCount() != 1) return;
  w.tabAt(0)->view->selectAnnotation(0, 0);
  answerSealDialog(out);
  QAction* a = findAction(w, "Stamp and Sig&n...");
  CHECK(a);
  if (!a) return;
  a->trigger();
  QFile f(out);
  CHECK(f.open(QIODevice::ReadOnly));
  const QByteArray b = f.readAll();
  std::vector<SignatureInfo> sigs;
  CHECK(verifySignatures(std::vector<uint8_t>(b.begin(), b.end()), &sigs));
  CHECK(sigs.size() == 1 && sigs[0].seal && sigs[0].signatureValid);
  if (sigs.size() == 1) CHECK(sigs[0].sealTemplate == id);
  std::vector<SealLogEntry> log;
  int bad = 0;
  CHECK(readSealLog(sealLogPath().toStdString(), &log, &bad));
  CHECK(log.size() == 1 && bad == -1);
  if (log.size() == 1) CHECK(log[0].templateId == id);
  for (int i = 0; i < w.tabCount(); ++i) w.tabAt(i)->dirty = false;
  QFile::remove(sealLogPath());
  lockStampTemplates();
  QDir(tdir).removeRecursively();
}

// EASYPDF_SEAL_SHOT=<png> (and EASYPDF_SHOT_QM=<easypdf_zh_CN.qm>): a sealed contract with
// the Signatures dialog showing the seal as valid, for the docs.
TEST(gui_seal_screenshot) {
  const QString shotPath = qEnvironmentVariable("EASYPDF_SEAL_SHOT");
  if (shotPath.isEmpty() || !signPluginAvailable()) return;
  QTranslator tr;
  const QString qm = qEnvironmentVariable("EASYPDF_SHOT_QM");
  if (!qm.isEmpty() && tr.load(qm)) QCoreApplication::installTranslator(&tr);
  theme::apply(*g_app, false);
  QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
  // run with EASYPDF_SIGN_TRUST=tests/data/sign/ca.pem so the test certificate counts as trusted
  const std::string cjk = "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc";
  QDir dir(QDir::temp().filePath("easypdf_seal_shot"));
  dir.mkpath(".");
  // a short contract page
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  const Color ink{30, 30, 34, 255};
  d->addText(0, {72, 712}, "\xE6\x9C\x8D\xE5\x8A\xA1\xE5\x90\x88\xE5\x90\x8C", 26, {0, 0, 0, 255}, cjk);  // 服务合同
  d->addText(0, {72, 684}, "Service Agreement No. 2026-0042", 12, {110, 110, 115, 255});
  const char* lines[] = {
      "\xE7\x94\xB2\xE6\x96\xB9\xE5\x92\x8C\xE4\xB9\x99\xE6\x96\xB9\xE5\xB0\xB1\xE8\xBD\xAF\xE4\xBB\xB6\xE7\xBB\xB4\xE6\x8A\xA4\xE6\x9C\x8D\xE5\x8A\xA1\xE8\xBE\xBE\xE6\x88\x90\xE5\xA6\x82\xE4\xB8\x8B\xE5\x8D\x8F\xE8\xAE\xAE\xE3\x80\x82",
      "The parties agree on the software maintenance service described below.",
      "\xE6\x9C\x8D\xE5\x8A\xA1\xE6\x9C\x9F\xE9\x99\x90\xE4\xB8\xBA\xE4\xB8\x80\xE5\xB9\xB4\xEF\xBC\x8C\xE8\x87\xAA\xE5\x8F\x8C\xE6\x96\xB9\xE7\x9B\x96\xE7\xAB\xA0\xE4\xB9\x8B\xE6\x97\xA5\xE8\xB5\xB7\xE7\x94\x9F\xE6\x95\x88\xE3\x80\x82",
      "The term is one year from the date both parties seal this agreement."};
  for (int l = 0; l < 16; ++l)
    d->addText(0, {72, float(640 - l * 22)}, lines[l % 4], 12, ink, l % 2 == 0 ? cjk : std::string());
  d->addText(0, {330, 250}, "\xE7\x94\xB2\xE6\x96\xB9\xEF\xBC\x88\xE7\x9B\x96\xE7\xAB\xA0\xEF\xBC\x89", 14, ink, cjk);  // 甲方（盖章）
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Circle;
  p.ringText = "\xE7\xA4\xBA\xE4\xBE\x8B\xE7\xA7\x91\xE6\x8A\x80\xE6\x9C\x89\xE9\x99\x90\xE5\x85\xAC\xE5\x8F\xB8";  // 示例科技有限公司
  p.text = "\xE5\x90\x88\xE5\x90\x8C\xE4\xB8\x93\xE7\x94\xA8\xE7\xAB\xA0";  // 合同专用章
  p.fontFile = cjk;
  p.color = Color{208, 0, 0, 255};
  p.width = 3;
  p.fontSize = 16;
  p.rotation = 6;
  p.rect = RectF{420, 200, 420, 200};
  const int idx = d->addAnnot(0, p);
  CHECK(idx == 0);
  d->renderPage(0, 0.25f);
  std::vector<uint8_t> in = d->saveToMemory(false), out;
  SignOptions o;
  o.pfxPath = std::string(EASYPDF_SIGN_TEST_DATA) + "/alice.p12";
  o.password = "test123";
  o.page = 0;
  o.sealAnnot = idx;
  o.sealText = p.ringText + " " + p.text;
  o.reason = QCoreApplication::translate("SignDialogs", "Seal: %1").arg(QString::fromStdString(o.sealText)).toStdString();
  o.sealTemplate = "contract-seal";
  o.sealUser = "operator";
  std::string err;
  CHECK(signPdf(in, o, &out, &err));
  const QString path = dir.filePath("contract-sealed.pdf");
  QFile f(path);
  CHECK(f.open(QIODevice::WriteOnly) && f.write(reinterpret_cast<const char*>(out.data()), qint64(out.size())) > 0);
  f.close();
  MainWindow w;
  w.resize(1180, 800);
  w.show();
  w.openFile(path);
  QTest::qWait(150);
  w.tabAt(0)->view->setZoom(0.9f);
  w.tabAt(0)->view->goToPage(0, 300);
  QTest::qWait(150);
  QPixmap win = w.grab();
  bool done = false;
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [&, t] {
    for (QWidget* x : QApplication::topLevelWidgets()) {
      auto* dl = qobject_cast<QDialog*>(x);
      if (!dl || !dl->isVisible() || dl->windowTitle() != QCoreApplication::translate("SignDialogs", "Signatures")) continue;
      t->stop();
      t->deleteLater();
      QTest::qWait(100);
      QPixmap dp = dl->grab();
      QPainter pt(&win);
      const QRect at(24, win.height() - dp.height() - 40, dp.width(), dp.height());
      pt.fillRect(at.adjusted(-1, -1, 1, 1), QColor(0, 0, 0, 60));
      pt.drawPixmap(at.topLeft(), dp);
      pt.end();
      done = true;
      dl->reject();
      return;
    }
  });
  t->start(20);
  QAction* show = findAction(w, QCoreApplication::translate("MainWindow", "Show Si&gnatures..."));
  CHECK(show);
  if (show) show->trigger();
  CHECK(done);
  CHECK(win.toImage().convertToFormat(QImage::Format_Indexed8, Qt::ThresholdDither).save(shotPath));
  QCoreApplication::removeTranslator(&tr);
  QLocale::setDefault(QLocale::c());
}


// ---------------------------------------------------------------- protected seals (0.7)
namespace {
// Calls `fn` once on the next visible dialog with this object name.
void onDialog(const QString& name, std::function<void(QDialog*)> fn) {
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, name, fn] {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      auto* d = qobject_cast<QDialog*>(w);
      if (!d || !d->isVisible() || d->objectName() != name) continue;
      t->stop();
      t->deleteLater();
      fn(d);
      return;
    }
  });
  t->start(20);
}
QPushButton* okOf(QDialog* d) {
  auto* bb = d->findChild<QDialogButtonBox*>();
  return bb ? bb->button(QDialogButtonBox::Ok) : nullptr;
}
// The mock key functions (tests/mock_sign.h: Alice, Bob, Carol) and fast template keys.
struct SealGui {
  QTemporaryDir tmp;
  QString dir;
  SealGui() {
    mockSign::keyFunctions() = true;
    setSignApiForTests(&mockSign::api());
    easypdf::vault::setTestHooks("", 2000);
    lockStampTemplates();
    dir = tmp.filePath("stamps");
    QDir().mkpath(dir);
    QFile::remove(sealLogPath());
  }
  ~SealGui() {
    setSignApiForTests(nullptr);
    easypdf::vault::setTestHooks("", 0);
    lockStampTemplates();
    QFile::remove(sealLogPath());
  }
};
struct SealShown {  // what the set-up dialog showed
  std::vector<uint8_t> key;
  QStringList recovery;
  bool okDisabled = false, qr = false;
};
// "New Protected Seal..." in the panel's menu: Alice and Bob may use it, Carol administers it.
// `shot`: called with the secrets dialog before it is answered (screenshots).
void answerNewSeal(SealShown* shown, std::function<void(QDialog*)> shot = {}, const QString& name = "Contract seal") {
  onDialog("newSealDialog", [name, shot](QDialog* d) {
    d->findChild<QLineEdit*>("sealName")->setText(name);
    auto* people = d->findChild<QListWidget*>("sealPeople");
    for (int i = 0; i < people->count(); ++i)
      people->item(i)->setCheckState(people->item(i)->data(Qt::UserRole).toString() == "mock:carol" ? Qt::Unchecked
                                                                                                    : Qt::Checked);
    auto* admin = d->findChild<QComboBox*>("sealAdmin");
    admin->setCurrentIndex(admin->findData("mock:carol"));
    if (shot) shot(d);
    okOf(d)->click();
  });
  onDialog("sealSecretsDialog", [shown, shot](QDialog* d) {
    auto* qr = d->findChild<QLabel*>("sealQr");
    shown->qr = qr && !qr->pixmap().isNull() && qr->pixmap().width() > 100;
    base32Decode(d->findChild<QLabel*>("sealSecret")->text().toStdString(), &shown->key);
    shown->recovery = d->findChild<QLabel*>("sealRecovery")->text().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    shown->okDisabled = !okOf(d)->isEnabled();
    d->findChild<QLineEdit*>("sealSetupCode")
        ->setText(QString::fromStdString(totpCode(shown->key, QDateTime::currentSecsSinceEpoch(), 6)));
    shown->okDisabled = shown->okDisabled && !okOf(d)->isEnabled();  // a code alone is not enough
    d->findChild<QCheckBox*>("sealScanned")->setChecked(true);
    if (shot) shot(d);
    okOf(d)->click();
  });
}
// The key and code dialogs of a use: `key` (certId), then the codes in turn.
void answerSealUse(const QString& key, QStringList codes, std::shared_ptr<QStringList> problems) {
  if (!key.isEmpty())
    onDialog("sealKeyDialog", [key](QDialog* d) {
      auto* k = d->findChild<QComboBox*>("sealKey");
      k->setCurrentIndex(k->findData(key));
      okOf(d)->click();
    });
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, codes, problems]() mutable {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      auto* d = qobject_cast<QDialog*>(w);
      if (!d || !d->isVisible() || d->objectName() != "sealCodeDialog") continue;
      auto* code = d->findChild<QLineEdit*>("sealCode");
      if (!code->text().isEmpty()) return;  // not taken yet
      if (auto* p = d->findChild<QLabel*>("sealCodeProblem"); p && p->isVisible()) problems->append(p->text());
      if (codes.isEmpty()) {
        t->stop();
        t->deleteLater();
        d->reject();
        return;
      }
      code->setText(codes.takeFirst());
      if (codes.isEmpty()) t->stop(), t->deleteLater();
      okOf(d)->click();
      return;
    }
  });
  t->start(20);
}
void answerStampAndSign(const QString& out) {
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, out] {
    for (QWidget* w : QApplication::topLevelWidgets()) {
      auto* d = qobject_cast<QDialog*>(w);
      if (!d || !d->isVisible() || d->windowTitle() != QCoreApplication::translate("SignDialogs", "Stamp and Sign")) continue;
      t->stop();
      t->deleteLater();
      answerFileDialog(out);
      d->accept();
      return;
    }
  });
  t->start(20);
}
QString sealDoc(const QDir& dir) {
  auto d = makeTextDoc(1);
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Circle;
  p.ringText = "EXAMPLE OFFICE";
  p.text = "Sample Seal";
  p.color = Color{208, 0, 0, 255};
  p.width = 2.5f;
  p.fontSize = 16;
  p.rect = RectF{420, 300, 420, 300};
  d->addAnnot(0, p);
  d->renderPage(0, 0.25f);
  const QString path = dir.filePath("pseal_src.pdf");
  d->save(path.toStdString(), false);
  return path;
}
}  // namespace

// Create from the selected stamp (QR, key, recovery codes, a phone code), then use: key, code,
// stamp and sign; the tab keeps its own stamp; the signature and the log record the use.
TEST(gui_protected_seal_create_and_use) {
  SealGui g;
  QDir dir(tabsDir());
  const QString src = sealDoc(dir), out = dir.filePath("pseal_src-sealed.pdf");
  QFile::remove(out);
  MainWindow w;
  w.openFiles({src});
  CHECK(w.tabCount() == 1);
  if (w.tabCount() != 1) return;
  PageView* v = w.tabAt(0)->view;
  v->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel);
  if (!panel) return;
  panel->setTemplateDir(g.dir);
  v->selectAnnotation(0, -1);
  v->selectAnnotation(0, 0);
  SealShown shown;
  answerNewSeal(&shown);
  QAction* make = panel->findChild<QAction*>("newProtectedSeal");
  CHECK(make);
  if (!make) return;
  make->trigger();
  const std::string tdir = g.dir.toStdString();
  StampTemplateInfo ti = stampTemplateInfo(tdir, "Contract seal");
  CHECK(ti.protectedSeal && shown.qr && shown.okDisabled && shown.key.size() == 20 && shown.recovery.size() == 8);
  if (!ti.protectedSeal) return;
  // the list: a shield, who may use it and until when; no password to change
  auto* list = panel->findChild<QComboBox*>("templates");
  const int at = list->findData("Contract seal");
  CHECK(at > 0 && !list->itemIcon(at).isNull());
  CHECK(list->itemData(at, Qt::ToolTipRole).toString().contains("Bob Example"));
  // use it on the selected stamp: Bob's key, a wrong code, then the right one
  auto problems = std::make_shared<QStringList>();
  const QString good = QString::fromStdString(totpCode(shown.key, QDateTime::currentSecsSinceEpoch() + 30, 6));
  QString wrong = good;
  wrong[0] = wrong[0] == '9' ? '0' : QChar(wrong[0].unicode() + 1);
  answerSealUse("mock:bob", {wrong, good}, problems);
  answerStampAndSign(out);
  list->setCurrentIndex(at);
  CHECK(problems->size() == 1 && problems->value(0) == sealProblem(SealStatus::WrongCode));
  CHECK(list->currentIndex() == 0);  // never applied as a plain template
  QFile f(out);
  CHECK(f.open(QIODevice::ReadOnly));
  const QByteArray b = f.readAll();
  f.close();
  std::vector<SignatureInfo> sigs;
  CHECK(verifySignatures(std::vector<uint8_t>(b.begin(), b.end()), &sigs) && sigs.size() == 1);
  if (sigs.size() == 1) {
    CHECK(sigs[0].seal && sigs[0].signatureValid && sigs[0].sealId == ti.id && sigs[0].sealTemplate == ti.id);
    CHECK(sigs[0].sealAuthorized == "CN=Bob Example, O=Example Works Ltd" && sigs[0].sealAuth == "totp");
    CHECK(sigs[0].signer == "CN=Bob Example, O=Example Works Ltd");
  }
  std::vector<SealLogEntry> log;
  int bad = 0;
  CHECK(readSealLog(sealLogPath().toStdString(), &log, &bad) && log.size() == 1 && bad == -1);
  if (log.size() == 1) CHECK(log[0].templateId == ti.id && log[0].auth == "totp" && log[0].result == "signed");
  // the sealed copy opened; the working tab still has its own plain stamp
  CHECK(w.tabCount() == 2);
  AnnotProps back;
  CHECK(w.tabAt(0)->doc->annotProps(0, 0, &back) && back.text == "Sample Seal" && back.templateId != ti.id);
  // the stamp in the sealed copy is now a signature; a stamp that claims the seal's id gets the
  // seal's checks, not a plain signature (cancelled here at the code)
  back.templateId = ti.id;
  CHECK(w.tabAt(0)->doc->setAnnotProps(0, 0, back));
  w.setCurrentIndex(0);
  w.tabAt(0)->view->selectAnnotation(0, 0);
  auto again = std::make_shared<QStringList>();
  answerSealUse("mock:alice", {}, again);
  findAction(w, "Stamp and Sig&n...")->trigger();
  CHECK(readSealLog(sealLogPath().toStdString(), &log, &bad) && log.size() == 1);  // nothing signed
  // a recovery code works once
  const QString out2 = dir.filePath("pseal_src-sealed2.pdf");
  QFile::remove(out2);
  answerSealUse("mock:alice", {shown.recovery.value(3)}, again);
  answerStampAndSign(out2);
  findAction(w, "Stamp and Sig&n...")->trigger();
  CHECK(readSealLog(sealLogPath().toStdString(), &log, &bad) && log.size() == 2);
  if (log.size() == 2) CHECK(log[1].auth == "recovery" && log[1].cert.find("Alice Example") != std::string::npos);
  for (int i = 0; i < w.tabCount(); ++i) w.tabAt(i)->dirty = false;
}

// No authorised key here: the key dialog offers a certificate file only; the import checks the
// administrator's signature and asks to trust the administrator once.
TEST(gui_protected_seal_import_and_refusals) {
  SealGui g;
  const std::string tdir = g.dir.toStdString();
  // a seal made elsewhere: Alice and Carol may use it, Carol administers it
  SealSecrets sec;
  CHECK(newSealSecrets(&sec));
  NewSeal ns;
  ns.name = "Office seal";
  ns.look.type = AnnotType::Stamp;
  ns.look.text = "Sample";
  SealCert alice;
  CHECK(sealCertOfKey("mock:alice", "", "", &alice));
  SealCert carol;
  CHECK(sealCertOfKey("mock:carol", "", "", &carol));
  ns.authorized = {alice, carol};
  ns.adminCertId = "mock:carol";
  QTemporaryDir other;
  const int64_t now = QDateTime::currentSecsSinceEpoch();
  CHECK(createProtectedSeal(other.path().toStdString(), ns, sec, 0, now, nullptr) == SealStatus::Ok);
  const QString file = other.filePath("Office seal.stamp");
  PropertyPanel panel;
  panel.setTemplateDir(g.dir);
  FakeAnnots fake;
  panel.setHooks(fake.hooks());
  AnnotProps a = shapeProps(PropertyPanel::toolFields(PageView::Tool::Stamp));
  a.type = AnnotType::Stamp;
  fake.props[std::make_pair(0, 0)] = a;
  panel.showAnnotation(0, 0);
  // a changed file is refused
  QFile::copy(file, other.filePath("changed.stamp"));
  {
    QFile c(other.filePath("changed.stamp"));
    CHECK(c.open(QIODevice::ReadWrite));
    QByteArray all = c.readAll();
    all[40] = char(all[40] ^ 1);
    c.seek(0);
    c.write(all);
  }
  auto boxes = std::make_shared<int>(0);
  answerFileDialog(other.filePath("changed.stamp"));
  answerMessageBoxes(QMessageBox::Ok, 1, boxes);
  panel.findChild<QAction*>("importProtectedSeal")->trigger();
  CHECK(*boxes == 1 && !stampTemplateInfo(tdir, "Office seal").exists);
  // the real file: asked to trust Carol (fingerprint shown), declined, then accepted
  QString text;
  onDialog("sealTrustAdmin", [&text](QDialog* d) {
    text = static_cast<QMessageBox*>(d)->informativeText();
    static_cast<QMessageBox*>(d)->button(QMessageBox::No)->click();
  });
  answerFileDialog(file);
  panel.findChild<QAction*>("importProtectedSeal")->trigger();
  SealInfo info;
  CHECK(readSealInfo(file.toStdString(), sealAdminsDir(other.path().toStdString()), false, &info) == SealStatus::Ok);
  CHECK(text.contains(QString::fromStdString(fingerprintText(info.admin.thumbprint))));
  CHECK(!stampTemplateInfo(tdir, "Office seal").exists);
  onDialog("sealTrustAdmin", [](QDialog* d) { static_cast<QMessageBox*>(d)->button(QMessageBox::Yes)->click(); });
  answerFileDialog(file);
  panel.findChild<QAction*>("importProtectedSeal")->trigger();
  CHECK(stampTemplateInfo(tdir, "Office seal").protectedSeal);
  CHECK(readSealInfo(sealFile(tdir, "Office seal"), sealAdminsDir(tdir), true, &info) == SealStatus::Ok && info.adminTrusted);
  // Bob is not authorised: his key is not offered, and his .pfx is refused
  SealUse use;
  bool offered = true;
  onDialog("sealKeyDialog", [&offered](QDialog* d) {
    auto* k = d->findChild<QComboBox*>("sealKey");
    offered = k->findData("mock:bob") >= 0 || k->findData("mock:alice") < 0;
    k->setCurrentIndex(k->count() - 1);
    d->findChild<QLineEdit*>("sealPfx")->setText(QDir::temp().filePath("bob.mockpfx"));
    QFile touch(QDir::temp().filePath("bob.mockpfx"));
    CHECK(touch.open(QIODevice::WriteOnly));
    for (QLineEdit* e : d->findChildren<QLineEdit*>())
      if (e->echoMode() == QLineEdit::Password) e->setText("pw");
    okOf(d)->click();
  });
  boxes = std::make_shared<int>(0);
  answerMessageBoxes(QMessageBox::Ok, 1, boxes);
  CHECK(!useProtectedSealDialog(&panel, g.dir, "Office seal", &use));
  CHECK(!offered && *boxes == 1);
  QFile::remove(QDir::temp().filePath("bob.mockpfx"));
  // an older plugin: a clear message, no dialog
  mockSign::keyFunctions() = false;
  setSignApiForTests(&mockSign::api());
  boxes = std::make_shared<int>(0);
  answerMessageBoxes(QMessageBox::Ok, 1, boxes);
  CHECK(!useProtectedSealDialog(&panel, g.dir, "Office seal", &use) && *boxes == 1);
  // the messages, in words
  CHECK(sealProblem(SealStatus::LockedOut, QDateTime(QDate(2027, 1, 15), QTime(14, 35)).toSecsSinceEpoch()).contains("14:35"));
  CHECK(qrCodeImage("otpauth://totp/EasyPdf%20Seal:x?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", 3).width() >= 29 * 3);
}

// EASYPDF_PSEAL_SHOTS=<folder> (and EASYPDF_SHOT_QM=<easypdf_zh_CN.qm>): the set-up step with the
// QR code and recovery codes, and the code prompt of a use, for the docs. Fictional names.
TEST(gui_protected_seal_screenshots) {
  const QString outDir = qEnvironmentVariable("EASYPDF_PSEAL_SHOTS");
  if (outDir.isEmpty()) return;
  QTranslator tr;
  const QString qm = qEnvironmentVariable("EASYPDF_SHOT_QM");
  if (!qm.isEmpty() && tr.load(qm)) QCoreApplication::installTranslator(&tr);
  theme::apply(*g_app, false);
  QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
  QSettings().setValue("toolsPanel", false);
  SealGui g;
  const std::string cjk = "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc";
  QDir dir(QDir::temp().filePath("easypdf_pseal_shot"));
  dir.mkpath(".");
  auto d = Document::createNew();
  d->insertBlankPage(0, 612, 792);
  const Color ink{30, 30, 34, 255};
  d->addText(0, {72, 712}, "\xE9\x87\x87\xE8\xB4\xAD\xE5\x90\x88\xE5\x90\x8C", 26, {0, 0, 0, 255}, cjk);  // 采购合同
  for (int l = 0; l < 16; ++l)
    d->addText(0, {72, float(660 - l * 22)},
               l % 2 ? "The buyer orders the goods listed in the annex at the prices shown there."
                     : "\xE4\xB9\xB0\xE6\x96\xB9\xE6\x8C\x89\xE9\x99\x84\xE4\xBB\xB6\xE6\x89\x80\xE5\x88\x97\xE4\xBB\xB7\xE6\xA0\xBC\xE8\xAE\xA2\xE8\xB4\xAD\xE8\xB4\xA7\xE7\x89\xA9\xE3\x80\x82",
               12, ink, l % 2 ? std::string() : cjk);
  d->addText(0, {330, 250}, "\xE4\xB9\xB0\xE6\x96\xB9\xEF\xBC\x88\xE7\x9B\x96\xE7\xAB\xA0\xEF\xBC\x89", 14, ink, cjk);  // 买方（盖章）
  AnnotProps p;
  p.type = AnnotType::Stamp;
  p.shape = StampShape::Circle;
  p.ringText = "\xE7\xA4\xBA\xE4\xBE\x8B\xE7\xA7\x91\xE6\x8A\x80\xE6\x9C\x89\xE9\x99\x90\xE5\x85\xAC\xE5\x8F\xB8";  // 示例科技有限公司
  p.text = "\xE5\x90\x88\xE5\x90\x8C\xE4\xB8\x93\xE7\x94\xA8\xE7\xAB\xA0";  // 合同专用章
  p.fontFile = cjk;
  p.color = Color{208, 0, 0, 255};
  p.width = 3;
  p.fontSize = 16;
  p.rect = RectF{420, 200, 420, 200};
  CHECK(d->addAnnot(0, p) == 0);
  const QString pdf = dir.filePath("contract.pdf");
  CHECK(d->save(pdf.toStdString(), false));
  MainWindow w;
  w.resize(1180, 800);
  w.show();
  w.openFile(pdf);
  QTest::qWait(150);
  w.tabAt(0)->view->setZoom(0.9f);
  w.tabAt(0)->view->goToPage(0, 300);
  PageView* v = w.tabAt(0)->view;
  v->selectAnnotation(0, 0);
  auto* panel = w.findChild<PropertyPanel*>();
  CHECK(panel);
  if (!panel) return;
  panel->setTemplateDir(g.dir);
  v->selectAnnotation(0, -1);
  v->selectAnnotation(0, 0);
  QTest::qWait(150);
  auto overlay = [&w](QDialog* dl, const QString& path) {
    QTest::qWait(100);
    QPixmap win = w.grab();
    QPixmap dp = dl->grab();
    QPainter pt(&win);
    const QRect at((win.width() - dp.width()) / 2 - 120, std::max(10, (win.height() - dp.height()) / 2), dp.width(), dp.height());
    pt.fillRect(at.adjusted(-1, -1, 1, 1), QColor(0, 0, 0, 60));
    pt.drawPixmap(at.topLeft(), dp);
    pt.end();
    CHECK(win.toImage().convertToFormat(QImage::Format_Indexed8, Qt::ThresholdDither).save(path));
  };
  SealShown shown;
  const QString name = QString::fromUtf8(p.text.c_str());
  answerNewSeal(&shown, [&](QDialog* dl) {  // the settings (not in the docs), then the secrets
    overlay(dl, outDir + (dl->objectName() == "newSealDialog" ? "/seal-settings.png" : "/screenshot-0.7-seal-create.png"));
  }, name);
  panel->findChild<QAction*>("newProtectedSeal")->trigger();
  auto* list = panel->findChild<QComboBox*>("templates");
  const int at = list->findData(name);
  CHECK(at > 0);
  onDialog("sealKeyDialog", [](QDialog* dl) {
    auto* k = dl->findChild<QComboBox*>("sealKey");
    k->setCurrentIndex(k->findData("mock:alice"));
    okOf(dl)->click();
  });
  onDialog("sealCodeDialog", [&](QDialog* dl) {
    dl->findChild<QLineEdit*>("sealCode")->setText("4917");
    overlay(dl, outDir + "/screenshot-0.7-seal-use.png");
    dl->reject();
  });
  list->setCurrentIndex(at);
  w.currentTab()->dirty = false;
  QSettings().setValue("toolsPanel", true);
  QCoreApplication::removeTranslator(&tr);
  QLocale::setDefault(QLocale::c());
}

// ---------------------------------------------------------------- 0.7.1 selection frames
namespace {
void dragPx(Fixture& f, QPoint a, QPoint b, int steps = 8) {
  QTest::mousePress(f.vp(), Qt::LeftButton, {}, a);
  for (int i = 1; i <= steps; ++i) {
    QPoint p = a + (b - a) * i / steps;
    QMouseEvent mv(QEvent::MouseMove, p, f.vp()->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, {});
    QApplication::sendEvent(f.vp(), &mv);
  }
  QTest::mouseRelease(f.vp(), Qt::LeftButton, {}, b);
}
bool near1(float a, float b, float tol = 1.f) { return std::abs(a - b) <= tol; }
PointF turned(PointF c, float dx, float dy, float deg) {
  const double t = deg * M_PI / 180;
  return {float(c.x + dx * std::cos(t) - dy * std::sin(t)), float(c.y + dx * std::sin(t) + dy * std::cos(t))};
}
}  // namespace

// A turned stamp: its outline is the turned box. Moving it again and again, and pulling a
// corner, keep its size and turn (it used to grow to its bounding box on every drag).
TEST(gui_rotated_stamp_move_and_resize) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Stamp);
  p.text = "OK";
  p.rect = {250, 350, 370, 300};
  p.rotation = 30;
  const int idx = f.doc->addAnnot(0, p);
  CHECK(idx >= 0);
  AnnotProps q;
  CHECK(f.doc->annotProps(0, idx, &q));
  const RectF r0 = q.rect.normalized();
  const float w0 = r0.width(), h0 = r0.height();
  f.view.selectAnnotation(0, idx);
  CHECK(f.view.selectionFrame().kind == SelFrame::Rotatable && near1(f.view.selectionFrame().rot, 30, 0.5f));
  const PointF c{(r0.left + r0.right) / 2, (r0.top + r0.bottom) / 2};
  for (int k = 0; k < 3; ++k) f.drag(0, {c.x + 20.f * k, c.y}, {c.x + 20.f * (k + 1), c.y});
  CHECK(f.doc->annotProps(0, idx, &q));
  CHECK(near1(q.rect.normalized().width(), w0) && near1(q.rect.normalized().height(), h0));
  CHECK(near1(q.rect.normalized().left, r0.left + 60, 2) && near1(q.rotation, 30, 0.5f));
  // Top-left corner a third of the way to the centre: smaller, the bottom-right corner stays.
  const RectF r1 = q.rect.normalized();
  const PointF c1{(r1.left + r1.right) / 2, (r1.top + r1.bottom) / 2};
  const PointF tl = turned(c1, -w0 / 2, h0 / 2, 30), br = turned(c1, w0 / 2, -h0 / 2, 30);
  f.drag(0, tl, {tl.x + (c1.x - tl.x) / 3, tl.y + (c1.y - tl.y) / 3});
  CHECK(f.doc->annotProps(0, idx, &q));
  const RectF r2 = q.rect.normalized();
  CHECK(r2.width() < w0 - 10 && r2.height() < h0 - 5 && near1(q.rotation, 30, 0.5f));
  const PointF c2{(r2.left + r2.right) / 2, (r2.top + r2.bottom) / 2};
  const PointF br2 = turned(c2, r2.width() / 2, -r2.height() / 2, 30);
  CHECK(near1(br2.x, br.x, 1.5f) && near1(br2.y, br.y, 1.5f));
}

// The round handle above a box turns it about its centre; its size stays.
TEST(gui_rotate_by_handle) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Rect);
  p.rect = {200, 400, 300, 350};
  const int idx = f.doc->addAnnot(0, p);
  CHECK(idx >= 0);
  f.view.selectAnnotation(0, idx);
  CHECK(f.view.selectionFrame().kind == SelFrame::Rotatable);
  const QPoint handle = f.at(0, 250, 400) + QPoint(0, -25);
  const QPoint centre = f.at(0, 250, 375);
  dragPx(f, handle, centre + QPoint(60, 0), 12);  // a quarter turn, clockwise on screen
  AnnotProps q;
  CHECK(f.doc->annotProps(0, idx, &q));
  CHECK(near1(q.rotation, -90, 1.5f) && near1(q.rect.normalized().width(), 100) &&
        near1(q.rect.normalized().height(), 50));
  for (const AnnotInfo& a : f.doc->annotations(0))  // /Rect: the turned box's bounds
    if (a.index == idx) CHECK(a.rect.normalized().height() > 95 && a.rect.normalized().width() < 60);
}

// A line or arrow: an end follows the mouse about the other end.
TEST(gui_line_end_drag) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Arrow);
  p.strokes = {{{200, 300}, {300, 300}}};
  const int idx = f.doc->addAnnot(0, p);
  CHECK(idx >= 0);
  f.view.selectAnnotation(0, idx);
  CHECK(f.view.selectionFrame().kind == SelFrame::Line);
  f.drag(0, {300, 300}, {300, 400});
  AnnotProps q;
  CHECK(f.doc->annotProps(0, idx, &q) && q.strokes.size() == 1 && q.strokes[0].size() == 2);
  if (q.strokes.size() == 1 && q.strokes[0].size() == 2) {
    CHECK(near1(q.strokes[0][0].x, 200) && near1(q.strokes[0][0].y, 300));
    CHECK(near1(q.strokes[0][1].x, 300, 1.5f) && near1(q.strokes[0][1].y, 400, 1.5f));
  }
  f.drag(0, {250, 350}, {250, 330});  // the body moves both ends
  CHECK(f.doc->annotProps(0, idx, &q) && near1(q.strokes[0][0].y, 280, 1.5f) && near1(q.strokes[0][1].y, 380, 1.5f));
}

// An added image: the Select tool picks it, moves, resizes (keeping its shape), turns and
// deletes it.
TEST(gui_image_select_edit_delete) {
  Fixture f(makeTextDoc(1));
  QImage img(40, 20, QImage::Format_RGB32);
  img.fill(Qt::blue);
  const QString path = QDir::temp().filePath("easypdf_gui_img071.png");
  CHECK(img.save(path));
  const int objs = f.doc->pageObjectCount(0);
  CHECK(f.doc->addImage(0, {300, 300, 400, 250}, Image::fromFile(path.toStdString())));
  f.view.invalidatePage(0);
  f.view.setTool(PageView::Tool::Select);
  f.click(0, 350, 275);
  CHECK(f.view.hasSelectedImage());
  f.drag(0, {350, 275}, {370, 255});
  RectF b;
  float rot = 0;
  CHECK(f.doc->imageFrame(0, objs, &b, &rot) && near1(b.left, 320, 1.5f) && near1(b.top, 280, 1.5f));
  f.drag(0, {420, 230}, {470, 230});  // bottom-right corner: 1.5 times, same proportions
  CHECK(f.doc->imageFrame(0, objs, &b, &rot));
  CHECK(near1(b.width(), 150, 2) && near1(b.top - b.bottom, 75, 2) && near1(b.left, 320, 1.5f) && near1(b.top, 280, 1.5f));
  const PointF c{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
  dragPx(f, f.at(0, c.x, b.top) + QPoint(0, -25), f.at(0, c.x, c.y) + QPoint(-80, 0), 12);
  CHECK(f.doc->imageFrame(0, objs, &b, &rot) && near1(rot, 90, 1.5f) && near1(b.width(), 150, 2));
  QTest::keyClick(f.vp(), Qt::Key_Delete);
  CHECK(f.doc->pageObjectCount(0) == objs && !f.view.hasSelectedImage());
}

// Locked annotations can be selected but not moved or deleted; night mode keeps pictures.
TEST(gui_locked_annotation_and_night_image) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Rect);
  p.rect = {200, 400, 300, 350};
  const int idx = f.doc->addAnnot(0, p);
  CHECK(idx >= 0 && f.doc->setAnnotationLocked(0, idx, true));
  f.view.invalidatePage(0);
  f.view.setTool(PageView::Tool::Select);
  f.click(0, 250, 375);
  CHECK(f.view.selectedAnnotIndex() == idx && f.view.selectionFrame().locked);
  f.drag(0, {250, 375}, {280, 375});
  AnnotProps q;
  CHECK(f.doc->annotProps(0, idx, &q) && near1(q.rect.normalized().left, 200));
  QTest::keyClick(f.vp(), Qt::Key_Delete);
  CHECK(f.doc->annotations(0).size() == 1);
  CHECK(f.view.setSelectedAnnotationLocked(false) && !f.view.selectionFrame().locked);
  QTest::keyClick(f.vp(), Qt::Key_Delete);
  CHECK(f.doc->annotations(0).empty());
  // Night mode turns the page dark, but a red picture stays red.
  QImage img(20, 20, QImage::Format_RGB32);
  img.fill(QColor(220, 30, 30));
  const QString path = QDir::temp().filePath("easypdf_gui_night071.png");
  CHECK(img.save(path));
  CHECK(f.doc->addImage(0, {300, 300, 400, 200}, Image::fromFile(path.toStdString())));
  f.view.invalidatePage(0);
  f.view.setNightMode(true);
  const QImage shot = f.vp()->grab().toImage();
  const QRgb in = shot.pixel(f.at(0, 350, 250)), paper = shot.pixel(f.at(0, 500, 150));
  CHECK(qRed(in) > 180 && qGreen(in) < 80 && qGray(paper) < 60);
  f.view.setNightMode(false);
}

// ---------------------------------------------------------------- 0.7.1 Select tool coverage
// Every object the tools add, unlocked, with the Select tool: (1) a click selects it, (2) a
// drag on its body moves it, (3) a corner drag resizes it (where that makes sense), (4) Delete
// removes it. Objects sit in the empty part of the page (the text is at y 650..720), so a press
// selects at once; markups lie on text and are picked by a click.
namespace {
// The box the Select tool edits: the stored props' box (unrotated), else /Rect.
RectF selBox(Fixture& f, int idx) {
  AnnotProps p;
  if (f.doc->annotProps(0, idx, &p) && p.rect.width() != 0) return p.rect.normalized();
  for (const AnnotInfo& a : f.doc->annotations(0))
    if (a.index == idx) return a.rect.normalized();
  return {};
}
PointF mid(const RectF& r) { return {(r.left + r.right) / 2, (r.top + r.bottom) / 2}; }
void deselect(Fixture& f) {
  f.view.setTool(PageView::Tool::Select);
  QTest::keyClick(f.vp(), Qt::Key_Escape);
  f.view.clearSelection();
}
// Checks (1)-(4) on box-like annotation `idx` (Square, Circle, Ink, text box, stamp, note).
void checkBoxAnnot(Fixture& f, int idx, bool resize = true) {
  CHECK(idx >= 0);
  if (idx < 0) return;
  f.view.invalidatePage(0);
  deselect(f);
  const size_t n0 = f.doc->annotations(0).size();
  const RectF r0 = selBox(f, idx);
  f.click(0, mid(r0).x, mid(r0).y);  // (1)
  CHECK(f.view.selectedAnnotIndex() == idx && !f.view.selectionFrame().locked);
  f.drag(0, mid(r0), {mid(r0).x + 30, mid(r0).y - 20});  // (2)
  const RectF r1 = selBox(f, idx);
  CHECK(near1(r1.left, r0.left + 30, 1.5f) && near1(r1.top, r0.top - 20, 1.5f));
  CHECK(near1(r1.width(), r0.width(), 1.5f) && near1(r1.height(), r0.height(), 1.5f));
  CHECK(f.view.selectedAnnotIndex() == idx);
  if (resize) {  // (3) the bottom-right corner, 40 right and 20 down: the top-left stays
    f.drag(0, {r1.right, r1.bottom}, {r1.right + 40, r1.bottom - 20});
    const RectF r2 = selBox(f, idx);
    CHECK(near1(r2.left, r1.left, 1.5f) && near1(r2.top, r1.top, 1.5f));
    CHECK(near1(r2.width(), r1.width() + 40, 2) && near1(r2.height(), r1.height() + 20, 2));
  }
  QTest::keyClick(f.vp(), Qt::Key_Delete);  // (4)
  CHECK(f.doc->annotations(0).size() == n0 - 1 && !f.view.hasSelectedAnnotation());
}
// Line or arrow: select on the line, move by the body, stretch by an end, delete.
void checkLineAnnot(Fixture& f, int idx) {
  CHECK(idx >= 0);
  if (idx < 0) return;
  f.view.invalidatePage(0);
  deselect(f);
  const size_t n0 = f.doc->annotations(0).size();
  f.click(0, 250, 300);
  CHECK(f.view.selectedAnnotIndex() == idx && f.view.selectionFrame().kind == SelFrame::Line);
  f.drag(0, {250, 300}, {270, 280});
  AnnotProps q;
  CHECK(f.doc->annotProps(0, idx, &q) && q.strokes.size() == 1 && q.strokes[0].size() == 2);
  if (q.strokes.size() == 1 && q.strokes[0].size() == 2) {
    CHECK(near1(q.strokes[0][0].x, 220, 1.5f) && near1(q.strokes[0][0].y, 280, 1.5f));
    CHECK(near1(q.strokes[0][1].x, 320, 1.5f) && near1(q.strokes[0][1].y, 280, 1.5f));
  }
  f.drag(0, {320, 280}, {360, 280});  // the far end: longer, the near end stays
  CHECK(f.doc->annotProps(0, idx, &q) && q.strokes.size() == 1 && q.strokes[0].size() == 2);
  if (q.strokes.size() == 1 && q.strokes[0].size() == 2)
    CHECK(near1(q.strokes[0][0].x, 220, 1.5f) && near1(q.strokes[0][1].x, 360, 1.5f));
  QTest::keyClick(f.vp(), Qt::Key_Delete);
  CHECK(f.doc->annotations(0).size() == n0 - 1 && !f.view.hasSelectedAnnotation());
}
}  // namespace

TEST(gui_select_square_by_tool) {  // drawn with the Rect tool
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Rect);
  f.drag(0, {200, 450}, {300, 380});
  CHECK(f.doc->annotations(0).size() == 1);
  checkBoxAnnot(f, f.doc->annotations(0).empty() ? -1 : f.doc->annotations(0).back().index);
}

TEST(gui_select_circle) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Ellipse);
  p.rect = {200, 450, 320, 380};
  checkBoxAnnot(f, f.doc->addAnnot(0, p));
}

TEST(gui_select_line) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Line);
  p.strokes = {{{200, 300}, {300, 300}}};
  checkLineAnnot(f, f.doc->addAnnot(0, p));
}

TEST(gui_select_arrow_by_tool) {  // drawn with the Arrow tool
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Arrow);
  f.drag(0, {200, 300}, {300, 300});
  CHECK(f.doc->annotations(0).size() == 1);
  checkLineAnnot(f, f.doc->annotations(0).empty() ? -1 : f.doc->annotations(0).back().index);
}

// A freehand stroke drawn with the Ink tool. Found 0.7.1: a move or resize stretches the
// stroke by its line width each time (the frame is /Rect, padded for the pen; the core maps the
// strokes from their own, smaller box onto it).
TEST(gui_select_ink_by_tool) {
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Ink);
  f.drag(0, {200, 450}, {300, 380}, 10);
  CHECK(f.doc->annotations(0).size() == 1);
  AnnotProps q;
  const int idx = f.doc->annotations(0).empty() ? -1 : f.doc->annotations(0).back().index;
  CHECK(idx >= 0 && f.doc->annotProps(0, idx, &q) && !q.strokes.empty() && q.strokes[0].size() > 2);
  checkBoxAnnot(f, idx);
}

TEST(gui_select_textbox) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::TextBox);
  p.text = "Box text";
  p.rect = {200, 450, 350, 390};
  checkBoxAnnot(f, f.doc->addAnnot(0, p));
}

TEST(gui_select_stamp) {
  Fixture f(makeTextDoc(1));
  AnnotProps p = PropertyPanel::toolDefaults(PageView::Tool::Stamp);
  p.text = "OK";
  p.rect = {200, 450, 320, 400};
  checkBoxAnnot(f, f.doc->addAnnot(0, p));
}

TEST(gui_select_note_by_tool) {  // placed with the Note tool (a 20 pt icon)
  Fixture f(makeTextDoc(1));
  f.view.setTool(PageView::Tool::Note);
  f.click(0, 300, 400);
  CHECK(f.doc->annotations(0).size() == 1);
  checkBoxAnnot(f, f.doc->annotations(0).empty() ? -1 : f.doc->annotations(0).back().index);
}

// Markups follow their text: a click selects them and Delete removes them; a drag on the body
// leaves them where they are (no move or resize by design).
TEST(gui_select_markups) {
  Fixture f(makeTextDoc(1));
  const auto hits = f.doc->search("quick");
  CHECK(hits.size() == 1);
  if (hits.size() != 1) return;
  const RectF r = hits[0].rects[0];
  for (AnnotType t : {AnnotType::Highlight, AnnotType::Underline, AnnotType::StrikeOut, AnnotType::Squiggly}) {
    CHECK(f.doc->addMarkup(0, t, hits[0].rects, {255, 0, 0, 255}));
    const int idx = f.doc->annotations(0).back().index;
    f.view.invalidatePage(0);
    deselect(f);
    f.click(0, mid(r).x, mid(r).y);
    CHECK(f.view.selectedAnnotIndex() == idx);
    const RectF before = f.doc->annotations(0).back().rect.normalized();
    f.drag(0, mid(r), {mid(r).x + 30, mid(r).y - 30});
    const RectF after = f.doc->annotations(0).back().rect.normalized();
    CHECK(near1(after.left, before.left, 0.5f) && near1(after.top, before.top, 0.5f));
    if (f.view.selectedAnnotIndex() != idx) f.click(0, mid(r).x, mid(r).y);
    QTest::keyClick(f.vp(), Qt::Key_Delete);
    CHECK(f.doc->annotations(0).empty() && !f.view.hasSelectedAnnotation());
    while (!f.doc->annotations(0).empty()) f.doc->removeAnnotation(0, f.doc->annotations(0).back().index);
  }
}

// Found 0.7.1: links are skipped by Document::annotationAt, so the Select tool can't pick,
// move, resize or delete them.
TEST(gui_select_link) {
  Fixture f(makeTextDoc(1));
  CHECK(f.view.addLink(0, {200, 450, 320, 400}, "https://example.com/"));
  CHECK(f.doc->annotations(0).size() == 1);
  if (f.doc->annotations(0).size() != 1) return;
  const int idx = f.doc->annotations(0).back().index;
  deselect(f);
  f.click(0, 260, 425);
  CHECK(f.view.selectedAnnotIndex() == idx);  // (1)
  f.drag(0, {260, 425}, {290, 405});  // (2)
  RectF r = f.doc->annotations(0).back().rect.normalized();
  CHECK(near1(r.left, 230, 1.5f) && near1(r.top, 430, 1.5f));
  f.drag(0, {r.right, r.bottom}, {r.right + 40, r.bottom - 20});  // (3)
  const RectF r2 = f.doc->annotations(0).back().rect.normalized();
  CHECK(near1(r2.width(), r.width() + 40, 2) && near1(r2.height(), r.height() + 20, 2));
  QTest::keyClick(f.vp(), Qt::Key_Delete);  // (4)
  CHECK(f.doc->annotations(0).empty());
}

// Tool::Text writes a text object into the page content (not an annotation), marked as added:
// a click with the Select tool picks it, a drag on it then moves it, Delete removes it. A drag
// started on it before it is picked still selects its text, so it can be marked up.
TEST(gui_select_added_text_object) {
  Fixture f(makeTextDoc(1));
  const int objs = f.doc->pageObjectCount(0);
  CHECK(f.doc->addText(0, {200, 400}, "Added text", 18, {0, 0, 0, 255}));
  f.view.invalidatePage(0);
  CHECK(f.doc->pageObjectCount(0) == objs + 1);
  RectF b0;
  for (const PageObjectInfo& o : f.doc->pageObjects(0))
    if (o.index == objs) b0 = o.bounds.normalized();
  CHECK(b0.width() > 20);
  deselect(f);
  f.drag(0, {b0.left + 1, mid(b0).y}, {b0.right - 1, mid(b0).y});
  CHECK(!f.view.hasSelectedObject() && f.view.selectedText().contains("Added"));
  deselect(f);
  f.click(0, mid(b0).x, mid(b0).y);
  CHECK(f.view.hasSelectedObject() && !f.view.hasSelection());  // (1)
  f.drag(0, mid(b0), {mid(b0).x + 30, mid(b0).y - 20});  // (2)
  RectF b1;
  for (const PageObjectInfo& o : f.doc->pageObjects(0))
    if (o.index == objs) b1 = o.bounds.normalized();
  CHECK(near1(b1.left, b0.left + 30, 1.5f) && near1(b1.top, b0.top - 20, 1.5f));
  if (!f.view.hasSelectedObject()) f.click(0, mid(b1).x, mid(b1).y);
  QTest::keyClick(f.vp(), Qt::Key_Delete);  // (4); no resize for text (its font size is set)
  CHECK(f.doc->pageObjectCount(0) == objs);
}

int main(int argc, char** argv) {
  QStandardPaths::setTestModeEnabled(true);  // the window's QSettings stay out of the user's
  QSettings::setDefaultFormat(QSettings::IniFormat);
  EasyApplication app(argc, argv);
  QCoreApplication::setOrganizationName("EasyPdfTests");
  g_app = &app;
  initLibrary();
  int rc = runAllTests();
  shutdownLibrary();
  return rc;
}

// ---------------------------------------------------------------- big files (0.7.6)
namespace {
// `n` pages; portrait, and from page `wideFrom` every 7th page landscape (wider and shorter).
QString mixedSizesDoc(const QString& name, int n, int wideFrom) {
  auto d = Document::createNew();
  for (int i = 0; i < n; ++i) {
    const bool wide = i >= wideFrom && i % 7 == 6;
    d->insertBlankPage(i, wide ? 792 : 612, wide ? 612 : 792);
  }
  const QString path = QDir(tabsDir()).filePath(name + ".pdf");
  d->save(path.toStdString(), false);
  return path;
}
bool allSizesKnown(const Document* d) {
  for (int i = 0; i < d->pageCount(); ++i)
    if (d->knownPageSize(i, {-1, -1}).width < 0) return false;
  return true;
}
}  // namespace

// Over 1000 pages (Lee: or 50 MB) page sizes are read as needed. A jump before they are read
// keeps its page in view while the rest come in; afterwards every page has its own size, the
// fitted zoom follows the widest page and the thumbnail rows are all the same height.
TEST(gui_big_file_page_sizes_on_demand) {
  const QString path = mixedSizesDoc("big_mixed", 1500, 500);
  MainWindow w;
  w.resize(1000, 800);
  w.show();
  QTest::qWait(10);
  w.openFile(path);  // no event loop yet: only the first pages were read
  DocumentTab* t = w.currentTab();
  CHECK(t && t->doc->lazyPageSizes() && !allSizesKnown(t->doc.get()));
  if (!t) return;
  PageView* v = t->view;
  const float z0 = v->zoom();
  v->goToPage(1200);  // laid out with page 1's size so far
  for (int k = 0; k < 200 && !allSizesKnown(t->doc.get()); ++k) QTest::qWait(10);
  QTest::qWait(30);
  CHECK(allSizesKnown(t->doc.get()));
  CHECK(v->zoom() < z0 - 0.01f);  // fit to width: page 507 is wider than page 1
  const QRect r = v->pageRectInViewport(1200);
  CHECK(r.top() > -40 && r.top() < 40);  // still at the top of the view
  for (int i : {0, 6, 506, 507, 1200, 1499}) {
    const SizeF s = t->doc->pageSize(i);
    const QRect p = v->pageRectInViewport(i);
    CHECK(p.width() == int(std::lround(s.width * v->zoom())) && p.height() == int(std::lround(s.height * v->zoom())));
  }
  CHECK(v->pageRectInViewport(508).top() > v->pageRectInViewport(507).bottom());
  v->goToPage(507);
  QTest::qWait(10);
  CHECK(v->currentPage() == 507);
  {  // undo opens the document again with no sizes read: the view keeps the page, not the pixel
    auto fresh = Document::open(path.toStdString());
    CHECK(fresh && !allSizesKnown(fresh.get()));
    if (fresh) {
      v->setDocument(fresh.get(), true);
      CHECK(v->currentPage() == 507);
      for (int k = 0; k < 200 && !allSizesKnown(fresh.get()); ++k) QTest::qWait(10);
      QTest::qWait(30);
      CHECK(v->currentPage() == 507);
      v->setDocument(t->doc.get(), true);
    }
  }
  auto* thumbs = w.findChild<QListWidget*>();
  CHECK(thumbs && thumbs->uniformItemSizes());
  if (thumbs) {
    thumbs->scrollToItem(thumbs->item(506));
    QTest::qWait(10);
    CHECK(thumbs->visualItemRect(thumbs->item(506)).height() == thumbs->visualItemRect(thumbs->item(505)).height());
  }
}

// Smaller files read every page size when they open: nothing is estimated.
TEST(gui_small_file_page_sizes_at_once) {
  const QString path = mixedSizesDoc("small_mixed", 300, 0);
  MainWindow w;
  w.resize(900, 700);
  w.show();
  w.openFile(path);
  DocumentTab* t = w.currentTab();
  CHECK(t && !t->doc->lazyPageSizes() && allSizesKnown(t->doc.get()));
}

// ---------------------------------------------------------------- recent files, auto-save (0.7.9)
namespace {
QMenu* menuTitled(MainWindow& w, const QString& title) {
  for (QMenu* m : w.findChildren<QMenu*>())
    if (m->title() == title) return m;
  return nullptr;
}
QStringList recentTips(QMenu* m) {  // the files the menu shows, as it opens
  emit m->aboutToShow();
  QStringList out;
  for (QAction* a : m->actions())
    if (a->isEnabled() && a->text().startsWith('&') && a->text()[1].isDigit()) out << a->toolTip();
  return out;
}
QString nativePath(const QString& p) { return QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(p).absoluteFilePath())); }

QStringList copies() {  // the recovery copies on the disk
  return QDir(RecoveryStore::dir()).entryList({"*.recovery*"}, QDir::Files);
}
// Short delays, an empty recovery folder and the default mode for one test.
struct AutosaveSetup {
  explicit AutosaveSetup(int mode = 1, const char* ms = "60") {
    QDir(RecoveryStore::dir()).removeRecursively();
    qputenv("EASYPDF_AUTOSAVE_MS", ms);
    QSettings().setValue("autosave", mode);
  }
  ~AutosaveSetup() {
    qunsetenv("EASYPDF_AUTOSAVE_MS");
    QSettings().remove("autosave");
    QDir(RecoveryStore::dir()).removeRecursively();
  }
};
template <class F>
bool waitFor(F f) {
  for (int i = 0; i < 300 && !f(); ++i) QTest::qWait(10);
  return f();
}
// What a crashed run leaves: its copies, under a session whose lock nobody holds.
int crash() {
  const QDir d(RecoveryStore::dir());
  int n = 0;
  for (const QString& f : d.entryList({"*.recovery"}, QDir::Files))
    if (!f.startsWith("dead_") && QFile::copy(d.filePath(f), d.filePath("dead_" + QString::number(n) + '-' + QString::number(n)) + ".recovery")) ++n;
  return n;
}
// Presses the button with this role in the next message box.
void answerRole(QMessageBox::ButtonRole role, std::shared_ptr<int> count) {
  auto* t = new QTimer;
  QObject::connect(t, &QTimer::timeout, [t, role, count] {
    for (QWidget* w : QApplication::topLevelWidgets())
      if (auto* b = qobject_cast<QMessageBox*>(w); b && b->isVisible())
        for (QAbstractButton* x : b->buttons())
          if (b->buttonRole(x) == role) {
            t->stop();
            t->deleteLater();
            ++*count;
            x->click();
            return;
          }
  });
  t->start(20);
}
void closeUnsaved(MainWindow& w) {
  for (int i = 0; i < w.tabCount(); ++i) w.tabAt(i)->dirty = false;
}
QByteArray contents(const QString& p) {
  QFile f(p);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
}  // namespace

TEST(gui_recent_files) {
  QSettings().remove("recentFiles");
  QDir dir(tabsDir());
  QStringList files;
  for (int i = 0; i < 12; ++i) files << writeDoc(dir, "recent & " + QString::number(i), 1);
  MainWindow w;
  QMenu* m = menuTitled(w, "Open &Recent");
  CHECK(m);
  if (!m) return;
  CHECK(recentTips(m).isEmpty() && m->actions().size() == 1 && !m->actions()[0]->isEnabled());
  for (const QString& f : files) w.openFile(f);
  QStringList tips = recentTips(m);
  // The tenth has "1&0", so nine start with a digit's mnemonic.
  CHECK(tips.size() == 9 && tips[0] == nativePath(files[11]) && tips[8] == nativePath(files[3]));
  CHECK(QSettings().value("recentFiles").toStringList().size() == 10);
  CHECK(m->actions()[0]->text().contains("recent && 11.pdf"));
  // Opened again (its tab is only shown): moves to the front, once.
  w.openFile(files[5]);
  tips = recentTips(m);
  CHECK(tips[0] == nativePath(files[5]) && tips.count(nativePath(files[5])) == 1);
  // A file that is gone: asked about, removed from the list, no tab.
  const int tabs = w.tabCount();
  CHECK(tips.contains(nativePath(files[4])));
  while (w.tabCount()) w.closeTab(0);
  QFile::remove(files[4]);
  auto asked = std::make_shared<int>(0);
  answerMessageBoxes(QMessageBox::Yes, 1, asked);
  for (QAction* a : m->actions())
    if (a->toolTip() == nativePath(files[4])) {
      a->trigger();
      break;
    }
  CHECK(tabs == 12 && *asked == 1 && w.tabCount() == 0);
  CHECK(!recentTips(m).contains(nativePath(files[4])));
  // One that is there opens.
  m->actions()[0]->trigger();
  CHECK(w.tabCount() == 1 && w.currentTab()->path == QFileInfo(files[5]).absoluteFilePath());
  // Clear.
  emit m->aboutToShow();
  m->actions().last()->trigger();
  CHECK(recentTips(m).isEmpty());
}

// Default mode: the file stays as it is, a copy appears, survives a crash and comes back;
// saving or closing removes it.
TEST(gui_autosave_recovery) {
  AutosaveSetup setup;
  QDir dir(tabsDir());
  const QString a = writeDoc(dir, "auto_a"), b = writeDoc(dir, "auto_b", 3);
  const QByteArray before = contents(a);
  {
    MainWindow w;
    w.openFiles({a, b});
    QTest::qWait(150);
    CHECK(copies().isEmpty());  // nothing changed, nothing written
    CHECK(w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED"));
    CHECK(w.tabAt(1)->view->addStamp(2, {300, 400}, "DRAFT"));
    CHECK(waitFor([] { return copies().size() == 2 && copies().filter("tmp").isEmpty(); }));
    CHECK(contents(a) == before && w.tabAt(0)->dirty);
    // Our own copies are not offered while we run.
    w.offerRecovery();
    // A later change is in the copy too.
    const QString own = w.tabAt(0)->recovery;
    const QByteArray first = contents(own);
    CHECK(w.tabAt(0)->view->addStamp(1, {300, 400}, "FINAL"));
    CHECK(waitFor([&] { return contents(own).size() > first.size() && w.tabAt(0)->kept == w.tabAt(0)->edits; }));
    QTest::qWait(100);
    CHECK(crash() == 2);
    // Saved: its copy goes; the other goes with its tab.
    w.openFile(a);  // shows its tab
    findAction(w, "&Save")->trigger();
    CHECK(!w.tabAt(0)->dirty && !QFile::exists(own) && copies().size() == 3);
    closeUnsaved(w);
    w.closeTab(1);
    CHECK(copies().size() == 2);
  }
  CHECK(copies().size() == 2);
  writeDoc(dir, "auto_a");  // a: changed since the crash; b: as it was
  {
    MainWindow w;
    auto asked = std::make_shared<int>(0);
    answerRole(QMessageBox::RejectRole, asked);  // later
    w.offerRecovery();
    CHECK(*asked == 1 && w.tabCount() == 0 && copies().size() == 2);
    answerRole(QMessageBox::AcceptRole, asked);
    w.offerRecovery();
    CHECK(*asked == 2 && w.tabCount() == 2 && copies().size() == 2);
    if (w.tabCount() != 2) return;
    DocumentTab *ta = w.tabAt(0), *tb = w.tabAt(1);
    if (!ta->path.isEmpty()) std::swap(ta, tb);
    CHECK(ta->path.isEmpty() && ta->dirty && ta->name() == "auto_a (recovered).pdf");
    CHECK(ta->doc->annotations(0).size() == 1 && ta->doc->annotations(1).size() == 1);
    CHECK(tb->path == QFileInfo(b).absoluteFilePath() && tb->dirty && tb->doc->annotations(2).size() == 1);
    w.offerRecovery();  // now ours: not offered twice
    CHECK(*asked == 2);
    closeUnsaved(w);
  }
  CHECK(copies().isEmpty());  // the window closed normally
}

// Deleting the copies, and copies that are damaged or not ours.
TEST(gui_autosave_discard_copies) {
  AutosaveSetup setup;
  const QString a = writeDoc(QDir(tabsDir()), "auto_del");
  MainWindow w;
  w.openFiles({a});
  w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED");
  CHECK(waitFor([] { return copies().size() == 1 && copies().filter("tmp").isEmpty(); }));
  CHECK(crash() == 1);
  QFile junk(RecoveryStore::dir() + "/dead_9-1.recovery"), half(RecoveryStore::dir() + "/dead_9-2.recovery-tmp");
  CHECK(junk.open(QIODevice::WriteOnly) && junk.write("nonsense") == 8 && half.open(QIODevice::WriteOnly));
  junk.close();
  half.close();
  auto asked = std::make_shared<int>(0);
  answerRole(QMessageBox::DestructiveRole, asked);
  w.offerRecovery();
  CHECK(*asked == 1 && w.tabCount() == 1 && copies().size() == 2);  // our own and the junk
  closeUnsaved(w);
}

// Off: nothing is written. Switching it off removes the copies; the choice is kept.
TEST(gui_autosave_modes) {
  AutosaveSetup setup(0);
  const QString a = writeDoc(QDir(tabsDir()), "auto_modes");
  MainWindow w;
  w.openFiles({a});
  DocumentTab* t = w.tabAt(0);
  t->view->addStamp(0, {300, 400}, "APPROVED");
  QTest::qWait(300);
  CHECK(copies().isEmpty());
  QAction *copy = findAction(w, "Keep a &Recovery Copy (Original Unchanged)"), *file = findAction(w, "Save to the Original &File"),
          *off = nullptr;
  for (QAction* x : menuTitled(w, "A&uto-Save")->actions())
    if (x->text() == "&Off") off = x;
  CHECK(copy && file && off && off->isChecked());
  if (!copy || !file || !off) return;
  copy->trigger();  // the change made before counts
  CHECK(waitFor([] { return copies().size() == 1; }));
  off->trigger();
  CHECK(copies().isEmpty() && off->isChecked() && !copy->isChecked() && QSettings().value("autosave").toInt() == 0);
  const QByteArray before = contents(a);
  file->trigger();
  CHECK(waitFor([&] { return !t->dirty; }) && contents(a) != before && copies().isEmpty());
  CHECK(QSettings().value("autosave").toInt() == 2);
  auto r = Document::open(a.toStdString());
  CHECK(r && r->annotations(0).size() == 1);
  closeUnsaved(w);
}

// Saving in place never overwrites what another program wrote, never touches a file that
// cannot be written, and keeps a copy instead.
TEST(gui_autosave_in_place_guards) {
  AutosaveSetup setup(2);
  QDir dir(tabsDir());
  const QString changed = writeDoc(dir, "auto_changed"), gone = writeDoc(dir, "auto_gone");
  MainWindow w;
  w.openFiles({changed, gone});
  Document::releaseFile(changed.toStdString());
  Document::releaseFile(gone.toStdString());
  QFile f(changed);
  CHECK(f.open(QIODevice::WriteOnly) && f.write("other program") == 13);
  f.close();
  CHECK(QFile::remove(gone));
  w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED");
  w.tabAt(1)->view->addStamp(0, {300, 400}, "APPROVED");
  CHECK(waitFor([] { return copies().size() == 2 && copies().filter("tmp").isEmpty(); }));
  CHECK(contents(changed) == "other program" && !QFile::exists(gone) && w.tabAt(0)->dirty && w.tabAt(1)->dirty);
  const QString locked = writeDoc(dir, "auto_locked");
  QFile::setPermissions(locked, QFile::ReadOwner | QFile::ReadUser);
  if (!QFileInfo(locked).isWritable()) {  // root may write anything
    const QByteArray before = contents(locked);
    w.openFile(locked);
    w.tabAt(2)->view->addStamp(0, {300, 400}, "APPROVED");
    CHECK(waitFor([] { return copies().size() == 3 && copies().filter("tmp").isEmpty(); }));
    CHECK(contents(locked) == before && w.tabAt(2)->dirty);
  }
  QFile::setPermissions(locked, QFile::ReadOwner | QFile::ReadUser | QFile::WriteOwner | QFile::WriteUser);
  closeUnsaved(w);
}

TEST(gui_autosave_signed) {
  if (!signPluginAvailable()) return;
  AutosaveSetup setup(2);
  QDir dir(tabsDir());
  const QByteArray raw = contents(writeDoc(dir, "auto_sig_plain"));
  const QString path = dir.filePath("auto_signed.pdf");
  SignOptions o;
  o.pfxPath = std::string(EASYPDF_SIGN_TEST_DATA) + "/alice.p12";
  o.password = "test123";
  std::vector<uint8_t> sig;
  std::string err;
  CHECK(signPdf(std::vector<uint8_t>(raw.begin(), raw.end()), o, &sig, &err));
  QFile out(path);
  CHECK(out.open(QIODevice::WriteOnly) && out.write(reinterpret_cast<const char*>(sig.data()), qint64(sig.size())) > 0);
  out.close();
  const QByteArray before = contents(path);
  MainWindow w;
  w.openFiles({path});
  w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED");
  CHECK(waitFor([] { return copies().size() == 1 && copies().filter("tmp").isEmpty(); }));
  CHECK(contents(path) == before && w.tabAt(0)->dirty);
  CHECK(contents(w.tabAt(0)->recovery).contains(before));  // an update after the signed bytes
  closeUnsaved(w);
}

// A protected document asks for its password when it is recovered; its copy is encrypted.
TEST(gui_autosave_protected) {
  AutosaveSetup setup;
  const QString path = QDir(tabsDir()).filePath("auto_protected.pdf");
  Document::WriteOptions o;
  o.encrypt = true;
  o.userPassword = "secret";
  if (!makeTextDoc(2)->saveWithQpdf(path.toStdString(), o)) return;  // built without qpdf
  {
    MainWindow w;
    answerDialogs({"secret"});
    w.openFiles({path});
    CHECK(w.tabCount() == 1);
    if (w.tabCount() != 1) return;
    w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED");
    CHECK(waitFor([] { return copies().size() == 1 && copies().filter("tmp").isEmpty(); }));
    CHECK(crash() == 1);
    closeUnsaved(w);
  }
  MainWindow w;
  auto asked = std::make_shared<int>(0);
  answerRole(QMessageBox::AcceptRole, asked);
  answerDialogs({"secret"});
  w.offerRecovery();
  CHECK(w.tabCount() == 1 && w.tabAt(0)->doc->isEncrypted() && w.tabAt(0)->doc->annotations(0).size() == 1);
  closeUnsaved(w);
}

// Typing into a form field goes on while a copy is made, and the typed text is in the next one.
// (Its letters are not taken as tool shortcuts: E is the eraser.)
TEST(gui_autosave_while_typing) {
  AutosaveSetup setup(2);
  const QString path = QDir(tabsDir()).filePath("auto_form.pdf");
  CHECK(makeFormDoc()->save(path.toStdString()));
  MainWindow w;
  w.resize(900, 1100);
  w.show();
  w.openFiles({path});
  DocumentTab* t = w.currentTab();
  PageView* v = t->view;
  v->setZoom(1.0f);
  QTest::qWait(50);
  auto click = [&](float x, float y) {
    const QPoint p = v->toViewport(0, PointF{x, y}).toPoint();
    QTest::mousePress(v->viewport(), Qt::LeftButton, {}, p);
    QTest::mouseRelease(v->viewport(), Qt::LeftButton, {}, p);
  };
  click(150, 710);
  CHECK(v->typingInForm());
  QTest::keyClicks(v->viewport(), "Ali");
  QTest::qWait(400);
  CHECK(v->typingInForm());
  QTest::keyClicks(v->viewport(), "ce");
  click(400, 400);
  CHECK(waitFor([&] { return !t->dirty; }));  // saved to the file, once the field was left
  auto r = Document::open(path.toStdString());
  std::string name;
  if (r)
    for (auto& f : r->formFields())
      if (f.name == "name") name = f.value;
  CHECK(name == "Alice");
  closeUnsaved(w);
}

// A big file: the copy holds only the changes, comes back over the unchanged file, and is
// refused (not opened wrongly) over a changed one.
TEST(gui_autosave_big_file) {
  AutosaveSetup setup;
  const QString path = mixedSizesDoc("auto_big", 1500, 500);
  QFile f(path);
  CHECK(f.open(QIODevice::Append));  // 40 MB of a comment: over the 32 MB limit
  const QByteArray pad = "\n%" + QByteArray(1 << 20, 'x');
  const QByteArray tail = contents(path);
  for (int i = 0; i < 40; ++i) f.write(pad);
  f.write(tail.mid(tail.lastIndexOf("startxref")).prepend('\n'));
  f.close();
  {
    MainWindow w;
    w.openFiles({path});
    CHECK(w.tabCount() == 1 && w.tabAt(0)->doc->isStreamed());
    if (w.tabCount() != 1) return;
    w.tabAt(0)->view->addStamp(506, {200, 300}, "APPROVED");
    CHECK(waitFor([] { return copies().size() == 1 && copies().filter("tmp").isEmpty(); }));
    CHECK(QFileInfo(w.tabAt(0)->recovery).size() < (2 << 20));
    CHECK(crash() == 1);
    closeUnsaved(w);
  }
  auto asked = std::make_shared<int>(0);
  QFile::copy(RecoveryStore::dir() + "/dead_0-0.recovery", path + ".keep");
  {
    MainWindow w;
    answerRole(QMessageBox::AcceptRole, asked);
    w.offerRecovery();
    CHECK(w.tabCount() == 1 && w.tabAt(0)->doc->pageCount() == 1500 && w.tabAt(0)->doc->annotations(506).size() == 1);
    CHECK(w.tabCount() == 1 && w.tabAt(0)->path == QFileInfo(path).absoluteFilePath());
    closeUnsaved(w);
  }
  CHECK(copies().isEmpty());
  QFile::rename(path + ".keep", RecoveryStore::dir() + "/dead_0-0.recovery");
  CHECK(f.open(QIODevice::Append) && f.write("\n") == 1);
  f.close();
  MainWindow w;
  answerRole(QMessageBox::AcceptRole, asked);
  auto told = std::make_shared<int>(0);
  answerMessageBoxes(QMessageBox::Ok, 1, told);
  w.offerRecovery();
  CHECK(w.tabCount() == 0 && *told == 1 && copies().size() == 1);
  QFile::remove(path);
}

// A second process that is killed (Task Manager, power cut): its copies are left alone while it
// runs and offered once it is gone. Run as the child, this test only edits and waits.
TEST(gui_autosave_killed_process) {
  const QString path = QDir(tabsDir()).filePath("auto_killed.pdf");
  if (qEnvironmentVariableIsSet("EASYPDF_TEST_CHILD")) {
    MainWindow w;
    w.openFiles({path});
    if (w.tabCount() == 1) w.tabAt(0)->view->addStamp(0, {300, 400}, "APPROVED");
    QTest::qWait(60000);
    return;
  }
  AutosaveSetup setup;
  writeDoc(QDir(tabsDir()), "auto_killed");
  QProcess p;
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("EASYPDF_TEST_CHILD", "1");
  env.insert("EASYPDF_TEST_FILTER", "=gui_autosave_killed_process");
  p.setProcessEnvironment(env);
  p.start(QCoreApplication::applicationFilePath(), QStringList());
  CHECK(p.waitForStarted());
  bool there = false;
  for (int i = 0; i < 2000 && !there; ++i) {
    QTest::qWait(10);
    there = copies().size() == 1 && copies().filter("tmp").isEmpty();
  }
  CHECK(there);
  MainWindow w;
  w.offerRecovery();  // still running: no question (it would block here)
  CHECK(w.tabCount() == 0 && copies().size() == 1);
  p.kill();
  CHECK(p.waitForFinished());
  auto asked = std::make_shared<int>(0);
  answerRole(QMessageBox::AcceptRole, asked);
  w.offerRecovery();
  CHECK(*asked == 1 && w.tabCount() == 1 && w.tabAt(0)->doc->annotations(0).size() == 1);
  closeUnsaved(w);
}
