#pragma once
// Opt-in performance log: how long each step of opening, laying out and showing a document
// takes. On with EASYPDF_PERF_LOG=1 or setEnabled(true) (Help > Performance log in the app).
// Each line goes to <temp>/easypdf-perf.log: time, step, milliseconds and counts such as pages
// or bytes, never names or contents of documents. When off, a Scope costs one flag test.
#include <cstdint>
#include <string>

namespace easypdf::perf {

bool enabled();
void setEnabled(bool on);
std::string logPath();
int64_t nowUs();  // monotonic microseconds

// One timed step; nested steps are indented under the step that runs them.
class Scope {
 public:
  explicit Scope(const char* what);
  ~Scope();
  void detail(std::string d) { detail_ = std::move(d); }  // e.g. "40000 pages"
  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

 private:
  const char* what_;
  int64_t t0_ = -1;
  std::string detail_;
};

// A step measured by hand (start from nowUs()), e.g. from opening to the first paint.
void note(const char* what, int64_t startUs, const std::string& detail = {});

}  // namespace easypdf::perf
