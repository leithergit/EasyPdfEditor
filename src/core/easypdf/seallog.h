// EasyPdf Editor - local seal usage log (who used which stamp, when, on which file).
//
// One UTF-8 line per use, appended to <settings folder>/stamps/usage.log by the app (the CLI
// only with --log). Lines are never changed or removed by the program. Each line ends with a
// SHA-256 hash chained over the previous line ("h1:"), so an edited, removed or reordered line
// is found when the log is checked. Without a key a person who rewrites the whole chain can
// still forge it; the signed /EasyPdfSeal record in the PDF itself is the proof that counts.
#pragma once

#include <string>
#include <vector>

namespace easypdf {

struct SealLogEntry {
  std::string time;        // "2026-12-17 10:23:45 -07:00"; appendSealLog fills it when empty
  std::string file;        // file name of the signed copy
  int page = 0;            // 1-based
  std::string templateId;  // stamp template, when the stamp came from one
  std::string text;        // what the stamp says
  std::string cert;        // subject of the signing certificate
  std::string user;        // operating-system user
  std::string result;      // "signed", or "failed: <reason>"
};

// Appends one line. Creates the file, not its folder.
bool appendSealLog(const std::string& path, SealLogEntry e, std::string* error = nullptr);
// Reads every line (oldest first) and checks the chain: *firstBad = index of the first entry
// whose line was changed, or that follows a removed or reordered line; -1 when all check.
// A missing file is an empty log.
bool readSealLog(const std::string& path, std::vector<SealLogEntry>* out, int* firstBad,
                 std::string* error = nullptr);

std::string osUserName();  // the signed-in user's name ("" if unknown)
std::string hostName();    // this computer's name ("" if unknown)

}  // namespace easypdf
