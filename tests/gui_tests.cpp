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

#include "../src/app/pageview.h"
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

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  g_app = &app;
  initLibrary();
  int rc = runAllTests();
  shutdownLibrary();
  return rc;
}
