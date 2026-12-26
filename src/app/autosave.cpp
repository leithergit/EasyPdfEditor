// Auto-save and crash recovery (0.7.9): the store of recovery copies, and MainWindow's timer,
// menu and recovery question.
#include "autosave.h"

#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTimer>
#include <algorithm>

#include "easypdf/perflog.h"
#include "fileio.h"
#include "mainwindow.h"
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace easypdf;

namespace {
constexpr char kMagic[] = "EPRC1\n";
constexpr char kExt[] = ".recovery", kTmp[] = ".recovery-tmp";
constexpr qint64 kAddedOnlyMin = qint64(32) << 20;  // from here a copy holds only the additions
constexpr qint64 kInPlaceMax = qint64(50) << 20;    // bigger files are never rewritten unasked

// Runs in the writer thread: plain file calls only. The data is on the disk before the old
// copy is replaced, so a power cut leaves one of the two.
bool writeCopy(const std::string& path, const std::string& head, const std::vector<uint8_t>& data) {
  const std::string tmp = path + "-tmp";
  FILE* f = fileio::open(tmp, "wb");
  if (!f) return false;
  bool ok = std::fwrite(head.data(), 1, head.size(), f) == head.size() &&
            std::fwrite(data.data(), 1, data.size(), f) == data.size() && std::fflush(f) == 0;
#ifdef _WIN32
  if (ok) _commit(_fileno(f));
#else
  if (ok) fsync(fileno(f));
#endif
  if (std::fclose(f) != 0) ok = false;
  if (ok) ok = fileio::replace(tmp, path);
  if (!ok) fileio::remove(tmp);
  return ok;
}

// Magic and JSON line; `f` is left at the document's bytes.
bool readHead(QFile& f, RecoveryCopy* c) {
  if (!f.open(QIODevice::ReadOnly) || f.readLine(16) != kMagic) return false;
  const QJsonObject o = QJsonDocument::fromJson(f.readLine(1 << 20)).object();
  if (o.isEmpty()) return false;
  c->file = f.fileName();
  c->path = o["path"].toString();
  c->name = o["name"].toString();
  c->disk = {o["size"].toString("-1").toLongLong(), o["mtime"].toString().toLongLong()};
  c->addedOnly = o["addedOnly"].toBool();
  c->time = QDateTime::fromString(o["time"].toString(), Qt::ISODate);
  return true;
}
}  // namespace

DiskState DiskState::of(const QString& path) {
  const QFileInfo i(path);
  if (path.isEmpty() || !i.isFile()) return {};
  return {i.size(), i.lastModified().toMSecsSinceEpoch()};
}

// ---------------------------------------------------------------- store
RecoveryStore::RecoveryStore() = default;
RecoveryStore::~RecoveryStore() { join(); }

QString RecoveryStore::dir() {
  return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/recovery";
}

void RecoveryStore::join() {
  if (writer_.joinable()) writer_.join();
}

bool RecoveryStore::begin() {
  if (lock_) return true;
  const QString d = dir();
  if (!QDir().mkpath(d)) return false;
#ifndef Q_OS_WIN  // Windows: the local data folder is the user's own already
  QFile::setPermissions(d, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
#endif
  session_ = QString::number(QDateTime::currentMSecsSinceEpoch(), 36) + '_' +
             QString::number(QCoreApplication::applicationPid());
  auto lock = std::make_unique<QLockFile>(d + '/' + session_ + ".lock");
  lock->setStaleLockTime(0);  // stale only when the process is gone
  if (!lock->tryLock(0)) return false;
  lock_ = std::move(lock);
  return true;
}

QString RecoveryStore::newName() {
  return dir() + '/' + session_ + '-' + QString::number(++next_) + kExt;
}

void RecoveryStore::write(RecoveryCopy* c, std::vector<uint8_t>&& data) {
  join();
  if (!begin()) {
    state_ = Failed;
    return;
  }
  if (c->file.isEmpty()) c->file = newName();
  // 64-bit numbers as text: JSON's are doubles.
  const QJsonObject o{{"path", c->path}, {"name", c->name},
                      {"size", QString::number(c->disk.size)}, {"mtime", QString::number(c->disk.time)},
                      {"addedOnly", c->addedOnly},
                      {"time", QDateTime::currentDateTime().toString(Qt::ISODate)}};
  std::string head = kMagic + QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString() + '\n';
  state_ = Writing;
  writer_ = std::thread([this, file = c->file.toStdString(), head = std::move(head), data = std::move(data)] {
    state_ = writeCopy(file, head, data) ? Idle : Failed;
  });
}

bool RecoveryStore::takeFailure() {
  int failed = Failed;
  return state_.compare_exchange_strong(failed, Idle);
}

void RecoveryStore::remove(QString* file) {
  if (file->isEmpty()) return;
  join();  // it may be the one being written
  QFile::remove(*file);
  file->clear();
}

QList<RecoveryCopy> RecoveryStore::leftovers() {
  QList<RecoveryCopy> out;
  const QDir d(dir());
  if (!d.exists()) return out;
  QString session;
  std::unique_ptr<QLockFile> lock;  // of the session being looked at: free = that run is over
  bool over = false;
  for (const QString& n : d.entryList({QString('*') + kExt, QString('*') + kTmp}, QDir::Files, QDir::Name)) {
    const QString s = n.section('-', 0, 0);
    if (s == session_) continue;
    if (s != session) {
      session = s;
      lock = std::make_unique<QLockFile>(d.filePath(s + ".lock"));
      lock->setStaleLockTime(0);
      over = lock->tryLock(0);
    }
    if (!over) continue;
    QFile f(d.filePath(n));
    RecoveryCopy c;
    if (n.endsWith(kTmp)) f.remove();  // half written when that run ended
    else if (readHead(f, &c)) out << c;
  }
  return out;
}

bool RecoveryStore::adopt(RecoveryCopy* c) {
  if (!begin()) return false;
  const QString to = newName();
  if (!QFile::rename(c->file, to)) return false;
  c->file = to;
  return true;
}

std::vector<uint8_t> RecoveryStore::read(const RecoveryCopy& c) {
  QFile f(c.file), base(c.path);
  RecoveryCopy same;
  if (!readHead(f, &same)) return {};
  if (c.addedOnly && !base.open(QIODevice::ReadOnly)) return {};
  const qint64 n0 = c.addedOnly ? base.size() : 0, n1 = f.size() - f.pos();
  std::vector<uint8_t> out;
  try {
    out.resize(size_t(n0 + n1));
  } catch (const std::exception&) {  // no room for it
    return {};
  }
  char* p = reinterpret_cast<char*>(out.data());
  if ((n0 && base.read(p, n0) != n0) || f.read(p + n0, n1) != n1) out.clear();
  return out;
}

// ---------------------------------------------------------------- MainWindow
void MainWindow::addAutosaveMenu(QMenu* file) {
  bool ok = false;
  const int ms = qEnvironmentVariableIntValue("EASYPDF_AUTOSAVE_MS", &ok);  // for the tests
  autosaveEvery_ = autosavePause_ = ok ? ms : 30000;
  autosaveTimer_ = new QTimer(this);
  autosaveTimer_->setSingleShot(true);
  connect(autosaveTimer_, &QTimer::timeout, this, &MainWindow::autosave);
  recovery_ = std::make_unique<RecoveryStore>();
  const int mode = QSettings().value("autosave", int(Autosave::Copy)).toInt();
  autosaveMode_ = mode == int(Autosave::Off) || mode == int(Autosave::File) ? Autosave(mode) : Autosave::Copy;

  QMenu* m = file->addMenu(tr("A&uto-Save"));
  auto* group = new QActionGroup(m);
  auto add = [&](const QString& text, Autosave value) {
    QAction* a = m->addAction(text);
    a->setCheckable(true);
    a->setChecked(value == autosaveMode_);
    group->addAction(a);
    connect(a, &QAction::triggered, this, [this, value] { setAutosave(value); });
  };
  add(tr("Keep a &Recovery Copy (Original Unchanged)"), Autosave::Copy);
  add(tr("Save to the Original &File"), Autosave::File);
  add(tr("&Off"), Autosave::Off);
}

void MainWindow::setAutosave(Autosave mode) {
  autosaveMode_ = mode;
  QSettings().setValue("autosave", int(mode));
  autosaveTimer_->stop();
  for (const auto& t : docs_) {
    if (mode == Autosave::Off) recovery_->remove(&t->recovery);
    t->kept = -1;  // changed documents are looked at again
  }
  if (mode != Autosave::Off) autosaveTimer_->start(autosaveEvery_);
  statusBar()->showMessage(
      mode == Autosave::Copy ? tr("A recovery copy is kept of changed documents; their files change only when you save.")
      : mode == Autosave::File ? tr("Changed documents are saved to their files automatically.")
                               : tr("Auto-save is off."), 6000);
}

void MainWindow::markDirty(DocumentTab* t) {
  t->dirty = true;
  ++t->edits;
  lastEdit_.start();
  if (autosaveMode_ != Autosave::Off && !autosaveTimer_->isActive()) autosaveTimer_->start(autosavePause_);
}

void MainWindow::autosave() {
  const int retry = std::min(2000, autosaveEvery_);
  // Not under a dialog or menu, nor in the middle of a drag, nor between two quick edits.
  if (QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
      QApplication::mouseButtons() != Qt::NoButton || recovery_->busy() ||
      (lastEdit_.isValid() && lastEdit_.elapsed() < retry && ++autosaveWaits_ <= 5)) {
    autosaveTimer_->start(retry);
    return;
  }
  autosaveWaits_ = 0;
  if (recovery_->takeFailure())
    statusBar()->showMessage(tr("Auto-save could not write a recovery copy to %1").arg(QDir::toNativeSeparators(RecoveryStore::dir())), 10000);
  QElapsedTimer cost;
  cost.start();
  bool typing = false, more = false, done = false;
  qint64 bytes = 0;
  for (const auto& t : docs_) {  // one document per turn: the window stays responsive
    if (!t->dirty || t->kept == t->edits) continue;
    // Text being typed into a form field is in the document only when the field is left:
    // copy what there is once, and again afterwards.
    PageView* peer = t->view->peer();
    const bool inField = t->view->typingInForm() || (peer && peer->typingInForm());
    typing = typing || inField;
    if (inField && t->keptTyping == t->edits) continue;
    if (done) {
      more = true;
      break;
    }
    bytes = autosaveTab(t.get(), inField);
    done = true;
  }
  // Slow or big ones are written less often: at most 5% of the time and 1 MB/s on average.
  if (done) autosavePause_ = int(std::clamp<qint64>(std::max(cost.elapsed() * 20, (bytes >> 20) * 1000), autosaveEvery_, 600000));
  if (more || recovery_->busy()) autosaveTimer_->start(retry);  // busy: look at the result
  else if (typing) autosaveTimer_->start(autosavePause_);
}

qint64 MainWindow::autosaveTab(DocumentTab* t, bool inField) {
  perf::Scope ps("auto-save");
  if (autosaveMode_ == Autosave::File && !t->path.isEmpty() && !inField) {
    // The file is only rewritten unasked when nothing can go wrong with it.
    const DiskState now = DiskState::of(t->path);
    QString why;
    if (t->doc->signatureCount() > 0) why = tr("it is signed");
    else if (now.size > kInPlaceMax) why = tr("it is over 50 MB");
    else if (!(now == t->disk)) why = tr("another program changed or removed the file");
    else if (!writeDocument(t)) why = tr("the file cannot be written");
    if (why.isEmpty()) {
      statusBar()->showMessage(tr("Auto-saved %1").arg(t->name()), 4000);
      return t->disk.size;
    }
    if (!t->told)
      statusBar()->showMessage(tr("%1 is not auto-saved to its file: %2. A recovery copy is kept instead.").arg(t->name(), why), 10000);
    t->told = true;
  }
  RecoveryCopy c;
  c.file = t->recovery;
  c.path = t->path;
  c.name = t->name();
  c.disk = t->disk;
  c.addedOnly = t->disk.size >= kAddedOnlyMin && t->doc->streamsFrom(t->path.toStdString());
  auto data = t->doc->recoveryBytes(&c.addedOnly);
  if (data.empty()) return 0;  // PDFium could not write it; tried again after the next change
  const qint64 bytes = qint64(data.size());
  if (perf::enabled()) ps.detail(std::to_string(bytes >> 10) + " KB");
  recovery_->write(&c, std::move(data));
  t->recovery = c.file;
  (inField ? t->keptTyping : t->kept) = t->edits;
  return bytes;
}

void MainWindow::offerRecovery() {
  const QList<RecoveryCopy> found = recovery_->leftovers();
  if (found.isEmpty()) return;
  QStringList names;
  for (const RecoveryCopy& c : found.mid(0, 8))
    names << c.name + QString::fromUtf8("  –  ") + QLocale().toString(c.time, QLocale::ShortFormat);
  if (found.size() > 8) names << QString::fromUtf8("…");
  QMessageBox box(QMessageBox::Question, tr("Recover Documents"),
                  tr("EasyPdf Editor did not close normally. Recover the unsaved changes to %n document(s)?", nullptr, int(found.size())),
                  QMessageBox::NoButton, this);
  box.setInformativeText(names.join('\n') + "\n\n" +
                         tr("The files themselves stay unchanged until you save."));
  auto* yes = box.addButton(tr("Recover"), QMessageBox::AcceptRole);
  auto* no = box.addButton(tr("Delete Copies"), QMessageBox::DestructiveRole);
  auto* later = box.addButton(tr("Later"), QMessageBox::RejectRole);
  box.setDefaultButton(yes);
  box.setEscapeButton(later);
  box.exec();
  for (RecoveryCopy c : found) {
    if (box.clickedButton() == no) QFile::remove(c.file);
    else if (box.clickedButton() == yes) recover(c);
  }
}

bool MainWindow::recover(RecoveryCopy c) {
  const bool same = !c.path.isEmpty() && DiskState::of(c.path) == c.disk;
  std::string err;
  std::unique_ptr<Document> d;
  if (c.addedOnly && !same) {
    err = tr("The copy only holds the changes to %1, and that file was changed, moved or deleted since.")
              .arg(QDir::toNativeSeparators(c.path)).toStdString();
  } else {
    bool ok = true, needPw = false;
    QString pw;
    do {
      if (needPw) pw = QInputDialog::getText(this, tr("Password"), tr("%1 is protected. Password:").arg(c.name),
                                             QLineEdit::Password, {}, &ok);
      if (!ok) return false;  // the copy stays for the next start
      d = Document::openMemory(RecoveryStore::read(c), pw.toStdString(), &err, &needPw);
    } while (!d && needPw);
  }
  if (!d) {
    QMessageBox::warning(this, tr("Recover Documents"),
                         tr("%1 could not be recovered:\n%2").arg(c.name, QString::fromStdString(err)));
    return false;
  }
  // Over a file that is not the one that was edited, or is open already, nothing is saved
  // without asking where.
  const bool keepPath = same && tabOfFile(c.path) < 0;
  DocumentTab* t = addTab(std::move(d), keepPath ? c.path : QString());
  if (!keepPath)
    t->title = c.path.isEmpty() ? c.name : tr("%1 (recovered).pdf").arg(QFileInfo(c.name).completeBaseName());
  view_->setZoom(1, PageView::FitMode::Width);
  markDirty(t);
  if (recovery_->adopt(&c)) {  // it goes when the document is saved or closed
    t->recovery = c.file;
    t->kept = t->edits;
  }
  updateTitle();
  updateActions();
  return true;
}
