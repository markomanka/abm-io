// SPDX-License-Identifier: Apache-2.0
#include "abmio/schema.h"

#include <cstdio>
#include <utility>

#include <set>
#include <string>
#include <utility>

namespace abmio {

std::size_t SizeOf(ElementType t) {
  switch (t) {
    case ElementType::kNone:
      return 0;
    case ElementType::kBool:
    case ElementType::kChar:
    case ElementType::kInt8:
    case ElementType::kUInt8:
      return 1;
    case ElementType::kInt16:
    case ElementType::kUInt16:
      return 2;
    case ElementType::kInt32:
    case ElementType::kUInt32:
    case ElementType::kFloat32:
      return 4;
    case ElementType::kInt64:
    case ElementType::kUInt64:
    case ElementType::kFloat64:
    case ElementType::kAgentId:
      return 8;
  }
  return 0;
}

const char* ToString(ElementType t) {
  switch (t) {
    case ElementType::kNone:
      return "none";
    case ElementType::kBool:
      return "bool";
    case ElementType::kChar:
      return "char";
    case ElementType::kInt8:
      return "int8";
    case ElementType::kUInt8:
      return "uint8";
    case ElementType::kInt16:
      return "int16";
    case ElementType::kUInt16:
      return "uint16";
    case ElementType::kInt32:
      return "int32";
    case ElementType::kUInt32:
      return "uint32";
    case ElementType::kInt64:
      return "int64";
    case ElementType::kUInt64:
      return "uint64";
    case ElementType::kFloat32:
      return "float32";
    case ElementType::kFloat64:
      return "float64";
    case ElementType::kAgentId:
      return "agent id";
  }
  return "unknown";
}

const char* ToString(Kind k) {
  switch (k) {
    case Kind::kScalar:
      return "scalar";
    case Kind::kArray:
      return "array";
    case Kind::kVector:
      return "vector";
    case Kind::kString:
      return "string";
    case Kind::kRecord:
      return "record";
    case Kind::kPolymorphicList:
      return "polymorphic list";
    case Kind::kMap:
      return "map";
  }
  return "unknown";
}

const TypeDescription* Schema::Find(TypeId id) const {
  for (const auto& t : types) {
    if (t.id == id) {
      return &t;
    }
  }
  return nullptr;
}

namespace {

Status Fail(std::string* why, std::string message) {
  if (why != nullptr) {
    *why = std::move(message);
  }
  return Status::kBadSchema;
}

bool IsFloat(ElementType t) {
  return t == ElementType::kFloat32 || t == ElementType::kFloat64;
}

bool IsSignedInteger(ElementType t) {
  return t == ElementType::kInt8 || t == ElementType::kInt16 ||
         t == ElementType::kInt32 || t == ElementType::kInt64;
}

bool IsUnsignedInteger(ElementType t) {
  return t == ElementType::kUInt8 || t == ElementType::kUInt16 ||
         t == ElementType::kUInt32 || t == ElementType::kUInt64;
}

// A narrower (or equal) element type of the same category and signedness.
bool CanStoreAs(ElementType element, ElementType stored) {
  const bool same_category =
      (IsFloat(element) && IsFloat(stored)) ||
      (IsSignedInteger(element) && IsSignedInteger(stored)) ||
      (IsUnsignedInteger(element) && IsUnsignedInteger(stored));
  return same_category && SizeOf(stored) <= SizeOf(element);
}

bool IsPrintable(const std::string& s) {
  for (unsigned char c : s) {
    if (c < 0x20 || c > 0x7e) {
      return false;
    }
  }
  return true;
}

// Whether `s` is UTF-8 without control characters other than a new line: what
// a file's text and JSON may hold as it stands.
bool IsText(const std::string& s) {
  const std::size_t n = s.size();
  std::size_t i = 0;
  while (i < n) {
    const auto lead = static_cast<unsigned char>(s[i]);
    if (lead < 0x80) {
      if ((lead < 0x20 && lead != '\n') || lead == 0x7f) {
        return false;
      }
      ++i;
      continue;
    }
    std::size_t more = 0;   // continuation bytes
    uint32_t code = 0;      // the character's number
    uint32_t smallest = 0;  // that needs this many bytes
    if ((lead & 0xe0) == 0xc0) {
      more = 1, code = lead & 0x1fu, smallest = 0x80;
    } else if ((lead & 0xf0) == 0xe0) {
      more = 2, code = lead & 0x0fu, smallest = 0x800;
    } else if ((lead & 0xf8) == 0xf0) {
      more = 3, code = lead & 0x07u, smallest = 0x10000;
    } else {
      return false;
    }
    if (n - i <= more) {
      return false;
    }
    for (std::size_t k = 1; k <= more; ++k) {
      const auto next = static_cast<unsigned char>(s[i + k]);
      if ((next & 0xc0) != 0x80) {
        return false;
      }
      code = (code << 6) | (next & 0x3fu);
    }
    if (code < smallest || code > 0x10ffff ||
        (code >= 0xd800 && code <= 0xdfff) || (code >= 0x80 && code < 0xa0)) {
      return false;
    }
    i += more + 1;
  }
  return true;
}

Status CheckField(const FieldDescription& f, const Schema& schema,
                  const std::string& owner, std::string* why) {
  if (f.name.empty()) {
    return Fail(why, owner + ": a field has no name");
  }
  const std::string where = owner + "." + f.name;
  if (!IsPrintable(f.name) || !IsPrintable(f.unit) || !IsPrintable(f.term)) {
    return Fail(why,
                where + ": names, units and terms must be printable ASCII");
  }
  if (!IsText(f.doc)) {
    return Fail(why, where +
                         ": its documentation must be UTF-8 without control "
                         "characters other than a new line");
  }
  const bool has_elements =
      f.kind != Kind::kRecord && f.kind != Kind::kPolymorphicList;
  if (has_elements && f.element == ElementType::kNone) {
    return Fail(why, where +
                         ": no element type (a reference must hold 64-bit "
                         "unsigned integers)");
  }
  switch (f.kind) {
    case Kind::kScalar:
      if (f.count != 1) {
        return Fail(why, where + ": a scalar has exactly one element");
      }
      break;
    case Kind::kArray:
      if (f.count == 0) {
        return Fail(why, where + ": an array needs at least one element");
      }
      break;
    case Kind::kVector:
      if (f.count != 0) {
        return Fail(why, where + ": a vector has no fixed count");
      }
      break;
    case Kind::kString:
      if (f.count != 0 || f.element != ElementType::kChar) {
        return Fail(
            why, where + ": a string holds characters and has no fixed count");
      }
      break;
    case Kind::kRecord:
    case Kind::kPolymorphicList:
      if (f.element != ElementType::kNone || f.count != 0) {
        return Fail(
            why, where + ": a record or list has no element type and no count");
      }
      if (schema.Find(f.record_type) == nullptr) {
        return Fail(why, where + ": its record type is not in the schema");
      }
      break;
    case Kind::kMap:
      if (f.count == 0) {
        return Fail(why, where + ": a map's values need at least one element");
      }
      if (f.element == ElementType::kAgentId) {
        return Fail(why, where + ": a map's values cannot be references");
      }
      if (f.key != ElementType::kAgentId && !IsSignedInteger(f.key) &&
          !IsUnsignedInteger(f.key)) {
        return Fail(why,
                    where + ": a map's keys are integers or agent identifiers");
      }
      break;
  }
  if (f.kind != Kind::kMap && f.key != ElementType::kNone) {
    return Fail(why, where + ": only a map has keys");
  }
  if (!f.enumerators.empty()) {
    if (f.kind != Kind::kScalar ||
        !(IsSignedInteger(f.element) || IsUnsignedInteger(f.element))) {
      return Fail(why, where + ": only an integer scalar has enumerators");
    }
    for (std::size_t i = 0; i < f.enumerators.size(); ++i) {
      const std::string& name = f.enumerators[i].first;
      if (name.empty() || name.find_first_of(",:;=") != std::string::npos) {
        return Fail(why,
                    where + ": an enumerator needs a name without , : ; =");
      }
      for (std::size_t j = 0; j < i; ++j) {
        if (f.enumerators[j].first == name) {
          return Fail(why, where + ": enumerator " + name + " appears twice");
        }
      }
    }
  }
  if (f.stored != ElementType::kNone && f.stored != f.element &&
      !CanStoreAs(f.element, f.stored)) {
    return Fail(why,
                where + ": cannot be stored as " + ToString(f.stored) +
                    ", which is not a narrower type of the same category as " +
                    ToString(f.element));
  }
  return Status::kOk;
}

}  // namespace

Status Validate(const Schema& schema, std::string* why) {
  std::set<std::string> type_names;
  for (const auto& t : schema.types) {
    if (t.qualified_name.empty() || !IsPrintable(t.qualified_name)) {
      return Fail(why,
                  "a type has no name, or one that is not printable ASCII");
    }
    if (!IsText(t.doc)) {
      return Fail(why, t.qualified_name +
                           ": its documentation must be UTF-8 without control "
                           "characters other than a new line");
    }
    if (t.id == kNoType) {
      return Fail(why,
                  t.qualified_name + ": type identifier 0 means \"no type\"");
    }
    if (!type_names.insert(t.qualified_name).second) {
      return Fail(why, t.qualified_name + ": described twice");
    }
    const TypeDescription* first = schema.Find(t.id);
    if (first != &t) {
      return Fail(
          why,
          t.qualified_name + " and " + first->qualified_name +
              " share a type identifier; give one of them an explicit kId");
    }
  }
  for (const auto& t : schema.types) {
    // Walk the base types: each must exist, and the chain must end.
    std::set<std::string> field_names;
    std::set<TypeId> seen;
    const TypeDescription* current = &t;
    while (current != nullptr) {
      if (!seen.insert(current->id).second) {
        return Fail(why, t.qualified_name + ": its base types form a cycle");
      }
      for (const auto& f : current->fields) {
        if (!field_names.insert(f.name).second) {
          return Fail(why, t.qualified_name + ": field " + f.name +
                               " appears twice in the type or its base types");
        }
      }
      if (current->base == kNoType) {
        break;
      }
      const TypeDescription* base = schema.Find(current->base);
      if (base == nullptr) {
        return Fail(why, current->qualified_name +
                             ": its base type is not in the schema");
      }
      current = base;
    }
    for (const auto& f : t.fields) {
      const Status s = CheckField(f, schema, t.qualified_name, why);
      if (s != Status::kOk) {
        return s;
      }
    }
  }
  std::set<std::string> relation_names;
  for (const auto& r : schema.relations) {
    if (r.name.empty() || !IsPrintable(r.name) || !IsPrintable(r.term)) {
      return Fail(why,
                  "a relation has no name, or a name or term that is not "
                  "printable ASCII");
    }
    if (!relation_names.insert(r.name).second) {
      return Fail(why, "relation " + r.name + ": described twice");
    }
    std::set<std::string> attribute_names;
    for (const auto& f : r.attributes) {
      if (!attribute_names.insert(f.name).second) {
        return Fail(why, "relation " + r.name + ": attribute " + f.name +
                             " appears twice");
      }
      const Status s = CheckField(f, schema, "relation " + r.name, why);
      if (s != Status::kOk) {
        return s;
      }
    }
  }
  return Status::kOk;
}

namespace {

void Quote(const std::string& text, std::string* out) {
  out->push_back('"');
  for (const char c : text) {
    switch (c) {
      case '"':
        *out += "\\\"";
        break;
      case '\\':
        *out += "\\\\";
        break;
      case '\n':
        *out += "\\n";
        break;
      case '\t':
        *out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char escaped[8];
          std::snprintf(escaped, sizeof escaped, "\\u%04x",
                        static_cast<unsigned>(c));
          *out += escaped;
        } else {
          out->push_back(c);
        }
    }
  }
  out->push_back('"');
}

void Id(TypeId id, std::string* out) {
  if (id == kNoType) {
    *out += "null";
    return;
  }
  char hex[24];
  std::snprintf(hex, sizeof hex, "\"0x%016llx\"",
                static_cast<unsigned long long>(id));
  *out += hex;
}

// Written only where there is some, so that the schema of a model without it
// is the same text as before.
void Doc(const std::string& doc, std::string* out) {
  if (!doc.empty()) {
    *out += ",\"doc\":";
    Quote(doc, out);
  }
}

void Fields(const std::vector<FieldDescription>& fields, std::string* out) {
  *out += "[";
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const FieldDescription& f = fields[i];
    *out += i == 0 ? "{\"name\":" : ",{\"name\":";
    Quote(f.name, out);
    *out += ",\"kind\":";
    Quote(ToString(f.kind), out);
    *out += ",\"element\":";
    Quote(ToString(f.element), out);
    *out += ",\"count\":" + std::to_string(f.count);
    *out += ",\"stored\":";
    Quote(ToString(f.stored), out);
    *out += ",\"record_type\":";
    Id(f.record_type, out);
    if (f.kind == Kind::kMap) {
      *out += ",\"key\":";
      Quote(ToString(f.key), out);
    }
    if (!f.enumerators.empty()) {
      *out += ",\"enumerators\":[";
      for (std::size_t e = 0; e < f.enumerators.size(); ++e) {
        *out += e == 0 ? "{\"name\":" : ",{\"name\":";
        Quote(f.enumerators[e].first, out);
        *out += ",\"value\":" + std::to_string(f.enumerators[e].second) + "}";
      }
      *out += "]";
    }
    *out += ",\"roles\":[";
    const char* separator = "";
    for (const auto& role : {std::make_pair(Role::kCheckpoint, "checkpoint"),
                             std::make_pair(Role::kExchange, "exchange"),
                             std::make_pair(Role::kExport, "export")}) {
      if (HasRole(f.roles, role.first)) {
        *out += separator;
        Quote(role.second, out);
        separator = ",";
      }
    }
    *out += "],\"unit\":";
    Quote(f.unit, out);
    *out += ",\"term\":";
    Quote(f.term, out);
    Doc(f.doc, out);
    *out += "}";
  }
  *out += "]";
}

}  // namespace

std::string ToJson(const Schema& schema) {
  std::string out = "{\"format\":\"abm-io schema\",\"version\":1,\"types\":[";
  for (std::size_t i = 0; i < schema.types.size(); ++i) {
    const TypeDescription& t = schema.types[i];
    out += i == 0 ? "{\"name\":" : ",{\"name\":";
    Quote(t.qualified_name, &out);
    out += ",\"id\":";
    Id(t.id, &out);
    out += ",\"base\":";
    Id(t.base, &out);
    out += ",\"version\":" + std::to_string(t.version);
    out += ",\"term\":";
    Quote(t.term, &out);
    Doc(t.doc, &out);
    out += ",\"fields\":";
    Fields(t.fields, &out);
    out += "}";
  }
  out += "],\"relations\":[";
  for (std::size_t i = 0; i < schema.relations.size(); ++i) {
    const RelationDescription& r = schema.relations[i];
    out += i == 0 ? "{\"name\":" : ",{\"name\":";
    Quote(r.name, &out);
    out += ",\"term\":";
    Quote(r.term, &out);
    out += ",\"attributes\":";
    Fields(r.attributes, &out);
    out += "}";
  }
  out += "]}";
  return out;
}

}  // namespace abmio
