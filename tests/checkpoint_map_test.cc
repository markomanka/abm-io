// SPDX-License-Identifier: Apache-2.0
// Maps in checkpoints (#86): a map comes back with every entry, is written in
// the order of its keys whatever order a hash table keeps, and a file whose
// keys do not increase, or whose keys or values have another type than the
// model's, is refused with the field named.
#include <gtest/gtest.h>
#include <hdf5.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/schema.h"
#include "abmio/visit.h"

namespace ckpt_map {

// A simulator's own identifier and vector, as BioDynaMo's AgentUid and Real3.
struct Uid {
  uint32_t index = 0;
  uint32_t reused = 0;
  bool operator==(const Uid& o) const {
    return index == o.index && reused == o.reused;
  }
};
struct UidHash {
  std::size_t operator()(const Uid& u) const {
    return std::hash<uint64_t>()((uint64_t{u.reused} << 32) | u.index);
  }
};
struct Vec3 {
  double x[3] = {0, 0, 0};
  bool operator==(const Vec3& o) const {
    return x[0] == o.x[0] && x[1] == o.x[1] && x[2] == o.x[2];
  }
};

// Like BioDynaMo's NeuronSoma, whose daughters_coord_ is such a map.
template <class Rate>
struct SomaOf {
  uint64_t uid = 0;
  std::unordered_map<Uid, Vec3, UidHash> daughters;
  std::map<Rate, float> rates;
};
using Soma = SomaOf<int32_t>;

}  // namespace ckpt_map

namespace abmio {

template <>
struct FieldTraits<ckpt_map::Uid> {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = uint64_t;
  static constexpr bool kReference = true;
  static uint64_t Load(const ckpt_map::Uid& u) {
    return (uint64_t{u.reused} << 32) | u.index;
  }
  static void Store(ckpt_map::Uid& u, uint64_t id) {
    u.index = static_cast<uint32_t>(id);
    u.reused = static_cast<uint32_t>(id >> 32);
  }
};
template <>
struct FieldTraits<ckpt_map::Vec3> {
  static constexpr Kind kKind = Kind::kArray;
  using Element = double;
  static constexpr uint32_t kCount = 3;
  static double& At(ckpt_map::Vec3& v, std::size_t i) { return v.x[i]; }
};
template <class Rate>
struct TypeTraits<ckpt_map::SomaOf<Rate>> {
  static constexpr const char* kName = "ckpt_map::Soma";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid"), &ckpt_map::SomaOf<Rate>::uid);
    v(Field("daughters").Unit("um"), &ckpt_map::SomaOf<Rate>::daughters);
    v(Field("rates").Roles(Role::kCheckpoint), &ckpt_map::SomaOf<Rate>::rates);
  }
};

namespace {

constexpr const char* kTable = "agents/ckpt_map.Soma";

std::string Path(const std::string& name) {
  return ::testing::TempDir() + "abmio_map_" + name + ".h5";
}

void Write(const std::string& path, std::vector<ckpt_map::Soma>& all,
           uint64_t chunk_rows = 2) {
  std::string why;
  CheckpointWriter writer;
  CheckpointOptions options;
  options.chunk_rows = chunk_rows;
  ASSERT_EQ(writer.Open(path, options, &why), Status::kOk) << why;
  ASSERT_EQ(writer.WriteTable<ckpt_map::Soma>(
                kTable, all.size(),
                [&all](uint64_t i) -> ckpt_map::Soma& { return all[i]; }, &why),
            Status::kOk)
      << why;
  ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
}

template <class T>
Status Read(const std::string& path, std::vector<T>* out, std::string* why) {
  CheckpointReader reader;
  CheckpointOptions options;
  options.chunk_rows = 2;
  Status s = reader.Open(path, options, why);
  uint64_t rows = 0;
  if (s == Status::kOk) {
    s = reader.Rows<T>(kTable, &rows, why);
  }
  if (s == Status::kOk) {
    out->resize(rows);
    s = reader.ReadTable<T>(
        kTable, rows, [out](uint64_t i) -> T& { return (*out)[i]; }, why);
  }
  return s;
}

// Five somas, one with empty maps, over three blocks of two.
std::vector<ckpt_map::Soma> Some() {
  std::vector<ckpt_map::Soma> v(5);
  for (uint32_t i = 0; i < v.size(); ++i) {
    v[i].uid = 100 + i;
    if (i == 2) {
      continue;
    }
    for (uint32_t d = 0; d < i + 1; ++d) {
      ckpt_map::Vec3 at;
      at.x[0] = i + 0.5 * d;
      at.x[1] = -1.0 * d;
      at.x[2] = 1e-3 * i;
      v[i].daughters[ckpt_map::Uid{40 - 3 * d, i}] = at;
      v[i].rates[static_cast<int32_t>(7 - 5 * static_cast<int32_t>(d))] =
          0.25f * d;
    }
  }
  return v;
}

std::vector<char> Bytes(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<char>(std::istreambuf_iterator<char>(in),
                           std::istreambuf_iterator<char>());
}

TEST(CheckpointMaps, DescribedWithKeysAndValues) {
  const TypeDescription d = Describe<ckpt_map::Soma>();
  ASSERT_EQ(d.fields.size(), 3u);
  EXPECT_EQ(d.fields[1].kind, Kind::kMap);
  EXPECT_EQ(d.fields[1].key, ElementType::kAgentId);
  EXPECT_EQ(d.fields[1].element, ElementType::kFloat64);
  EXPECT_EQ(d.fields[1].count, 3u);
  EXPECT_EQ(d.fields[2].key, ElementType::kInt32);
  EXPECT_EQ(d.fields[2].element, ElementType::kFloat32);
  EXPECT_EQ(d.fields[2].count, 1u);
  Schema schema;
  schema.types.push_back(d);
  std::string why;
  EXPECT_EQ(Validate(schema, &why), Status::kOk) << why;
  const std::string json = ToJson(schema);
  EXPECT_NE(json.find("\"kind\":\"map\""), std::string::npos) << json;
  EXPECT_NE(json.find("\"key\":\"agent id\""), std::string::npos) << json;
  // Only fixed-size fields are sent as elements; maps take the other path.
  EXPECT_EQ(ElementSizes<ckpt_map::Soma>(Role::kExchange),
            std::vector<uint32_t>{8});
}

TEST(CheckpointMaps, ValidateRefusesMalformedMaps) {
  Schema schema;
  schema.types.push_back(Describe<ckpt_map::Soma>());
  std::string why;
  Schema float_keys = schema;
  float_keys.types[0].fields[2].key = ElementType::kFloat64;
  EXPECT_EQ(Validate(float_keys, &why), Status::kBadSchema);
  EXPECT_NE(why.find("integers or agent identifiers"), std::string::npos)
      << why;
  Schema no_count = schema;
  no_count.types[0].fields[2].count = 0;
  EXPECT_EQ(Validate(no_count, &why), Status::kBadSchema);
  Schema keyed_scalar = schema;
  keyed_scalar.types[0].fields[0].key = ElementType::kInt32;
  EXPECT_EQ(Validate(keyed_scalar, &why), Status::kBadSchema);
  EXPECT_NE(why.find("only a map has keys"), std::string::npos) << why;
}

TEST(CheckpointMaps, EntriesComeBack) {
  auto all = Some();
  const std::string path = Path("roundtrip");
  Write(path, all);
  std::vector<ckpt_map::Soma> back;
  std::string why;
  ASSERT_EQ(Read(path, &back, &why), Status::kOk) << why;
  ASSERT_EQ(back.size(), all.size());
  for (std::size_t i = 0; i < all.size(); ++i) {
    EXPECT_EQ(back[i].uid, all[i].uid);
    EXPECT_EQ(back[i].daughters, all[i].daughters) << i;
    EXPECT_EQ(back[i].rates, all[i].rates) << i;
  }
}

TEST(CheckpointMaps, ReadingReplacesWhatAMapHeld) {
  auto all = Some();
  const std::string path = Path("replace");
  Write(path, all);
  std::vector<ckpt_map::Soma> back(all.size());
  for (auto& soma : back) {
    soma.daughters[ckpt_map::Uid{999, 9}] = ckpt_map::Vec3();
    soma.rates[-100] = 1.0f;
  }
  std::string why;
  ASSERT_EQ(Read(path, &back, &why), Status::kOk) << why;
  for (std::size_t i = 0; i < all.size(); ++i) {
    EXPECT_EQ(back[i].daughters, all[i].daughters) << i;
    EXPECT_EQ(back[i].rates, all[i].rates) << i;
  }
}

using Daughters =
    std::unordered_map<ckpt_map::Uid, ckpt_map::Vec3, ckpt_map::UidHash>;

// The same entries in a table of `buckets` buckets, inserted forwards or
// backwards.
Daughters Rebuilt(const Daughters& from, std::size_t buckets, bool backwards) {
  std::vector<std::pair<ckpt_map::Uid, ckpt_map::Vec3>> entries(from.begin(),
                                                                from.end());
  if (backwards) {
    entries.assign(entries.rbegin(), entries.rend());
  }
  Daughters to;
  to.rehash(buckets);
  to.insert(entries.begin(), entries.end());
  return to;
}

std::vector<uint32_t> Order(const Daughters& d) {
  std::vector<uint32_t> order;
  for (const auto& entry : d) {
    order.push_back(entry.first.index);
  }
  return order;
}

TEST(CheckpointMaps, AHashTablesOrderDoesNotReachTheFile) {
  auto all = Some();
  // Find a table size and insertion order that visit the largest map's
  // entries in another order: without one, the test would show nothing.
  std::size_t buckets = 0;
  bool backwards = false;
  for (std::size_t b : {1, 2, 3, 5, 7, 11, 13, 17, 97, 997}) {
    for (bool back : {false, true}) {
      if (buckets == 0 && Order(Rebuilt(all[4].daughters, b, back)) !=
                              Order(all[4].daughters)) {
        buckets = b;
        backwards = back;
      }
    }
  }
  ASSERT_NE(buckets, 0u) << "no table visits the entries in another order";
  auto shuffled = all;
  for (auto& soma : shuffled) {
    soma.daughters = Rebuilt(soma.daughters, buckets, backwards);
  }
  const std::string a = Path("order_a");
  const std::string b = Path("order_b");
  Write(a, all);
  Write(b, shuffled);
  EXPECT_EQ(Bytes(a), Bytes(b));
}

TEST(CheckpointMaps, KeysThatDoNotIncreaseAreRefused) {
  auto all = Some();
  const std::string path = Path("damaged");
  Write(path, all);
  hid_t file = H5Fopen(path.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
  ASSERT_GE(file, 0);
  const std::string name = std::string(kTable) + "/rates/keys";
  hid_t set = H5Dopen2(file, name.c_str(), H5P_DEFAULT);
  ASSERT_GE(set, 0);
  hid_t space = H5Dget_space(set);
  const hssize_t n = H5Sget_simple_extent_npoints(space);
  H5Sclose(space);
  ASSERT_GT(n, 2);
  std::vector<int32_t> keys(static_cast<std::size_t>(n));
  ASSERT_GE(H5Dread(set, H5T_NATIVE_INT32, H5S_ALL, H5S_ALL, H5P_DEFAULT,
                    keys.data()),
            0);
  // The first soma has one entry and the second two: make those two equal.
  keys[2] = keys[1];
  EXPECT_GE(H5Dwrite(set, H5T_NATIVE_INT32, H5S_ALL, H5S_ALL, H5P_DEFAULT,
                     keys.data()),
            0);
  H5Dclose(set);
  H5Fclose(file);
  std::vector<ckpt_map::Soma> back;
  std::string why;
  EXPECT_EQ(Read(path, &back, &why), Status::kCorrupt);
  EXPECT_NE(why.find("field rates has keys that do not increase, at row 1"),
            std::string::npos)
      << why;
}

TEST(CheckpointMaps, KeysOfAnotherTypeStopTheResume) {
  auto all = Some();
  const std::string path = Path("wider");
  Write(path, all);
  std::vector<ckpt_map::SomaOf<int64_t>> wider;
  std::string why;
  EXPECT_EQ(Read(path, &wider, &why), Status::kBadSchema);
  EXPECT_NE(why.find("field rates has keys of int32"), std::string::npos)
      << why;
  EXPECT_NE(why.find("int64 in the model"), std::string::npos) << why;
}

}  // namespace
}  // namespace abmio
