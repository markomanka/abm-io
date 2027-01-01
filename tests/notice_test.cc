// SPDX-License-Identifier: Apache-2.0
// The messages abm-io gives (abmio/notice.h), and the one a writer has: that
// it deleted its own unfinished file (docs/SAVE-FAILURES.md). Files left by a
// disk that fails are in disk_failure_test.cc.
#include "abmio/notice.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/records.h"
#include "tell.h"

namespace abmio {
namespace {

using ::testing::internal::CaptureStderr;
using ::testing::internal::GetCapturedStderr;

std::string Directory() {
  std::string pattern = ::testing::TempDir() + "abmio_notice_XXXXXX";
  std::vector<char> buffer(pattern.begin(), pattern.end());
  buffer.push_back('\0');
  const char* made = ::mkdtemp(buffer.data());
  EXPECT_NE(made, nullptr);
  return made == nullptr ? pattern : std::string(made);
}

bool Exists(const std::string& path) {
  struct stat st = {};
  return ::stat(path.c_str(), &st) == 0;
}

// Options whose messages are kept in `log`.
CheckpointOptions Into(std::vector<Notice>* log) {
  CheckpointOptions options;
  options.notify = [log](const Notice& n) { log->push_back(n); };
  return options;
}

Status WriteOne(CheckpointWriter* writer, std::string* why) {
  SimulationRecord sim;
  return writer->WriteRecord(kSimulationRecord, sim, why);
}

TEST(Notice, GoesToTheFunctionGivenAndNowhereElse) {
  std::vector<Notice> log;
  CaptureStderr();
  Tell(Into(&log).notify, Notice::kWarning, "The folder /a cannot be read.");
  EXPECT_EQ(GetCapturedStderr(), "");
  ASSERT_EQ(log.size(), 1u);
  EXPECT_EQ(log[0].level, Notice::kWarning);
  EXPECT_EQ(log[0].text, "The folder /a cannot be read.");
}

TEST(Notice, WithoutAFunctionOnlyWarningsAndErrorsAreShown) {
  CaptureStderr();
  Tell(nullptr, Notice::kInfo, "One.");
  Tell(nullptr, Notice::kWarning, "Two.");
  Tell(nullptr, Notice::kError, "Three.");
  EXPECT_EQ(GetCapturedStderr(),
            "abm-io: warning: Two.\nabm-io: error: Three.\n");
}

TEST(Notice, AFunctionThatThrowsDoesNotStopTheRunOrLoseAWarning) {
  const Notify broken = [](const Notice&) {
    throw std::runtime_error("the log is full");
  };
  CaptureStderr();
  Tell(broken, Notice::kInfo, "One.");
  Tell(broken, Notice::kWarning, "Two.");
  EXPECT_EQ(GetCapturedStderr(), "abm-io: warning: Two.\n");
}

TEST(WriterNotice, AFinishedFileGivesNone) {
  const std::string path = Directory() + "/a.h5";
  std::vector<Notice> log;
  std::string why;
  {
    CheckpointWriter writer;
    ASSERT_EQ(writer.Open(path, Into(&log), &why), Status::kOk) << why;
    ASSERT_EQ(WriteOne(&writer, &why), Status::kOk) << why;
    ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
  }
  EXPECT_TRUE(Exists(path));
  EXPECT_TRUE(log.empty());
}

// Two simulations in one process, each with its own log; and one with none,
// which must not fall to either of them.
TEST(WriterNotice, EachWriterTellsItsOwnFunctionWhichFileItDeleted) {
  const std::string d = Directory();
  std::vector<Notice> first, second;
  std::string why;
  auto a = std::make_unique<CheckpointWriter>();
  auto b = std::make_unique<CheckpointWriter>();
  auto silent = std::make_unique<CheckpointWriter>();
  ASSERT_EQ(a->Open(d + "/a.h5", Into(&first), &why), Status::kOk) << why;
  ASSERT_EQ(b->Open(d + "/b.h5", Into(&second), &why), Status::kOk) << why;
  ASSERT_EQ(silent->Open(d + "/c.h5", {}, &why), Status::kOk) << why;
  ASSERT_EQ(WriteOne(a.get(), &why), Status::kOk) << why;
  ASSERT_TRUE(Exists(d + "/a.h5.tmp"));

  a.reset();
  ASSERT_EQ(first.size(), 1u);
  EXPECT_TRUE(second.empty());
  EXPECT_EQ(first[0].level, Notice::kInfo);
  EXPECT_NE(first[0].text.find(d + "/a.h5.tmp ("), std::string::npos)
      << first[0].text;
  EXPECT_NE(first[0].text.find(" bytes)"), std::string::npos) << first[0].text;
  EXPECT_FALSE(Exists(d + "/a.h5.tmp"));
  EXPECT_TRUE(Exists(d + "/b.h5.tmp")) << "another writer's file";

  CaptureStderr();
  silent.reset();
  EXPECT_EQ(GetCapturedStderr(), "") << "information, with nobody to tell";
  EXPECT_FALSE(Exists(d + "/c.h5.tmp"));

  b.reset();
  EXPECT_EQ(first.size(), 1u);
  EXPECT_EQ(second.size(), 1u);
}

TEST(WriterNotice, OpeningAgainAbandonsTheFileBefore) {
  const std::string d = Directory();
  std::vector<Notice> log;
  std::string why;
  CheckpointWriter writer;
  ASSERT_EQ(writer.Open(d + "/a.h5", Into(&log), &why), Status::kOk) << why;
  // The same name again, as a second try would, then another.
  ASSERT_EQ(writer.Open(d + "/a.h5", Into(&log), &why), Status::kOk) << why;
  ASSERT_EQ(writer.Open(d + "/b.h5", Into(&log), &why), Status::kOk) << why;
  EXPECT_EQ(log.size(), 2u);
  EXPECT_FALSE(Exists(d + "/a.h5.tmp"));
  ASSERT_EQ(WriteOne(&writer, &why), Status::kOk) << why;
  ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
  EXPECT_TRUE(Exists(d + "/b.h5"));
}

// The previous file of that name is a whole one, and stays.
TEST(WriterNotice, TheFileUnderTheFinalNameIsNeverDeleted) {
  const std::string path = Directory() + "/a.h5";
  std::string why;
  {
    CheckpointWriter writer;
    ASSERT_EQ(writer.Open(path, {}, &why), Status::kOk) << why;
    ASSERT_EQ(WriteOne(&writer, &why), Status::kOk) << why;
    ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
  }
  {
    CheckpointWriter writer;
    ASSERT_EQ(writer.Open(path, {}, &why), Status::kOk) << why;
  }
  EXPECT_FALSE(Exists(path + ".tmp"));
  CheckpointReader reader;
  EXPECT_EQ(reader.Open(path, {}, &why), Status::kOk) << why;
}

// What stands under the unfinished file's name is not the writer's when the
// writer could not create it, or when something else took its place.
TEST(WriterNotice, OnlyTheWritersOwnFileIsDeleted) {
  const std::string d = Directory();
  std::vector<Notice> log;
  std::string why;
  ASSERT_EQ(::mkdir((d + "/a.h5.tmp").c_str(), 0755), 0);
  {
    CheckpointWriter writer;
    EXPECT_EQ(writer.Open(d + "/a.h5", Into(&log), &why), Status::kIo);
  }
  EXPECT_TRUE(Exists(d + "/a.h5.tmp"));
  EXPECT_TRUE(log.empty()) << log[0].text;

  const std::string temporary = d + "/b.h5.tmp";
  {
    CheckpointWriter writer;
    ASSERT_EQ(writer.Open(d + "/b.h5", Into(&log), &why), Status::kOk) << why;
    ASSERT_EQ(std::rename(temporary.c_str(), (d + "/moved").c_str()), 0);
    ASSERT_EQ(::mkdir(temporary.c_str(), 0755), 0);
  }
  EXPECT_TRUE(Exists(temporary));
  ASSERT_EQ(log.size(), 1u);
  EXPECT_EQ(log[0].level, Notice::kWarning);
  EXPECT_NE(log[0].text.find(temporary + " is not a regular file"),
            std::string::npos)
      << log[0].text;
}

}  // namespace
}  // namespace abmio
