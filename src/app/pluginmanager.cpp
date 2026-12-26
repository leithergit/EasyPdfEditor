// The Plugins window (pluginmanager.h). Network work runs on a plain std::thread that only
// fills a Job; the window polls it with a timer, so no network library is linked (WinHTTP on
// Windows, the system curl elsewhere, see easypdf/pluginstore.h).
#include "pluginmanager.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtCore/private/qzipreader_p.h>

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <vector>

#include "dialogs.h"
#include "easypdf/ocr.h"
#include "easypdf/plugins.h"
#include "easypdf/pluginstore.h"

namespace store = easypdf::store;

namespace {

struct PluginDef {
  const char* id;
  const char* name;
  const char* about;
};
const PluginDef kPlugins[] = {
    {"ocr", QT_TRANSLATE_NOOP("Plugins", "Text Recognition (OCR)"),
     QT_TRANSLATE_NOOP("Plugins", "Makes scanned pages searchable and copyable (Chinese and English). Comes with "
                                  "the standard model (PP-OCRv6 tiny): fastest, about 1 s per page on one core; "
                                  "fine for clean scans and print.")},
    // Model packs: model files only, read by the OCR plugin; picked in the OCR dialog.
    // Accuracy from the PP-OCRv6 paper (Table 6); speed and memory as measured for docs/PLUGINS.md.
    {"ocr-small", QT_TRANSLATE_NOOP("Plugins", "OCR Model: Small"),
     QT_TRANSLATE_NOOP("Plugins", "More accurate on poor scans, small print, Traditional Chinese and handwriting "
                                  "(paper: printed Chinese 90.5% vs 86.7%, handwriting 57.6% vs 40.1%). "
                                  "3-4x slower, about twice the memory. Needs the OCR plugin.")},
    {"ocr-medium", QT_TRANSLATE_NOOP("Plugins", "OCR Model: Medium"),
     QT_TRANSLATE_NOOP("Plugins", "The most accurate (paper: printed Chinese 91.5%, handwriting 62.1%), and much "
                                  "slower and larger than Small. Needs the OCR plugin.")},
    {"sign", QT_TRANSLATE_NOOP("Plugins", "Digital Signatures"),
     QT_TRANSLATE_NOOP("Plugins", "Signs PDFs and checks their signatures; protected stamps need it too.")},
    {"office", QT_TRANSLATE_NOOP("Plugins", "Office Conversion"),
     QT_TRANSLATE_NOOP("Plugins", "Word, Excel and PowerPoint to and from PDF, through Office, WPS or LibreOffice "
                                  "on this computer.")},
    {"xfa", QT_TRANSLATE_NOOP("Plugins", "Dynamic XFA Forms"),
     QT_TRANSLATE_NOOP("Plugins", "Shows dynamic XFA forms and turns them into ordinary pages (with its engine).")},
};

class Plugins {
  Q_DECLARE_TR_FUNCTIONS(Plugins)
};

// A plugin (its library is there) or an OCR model pack (its model files are there).
bool present(const std::string& id) {
  return id.compare(0, 4, "ocr-") == 0 ? !easypdf::ocrModelDir(id.substr(4)).empty() : easypdf::pluginAvailable(id);
}

QString mb(uint64_t bytes) { return QString::number(double(bytes) / 1e6, 'f', bytes < 1000000 ? 2 : 1) + " MB"; }

// Background work the window polls: the thread writes, the timer reads.
struct Job {
  std::atomic<uint64_t> done{0}, total{0};
  std::atomic<bool> cancel{false}, finished{false};
  bool ok = false;
  std::string error;
  std::thread thread;
  ~Job() {
    cancel = true;
    if (thread.joinable()) thread.join();
  }
};

// Known message from the store, in the UI language; anything else as it is.
QString niceError(const std::string& e) {
  if (e == "cancelled") return Plugins::tr("Cancelled.");
  if (e == "the server does not have the file" || e.rfind("the server answered 404", 0) == 0)
    return Plugins::tr("The plugin packages for this version are not on GitHub yet.");
  if (e == "curl was not found") return Plugins::tr("Downloading needs the curl program, which was not found.");
  if (e == "checksum")
    return Plugins::tr("The download is damaged (its checksum does not match). Please try again.");
  if (e == "the download was cut off") return Plugins::tr("The download was cut off. Please try again.");
  if (e == "the plugin's folder cannot be changed")
    return Plugins::tr("The folder this plugin is in cannot be changed (it may need administrator rights).");
  if (e == "cannot check the download") return Plugins::tr("This build cannot check downloads (no SHA-256).");
  return QString::fromStdString(e);
}

// Unpacks the part of `archive` under ".../plugins/<id>/" into `stage`.
bool unpack(const QString& archive, const QString& id, const QString& stage, QString* error) {
  const QString key = "plugins/" + id + "/";
  if (archive.endsWith(".zip")) {
    QZipReader zip(archive);
    if (!zip.isReadable()) {
      *error = Plugins::tr("Cannot read %1.").arg(archive);
      return false;
    }
    for (const QZipReader::FileInfo& fi : zip.fileInfoList()) {
      const int at = fi.filePath.indexOf(key);
      if (at < 0) continue;
      const QString rel = fi.filePath.mid(at + key.size());
      if (rel.isEmpty()) continue;
      if (rel.contains("..") || rel.startsWith('/') || rel.contains(':') || rel.contains('\\')) {
        *error = Plugins::tr("%1 holds an unsafe file name.").arg(archive);
        return false;
      }
      const QString out = stage + "/" + rel;
      if (fi.isDir) {
        QDir().mkpath(out);
        continue;
      }
      if (!fi.isFile) continue;
      QDir().mkpath(QFileInfo(out).absolutePath());
      QFile f(out);
      if (!f.open(QIODevice::WriteOnly) || f.write(zip.fileData(fi.filePath)) != fi.size) {
        *error = Plugins::tr("Cannot write %1.").arg(out);
        return false;
      }
      f.close();
      if (fi.permissions & QFile::ExeOwner) f.setPermissions(f.permissions() | QFile::ExeOwner | QFile::ExeGroup);
    }
    return true;
  }
  // tar.xz (Linux): the system tar, into a scratch folder, then the plugin's part moved up.
  const QString tmp = stage + "/.unpack";
  QDir().mkpath(tmp);
  QProcess tar;
  tar.start("tar", {"-xJf", archive, "-C", tmp});
  if (!tar.waitForFinished(120000) || tar.exitStatus() != QProcess::NormalExit || tar.exitCode() != 0) {
    *error = Plugins::tr("Cannot unpack %1: %2").arg(archive, QString::fromLocal8Bit(tar.readAllStandardError()).trimmed());
    QDir(tmp).removeRecursively();
    return false;
  }
  QString from;
  for (const QString& p : {tmp + "/" + key, tmp + "/bin/" + key})
    if (QFileInfo(p).isDir()) from = p;
  bool ok = !from.isEmpty();
  if (ok)
    for (const QString& n : QDir(from).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
      QFile::remove(stage + "/" + n);
      QDir(stage + "/" + n).removeRecursively();
      ok = QDir().rename(from + "/" + n, stage + "/" + n) && ok;
    }
  QDir(tmp).removeRecursively();
  if (!ok) *error = Plugins::tr("%1 does not hold the plugin.").arg(archive);
  return ok;
}

class PluginWindow : public QDialog {
  Q_DECLARE_TR_FUNCTIONS(Plugins)

 public:
  explicit PluginWindow(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Plugins"));
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Optional parts, downloaded only when you need them. They are unpacked into "
                                "the program's plugins folder: nothing is installed in the system."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    grid_ = new QGridLayout;
    grid_->setHorizontalSpacing(16);
    grid_->setVerticalSpacing(4);
    grid_->setColumnStretch(0, 1);
    v->addLayout(grid_);
    int row = 0;
    for (const PluginDef& d : kPlugins) {
      Row r;
      r.id = d.id;
      auto* name = new QLabel("<b>" + tr(d.name) + "</b>");
      auto* about = new QLabel(tr(d.about));
      about->setWordWrap(true);
      about->setForegroundRole(QPalette::PlaceholderText);
      r.status = new QLabel;
      r.get = new QPushButton;
      r.remove = new QPushButton(tr("Remove"));
      r.bar = new QProgressBar;
      r.bar->setTextVisible(false);
      r.bar->setMaximumHeight(6);
      r.bar->hide();
      r.name = name;
      r.about = about;
      grid_->addWidget(name, row, 0);
      grid_->addWidget(r.status, row, 1, Qt::AlignRight);
      grid_->addWidget(r.get, row, 2);
      grid_->addWidget(r.remove, row, 3);
      grid_->addWidget(about, row + 1, 0, 1, 2);
      grid_->addWidget(r.bar, row + 2, 0, 1, 4);
      const int i = int(rows_.size());
      connect(r.get, &QPushButton::clicked, this, [this, i] { get(i); });
      connect(r.remove, &QPushButton::clicked, this, [this, i] { removeOne(i); });
      rows_.push_back(r);
      row += 3;
    }
    note_ = new QLabel;
    note_->setWordWrap(true);
    v->addWidget(note_);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close);
    retry_ = box->addButton(tr("Try Again"), QDialogButtonBox::ActionRole);
    retry_->hide();
    connect(retry_, &QPushButton::clicked, this, [this] { fetchList(); });
    QPushButton* folder = box->addButton(tr("Open Plugins Folder"), QDialogButtonBox::ActionRole);
    connect(folder, &QPushButton::clicked, this, [] {
      const std::string d = store::installDir();
      if (!d.empty()) QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(d)));
    });
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(box);
    timer_.setInterval(100);
    connect(&timer_, &QTimer::timeout, this, [this] { poll(); });
    resize(620, sizeHint().height());
    refresh();
    fetchList();
  }

  // Starts getting `id` once the list is there; done() is then true when it can be used now.
  void installWhenReady(const QString& id) { wanted_ = id; }
  bool installedNow() const { return installedNow_; }

 private:
  struct Row {
    QString id;
    QLabel *name, *about, *status;
    QPushButton *get, *remove;
    QProgressBar* bar;
  };

  std::vector<store::Archive> archivesOf(const QString& id) const {
    std::vector<store::Archive> out;
    for (const store::Archive& a : list_)
      if (QString::fromStdString(a.plugin) == id) out.push_back(a);
    return out;
  }
  static std::string recordOf(const std::vector<store::Archive>& as) {
    std::string r;
    for (const store::Archive& a : as) r += a.sha256 + "  " + a.file + "\n";
    return r;
  }

  void refresh() {
    const bool busy = bool(job_);
    for (Row& r : rows_) {
      const std::string id = r.id.toStdString();
      const bool there = present(id);
      const auto as = archivesOf(r.id);
      // A model pack is listed once the release offers it (or it is there).
      const bool shown = there || !as.empty() || !r.id.startsWith("ocr-");
      for (QWidget* w : {(QWidget*)r.name, (QWidget*)r.about, (QWidget*)r.status}) w->setVisible(shown);
      if (!shown) {
        r.get->hide();
        r.remove->hide();
        continue;
      }
      uint64_t size = 0;
      for (const auto& a : as) size += a.size;
      const std::string rec = there ? store::installedRecord(id) : std::string();
      QString status;
      if (store::pendingRestart(id)) status = tr("Changes after a restart");
      else if (there) status = tr("Installed, %1").arg(mb(store::installedSize(id)));
      else status = as.empty() ? tr("Not installed") : tr("Download %1").arg(mb(size));
      r.status->setText(status);
      const bool newer = there && !as.empty() && rec != recordOf(as);
      r.get->setText(!there ? tr("Download") : rec.empty() ? tr("Reinstall") : tr("Update"));
      r.get->setVisible((!there || newer) && !as.empty());
      r.get->setEnabled(!busy);
      r.remove->setVisible(there);
      r.remove->setEnabled(!busy);
    }
  }

  // Runs `work` on a thread; `then` on the window's thread when it ends.
  void start(int row, std::function<bool(Job&)> work, std::function<void(Job&)> then) {
    job_ = std::make_unique<Job>();
    jobRow_ = row;
    then_ = std::move(then);
    Job* j = job_.get();
    j->thread = std::thread([j, work] {
      j->ok = work(*j);
      j->finished = true;
    });
    if (row >= 0) rows_[size_t(row)].bar->show();
    timer_.start();
    refresh();
  }

  void poll() {
    if (!job_) return;
    if (jobRow_ >= 0) {
      QProgressBar* b = rows_[size_t(jobRow_)].bar;
      const uint64_t t = job_->total;
      b->setRange(0, t ? 1000 : 0);
      if (t) b->setValue(int(std::min<uint64_t>(1000, job_->done * 1000 / t)));
    }
    if (!job_->finished) return;
    timer_.stop();
    job_->thread.join();
    std::unique_ptr<Job> j = std::move(job_);
    if (jobRow_ >= 0) rows_[size_t(jobRow_)].bar->hide();
    jobRow_ = -1;
    auto then = std::move(then_);
    then(*j);
    refresh();
  }

  void fetchList() {
    retry_->hide();
    note_->setText(tr("Getting the list of plugins from GitHub..."));
    // No Qt calls on the worker thread: only the store's plain functions.
    const QString file = QDir::temp().filePath(QString::fromStdString(store::manifestName()));
    const std::string path = QDir::toNativeSeparators(file).toStdString();
    start(-1,
          [path](Job& j) {
            return store::download(store::url(store::manifestName()), path,
                                   [&j](uint64_t, uint64_t) { return !j.cancel; }, &j.error);
          },
          [this, file](Job& j) {
            std::string err, text;
            QFile f(file);
            if (j.ok && f.open(QIODevice::ReadOnly)) text = f.readAll().toStdString();
            f.close();
            f.remove();
            if (!j.ok || !store::parseManifest(text, &list_, &err)) {
              note_->setText(tr("Cannot get the list of plugins: %1").arg(niceError(j.ok ? err : j.error)));
              retry_->show();
              wanted_.clear();
              return;
            }
            note_->setText(tr("From the EasyPdf Editor %1 release on GitHub; each download is checked with "
                              "SHA-256.").arg(store::version()));
            if (!wanted_.isEmpty())
              for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].id == wanted_) QTimer::singleShot(0, this, [this, i] { get(int(i)); });
          });
  }

  void get(int i) {
    if (job_) return;
    const QString id = rows_[size_t(i)].id;
    const bool asked = id == wanted_;
    wanted_.clear();
    const auto as = archivesOf(id);
    const std::string dir = store::installDir();
    if (as.empty() || dir.empty()) {
      if (dir.empty()) note_->setText(tr("No folder for plugins can be written."));
      else if (!list_.empty()) note_->setText(tr("%1 is not offered for this version.").arg(tr(kPlugins[i].name)));
      return;
    }
    const std::string tmp = dir + "/.easypdf-pending";
    QDir().mkpath(QString::fromStdString(tmp));
    note_->setText(tr("Downloading %1...").arg(tr(kPlugins[i].name)));
    start(
        i,
        [as, tmp](Job& j) {
          uint64_t all = 0, before = 0;
          for (const auto& a : as) all += a.size;
          j.total = all;
          for (const auto& a : as) {
            const std::string file = tmp + "/" + a.file;
            if (!store::download(store::url(a.file), file,
                                 [&j, before](uint64_t done, uint64_t) {
                                   j.done = before + done;
                                   return !j.cancel;
                                 },
                                 &j.error))
              return false;
            std::string h;
            if (!store::fileSha256(file, &h)) {
              j.error = "cannot check the download";
              return false;
            }
            if (h != a.sha256) {
              j.error = "checksum";  // the file is removed on the window's thread
              return false;
            }
            before += a.size;
          }
          return true;
        },
        [this, i, id, as, tmp, asked](Job& j) {
          auto cleanup = [&] {
            for (const auto& a : as) QFile::remove(QString::fromStdString(tmp + "/" + a.file));
          };
          if (!j.ok) {
            cleanup();
            note_->setText(tr("%1 was not downloaded: %2").arg(tr(kPlugins[i].name), niceError(j.error)));
            return;
          }
          const QString stage = QString::fromStdString(store::stagingDir(id.toStdString()));
          QString err;
          bool ok = !stage.isEmpty();
          if (!ok) err = niceError("the plugin's folder cannot be changed");
          for (const auto& a : as)
            ok = ok && unpack(QString::fromStdString(tmp + "/" + a.file), id, stage, &err);
          cleanup();
          bool later = false;
          std::string e;
          if (ok && !store::commit(id.toStdString(), recordOf(as), &later, &e)) {
            ok = false;
            err = QString::fromStdString(e);
          }
          if (!ok) {
            if (!stage.isEmpty()) QDir(stage).removeRecursively();  // never an empty path: that is "."
            note_->setText(tr("%1 could not be added: %2").arg(tr(kPlugins[i].name), err));
            return;
          }
          note_->setText(later ? tr("%1 is ready and is used after EasyPdf Editor restarts.").arg(tr(kPlugins[i].name))
                               : tr("%1 is installed.").arg(tr(kPlugins[i].name)));
          if (id.startsWith("ocr-") && !easypdf::ocrAvailable())
            note_->setText(note_->text() + " " + tr("It needs Text Recognition (OCR) too."));
          if (asked && !later) {
            installedNow_ = true;
            QTimer::singleShot(600, this, &QDialog::accept);  // back to the feature that asked
          }
        });
  }

  void removeOne(int i) {
    const QString name = tr(kPlugins[i].name);
    if (QMessageBox::question(this, tr("Remove Plugin"), tr("Remove %1 from this computer? You can download it "
                                                            "again at any time.").arg(name)) != QMessageBox::Yes)
      return;
    bool later = false;
    std::string e;
    if (!store::remove(rows_[size_t(i)].id.toStdString(), &later, &e)) note_->setText(QString::fromStdString(e));
    else note_->setText(later ? tr("%1 is removed when EasyPdf Editor restarts (it is in use).").arg(name)
                              : tr("%1 is removed.").arg(name));
    refresh();
  }

  void reject() override {
    if (job_) job_->cancel = true;  // the destructor waits for the thread
    QDialog::reject();
  }

  QGridLayout* grid_;
  std::vector<Row> rows_;
  QLabel* note_;
  QPushButton* retry_;
  QTimer timer_;
  std::vector<store::Archive> list_;
  std::unique_ptr<Job> job_;
  int jobRow_ = -1;
  std::function<void(Job&)> then_;
  QString wanted_;
  bool installedNow_ = false;
};

}  // namespace

bool pluginManagerDialog(QWidget* parent, const char* install) {
  PluginWindow w(parent);
  if (install) w.installWhenReady(QString::fromLatin1(install));
  w.exec();
  return install && w.installedNow() && present(install);
}

bool offerPlugin(QWidget* parent, const QString& title, const QString& what, const char* id) {
  QMessageBox box(QMessageBox::Information, title, what, QMessageBox::Cancel, parent);
  box.setInformativeText(Plugins::tr("It can be downloaded from the EasyPdf Editor page on GitHub now; nothing is "
                            "installed in the system."));
  box.setDetailedText(pluginMissingText(Plugins::tr("Without a connection, it can be added by hand."), id));
  QPushButton* dl = box.addButton(Plugins::tr("Download..."), QMessageBox::AcceptRole);
  box.setDefaultButton(dl);
  box.exec();
  if (box.clickedButton() != dl) return false;
  return pluginManagerDialog(parent, id);
}
