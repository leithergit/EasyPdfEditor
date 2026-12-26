#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

class QLockFile;

// Size and time of a file on disk: tells whether another program changed it. size -1 = none.
struct DiskState {
  qint64 size = -1, time = 0;
  static DiskState of(const QString& path);
  bool operator==(const DiskState& o) const { return size == o.size && time == o.time; }
};

// Recovery copies of changed documents (0.7.9): what auto-save keeps so that a crash or a power
// cut does not lose the changes. They live in the user's local data folder, one file each, and
// go away when the document is saved or closed: only a crash leaves one behind.
// File: "EPRC1\n", one line of JSON (RecoveryCopy), then the document's bytes.
struct RecoveryCopy {
  QString file;        // the copy itself
  QString path, name;  // the document; path is empty for an untitled one
  DiskState disk;      // its file when it was opened or last saved
  bool addedOnly = false;  // holds only what was added to the file at `path` (big files)
  QDateTime time;
};

class RecoveryStore {
 public:
  RecoveryStore();
  ~RecoveryStore();  // waits for the writer
  static QString dir();
  // Writes the copy in the background; an empty c.file gets a new name. Not while busy().
  void write(RecoveryCopy* c, std::vector<uint8_t>&& data);
  bool busy() const { return state_ == Writing; }
  bool takeFailure();  // the last write failed (told once)
  void remove(QString* file);  // deletes the copy (if any) and clears the name
  // Copies left by a run that ended without closing its documents.
  QList<RecoveryCopy> leftovers();
  bool adopt(RecoveryCopy* c);  // a left-over copy becomes this run's
  // The document's bytes, joined with its file for `addedOnly`. Empty: cannot be read.
  static std::vector<uint8_t> read(const RecoveryCopy& c);

 private:
  enum State { Idle, Writing, Failed };
  bool begin();  // folder and lock file, at the first copy
  QString newName();
  void join();
  QString session_;
  std::unique_ptr<QLockFile> lock_;  // held while this run may own copies
  int next_ = 0;
  std::thread writer_;
  std::atomic<int> state_{Idle};
};
