// EasyPdf Editor - local seal usage log (who used which stamp, when, on which file).
//
// One UTF-8 line per use, appended to <settings folder>/stamps/usage.log by the app (the CLI
// only with --log). Lines are never changed or removed by the program. Each line ends with an
// HMAC-SHA256 chained over the previous line ("m1:"), keyed by this computer and account (the
// key sits beside the log: <folder>/.key on Linux/macOS, DPAPI-protected <folder>/.logkey on
// Windows), so an edited, removed or reordered line is found, and the chain cannot be rebuilt
// on another computer or account. Older "h1:" lines (plain SHA-256) are still read before the
// first keyed line, and count as unchanged only when that keyed line checks (on a computer with
// a key; else anyone could rewrite the whole log as "h1:" lines). Cutting lines off the end is
// not detected; the signed /EasyPdfSeal record in the PDF itself is the proof that counts.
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
  // 0.7 protected seals: how the use was confirmed ("totp", "totp-recent", "recovery"); written
  // as a 9th field only when set, so older lines read as before.
  std::string auth;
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
