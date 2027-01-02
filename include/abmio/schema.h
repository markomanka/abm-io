// SPDX-License-Identifier: Apache-2.0
// The schema (docs/INTEGRATION.md, "The schema"): descriptions of agent and
// behaviour types, their fields and the relations between agents, and the
// visitor protocol through which a simulator exposes its types.
//
// A simulator describes each type once, by specialising TypeTraits:
//
//   template <>
//   struct abmio::TypeTraits<bdm::Cell> {
//     static constexpr const char* kName = "bdm::Cell";
//     static constexpr uint32_t kVersion = 1;
//     using Base = bdm::Agent;  // or void
//     template <class V>
//     static void Visit(V& v) {
//       v(Field("position").Unit("um"), &bdm::Cell::position_);
//       v(Field("mother").Reference(), &bdm::Cell::mother_uid_);
//     }
//   };
//
// Visit passes pointers to members, never values, so Describe() derives a
// type's description without constructing an object, and the library's data
// visitors bind the object themselves. Optional members of TypeTraits: kId (an
// explicit type identifier, kept when the type is renamed), kTerm (an ontology
// term) and kDoc (what the type means, in words).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>
#include "abmio/status.h"

namespace abmio {

// ---------------------------------------------------------------------------
// Identifiers

// A type identifier is FNV-1a 64 over the bytes of the qualified name, so any
// tool (such as the generator) computes the same value. 0 means "no type".
using TypeId = uint64_t;
inline constexpr TypeId kNoType = 0;

constexpr TypeId TypeIdOf(std::string_view qualified_name) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  for (char c : qualified_name) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 0x100000001b3ULL;
  }
  return hash;
}

// An agent identifier is unique across processes for the whole run and never
// reused by abm-io. 0 means "no agent", as in an empty parent column.
using AgentId = uint64_t;
inline constexpr AgentId kNoAgent = 0;

// Hands out agent identifiers without coordination: process `rank` of `ranks`
// takes first + rank, first + rank + ranks, and so on. Each checkpoint records
// Peek() as the agents' next identifier (CheckpointWriter::SetNextIdentifier);
// after a restart, pass the largest such value among the files read as
// `first` (FirstAfterRestart), so that no identifier is issued twice even if
// its agent was removed; the number of processes may differ. Requires
// rank < ranks and first > 0.
class AgentIdAllocator {
 public:
  AgentIdAllocator(uint32_t rank, uint32_t ranks, AgentId first = 1)
      : next_(first + rank), stride_(ranks) {}
  AgentId Next() {
    const AgentId id = next_;
    next_ += stride_;
    return id;
  }
  AgentId Peek() const { return next_; }

 private:
  AgentId next_;
  uint64_t stride_;
};

// The `first` of a restarted run: the agents' next identifier the checkpoint
// recorded, or, for a file written before 0.5 that records none (0), one more
// than the largest identifier in it, which reissues the identifier of the
// newest agent if it had been removed.
constexpr AgentId FirstAfterRestart(AgentId recorded, AgentId largest) {
  return recorded != kNoAgent ? recorded : largest + 1;
}

// ---------------------------------------------------------------------------
// Fields

// What a field is stored or sent for. A field without roles is never stored or
// sent, like a cached neighbour list.
enum class Role : uint8_t {
  kNone = 0,
  kCheckpoint = 1,
  kExchange = 2,
  kExport = 4,
  kAll = 7
};

constexpr Role operator|(Role a, Role b) {
  return static_cast<Role>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}

// True if `set` includes every role in `r`; false for Role::kNone.
constexpr bool HasRole(Role set, Role r) {
  return r != Role::kNone &&
         (static_cast<uint8_t>(set) & static_cast<uint8_t>(r)) ==
             static_cast<uint8_t>(r);
}

// Element types, with their precision explicit. kAgentId marks references to
// agents, stored as 64-bit agent identifiers.
enum class ElementType : uint8_t {
  kNone,
  kBool,
  kChar,
  kInt8,
  kUInt8,
  kInt16,
  kUInt16,
  kInt32,
  kUInt32,
  kInt64,
  kUInt64,
  kFloat32,
  kFloat64,
  kAgentId
};

std::size_t SizeOf(ElementType t);
const char* ToString(ElementType t);

enum class Kind : uint8_t {
  kScalar,           // one element
  kArray,            // a fixed number of elements, such as a 3D position
  kVector,           // a variable number of elements
  kString,           // characters
  kRecord,           // a nested described type
  kPolymorphicList,  // a list of objects of described types sharing a base,
                     // such as behaviours
  kMap  // a variable number of entries, each an integer key and a value of
        // one or a fixed number of elements, such as a position per agent
};

const char* ToString(Kind k);

// How a visit function names a field. Builder methods chain:
// Field("diameter").Unit("um").StoredAs(ElementType::kFloat32).
struct Field {
  constexpr explicit Field(std::string_view field_name) : name(field_name) {}
  constexpr Field& Roles(Role r) {
    roles = r;
    return *this;
  }
  constexpr Field& Unit(std::string_view u) {
    unit = u;
    return *this;
  }
  constexpr Field& Term(std::string_view t) {
    term = t;
    return *this;
  }
  // What the field means, in words, for whoever opens the file: a formula, a
  // sign, a direction. UTF-8. Carried in files unchanged and never compared: if
  // the meaning changes, raise the type's version, which a resume does compare.
  constexpr Field& Doc(std::string_view d) {
    doc = d;
    return *this;
  }
  // Stores the field with a narrower element type of the same category, such as
  // float32 for a float64 member, in visualization files; checkpoints and the
  // exchange keep full precision. abm-io never converts units, only precision.
  constexpr Field& StoredAs(ElementType t) {
    stored = t;
    return *this;
  }
  // The member holds agent identifiers (64-bit unsigned integers).
  constexpr Field& Reference() {
    reference = true;
    return *this;
  }

  std::string_view name;
  Role roles = Role::kAll;
  std::string_view unit;
  std::string_view term;
  std::string_view doc;
  ElementType stored = ElementType::kNone;  // kNone: as in memory
  bool reference = false;
};

// One enumerator of an enumeration: its name in the source and its value.
struct Enumerator {
  std::string_view name;
  int64_t value;
};

struct FieldDescription {
  std::string name;
  Kind kind = Kind::kScalar;
  ElementType element =
      ElementType::kNone;  // kNone for records and polymorphic lists; for a
                           // map, its values' element type
  uint32_t count = 1;      // elements of a scalar or array, or of each value of
                           // a map; 0 otherwise
  ElementType stored = ElementType::kNone;  // kNone: as `element`
  TypeId record_type = kNoType;             // records and polymorphic lists
  Role roles = Role::kAll;
  std::string unit;
  std::string term;
  std::string doc;  // what it means, in words; empty if nobody said
  // For a member of enumeration type: its enumerators, in declaration order.
  // The value is stored as the underlying integer (`element`); the names are
  // recorded with it so that a resume can refuse a changed enumeration.
  std::vector<std::pair<std::string, int64_t>> enumerators;
  // For a map: its keys' element type, an integer or an agent identifier. kNone
  // for every other kind.
  ElementType key = ElementType::kNone;
};

struct TypeDescription {
  std::string qualified_name;
  TypeId id = kNoType;
  TypeId base = kNoType;  // kNoType: no base type
  uint32_t version = 1;
  std::string term;
  std::string doc;  // what it means, in words; empty if nobody said
  std::vector<FieldDescription>
      fields;  // this type's own fields; the base's come first
};

// A relation between agents, stored as an edge table: source and target agent
// identifiers, then the attribute fields. Lineage needs no relation: a
// reference field, such as a parent, is a column.
struct RelationDescription {
  std::string name;
  std::string term;
  std::vector<FieldDescription> attributes;
};

struct Schema {
  std::vector<TypeDescription> types;
  std::vector<RelationDescription> relations;

  const TypeDescription* Find(TypeId id) const;
};

/// The schema as JSON, the form in which a file carries it. The same schema
/// always gives the same text. Type identifiers are written as hexadecimal
/// strings, since a 64-bit number does not survive every JSON reader.
std::string ToJson(const Schema& schema);

// Checks a schema: unique type names and identifiers (a collision is an error),
// existing base types without cycles, unique field names within each type and
// its bases, consistent kinds and counts, stored types of the same category,
// existing record types, and unique relation names. On failure returns
// Status::kBadSchema and, if `why` is given, a description of the first
// problem.
Status Validate(const Schema& schema, std::string* why = nullptr);

// ---------------------------------------------------------------------------
// The visitor protocol

// Specialised by a simulator's adapter (or generated by abm-gen) for each type.
// The BioDynaMo fork declares this template too, in its
// core/util/abmio_friend.h, to befriend the specialisations without depending
// on abm-io; the two declarations must stay identical, and changing this one
// is a pair of pull requests, one per repository (docs/GENERATOR.md).
template <class T>
struct TypeTraits;

// The enumerators of an enumeration used as a member, specialised once per
// enumeration (abm-gen writes them from the header). Required: a member of
// enumeration type without it does not compile, since its values alone would
// not show a reordered or renumbered enumeration. For example:
//   template <>
//   struct EnumTraits<Secretion::Mode> {
//     static constexpr std::array<Enumerator, 2> kEnumerators = {
//         {{"kConstant", 0}, {"kPulsed", 1}}};
//   };
template <class E>
struct EnumTraits;

// Customisation point for a simulator's own member types (docs/GENERATOR.md),
// specialised once per simulator in its adapter. A specialisation provides:
//
// - kKind: kScalar, kArray, kVector or kPolymorphicList;
// - Element: an arithmetic type, or for kPolymorphicList the described base
//   type;
// - kCount, for kArray: the number of elements;
// - kReference, optional, for kScalar: true for an agent identifier, whose
//   Element is uint64_t.
//
// and, for the visitors that read and write data:
//
// - Element& At(M&, std::size_t): for kArray and kVector, and for kScalar
//   unless Load is given;
// - std::size_t Size(const M&) and void Resize(M&, std::size_t): for kVector;
// - Element Load(const M&) and void Store(M&, Element): for kScalar instead of
//   At, required for references and allowed for any scalar stored converted,
//   such as a pointer stored as an identifier; Store(m, Load(m)) must leave
//   m unchanged;
// - std::size_t Size(const M&), Element* At(M&, std::size_t) and
//   void Append(M&, Element*), which takes the object over: for
//   kPolymorphicList (abmio/visit.h).
//
// A std::vector of a declared scalar is a kVector of its stored elements.
template <class M>
struct FieldTraits;

namespace detail {

template <class T, class = void>
struct IsDescribed : std::false_type {};
template <class T>
struct IsDescribed<T, std::void_t<decltype(TypeTraits<T>::kName)>>
    : std::true_type {};

template <class M, class = void>
struct HasFieldTraits : std::false_type {};
template <class M>
struct HasFieldTraits<M, std::void_t<decltype(FieldTraits<M>::kKind)>>
    : std::true_type {};

template <class M, class = void>
struct IsFieldReference : std::false_type {};
template <class M>
struct IsFieldReference<M, std::void_t<decltype(FieldTraits<M>::kReference)>>
    : std::bool_constant<FieldTraits<M>::kReference> {};

// Whether a declared scalar is read and written through Load and Store, as
// references are and as any scalar stored converted may be, rather than At.
template <class M, class = void>
struct HasFieldLoad : std::false_type {};
template <class M>
struct HasFieldLoad<
    M, std::void_t<decltype(FieldTraits<M>::Load(std::declval<const M&>()))>>
    : std::true_type {};

template <class T, class = void>
struct HasExplicitId : std::false_type {};
template <class T>
struct HasExplicitId<T, std::void_t<decltype(TypeTraits<T>::kId)>>
    : std::true_type {};

template <class E, class = void>
struct HasEnumTraits : std::false_type {};
template <class E>
struct HasEnumTraits<E, std::void_t<decltype(EnumTraits<E>::kEnumerators)>>
    : std::true_type {};

// Whether `value`, an enumeration's underlying integer, is one of its
// enumerators.
template <class E, class U>
bool IsEnumerator(U value) {
  for (const Enumerator& e : EnumTraits<E>::kEnumerators) {
    if (e.value == static_cast<int64_t>(value)) {
      return true;
    }
  }
  return false;
}

template <class T, class = void>
struct HasTerm : std::false_type {};
template <class T>
struct HasTerm<T, std::void_t<decltype(TypeTraits<T>::kTerm)>>
    : std::true_type {};

template <class T, class = void>
struct HasDoc : std::false_type {};
template <class T>
struct HasDoc<T, std::void_t<decltype(TypeTraits<T>::kDoc)>> : std::true_type {
};

template <class T>
constexpr ElementType ElementOf() {
  if constexpr (std::is_same_v<T, bool>) {
    return ElementType::kBool;
  } else if constexpr (std::is_same_v<T, char>) {
    return ElementType::kChar;
  } else if constexpr (std::is_floating_point_v<T>) {
    return sizeof(T) == 4 ? ElementType::kFloat32 : ElementType::kFloat64;
  } else if constexpr (std::is_integral_v<T>) {
    constexpr bool kSigned = std::is_signed_v<T>;
    if constexpr (sizeof(T) == 1) {
      return kSigned ? ElementType::kInt8 : ElementType::kUInt8;
    } else if constexpr (sizeof(T) == 2) {
      return kSigned ? ElementType::kInt16 : ElementType::kUInt16;
    } else if constexpr (sizeof(T) == 4) {
      return kSigned ? ElementType::kInt32 : ElementType::kUInt32;
    } else {
      return kSigned ? ElementType::kInt64 : ElementType::kUInt64;
    }
  } else {
    return ElementType::kNone;
  }
}

template <class T>
constexpr bool kIsElement = std::is_arithmetic_v<T> && sizeof(T) <= 8;

// A container's value_type, or a type with no shape for anything else, so that
// a type abm-io does not know is refused in abm-io's words and not with an
// error about value_type.
struct NoValueType {};
template <class M, class = void>
struct ValueTypeOf {
  using type = NoValueType;
};
template <class M>
struct ValueTypeOf<M, std::void_t<typename M::value_type>> {
  using type = typename M::value_type;
};

template <class T>
struct Unpointer {
  using type = void;
};
template <class B>
struct Unpointer<B*> {
  using type = B;
};
template <class B>
struct Unpointer<std::unique_ptr<B>> {
  using type = B;
};

template <class T>
constexpr TypeId IdOf();

template <class M>
struct IsStdArray : std::false_type {};
template <class E, std::size_t N>
struct IsStdArray<std::array<E, N>> : std::true_type {};

template <class M>
struct IsStdVector : std::false_type {};
template <class E, class A>
struct IsStdVector<std::vector<E, A>> : std::true_type {};

template <class M>
struct IsStdMap : std::false_type {};
template <class K, class V, class C, class A>
struct IsStdMap<std::map<K, V, C, A>> : std::true_type {};
template <class K, class V, class H, class E, class A>
struct IsStdMap<std::unordered_map<K, V, H, E, A>> : std::true_type {};

// Whether K can be a map's key: an integer, not a character, whose order
// differs between platforms, a boolean, of which a damaged byte could make two
// keys equal, nor a floating-point number, which has no total order; or a
// simulator's own scalar of such an element, or a reference to an agent.
template <class E>
constexpr bool kIsKeyElement =
    std::is_integral_v<E> && !std::is_same_v<E, char> &&
    !std::is_same_v<E, bool> && sizeof(E) <= 8;

template <class K>
constexpr bool IsMapKey() {
  if constexpr (HasFieldTraits<K>::value) {
    if constexpr (IsFieldReference<K>::value) {
      return true;
    } else {
      return FieldTraits<K>::kKind == Kind::kScalar &&
             kIsKeyElement<typename FieldTraits<K>::Element>;
    }
  } else {
    return kIsKeyElement<K>;
  }
}

// Whether V can be a map's value: one element or a fixed number of them.
template <class V>
constexpr bool IsMapValue() {
  if constexpr (HasFieldTraits<V>::value) {
    return !IsFieldReference<V>::value &&
           (FieldTraits<V>::kKind == Kind::kScalar ||
            FieldTraits<V>::kKind == Kind::kArray);
  } else if constexpr (IsStdArray<V>::value) {
    return kIsElement<typename V::value_type>;
  } else if constexpr (std::is_array_v<V>) {
    return std::rank_v<V> == 1 && kIsElement<std::remove_extent_t<V>>;
  } else {
    return kIsElement<V>;
  }
}

template <class M>
FieldDescription ShapeOf();

template <class M>
FieldDescription ShapeOfMap() {
  using K = typename M::key_type;
  using V = typename M::mapped_type;
  static_assert(IsMapKey<K>(),
                "abm-io stores a map whose keys are integers or agent "
                "references (not characters, booleans, floating-point numbers "
                "or enumerations)");
  static_assert(IsMapValue<V>(),
                "abm-io stores a map whose values are one element or a fixed "
                "number of them (not enumerations, references, vectors, "
                "strings or records)");
  const FieldDescription key = ShapeOf<K>();
  const FieldDescription value = ShapeOf<V>();
  FieldDescription d;
  d.kind = Kind::kMap;
  d.key = key.element;
  d.element = value.element;
  d.count = value.count;
  return d;
}

// Whether E is a simulator's own scalar type, declared with FieldTraits: an
// agent identifier or pointer, or a scalar stored converted.
template <class E>
constexpr bool IsDeclaredScalar() {
  if constexpr (HasFieldTraits<E>::value) {
    return FieldTraits<E>::kKind == Kind::kScalar &&
           kIsElement<typename FieldTraits<E>::Element>;
  } else {
    return false;
  }
}

template <class M>
FieldDescription ShapeOfContainer() {
  FieldDescription d;
  using Value = typename ValueTypeOf<M>::type;
  if constexpr (IsStdArray<M>::value && kIsElement<Value>) {
    d.kind = Kind::kArray;
    d.element = ElementOf<Value>();
    d.count = static_cast<uint32_t>(std::tuple_size_v<M>);
  } else if constexpr (IsStdVector<M>::value && kIsElement<Value>) {
    d.kind = Kind::kVector;
    d.element = ElementOf<Value>();
    d.count = 0;
  } else if constexpr (IsStdVector<M>::value && IsDeclaredScalar<Value>()) {
    // Such as a list of pointers to agents: their identifiers.
    d.kind = Kind::kVector;
    d.element = IsFieldReference<Value>::value
                    ? ElementType::kAgentId
                    : ElementOf<typename FieldTraits<Value>::Element>();
    d.count = 0;
  } else if constexpr (IsStdVector<M>::value &&
                       IsDescribed<typename Unpointer<Value>::type>::value) {
    d.kind = Kind::kPolymorphicList;
    d.count = 0;
    d.record_type = IdOf<typename Unpointer<Value>::type>();
  } else if constexpr (IsStdMap<M>::value) {
    d = ShapeOfMap<M>();
  } else {
    static_assert(
        sizeof(M) == 0,
        "abm-io cannot describe this member type: use an arithmetic type, a "
        "fixed array, std::array, std::vector, std::string, a described type, "
        "a std::vector of pointers to a described type or of a scalar declared "
        "with FieldTraits, or a std::map or std::unordered_map");
  }
  return d;
}

// Shape of a member type: kind, element type, count and record type.
template <class M>
FieldDescription ShapeOfDeclared() {
  using Traits = FieldTraits<M>;
  FieldDescription d;
  d.kind = Traits::kKind;
  if constexpr (Traits::kKind == Kind::kPolymorphicList) {
    static_assert(
        IsDescribed<typename Traits::Element>::value,
        "FieldTraits: a polymorphic list's Element must be a described type");
    d.count = 0;
    d.record_type = IdOf<typename Traits::Element>();
  } else {
    static_assert(Traits::kKind == Kind::kScalar ||
                      Traits::kKind == Kind::kArray ||
                      Traits::kKind == Kind::kVector,
                  "FieldTraits: kKind must be kScalar, kArray, kVector or "
                  "kPolymorphicList");
    static_assert(kIsElement<typename Traits::Element>,
                  "FieldTraits: Element must be an arithmetic type");
    d.element = ElementOf<typename Traits::Element>();
    if constexpr (Traits::kKind == Kind::kArray) {
      d.count = Traits::kCount;
    } else if constexpr (Traits::kKind == Kind::kVector) {
      d.count = 0;
    }
    if constexpr (IsFieldReference<M>::value) {
      static_assert(Traits::kKind == Kind::kScalar,
                    "FieldTraits: references are scalars");
      d.element = ElementType::kAgentId;
    }
  }
  return d;
}

template <class M>
FieldDescription ShapeOf() {
  FieldDescription d;
  if constexpr (HasFieldTraits<M>::value) {
    d = ShapeOfDeclared<M>();
  } else if constexpr (std::is_enum_v<M>) {
    static_assert(HasEnumTraits<M>::value,
                  "abm-io stores an enumeration as its underlying integer and "
                  "needs its enumerators: specialise abmio::EnumTraits for it "
                  "(abm-gen writes it from the header)");
    d.kind = Kind::kScalar;
    d.element = ElementOf<std::underlying_type_t<M>>();
    for (const Enumerator& e : EnumTraits<M>::kEnumerators) {
      d.enumerators.emplace_back(std::string(e.name), e.value);
    }
  } else if constexpr (kIsElement<M>) {
    d.kind = Kind::kScalar;
    d.element = ElementOf<M>();
  } else if constexpr (std::is_array_v<M> && std::rank_v<M> == 1 &&
                       kIsElement<std::remove_extent_t<M>>) {
    d.kind = Kind::kArray;
    d.element = ElementOf<std::remove_extent_t<M>>();
    d.count = static_cast<uint32_t>(std::extent_v<M>);
  } else if constexpr (std::is_same_v<M, std::string>) {
    d.kind = Kind::kString;
    d.element = ElementType::kChar;
    d.count = 0;
  } else if constexpr (IsDescribed<M>::value) {
    d.kind = Kind::kRecord;
    d.count = 0;
    d.record_type = IdOf<M>();
  } else {
    d = ShapeOfContainer<M>();
  }
  return d;
}

template <class T>
constexpr TypeId IdOf() {
  if constexpr (HasExplicitId<T>::value) {
    return TypeTraits<T>::kId;
  } else {
    return TypeIdOf(TypeTraits<T>::kName);
  }
}

class Describer {
 public:
  explicit Describer(std::vector<FieldDescription>* out) : out_(out) {}

  template <class M, class C>
  void operator()(const Field& f, M C::*) {
    FieldDescription d = ShapeOf<M>();
    d.name = std::string(f.name);
    d.roles = f.roles;
    d.unit = std::string(f.unit);
    d.term = std::string(f.term);
    d.doc = std::string(f.doc);
    d.stored = f.stored;
    if (f.reference) {
      // Agent identifiers are 64-bit unsigned; on any other member the field
      // gets no element type, which Validate() reports.
      d.element = d.element == ElementType::kUInt64 ? ElementType::kAgentId
                                                    : ElementType::kNone;
    }
    out_->push_back(std::move(d));
  }

 private:
  std::vector<FieldDescription>* out_;
};

}  // namespace detail

// The description of type T, from TypeTraits<T>.
template <class T>
TypeDescription Describe() {
  using Traits = TypeTraits<T>;
  TypeDescription d;
  d.qualified_name = Traits::kName;
  d.id = detail::IdOf<T>();
  d.version = Traits::kVersion;
  if constexpr (!std::is_void_v<typename Traits::Base>) {
    d.base = detail::IdOf<typename Traits::Base>();
  }
  if constexpr (detail::HasTerm<T>::value) {
    d.term = Traits::kTerm;
  }
  if constexpr (detail::HasDoc<T>::value) {
    d.doc = Traits::kDoc;
  }
  detail::Describer describer(&d.fields);
  Traits::Visit(describer);
  return d;
}

// The fields of type T alone, for example as the attributes of a relation.
template <class T>
std::vector<FieldDescription> DescribeFields() {
  return Describe<T>().fields;
}

}  // namespace abmio
