// SPDX-License-Identifier: Apache-2.0
// A std::vector of a simulator's own scalar type, declared with FieldTraits,
// in a checkpoint: a list of pointers to agents, stored as their identifiers,
// as BioDynaMo's NeuronSoma holds its daughters, and a list of scalars stored
// converted.
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/schema.h"

namespace ckpt_decl {

struct Uid {
  uint32_t index = UINT32_MAX;  // the null identifier is all ones
  uint32_t reused = UINT32_MAX;
};

struct Pointer {
  Uid uid;
  bool operator==(const Pointer& o) const {
    return uid.index == o.uid.index && uid.reused == o.uid.reused;
  }
};

struct Level {  // stored converted: a double in a struct, stored as a float
  double value = 0;
  bool operator==(const Level& o) const { return value == o.value; }
};

struct Soma {
  uint64_t id = 0;
  std::vector<Pointer> daughters;
  std::vector<Level> levels;
};

}  // namespace ckpt_decl

namespace abmio {

template <>
struct FieldTraits<ckpt_decl::Pointer> {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = uint64_t;
  static constexpr bool kReference = true;
  static uint64_t Load(const ckpt_decl::Pointer& p) {
    return (uint64_t{p.uid.reused} << 32) | p.uid.index;
  }
  static void Store(ckpt_decl::Pointer& p, uint64_t id) {
    p.uid.index = static_cast<uint32_t>(id);
    p.uid.reused = static_cast<uint32_t>(id >> 32);
  }
};

template <>
struct FieldTraits<ckpt_decl::Level> {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = float;
  static float Load(const ckpt_decl::Level& l) {
    return static_cast<float>(l.value);
  }
  static void Store(ckpt_decl::Level& l, float v) { l.value = v; }
};

template <>
struct TypeTraits<ckpt_decl::Soma> {
  static constexpr const char* kName = "ckpt_decl::Soma";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("id"), &ckpt_decl::Soma::id);
    v(Field("daughters"), &ckpt_decl::Soma::daughters);
    v(Field("levels"), &ckpt_decl::Soma::levels);
  }
};

namespace {

TEST(CheckpointDeclaredVectors, DescribedAsVectorsOfTheirStoredElements) {
  const TypeDescription d = Describe<ckpt_decl::Soma>();
  ASSERT_EQ(d.fields.size(), 3u);
  EXPECT_EQ(d.fields[1].kind, Kind::kVector);
  EXPECT_EQ(d.fields[1].element, ElementType::kAgentId);
  EXPECT_EQ(d.fields[2].kind, Kind::kVector);
  EXPECT_EQ(d.fields[2].element, ElementType::kFloat32);
  Schema s;
  s.types = {d};
  std::string why;
  EXPECT_EQ(Validate(s, &why), Status::kOk) << why;
}

TEST(CheckpointDeclaredVectors, ComeBackThroughLoadAndStore) {
  // Five somas over three blocks of two; one has empty lists, one a null
  // daughter.
  std::vector<ckpt_decl::Soma> all(5);
  for (uint32_t i = 0; i < all.size(); ++i) {
    all[i].id = 100 + i;
    if (i == 2) {
      continue;
    }
    for (uint32_t d = 0; d < i + 1; ++d) {
      all[i].daughters.push_back({{10 * i + d, d}});
      all[i].levels.push_back({0.25 * d + i});
    }
  }
  all[3].daughters[1] = ckpt_decl::Pointer{};
  const std::vector<ckpt_decl::Soma> before = all;

  const std::string path = ::testing::TempDir() + "abmio_declared_vectors.h5";
  std::string why;
  {
    CheckpointWriter writer;
    CheckpointOptions options;
    options.chunk_rows = 2;
    ASSERT_EQ(writer.Open(path, options, &why), Status::kOk) << why;
    ASSERT_EQ(
        writer.WriteTable<ckpt_decl::Soma>(
            "agents/s", all.size(),
            [&all](uint64_t i) -> ckpt_decl::Soma& { return all[i]; }, &why),
        Status::kOk)
        << why;
    ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
  }
  for (std::size_t i = 0; i < all.size(); ++i) {  // writing changed nothing
    EXPECT_EQ(all[i].daughters, before[i].daughters);
    EXPECT_EQ(all[i].levels, before[i].levels);
  }

  // What the lists held before reading is replaced.
  std::vector<ckpt_decl::Soma> back(all.size());
  back[0].daughters.resize(7);
  back[2].levels.resize(3);
  CheckpointReader reader;
  CheckpointOptions options;
  options.chunk_rows = 2;
  ASSERT_EQ(reader.Open(path, options, &why), Status::kOk) << why;
  ASSERT_EQ(
      reader.ReadTable<ckpt_decl::Soma>(
          "agents/s", back.size(),
          [&back](uint64_t i) -> ckpt_decl::Soma& { return back[i]; }, &why),
      Status::kOk)
      << why;
  for (std::size_t i = 0; i < all.size(); ++i) {
    EXPECT_EQ(back[i].id, all[i].id);
    EXPECT_EQ(back[i].daughters, all[i].daughters) << "soma " << i;
    EXPECT_EQ(back[i].levels, all[i].levels) << "soma " << i;
  }
}

}  // namespace
}  // namespace abmio
