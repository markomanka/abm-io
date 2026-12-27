// SPDX-License-Identifier: Apache-2.0
// Compiles abm-gen's output for the miniature BioDynaMo and checks that the
// descriptions are valid and drive the data visitors, private members included.
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include "abmio/visit.h"
#include "generated.h"

namespace abmio {
namespace {

struct Names {
  std::vector<std::string> names;
  template <class M>
  void operator()(const Field& f, M&) {
    names.emplace_back(f.name);
  }
};

struct Recorder {
  std::vector<uint32_t> sizes;
  template <class T>
  void operator()(T& x) {
    sizes.push_back(static_cast<uint32_t>(sizeof(T)));
    x = static_cast<T>(sizes.size());
  }
};

TEST(Generated, TheDescriptionsFormAValidSchema) {
  Schema s;
  s.types = {Describe<bdm::Agent>(), Describe<bdm::Cell>(),
             Describe<bdm::Behavior>(), Describe<bdm::GrowthDivision>(),
             Describe<model::MyCell>()};
  std::string why;
  EXPECT_EQ(Validate(s, &why), Status::kOk) << why;
  EXPECT_EQ(s.Find(TypeIdOf("model::MyCell"))->base, TypeIdOf("bdm::Cell"));
  EXPECT_EQ(s.Find(TypeIdOf("bdm::Cell"))->version, 4u);
}

TEST(Generated, SimulatorTypesAreDescribed) {
  const TypeDescription agent = Describe<bdm::Agent>();
  ASSERT_EQ(agent.fields.size(),
            3u);  // the lock and the static flag are transient
  EXPECT_EQ(agent.fields[0].element, ElementType::kAgentId);
  EXPECT_EQ(agent.fields[2].kind, Kind::kPolymorphicList);
  const TypeDescription cell = Describe<bdm::Cell>();
  EXPECT_EQ(cell.fields[0].kind, Kind::kArray);
  EXPECT_EQ(cell.fields[0].count, 3u);
  EXPECT_EQ(cell.fields[0].unit, "um");
  EXPECT_EQ(cell.fields[0].doc, "");
  EXPECT_EQ(cell.fields[2].name, "volume");
  EXPECT_EQ(cell.fields[2].doc,
            "The cell's volume, kept equal to that of a \"sphere\" of its "
            "diameter: π d³ / 6.");
  EXPECT_EQ(cell.fields[3].element, ElementType::kAgentId);
  const TypeDescription mycell = Describe<model::MyCell>();
  ASSERT_EQ(mycell.fields.size(), 3u);
  EXPECT_EQ(mycell.fields[2].kind, Kind::kVector);
  EXPECT_EQ(mycell.fields[2].roles, Role::kCheckpoint | Role::kExport);
}

TEST(Generated, EnumerationsCarryTheirEnumeratorsFromTheHeader) {
  // A private enumeration nested in a class, with a narrow underlying type.
  const TypeDescription growth = Describe<bdm::GrowthDivision>();
  const FieldDescription& phase = growth.fields[2];
  EXPECT_EQ(phase.name, "phase");
  EXPECT_EQ(phase.kind, Kind::kScalar);
  EXPECT_EQ(phase.element, ElementType::kUInt8);
  const std::vector<std::pair<std::string, int64_t>> phases = {
      {"kGrowing", 0}, {"kDividing", 3}};
  EXPECT_EQ(phase.enumerators, phases);
  // An enumeration at namespace scope, reached through an alias, with a
  // negative enumerator and implicit values.
  const TypeDescription mycell = Describe<model::MyCell>();
  const FieldDescription& fate = mycell.fields[1];
  EXPECT_EQ(fate.name, "fate");
  const std::vector<std::pair<std::string, int64_t>> fates = {
      {"kStem", -1}, {"kProgenitor", 0}, {"kDifferentiated", 1}};
  EXPECT_EQ(fate.enumerators, fates);
}

TEST(Generated, VisitorsReachPrivateMembers) {
  model::MyCell c;
  Names n;
  VisitFields<model::MyCell>(n, c, Role::kExchange);
  const std::vector<std::string> expected = {
      "uid",    "box_idx", "behaviors", "position", "diameter",
      "volume", "mother",  "cell_type", "fate"};
  EXPECT_EQ(n.names, expected);  // concentrations has no exchange role
  Recorder r;
  VisitElements<model::MyCell>(r, c, Role::kExchange);
  EXPECT_EQ(r.sizes, ElementSizes<model::MyCell>(Role::kExchange));
}

TEST(Generated, TheBehaviourBaseListsEveryBehaviourFound) {
  // BioDynaMo's and the model's, in the order abm-gen found them.
  static_assert(std::is_same_v<TypeTraits<bdm::Behavior>::Subtypes,
                               std::tuple<bdm::GrowthDivision, model::Pulse>>);
  std::vector<std::unique_ptr<bdm::Behavior>> list;
  list.push_back(std::make_unique<model::Pulse>());
  list.push_back(std::make_unique<bdm::GrowthDivision>());
  std::vector<TypeId> ids;
  std::string why;
  ASSERT_TRUE(ForEachElement(
      list, [&ids](TypeId id, auto&) { ids.push_back(id); }, &why))
      << why;
  const std::vector<TypeId> expected = {TypeIdOf("model::Pulse"),
                                        TypeIdOf("bdm::GrowthDivision")};
  EXPECT_EQ(ids, expected);
  std::vector<std::unique_ptr<bdm::Behavior>> back;
  for (TypeId id : ids) {
    ASSERT_TRUE(AppendElement(back, id, [](auto&) {}, &why)) << why;
  }
  ASSERT_EQ(back.size(), 2u);
  EXPECT_NE(dynamic_cast<model::Pulse*>(back[0].get()), nullptr);
  EXPECT_NE(dynamic_cast<bdm::GrowthDivision*>(back[1].get()), nullptr);
}

}  // namespace
}  // namespace abmio
