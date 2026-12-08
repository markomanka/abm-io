// SPDX-License-Identifier: Apache-2.0
// Members of enumeration type: described as their underlying integer with
// their enumerators, which Validate() checks and the schema's JSON carries.
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>

#include "abmio/schema.h"

namespace enum_test {

enum class Mode : uint8_t { kConstant = 0, kPulsed = 1, kOff = 7 };
enum Method { kEuler, kRungeKutta };  // unscoped, as old code has them

struct Secretor {
  Mode mode = Mode::kConstant;
  Method method = kEuler;
};

}  // namespace enum_test

namespace abmio {

template <>
struct EnumTraits<enum_test::Mode> {
  static constexpr std::array<Enumerator, 3> kEnumerators = {
      {{"kConstant", 0}, {"kPulsed", 1}, {"kOff", 7}}};
};
template <>
struct EnumTraits<enum_test::Method> {
  static constexpr std::array<Enumerator, 2> kEnumerators = {
      {{"kEuler", 0}, {"kRungeKutta", 1}}};
};
template <>
struct TypeTraits<enum_test::Secretor> {
  static constexpr const char* kName = "enum_test::Secretor";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("mode"), &enum_test::Secretor::mode);
    v(Field("method"), &enum_test::Secretor::method);
  }
};

namespace {

TEST(Enumerations, AreDescribedAsTheirUnderlyingIntegerWithTheirNames) {
  const TypeDescription d = Describe<enum_test::Secretor>();
  ASSERT_EQ(d.fields.size(), 2u);
  EXPECT_EQ(d.fields[0].kind, Kind::kScalar);
  EXPECT_EQ(d.fields[0].element, ElementType::kUInt8);
  ASSERT_EQ(d.fields[0].enumerators.size(), 3u);
  EXPECT_EQ(d.fields[0].enumerators[2].first, "kOff");
  EXPECT_EQ(d.fields[0].enumerators[2].second, 7);
  EXPECT_EQ(d.fields[1].element,
            detail::ElementOf<std::underlying_type_t<enum_test::Method>>());
  EXPECT_EQ(d.fields[1].enumerators.size(), 2u);
}

TEST(Enumerations, ValidateAcceptsThemAndTheJsonCarriesThem) {
  Schema s;
  s.types.push_back(Describe<enum_test::Secretor>());
  std::string why;
  EXPECT_EQ(Validate(s, &why), Status::kOk) << why;
  EXPECT_NE(ToJson(s).find("\"enumerators\":[{\"name\":\"kConstant\","
                           "\"value\":0},{\"name\":\"kPulsed\",\"value\":1},"
                           "{\"name\":\"kOff\",\"value\":7}]"),
            std::string::npos)
      << ToJson(s);
}

TEST(Enumerations, ValidateRefusesEnumeratorsThatCannotBeRecorded) {
  struct Case {
    const char* what;
    void (*change)(FieldDescription*);
    const char* expected;
  };
  const Case cases[] = {
      {"on a float",
       [](FieldDescription* f) { f->element = ElementType::kFloat64; },
       "only an integer scalar"},
      {"on an array",
       [](FieldDescription* f) {
         f->kind = Kind::kArray;
         f->count = 2;
       },
       "only an integer scalar"},
      {"twice",
       [](FieldDescription* f) { f->enumerators[1].first = "kConstant"; },
       "kConstant appears twice"},
      {"unnamed", [](FieldDescription* f) { f->enumerators[0].first = ""; },
       "needs a name"},
      {"with a separator",
       [](FieldDescription* f) { f->enumerators[0].first = "k;Off"; },
       "needs a name"},
  };
  for (const Case& c : cases) {
    Schema s;
    s.types.push_back(Describe<enum_test::Secretor>());
    c.change(&s.types[0].fields[0]);
    std::string why;
    EXPECT_EQ(Validate(s, &why), Status::kBadSchema) << c.what;
    EXPECT_NE(why.find(c.expected), std::string::npos) << c.what << ": " << why;
  }
}

TEST(Enumerations, IsEnumeratorKnowsTheValues) {
  EXPECT_TRUE(detail::IsEnumerator<enum_test::Mode>(uint8_t{7}));
  EXPECT_FALSE(detail::IsEnumerator<enum_test::Mode>(uint8_t{2}));
}

}  // namespace
}  // namespace abmio
