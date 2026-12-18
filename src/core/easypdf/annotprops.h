#pragma once
// Editable properties of an annotation EasyPdf can create (0.5). One struct for every kind, so
// the property panel and the CLI use a single get/set pair. The core builds the appearance from
// these values (shapes share one base class in src/core/shapes.cpp) and keeps them in the
// annotation so a later edit starts from the same values.
#include "easypdf/document.h"

namespace easypdf {

enum class LineStyle : uint8_t { Solid, Dashed, Dotted };
enum class LineEnd : uint8_t { None, OpenArrow, ClosedArrow, Circle, Square, Diamond };
enum class StampShape : uint8_t { Rect, RoundRect, Circle, Ellipse, Triangle };

// Which fields apply to an annotation (AnnotProps::fields).
enum AnnotField : uint32_t {
  kFieldColor = 1u << 0,      // stroke / text / markup colour
  kFieldFill = 1u << 1,       // interior colour (a = 0: none)
  kFieldOpacity = 1u << 2,
  kFieldWidth = 1u << 3,      // line width in points
  kFieldLineStyle = 1u << 4,
  kFieldLineEnds = 1u << 5,   // startEnd / endEnd
  kFieldText = 1u << 6,       // contents; text box text; stamp centre text
  kFieldFont = 1u << 7,       // fontFile + fontSize
  kFieldRotation = 1u << 8,
  kFieldStamp = 1u << 9,      // shape, ringText, subText
};

struct AnnotProps {
  AnnotType type = AnnotType::Unknown;  // Stamp also covers text boxes (isTextBox)
  bool isTextBox = false;
  bool isArrow = false;                  // a Line drawn with the Arrow tool
  uint32_t fields = 0;                   // AnnotField bits valid for this annotation
  RectF rect;                            // position (page space); set it to move/resize
  Color color{220, 40, 40, 255};
  Color fill{0, 0, 0, 0};
  float opacity = 1.f;
  float width = 1.f;
  LineStyle lineStyle = LineStyle::Solid;
  LineEnd startEnd = LineEnd::None, endEnd = LineEnd::None;
  std::string text;
  std::string fontFile;   // empty: built-in font (Latin) or the app's CJK font chosen by caller
  float fontSize = 12.f;
  float rotation = 0.f;   // degrees, counter-clockwise, about the rect centre
  StampShape shape = StampShape::Rect;
  std::string ringText;   // text set along the edge (Circle / Ellipse / Triangle shapes)
  std::string subText;    // smaller line under the centre text (e.g. a date)
  // Added in 0.5 (after the first contract):
  // Line: {{from, to}}; Ink: the strokes. rect is their bounding box: setting another rect
  // moves/scales the points, setting other strokes replaces them.
  std::vector<std::vector<PointF>> strokes;
  // Highlight/Underline/StrikeOut/Squiggly: one rect per text run (from Document::textRects).
  // Fixed once created (rect is their union and cannot move them).
  std::vector<RectF> quads;
  // Added in 0.6: the id of the stamp template the look came from (32 hex digits, "id=" in the
  // key=value text; empty: none). Keep new fields at the end.
  std::string templateId;
};

// Notes on rect (page space, top > bottom):
//  - Stamp / text box: the unrotated box; /Rect is its rotated bounding box. A rect with zero
//    width or height gives a stamp its natural size around the rect's centre (also how a
//    template is placed). A stamp whose text, font, size, shape or width changes while rect
//    stays the same is fitted again around its centre; a text box grows downwards to fit.
//  - Square / Circle: the unrotated box too (0.7.1; same as /Rect while rotation is 0).
//  - Note: /Rect.

// The props as "key=value" lines (the template and /EasyPdfProps format; also what the CLI
// prints): kind, color/fill (RRGGBBAA), opacity, width, style, ends, size, font, rotation,
// shape, text, ring, sub, rect. Only the keys of the kind's fields are written.
std::string annotPropsToText(const AnnotProps& p);
// Applies "key=value" lines onto *p (other keys keep their values). False when a line is not
// understood (the other lines are still applied).
bool annotPropsFromText(const std::string& text, AnnotProps* p);

// Stamp templates (0.6): one file per template in `dir` (the app's settings folder/stamps),
// "<name>.stamp". The file is encrypted and bound to this computer and user account, and can
// also need a password (see src/core/stampvault.cpp for the format). A template copied to
// another computer cannot be opened. Plain 0.5 templates are read and re-saved encrypted.
enum class TemplateStatus : uint8_t {
  Ok,
  NotFound,       // no such template (or an invalid name)
  NeedsPassword,  // protected and not unlocked in this session: ask, then load with it
  WrongPassword,
  WrongMachine,   // made on another computer or by another user account
  Damaged,        // changed or broken file (fails its integrity check)
  Unsupported,    // made by a newer version, or this build has no encryption (no qpdf)
  WriteFailed,
  ProtectedSeal,  // 0.7: a protected seal, used through easypdf/sealauth.h only
};
// The status as a short English message (for the CLI and logs).
const char* templateStatusText(TemplateStatus s);

// Saves (replaces) a template with a new id; `password` empty: no password. A template with a
// password needs both this computer and the password. The password is remembered for this
// session (see lockStampTemplates).
bool saveStampTemplate(const std::string& dir, const std::string& name, const AnnotProps& p,
                       std::string* error = nullptr);
bool saveStampTemplate(const std::string& dir, const std::string& name, const AnnotProps& p,
                       const std::string& password, std::string* error = nullptr);
std::vector<std::string> stampTemplateNames(const std::string& dir);
// The name a template saved as `name` is listed under (characters a file name cannot hold
// replaced); empty when `name` cannot be a template name.
std::string stampTemplateName(const std::string& name);
// Loads a template. `password` is needed once per session for a protected template (empty:
// use what this session remembers); after it opens, the template stays unlocked until
// lockStampTemplates. out->templateId is the template's id.
TemplateStatus loadStampTemplate(const std::string& dir, const std::string& name, AnnotProps* out,
                                 const std::string& password, std::string* error = nullptr);
// Same, true only for TemplateStatus::Ok (protected templates: only when already unlocked).
bool loadStampTemplate(const std::string& dir, const std::string& name, AnnotProps* out);
bool removeStampTemplate(const std::string& dir, const std::string& name);

// What a template's file says without opening it (not authenticated: for display only).
struct StampTemplateInfo {
  bool exists = false;
  bool hasPassword = false;
  bool unlocked = false;  // its password was given (or it was saved) in this session
  bool plain = false;     // a 0.5 template, not yet encrypted
  std::string id;         // 32 hex digits (empty for plain templates)
  bool protectedSeal = false;  // 0.7: needs an authorised key and a code (easypdf/sealauth.h)
};
StampTemplateInfo stampTemplateInfo(const std::string& dir, const std::string& name);
// Sets, changes (`oldPassword` must be right, even when unlocked) or, with `newPassword`
// empty, removes a template's password. The template keeps its id.
TemplateStatus changeStampTemplatePassword(const std::string& dir, const std::string& name,
                                           const std::string& oldPassword,
                                           const std::string& newPassword, std::string* error = nullptr);
// Forgets every password given in this session (also done at exit).
void lockStampTemplates();
int unlockedStampTemplateCount();

}  // namespace easypdf

// Document members (declared in document.h):
//   bool annotProps(int page, int index, AnnotProps* out);   // false: not editable here
//   bool setAnnotProps(int page, int index, const AnnotProps& p, std::string* error = nullptr);
//        rebuilds the appearance in place; the annotation keeps its index
//   int addAnnot(int page, const AnnotProps& p, std::string* error = nullptr);  // index or -1
