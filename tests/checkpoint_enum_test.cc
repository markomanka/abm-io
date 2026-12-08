// SPDX-License-Identifier: Apache-2.0
// Enumerations in checkpoints: values come back, a changed enumeration stops
// the resume with the field named, and a value that is not an enumerator is
// refused rather than made into an invalid one.
#include <gtest/gtest.h>
#include <hdf5.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/schema.h"

namespace ckpt_enum {

enum class Mode : uint8_t { kConstant, kPulsed, kOff };
// The same enumeration after a change to its source: reordered, renamed.
enum class ModeReordered : uint8_t { kPulsed, kConstant, kOff };
enum class ModeRenamed : uint8_t { kConstant, kPulse, kOff };

template <class M>
struct SecretorOf {
  uint64_t uid = 0;
  M mode{};
};
using Secretor = SecretorOf<Mode>;

}  // namespace ckpt_enum

namespace abmio {

template <>
struct EnumTraits<ckpt_enum::Mode> {
  static constexpr std::array<Enumerator, 3> kEnumerators = {
      {{"kConstant", 0}, {"kPulsed", 1}, {"kOff", 2}}};
};
template <>
struct EnumTraits<ckpt_enum::ModeReordered> {
  static constexpr std::array<Enumerator, 3> kEnumerators = {
      {{"kPulsed", 0}, {"kConstant", 1}, {"kOff", 2}}};
};
template <>
struct EnumTraits<ckpt_enum::ModeRenamed> {
  static constexpr std::array<Enumerator, 3> kEnumerators = {
      {{"kConstant", 0}, {"kPulse", 1}, {"kOff", 2}}};
};
template <class M>
struct TypeTraits<ckpt_enum::SecretorOf<M>> {
  static constexpr const char* kName = "ckpt_enum::Secretor";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid"), &ckpt_enum::SecretorOf<M>::uid);
    v(Field("mode"), &ckpt_enum::SecretorOf<M>::mode);
  }
};

namespace {

constexpr const char* kTable = "agents/ckpt_enum.Secretor";

std::string Path(const std::string& name) {
  return ::testing::TempDir() + "abmio_enum_" + name + ".h5";
}

void Write(const std::string& path, std::vector<ckpt_enum::Secretor>& all) {
  std::string why;
  CheckpointWriter writer;
  ASSERT_EQ(writer.Open(path, {}, &why), Status::kOk) << why;
  ASSERT_EQ(
      writer.WriteTable<ckpt_enum::Secretor>(
          kTable, all.size(),
          [&all](uint64_t i) -> ckpt_enum::Secretor& { return all[i]; }, &why),
      Status::kOk)
      << why;
  ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
}

template <class T>
Status Read(const std::string& path, std::vector<T>* out, std::string* why) {
  CheckpointReader reader;
  Status s = reader.Open(path, {}, why);
  uint64_t rows = 0;
  if (s == Status::kOk) {
    s = reader.Rows<T>(kTable, &rows, why);
  }
  if (s == Status::kOk) {
    out->assign(rows, T());
    s = reader.ReadTable<T>(
        kTable, rows, [out](uint64_t i) -> T& { return (*out)[i]; }, why);
  }
  return s;
}

std::vector<ckpt_enum::Secretor> Some() {
  std::vector<ckpt_enum::Secretor> v(5);
  for (uint64_t i = 0; i < v.size(); ++i) {
    v[i].uid = 100 + i;
    v[i].mode = static_cast<ckpt_enum::Mode>(i % 3);
  }
  return v;
}

TEST(CheckpointEnumerations, ValuesComeBack) {
  auto all = Some();
  const std::string path = Path("roundtrip");
  Write(path, all);
  std::vector<ckpt_enum::Secretor> back;
  std::string why;
  ASSERT_EQ(Read(path, &back, &why), Status::kOk) << why;
  ASSERT_EQ(back.size(), all.size());
  for (std::size_t i = 0; i < all.size(); ++i) {
    EXPECT_EQ(back[i].uid, all[i].uid);
    EXPECT_EQ(back[i].mode, all[i].mode) << i;
  }
}

TEST(CheckpointEnumerations, AChangedEnumerationStopsTheResume) {
  auto all = Some();
  const std::string path = Path("changed");
  Write(path, all);
  std::string why;
  std::vector<ckpt_enum::SecretorOf<ckpt_enum::ModeReordered>> reordered;
  EXPECT_EQ(Read(path, &reordered, &why), Status::kBadSchema);
  EXPECT_NE(why.find("mode has enumerators kConstant:0,kPulsed:1,kOff:2 in "
                     "the file and kPulsed:0,kConstant:1,kOff:2 in the model"),
            std::string::npos)
      << why;
  std::vector<ckpt_enum::SecretorOf<ckpt_enum::ModeRenamed>> renamed;
  EXPECT_EQ(Read(path, &renamed, &why), Status::kBadSchema);
  EXPECT_NE(why.find("kPulse:1"), std::string::npos) << why;
}

TEST(CheckpointEnumerations, AValueThatIsNoEnumeratorIsRefused) {
  auto all = Some();
  const std::string path = Path("damaged");
  Write(path, all);
  hid_t file = H5Fopen(path.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
  ASSERT_GE(file, 0);
  const std::string name = std::string(kTable) + "/mode";
  hid_t set = H5Dopen2(file, name.c_str(), H5P_DEFAULT);
  ASSERT_GE(set, 0);
  const uint8_t damaged[5] = {0, 1, 9, 0, 1};
  EXPECT_GE(
      H5Dwrite(set, H5T_NATIVE_UINT8, H5S_ALL, H5S_ALL, H5P_DEFAULT, damaged),
      0);
  H5Dclose(set);
  H5Fclose(file);
  std::vector<ckpt_enum::Secretor> back;
  std::string why;
  EXPECT_NE(Read(path, &back, &why), Status::kOk);
  EXPECT_NE(why.find("mode: 9 is not one of its enumerators"),
            std::string::npos)
      << why;
}

}  // namespace
}  // namespace abmio
