// Annotation shapes and editable properties (0.5). Stub: the core annotation work replaces it.
#include "easypdf/annotprops.h"

namespace easypdf {

bool Document::annotProps(int, int, AnnotProps*) { return false; }
bool Document::setAnnotProps(int, int, const AnnotProps&, std::string* error) {
  if (error) *error = "not implemented";
  return false;
}
int Document::addAnnot(int, const AnnotProps&, std::string* error) {
  if (error) *error = "not implemented";
  return -1;
}

bool saveStampTemplate(const std::string&, const std::string&, const AnnotProps&, std::string*) {
  return false;
}
std::vector<std::string> stampTemplateNames(const std::string&) { return {}; }
bool loadStampTemplate(const std::string&, const std::string&, AnnotProps*) { return false; }
bool removeStampTemplate(const std::string&, const std::string&) { return false; }

}  // namespace easypdf
