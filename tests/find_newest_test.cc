// SPDX-License-Identifier: Apache-2.0
// Restarting from the newest checkpoint of several folders, and waiting for one
// that is missing (abmio/save.h, FindNewest; docs/SAVE-FAILURES.md). The clock
// is the test's own, so ten minutes pass at once.
#include "find_newest.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "abmio/store.h"

namespace abmio {
namespace {

using std::chrono::seconds;

void WriteText(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f << text;
}

class Restart : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string pattern = ::testing::TempDir() + "abmio_restart_XXXXXX";
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    ASSERT_NE(::mkdtemp(buffer.data()), nullptr);
    top = buffer.data();
    a = top + "/a";
    b = top + "/b";
    c = top + "/c";
    policy.folders = {a, b};
    policy.notify = [this](const Notice& n) { log.push_back(n); };
  }

  // A run that saves steps first to last, each in the folder `where` gives.
  void RunOf(uint64_t first, uint64_t last,
             const std::function<std::string(uint64_t)>& where,
             const std::string& name = "s") {
    SavePolicy saving = policy;
    saving.notify = [](const Notice&) {};
    CheckpointSaver saver(saving);
    for (uint64_t step = first; step <= last; ++step) {
      SimulationRecord at;
      at.step = step * 100;
      at.time = 0.5 * static_cast<double>(step);
      at.time_unit = "min";
      std::string saved_in, problem;
      ASSERT_EQ(saver.Save(
                    name + std::to_string(step), 0, at,
                    [&](const std::string& directory, std::string*) {
                      const std::string folder = where(step) + "/";
                      return directory.compare(0, folder.size(), folder) == 0
                                 ? Status::kOk
                                 : Status::kIo;
                    },
                    &saved_in, &problem),
                Status::kOk)
          << problem;
    }
  }
  std::function<std::string(uint64_t)> In(const std::string& folder) const {
    return [folder](uint64_t) { return folder; };
  }

  void Move(const std::string& from, const std::string& to) {
    ASSERT_EQ(std::rename(from.c_str(), to.c_str()), 0) << from;
  }

  Status Find() {
    log.clear();
    Clock clock;
    clock.now = [this] {
      return std::chrono::steady_clock::time_point(seconds(1000) + slept);
    };
    clock.sleep = [this](std::chrono::milliseconds time) {
      slept += time;
      if (slept >= back_after && !away.empty()) {
        Move(away, home);
        away.clear();
      }
    };
    slept = {};
    return FindNewestBy(clock, policy, &found, &unreachable, &why);
  }

  void Unplug(const std::string& folder, seconds after) {
    home = folder;
    away = top + "/unplugged";
    Move(home, away);
    back_after = after;
  }

  int Count(Notice::Level level, const std::string& text) const {
    int n = 0;
    for (const Notice& notice : log) {
      n += notice.level == level && notice.text.find(text) != std::string::npos;
    }
    return n;
  }

  static constexpr seconds kNever = seconds(1000000);
  std::string top, a, b, c, why, home, away;
  SavePolicy policy;
  std::vector<Notice> log;
  std::chrono::milliseconds slept{0};
  seconds back_after = kNever;
  FoundCheckpoint found;
  std::vector<std::string> unreachable;
};

TEST_F(Restart, TheNewestIsFoundInWhicheverFolder) {
  RunOf(1, 5, [&](uint64_t step) { return step == 4 ? b : a; });
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, a + "/s5");
  RunOf(6, 6, In(b));
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, b + "/s6");
  EXPECT_EQ(found.manifest.sequence, 6u);
  EXPECT_TRUE(log.empty());
  EXPECT_TRUE(unreachable.empty());
  EXPECT_EQ(slept.count(), 0);
  // Steps that go back, in a run resumed from an older one, do not deceive it.
  RunOf(3, 3, In(a), "again");
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, a + "/again3");
}

TEST_F(Restart, ARunWithNoCheckpointYet) {
  std::string problem;
  CheckpointSaver saver(policy);
  ASSERT_EQ(saver.Start(&problem), Status::kOk) << problem;
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_FALSE(found.found);
  EXPECT_TRUE(log.empty());
}

TEST_F(Restart, AMissingFolderIsWaitedForAndTheWarningSaysEverything) {
  policy.wait_option_name = "restore_wait";
  RunOf(1, 3, [&](uint64_t step) { return step == 3 ? b : a; });
  Unplug(b, seconds(150));
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, b + "/s3");
  EXPECT_EQ(std::chrono::duration_cast<seconds>(slept).count(), 150);
  ASSERT_EQ(log.size(), 4u);
  EXPECT_EQ(log[0].level, Notice::kWarning);
  const std::string begin =
      "The folder " + b +
      " cannot be read: it is missing. The newest checkpoint is number 3, at "
      "step 300 and time 1.5 min, in " +
      b +
      ". The newest that can be read is number 2, at step 200 and time 1 min, "
      "in " +
      a + ". Waiting for 10 minutes at most, until ";
  EXPECT_EQ(log[0].text.substr(0, begin.size()), begin);
  const std::string end =
      "; then the restart stops, and nothing is lost. To wait longer, or not "
      "at all, change `restore_wait` (now 10 minutes).";
  EXPECT_EQ(log[0].text.substr(begin.size() + 5), end) << "after a time, 07:36";
  EXPECT_EQ(Count(Notice::kWarning, "Still waiting, for 9 minutes more"), 1);
  EXPECT_EQ(Count(Notice::kWarning, "Still waiting, for 8 minutes more"), 1);
  EXPECT_EQ(log[3].level, Notice::kInfo);
}

TEST_F(Restart, AtTheLimitItStopsAndNeverGoesOnFromAnOlderOne) {
  RunOf(1, 3, [&](uint64_t step) { return step == 3 ? b : a; });
  Unplug(b, kNever);
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_FALSE(found.found);
  EXPECT_EQ(std::chrono::duration_cast<seconds>(slept).count(), 600);
  EXPECT_NE(why.find("stopped after waiting for 10 minutes "
                     "(`wait_for_folders`)"),
            std::string::npos)
      << why;
  EXPECT_NE(why.find("also delete " + a + "/newest"), std::string::npos) << why;
  EXPECT_EQ(Count(Notice::kError, why), 1);
  policy.wait_for_folders = seconds(0);
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_EQ(slept.count(), 0);
  EXPECT_NE(why.find("without waiting"), std::string::npos) << why;
  EXPECT_EQ(log.size(), 1u);

  // What the message advises works.
  policy.folders = {a};
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_NE(why.find("not among those to look in"), std::string::npos) << why;
  ASSERT_EQ(std::remove((a + "/newest").c_str()), 0);
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, a + "/s2");
}

// The folders that remain were not told, because they were full or gone: it is
// not known what the missing one holds, and it is waited for all the same.
TEST_F(Restart, AnUnknownDistanceIsSaidToBeUnknown) {
  RunOf(1, 2, In(a));
  Unplug(b, kNever);
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_NE(log[0].text.find("Whether a newer checkpoint is there is not "
                             "known."),
            std::string::npos)
      << log[0].text;
  EXPECT_EQ(why.find("also delete"), std::string::npos) << why;
}

TEST_F(Restart, AllFoldersMissing) {
  policy.wait_for_folders = seconds(90);
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_NE(why.find("No checkpoint is known."), std::string::npos) << why;
  EXPECT_NE(why.find("90 seconds"), std::string::npos) << why;
}

// Checkpoints committed without a CheckpointSaver count, and the saver that
// takes over tells the other folders of them.
TEST_F(Restart, AStoreWrittenWithoutThePolicyIsTakenOver) {
  ASSERT_EQ(::mkdir(a.c_str(), 0755), 0);
  std::string directory;
  SimulationRecord at;
  at.step = 700;
  ASSERT_EQ(PrepareCheckpoint(a, "s7", &directory, &why), Status::kOk) << why;
  ASSERT_EQ(CommitCheckpoint(a, "s7", 0, at, &why), Status::kOk) << why;
  policy.folders = {a};
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, a + "/s7");
  policy.folders = {a, b};
  ASSERT_EQ(CheckpointSaver(policy).Start(&why), Status::kOk) << why;
  policy.wait_for_folders = seconds(0);
  Unplug(a, kNever);
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_NE(why.find("number 1, at step 700"), std::string::npos) << why;
}

// An empty folder where a disk was is not a folder never used.
TEST_F(Restart, AnEmptyFolderThatTheRunHasUsedIsMissing) {
  RunOf(1, 2, In(a));
  Move(b, top + "/unplugged");
  ASSERT_EQ(::mkdir(b.c_str(), 0755), 0);
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_EQ(Count(Notice::kWarning, "its disk is not mounted"), 10);
}

// Then a missing folder may be that disk, under another name: both are named.
TEST_F(Restart, AnEmptyFolderMakesAMissingOneSuspectToo) {
  RunOf(1, 2, In(a));
  Move(b, top + "/unplugged");
  ASSERT_EQ(::mkdir(b.c_str(), 0755), 0);
  policy.folders = {a, b, c};
  policy.on_missing = [&](const MissingFolders& missing) {
    EXPECT_EQ(missing.folders.size(), 2u);
    return MissingAnswer();
  };
  EXPECT_EQ(Find(), Status::kIo);
}

TEST_F(Restart, AFolderNewToTheRunIsNotWaitedFor) {
  RunOf(1, 2, In(a));
  policy.folders = {a, b, c};
  ASSERT_EQ(Find(), Status::kOk) << "c does not exist: " << why;
  EXPECT_EQ(found.directory, a + "/s2");
  ASSERT_EQ(::mkdir(c.c_str(), 0755), 0);
  ASSERT_EQ(Find(), Status::kOk) << "c is empty: " << why;
  EXPECT_TRUE(log.empty());
  // But if one that was used is missing, c may be that one, moved.
  Unplug(b, kNever);
  ASSERT_EQ(::rmdir(c.c_str()), 0);
  policy.folders = {a, c};
  EXPECT_EQ(Find(), Status::kIo);
}

TEST_F(Restart, TheHookIsAskedAtTheStartAndAtTheLimit) {
  RunOf(1, 3, [&](uint64_t step) { return step == 3 ? b : a; });
  Unplug(b, seconds(900));
  std::vector<MissingFolders> asked;
  policy.on_missing = [&](const MissingFolders& missing) {
    asked.push_back(missing);
    MissingAnswer answer;
    answer.what = MissingAnswer::kWait;
    return answer;
  };
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, b + "/s3");
  ASSERT_EQ(asked.size(), 2u);
  EXPECT_EQ(asked[0].wait, seconds(600));
  EXPECT_EQ(asked[1].wait, seconds(0));
  ASSERT_EQ(asked[0].folders.size(), 1u);
  EXPECT_EQ(asked[0].folders[0].folder, b);
  EXPECT_EQ(asked[0].newest.sequence, 3u);
  EXPECT_EQ(asked[0].here.checkpoint, "s2");
  EXPECT_EQ(Count(Notice::kWarning, "Waiting for 10 minutes at most"), 2);
  EXPECT_EQ(Count(Notice::kError, ""), 0);
}

TEST_F(Restart, TheHookMayGoOnWithoutIt) {
  RunOf(1, 3, [&](uint64_t step) { return step == 3 ? b : a; });
  Unplug(b, kNever);
  policy.on_missing = [](const MissingFolders&) {
    MissingAnswer answer;
    answer.what = MissingAnswer::kGoOn;
    return answer;
  };
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, a + "/s2");
  EXPECT_EQ(unreachable, std::vector<std::string>{b});
  EXPECT_EQ(Count(Notice::kWarning, "goes on without it, as asked"), 1);
  // The run goes on with a number above the one it could not reach.
  policy.folders = {a};
  RunOf(4, 4, In(a));
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.manifest.sequence, 4u);
}

TEST_F(Restart, TheHookMayStopOrThrow) {
  RunOf(1, 1, In(a));
  Unplug(b, kNever);
  policy.on_missing = [](const MissingFolders&) { return MissingAnswer(); };
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_EQ(slept.count(), 0);
  EXPECT_NE(why.find("as asked"), std::string::npos) << why;
  policy.on_missing = [](const MissingFolders&) -> MissingAnswer {
    throw std::runtime_error("no terminal");
  };
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_EQ(std::chrono::duration_cast<seconds>(slept).count(), 600)
      << "as without a hook";
}

// The hook of a save may have named a folder that the policy does not know at
// the restart. Its path is told to the user, and not opened by itself.
TEST_F(Restart, AFolderOutsideThePolicyIsNamedAndMayBeAdded) {
  RunOf(1, 2, In(a));
  policy.folders = {a, b, c};
  RunOf(3, 3, In(c));
  policy.folders = {a, b};
  EXPECT_EQ(Find(), Status::kIo);
  EXPECT_EQ(slept.count(), 0) << "waiting would not help";
  EXPECT_NE(why.find("in " + c + ". That folder is not among those"),
            std::string::npos)
      << why;
  policy.on_missing = [&](const MissingFolders& missing) {
    EXPECT_TRUE(missing.folders.empty());
    MissingAnswer answer;
    answer.what = MissingAnswer::kUseFolder;
    answer.folder = missing.newest.folder;
    return answer;
  };
  ASSERT_EQ(Find(), Status::kOk) << why;
  EXPECT_EQ(found.directory, c + "/s3");
}

TEST_F(Restart, DamageIsRefusedAtOnce) {
  RunOf(1, 3, [&](uint64_t step) { return step == 3 ? b : a; });
  const std::string manifest = b + "/s3/manifest.json";
  Move(manifest, top + "/manifest");
  EXPECT_EQ(Find(), Status::kCorrupt) << "the newest, and not the one before";
  EXPECT_NE(why.find(b + ": "), std::string::npos) << why;
  Move(top + "/manifest", manifest);
  WriteText(a + "/newest", "damaged");
  EXPECT_EQ(Find(), Status::kCorrupt);
  EXPECT_NE(why.find(a + "/newest"), std::string::npos) << why;
  std::string problem;
  EXPECT_EQ(CheckpointSaver(policy).Start(&problem), Status::kCorrupt);
  WriteText(a + "/latest", "damaged");
  EXPECT_EQ(Find(), Status::kCorrupt);
  policy.folders = {a + "/latest"};
  EXPECT_EQ(Find(), Status::kBadSchema);
  policy.folders = {};
  EXPECT_EQ(Find(), Status::kBadSchema);
  EXPECT_EQ(slept.count(), 0);
}

// With the real clock, once.
TEST_F(Restart, TheLimitIsKept) {
  policy.wait_for_folders = seconds(1);
  const auto before = std::chrono::steady_clock::now();
  EXPECT_EQ(FindNewest(policy, &found, nullptr, &why), Status::kIo);
  EXPECT_GE(std::chrono::steady_clock::now() - before, seconds(1));
}

TEST(Newest, WhatIsWrittenReadsBackAndNothingElse) {
  Newest n;
  n.folders = {"/home/me/ABM IO", "/media/r\xC3\xA8te"};
  std::string why;
  for (int filled = 0; filled < 2; ++filled) {
    Newest back;
    const std::string text = ToJson(n);
    ASSERT_EQ(ParseNewest(text.data(), text.size(), &back, &why), Status::kOk)
        << why << text;
    EXPECT_TRUE(back == n);
    n.sequence = 41;
    n.checkpoint = "s41";
    n.step = 4100;
    n.time = 68.5;
    n.time_unit = "min";
    n.folder = n.folders[1];
  }
  const std::string good = ToJson(n);
  auto parse = [&](std::string from, const std::string& to) {
    std::string text = good;
    text.replace(text.find(from), from.size(), to);
    return ParseNewest(text.data(), text.size(), &n, &why);
  };
  EXPECT_EQ(parse("\"abmio_newest\": 1", "\"abmio_newest\": 2"),
            Status::kBadHeader);
  EXPECT_NE(why.find("format 2"), std::string::npos) << why;
  EXPECT_EQ(parse("\"abmio_newest\": 1, ", ""), Status::kCorrupt);
  EXPECT_EQ(parse("41", "0"), Status::kCorrupt);
  EXPECT_EQ(parse("\"s41\"", "\"../s41\""), Status::kCorrupt);
  EXPECT_EQ(parse("\"step\": 4100, ", ""), Status::kCorrupt);
  EXPECT_EQ(parse("68.5", "1e999"), Status::kCorrupt);
  EXPECT_EQ(parse("\"step\"", "\"steps\""), Status::kCorrupt);
  EXPECT_EQ(parse("/home", "/\\u0041"), Status::kCorrupt);
  EXPECT_EQ(ParseNewest(good.data(), good.size() - 4, &n, &why),
            Status::kCorrupt);
  EXPECT_FALSE(IsCheckpointName("newest"));
}

TEST(Newest, AFolderHasOneText) {
  EXPECT_EQ(FolderText("/a//b/./c/"), "/a/b/c");
  EXPECT_EQ(FolderText("/"), "/");
  EXPECT_EQ(FolderText("/a\"b\n"), "/a?b?");
  const std::string here = FolderText(".");
  EXPECT_EQ(here[0], '/');
  EXPECT_EQ(FolderText("x/"), here + "/x");
}

}  // namespace
}  // namespace abmio
