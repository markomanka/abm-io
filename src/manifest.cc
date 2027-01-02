// SPDX-License-Identifier: Apache-2.0
#include "abmio/manifest.h"

#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <locale>
#include <set>
#include <sstream>

namespace abmio {
namespace {

Status Fail(std::string* why, const std::string& message) {
  if (why != nullptr) {
    *why = message;
  }
  return Status::kCorrupt;
}

bool NameCharacter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
}

constexpr std::size_t kMaxPath = 4096;

bool PathCharacter(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x20 && u != 0x7f && c != '"' && c != '\\';
}

// A parser for exactly the JSON these files use: objects, arrays, strings
// without escapes, unsigned integers and real numbers.
class Parser {
 public:
  Parser(const char* data, std::size_t size) : p_(data), end_(data + size) {}

  bool Peek(char c) {
    Space();
    return p_ < end_ && *p_ == c;
  }
  bool Take(char c) {
    if (!Peek(c)) {
      return false;
    }
    ++p_;
    return true;
  }
  bool AtEnd() {
    Space();
    return p_ == end_;
  }
  // A string of printable ASCII other than '"' and '\\'; for a `path`, longer
  // and of any bytes that JSON does not escape.
  bool String(std::string* out, bool path = false) {
    if (!Take('"')) {
      return false;
    }
    out->clear();
    while (p_ < end_ && *p_ != '"') {
      const char c = *p_++;
      if (!(path ? PathCharacter(c) : c >= 0x20 && c <= 0x7e && c != '\\') ||
          out->size() >= (path ? kMaxPath : std::size_t{1024})) {
        return false;
      }
      out->push_back(c);
    }
    if (p_ == end_) {
      return false;
    }
    ++p_;
    return true;
  }
  // Decimal digits, no sign, no leading zero, no fraction, at most 2^64 - 1.
  bool Unsigned(uint64_t* out) {
    Space();
    if (p_ == end_ || *p_ < '0' || *p_ > '9') {
      return false;
    }
    if (*p_ == '0' && p_ + 1 < end_ && p_[1] >= '0' && p_[1] <= '9') {
      return false;
    }
    uint64_t v = 0;
    while (p_ < end_ && *p_ >= '0' && *p_ <= '9') {
      const uint64_t digit = static_cast<uint64_t>(*p_ - '0');
      if (v > (UINT64_MAX - digit) / 10) {
        return false;
      }
      v = v * 10 + digit;
      ++p_;
    }
    if (p_ < end_ && (*p_ == '.' || *p_ == 'e' || *p_ == 'E')) {
      return false;
    }
    *out = v;
    return true;
  }
  // A number as JSON writes it, whatever the language the program runs in.
  bool Real(double* out) {
    Space();
    std::string text;
    auto digits = [&] {
      const std::size_t before = text.size();
      while (p_ < end_ && *p_ >= '0' && *p_ <= '9' && text.size() < 64) {
        text.push_back(*p_++);
      }
      return text.size() > before;
    };
    auto one_of = [&](const char* set) {
      for (; *set != '\0'; ++set) {
        if (p_ < end_ && *p_ == *set) {
          text.push_back(*p_++);
          return true;
        }
      }
      return false;
    };
    one_of("-");
    const std::size_t first = text.size();
    if (!digits() || (text[first] == '0' && text.size() > first + 1)) {
      return false;
    }
    if (one_of(".") && !digits()) {
      return false;
    }
    if (one_of("eE")) {
      one_of("+-");
      if (!digits()) {
        return false;
      }
    }
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    return static_cast<bool>(in >> *out);
  }

 private:
  void Space() {
    while (p_ < end_ &&
           (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) {
      ++p_;
    }
  }
  const char* p_;
  const char* end_;
};

// Calls key(name) for each key of an object; key reads the value. Repeated
// keys are refused.
template <class Key>
bool Object(Parser& in, Key&& key) {
  if (!in.Take('{')) {
    return false;
  }
  std::set<std::string> seen;
  if (in.Take('}')) {
    return true;
  }
  do {
    std::string name;
    if (!in.String(&name) || !seen.insert(name).second || !in.Take(':') ||
        !key(name)) {
      return false;
    }
  } while (in.Take(','));
  return in.Take('}');
}

// Reads a format version; any but `supported` is refused, by name.
bool Version(Parser& in, uint32_t supported, const char* what, std::string* why,
             bool* other) {
  uint64_t v = 0;
  if (!in.Unsigned(&v) || v == 0) {
    return false;
  }
  if (v != supported) {
    *other = true;
    Fail(why, std::string("the ") + what + " is of format " +
                  std::to_string(v) +
                  (v < supported ? ", which has no sequence number; this "
                                   "abm-io reads format "
                                 : "; this abm-io reads format ") +
                  std::to_string(supported));
    return false;
  }
  return true;
}

std::string Text(double value) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out.precision(17);  // enough to give the same double back
  out << value;
  return out.str();
}

}  // namespace

bool IsCheckpointName(const std::string& name) {
  if (name.empty() || name.size() > 128 || name[0] == '.' || name == "latest" ||
      name == "newest") {
    return false;
  }
  if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) {
    return false;
  }
  for (char c : name) {
    if (!NameCharacter(c)) {
      return false;
    }
  }
  return true;
}

bool IsManifestTime(double time, const std::string& unit) {
  if ((time != 0 && !std::isnormal(time)) || unit.size() > 64) {
    return false;
  }
  for (char c : unit) {
    if (c < 0x20 || c > 0x7e || c == '"' || c == '\\') {
      return false;
    }
  }
  return true;
}

std::string ToJson(const Manifest& manifest) {
  std::string s = "{\"abmio_manifest\": " + std::to_string(kManifestFormat) +
                  ", \"checkpoint\": \"" + manifest.checkpoint +
                  "\", \"sequence\": " + std::to_string(manifest.sequence) +
                  ", \"step\": " + std::to_string(manifest.step) +
                  ", \"time\": " + Text(manifest.time) + ", \"time_unit\": \"" +
                  manifest.time_unit + "\", \"parts\": [";
  for (std::size_t i = 0; i < manifest.parts.size(); ++i) {
    s += i == 0 ? "\n  " : ",\n  ";
    s += "{\"name\": \"" + manifest.parts[i].name +
         "\", \"bytes\": " + std::to_string(manifest.parts[i].bytes) + "}";
  }
  s += manifest.parts.empty() ? "]}\n" : "\n]}\n";
  return s;
}

Status ParseManifest(const char* data, std::size_t size, Manifest* out,
                     std::string* why) {
  const std::string bad = "the manifest is malformed";
  if (size > kMaxManifestBytes) {
    return Fail(why, "the manifest is larger than abm-io accepts");
  }
  Manifest m;
  Parser in(data, size);
  bool version = false, other = false, has_parts = false;
  bool has_step = false, has_time = false, has_unit = false;
  std::set<std::string> names;
  const bool ok = Object(in, [&](const std::string& key) {
    if (key == "abmio_manifest") {
      version = Version(in, kManifestFormat, "manifest", why, &other);
      return version;
    }
    if (key == "checkpoint") {
      return in.String(&m.checkpoint) && IsCheckpointName(m.checkpoint);
    }
    if (key == "sequence") {
      return in.Unsigned(&m.sequence);
    }
    if (key == "step") {
      has_step = true;
      return in.Unsigned(&m.step);
    }
    if (key == "time") {
      has_time = true;
      return in.Real(&m.time);
    }
    if (key == "time_unit") {
      has_unit = true;
      return in.String(&m.time_unit);
    }
    if (key == "parts") {
      has_parts = true;
      if (!in.Take('[')) {
        return false;
      }
      if (in.Take(']')) {
        return true;
      }
      do {
        ManifestPart part;
        bool has_name = false, has_bytes = false;
        const bool part_ok = Object(in, [&](const std::string& k) {
          if (k == "name") {
            has_name = true;
            return in.String(&part.name) && IsCheckpointName(part.name);
          }
          if (k == "bytes") {
            has_bytes = true;
            return in.Unsigned(&part.bytes);
          }
          return false;
        });
        if (!part_ok || !has_name || !has_bytes ||
            !names.insert(part.name).second) {
          return false;
        }
        m.parts.push_back(std::move(part));
      } while (in.Take(','));
      return in.Take(']');
    }
    return false;
  });
  if (other) {
    return Status::kBadHeader;
  }
  if (!ok || !in.AtEnd() || !version || m.checkpoint.empty() ||
      m.sequence == 0 || !has_step || !has_time || !has_unit || !has_parts ||
      !IsManifestTime(m.time, m.time_unit)) {
    return Fail(why, bad);
  }
  *out = std::move(m);
  return Status::kOk;
}

std::string ToJson(const Pointer& pointer) {
  return "{\"abmio_pointer\": " + std::to_string(kPointerFormat) +
         ", \"checkpoint\": \"" + pointer.checkpoint +
         "\", \"sequence\": " + std::to_string(pointer.sequence) + "}\n";
}

Status ParsePointer(const char* data, std::size_t size, Pointer* out,
                    std::string* why) {
  if (size > kMaxManifestBytes) {
    return Fail(why, "the pointer is larger than abm-io accepts");
  }
  Parser in(data, size);
  bool version = false, other = false;
  Pointer pointer;
  const bool ok = Object(in, [&](const std::string& key) {
    if (key == "abmio_pointer") {
      version = Version(in, kPointerFormat, "pointer", why, &other);
      return version;
    }
    if (key == "checkpoint") {
      return in.String(&pointer.checkpoint) &&
             IsCheckpointName(pointer.checkpoint);
    }
    if (key == "sequence") {
      return in.Unsigned(&pointer.sequence);
    }
    return false;
  });
  if (other) {
    return Status::kBadHeader;
  }
  if (!ok || !in.AtEnd() || !version || pointer.checkpoint.empty() ||
      pointer.sequence == 0) {
    return Fail(why, "the pointer is malformed");
  }
  *out = std::move(pointer);
  return Status::kOk;
}

std::string FolderText(const std::string& path) {
  std::string whole = path;
  if (path.empty() || path[0] != '/') {
    char buffer[PATH_MAX];
    const char* here = ::getcwd(buffer, sizeof buffer);
    whole = std::string(here == nullptr ? "." : here) + "/" + path;
  }
  std::string out;
  std::size_t i = 0;
  while (i < whole.size()) {
    const std::size_t end = std::min(whole.find('/', i), whole.size());
    const std::string step = whole.substr(i, end - i);
    if (!step.empty() && step != ".") {
      out += "/" + step;
    }
    i = end + 1;
  }
  if (out.empty()) {
    out = "/";
  }
  for (char& c : out) {
    if (!PathCharacter(c)) {
      c = '?';
    }
  }
  return out.substr(0, kMaxPath);
}

std::string ToJson(const Newest& newest) {
  std::string s = "{\"abmio_newest\": " + std::to_string(kNewestFormat) +
                  ", \"sequence\": " + std::to_string(newest.sequence);
  if (newest.sequence != 0) {
    s += ", \"checkpoint\": \"" + newest.checkpoint +
         "\", \"step\": " + std::to_string(newest.step) +
         ", \"time\": " + Text(newest.time) + ", \"time_unit\": \"" +
         newest.time_unit + "\", \"folder\": \"" + newest.folder + "\"";
  }
  s += ", \"folders\": [";
  for (std::size_t i = 0; i < newest.folders.size(); ++i) {
    s += (i == 0 ? "\n  \"" : ",\n  \"") + newest.folders[i] + "\"";
  }
  return s + "\n]}\n";
}

Status ParseNewest(const char* data, std::size_t size, Newest* out,
                   std::string* why) {
  const std::string bad = "the file `newest` is malformed";
  if (size > kMaxManifestBytes) {
    return Fail(why, "the file `newest` is larger than abm-io accepts");
  }
  Newest n;
  Parser in(data, size);
  bool version = false, other = false;
  std::set<std::string> seen;
  const bool ok = Object(in, [&](const std::string& key) {
    seen.insert(key);
    if (key == "abmio_newest") {
      uint64_t v = 0;
      if (!in.Unsigned(&v) || v == 0) {
        return false;
      }
      other = v != kNewestFormat;
      version = !other;
      if (other) {
        Fail(why, "the file `newest` is of format " + std::to_string(v) +
                      "; this abm-io reads format " +
                      std::to_string(kNewestFormat));
      }
      return version;
    }
    if (key == "sequence") {
      return in.Unsigned(&n.sequence);
    }
    if (key == "checkpoint") {
      return in.String(&n.checkpoint) && IsCheckpointName(n.checkpoint);
    }
    if (key == "step") {
      return in.Unsigned(&n.step);
    }
    if (key == "time") {
      return in.Real(&n.time);
    }
    if (key == "time_unit") {
      return in.String(&n.time_unit);
    }
    if (key == "folder") {
      return in.String(&n.folder, true) && !n.folder.empty();
    }
    if (key == "folders") {
      if (!in.Take('[')) {
        return false;
      }
      do {
        std::string folder;
        if (!in.String(&folder, true) || folder.empty()) {
          return false;
        }
        n.folders.push_back(std::move(folder));
      } while (in.Take(','));
      return in.Take(']');
    }
    return false;
  });
  if (other) {
    return Status::kBadHeader;
  }
  // With a checkpoint all eight keys, without one only three.
  if (!ok || !in.AtEnd() || !version || seen.count("sequence") == 0 ||
      seen.count("folders") == 0 || seen.size() != (n.sequence != 0 ? 8 : 3) ||
      !IsManifestTime(n.time, n.time_unit)) {
    return Fail(why, bad);
  }
  *out = std::move(n);
  return Status::kOk;
}

}  // namespace abmio
