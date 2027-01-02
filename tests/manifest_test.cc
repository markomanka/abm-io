// SPDX-License-Identifier: Apache-2.0
// The manifest and the pointer: what is written reads back, and the parsers
// accept their fixed shape and nothing else.
#include <gtest/gtest.h>

#include <cmath>
#include <locale>
#include <string>
#include <vector>

#include "abmio/manifest.h"

namespace abmio {
namespace {

Status Parse(const std::string& text, Manifest* m, std::string* why) {
  return ParseManifest(text.data(), text.size(), m, why);
}

TEST(Manifest, WhatIsWrittenReadsBack) {
  Manifest m;
  m.checkpoint = "step-000123";
  m.sequence = 41;
  m.step = 4100;
  m.time = 0.1 + 0.2;  // not a short decimal
  m.time_unit = "min";
  m.parts = {{"part-00000.h5", 4096},
             {"part-00001.h5", 0},
             {"part-00002.h5", UINT64_MAX}};
  const std::string text = ToJson(m);
  Manifest back;
  std::string why;
  ASSERT_EQ(Parse(text, &back, &why), Status::kOk) << why << "\n" << text;
  EXPECT_TRUE(back == m);
  EXPECT_EQ(ToJson(back), text) << "the same manifest gives the same text";

  Manifest empty;
  empty.checkpoint = "first";
  empty.sequence = 1;
  ASSERT_EQ(Parse(ToJson(empty), &back, &why), Status::kOk) << why;
  EXPECT_TRUE(back == empty);
}

TEST(Manifest, KeysMayComeInAnyOrderWithAnySpacing) {
  Manifest m;
  std::string why;
  ASSERT_EQ(Parse("\n{ \"parts\" : [ { \"bytes\":7 ,\"name\":\"p.h5\" } ] ,"
                  "\t\"time\" :-1.5E+2,\"sequence\":3,\"time_unit\":\"\","
                  "\"step\":0,\"checkpoint\":\"c\",\"abmio_manifest\":2 }\n",
                  &m, &why),
            Status::kOk)
      << why;
  EXPECT_EQ(m.checkpoint, "c");
  EXPECT_EQ(m.sequence, 3u);
  EXPECT_EQ(m.time, -150);
  ASSERT_EQ(m.parts.size(), 1u);
  EXPECT_EQ(m.parts[0].bytes, 7u);
}

const char* const kGood =
    "{\"abmio_manifest\": 2, \"checkpoint\": \"c\", \"sequence\": 1, "
    "\"step\": 2, \"time\": 0.5, \"time_unit\": \"min\", "
    "\"parts\": [{\"name\": \"p\", \"bytes\": 1}]}";

// kGood with one piece replaced, so that each refusal is for that piece alone.
std::string With(const std::string& piece, const std::string& other) {
  std::string text = kGood;
  const std::size_t at = text.find(piece);
  EXPECT_NE(at, std::string::npos) << piece;
  return text.replace(at, piece.size(), other);
}

TEST(Manifest, AnythingElseIsRefused) {
  Manifest m;
  std::string why;
  ASSERT_EQ(Parse(kGood, &m, &why), Status::kOk) << why;
  std::vector<std::string> bad = {
      "",
      "{}",
      "[]",
      std::string(kGood) + " trailing",
      With("\"abmio_manifest\": 2, ", ""),
      With("\"abmio_manifest\": 2", "\"abmio_manifest\": 0"),
      With("\"abmio_manifest\": 2, ",
           "\"abmio_manifest\": 2, \"abmio_manifest\": 2, "),
      With("\"checkpoint\": \"c\", ", ""),
      With("\"sequence\": 1, ", ""),
      With("\"sequence\": 1", "\"sequence\": 0"),
      With("\"sequence\": 1", "\"sequence\": \"1\""),
      With("\"step\": 2, ", ""),
      With("\"step\": 2", "\"step\": 2.5"),
      With("\"time\": 0.5, ", ""),
      With("\"time_unit\": \"min\", ", ""),
      With("\"min\"", "\"" + std::string(65, 'm') + "\""),
      With(", \"parts\": [{\"name\": \"p\", \"bytes\": 1}]", ""),
      With("\"step\": 2", "\"step\": 2, \"extra\": 1"),
      With("\"c\"", "\"../etc\""),
      With("\"c\"", "\"latest\""),
      With("\"p\"", "\"/abs.h5\""),
      With("\"p\"", "\"a\\\"b\""),
      With(", \"bytes\": 1", ""),
      With("{\"name\"", ",{\"name\""),
      With("1}]", "1}, {\"name\": \"p\", \"bytes\": 2}]"),
  };
  for (const char* n :
       {"-1", "1.5", "01", "00", "09", "18446744073709551616"}) {
    bad.push_back(With("\"bytes\": 1", std::string("\"bytes\": ") + n));
  }
  for (const char* n : {"nan", "inf", "-", "+1", ".5", "1.", "01", "1e", "1e+",
                        "0x1", "1,5", "1e999", "1e-310", "\"1\""}) {
    bad.push_back(With("0.5", n));
  }
  bad.push_back(With("0.5", std::string(100, '1')));
  for (const std::string& text : bad) {
    why.clear();
    EXPECT_EQ(Parse(text, &m, &why), Status::kCorrupt) << text;
    EXPECT_FALSE(why.empty()) << text;
  }
}

TEST(Manifest, AnotherFormatIsRefusedWithItsVersion) {
  Manifest m;
  std::string why;
  EXPECT_EQ(Parse(With("manifest\": 2", "manifest\": 3"), &m, &why),
            Status::kBadHeader);
  EXPECT_NE(why.find("format 3"), std::string::npos) << why;
  // As written by 0.3 to 0.5.2.
  EXPECT_EQ(
      Parse("{\"abmio_manifest\": 1, \"checkpoint\": \"c\", \"parts\": []}", &m,
            &why),
      Status::kBadHeader);
  EXPECT_NE(why.find("no sequence number"), std::string::npos) << why;
}

TEST(Manifest, TimesComeBackToTheBitOrAreNotAccepted) {
  for (double t : {0.0, 0.1, -1.0 / 3, 1e300, 2.2250738585072014e-308,
                   123456789.123456789}) {
    Manifest m, back;
    m.checkpoint = "c";
    m.sequence = 1;
    m.time = t;
    std::string why;
    ASSERT_TRUE(IsManifestTime(t, ""));
    ASSERT_EQ(Parse(ToJson(m), &back, &why), Status::kOk) << why << ToJson(m);
    EXPECT_EQ(back.time, t);
  }
  EXPECT_FALSE(IsManifestTime(std::nan(""), "min"));
  EXPECT_FALSE(IsManifestTime(HUGE_VAL, "min"));
  EXPECT_FALSE(IsManifestTime(1e-310, "min"));
  EXPECT_FALSE(IsManifestTime(1, "\xc2\xb5s"));
}

// A program run in Italian or German may write 0,5 for 0.5 by default.
TEST(Manifest, TheProgramsLanguageDoesNotChangeTheText) {
  struct Comma : std::numpunct<char> {
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
  };
  Manifest m, back;
  std::string why;
  ASSERT_EQ(Parse(With("0.5", "12345.5"), &m, &why), Status::kOk) << why;
  const std::string text = ToJson(m);
  const std::locale before =
      std::locale::global(std::locale(std::locale::classic(), new Comma));
  EXPECT_EQ(ToJson(m), text);
  EXPECT_EQ(Parse(text, &back, &why), Status::kOk) << why;
  std::locale::global(before);
  EXPECT_TRUE(back == m);
}

TEST(Manifest, NamesCannotLeaveTheirDirectory) {
  for (const char* good :
       {"step-1", "part-00000.h5", "a", "A_b.c-9", "z-Z.09"}) {
    EXPECT_TRUE(IsCheckpointName(good)) << good;
  }
  for (const char* bad : {"", ".", "..", ".hidden", "a/b", "a\\b", "latest",
                          "x.tmp", "spa ce", "\xc3\xa9"}) {
    EXPECT_FALSE(IsCheckpointName(bad)) << bad;
  }
  EXPECT_FALSE(IsCheckpointName(std::string(129, 'a')));
  EXPECT_TRUE(IsCheckpointName(std::string(128, 'a')));
}

TEST(Pointer, WhatIsWrittenReadsBackAndNothingElse) {
  const Pointer pointer{"step-7", 12};
  const std::string text = ToJson(pointer);
  Pointer back;
  std::string why;
  ASSERT_EQ(ParsePointer(text.data(), text.size(), &back, &why), Status::kOk)
      << why;
  EXPECT_TRUE(back == pointer);
  const std::string open = "{\"abmio_pointer\": 2, ";
  for (const std::string& bad :
       {open + "\"sequence\": 1}", open + "\"checkpoint\": \"a\"}",
        open + "\"checkpoint\": \"..\", \"sequence\": 1}",
        open + "\"checkpoint\": \"a\", \"sequence\": 0}",
        open + "\"checkpoint\": \"a\", \"sequence\": 1, \"b\": 1}",
        open + "\"checkpoint\": \"a\", \"sequence\": 1",
        std::string("{\"checkpoint\": \"a\", \"sequence\": 1}")}) {
    EXPECT_EQ(ParsePointer(bad.data(), bad.size(), &back, &why),
              Status::kCorrupt)
        << bad;
  }
  for (const char* version : {"1", "9"}) {
    const std::string other = std::string("{\"abmio_pointer\": ") + version +
                              ", \"checkpoint\": \"a\"}";
    EXPECT_EQ(ParsePointer(other.data(), other.size(), &back, &why),
              Status::kBadHeader);
  }
}

}  // namespace
}  // namespace abmio
