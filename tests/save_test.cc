// SPDX-License-Identifier: Apache-2.0
// The save policy (abmio/save.h): folders in order, the hook, the numbers and
// the messages. The parts here are small text files and the failures are made
// by hand; real checkpoints on a disk that fails are in disk_failure_test.cc.
#include "abmio/save.h"

#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "abmio/store.h"

namespace abmio {
namespace {

bool Exists(const std::string& path) {
  struct stat st = {};
  return ::stat(path.c_str(), &st) == 0;
}

void WriteText(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f << text;
}

void Move(const std::string& from, const std::string& to) {
  ASSERT_EQ(std::rename(from.c_str(), to.c_str()), 0) << from;
}

SimulationRecord At(uint64_t step) {
  SimulationRecord at;
  at.step = step;
  at.time = 0.5 * static_cast<double>(step);
  at.time_unit = "min";
  return at;
}

class Save : public ::testing::Test {
 protected:
  void SetUp() override {
    std::string pattern = ::testing::TempDir() + "abmio_save_XXXXXX";
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    ASSERT_NE(::mkdtemp(buffer.data()), nullptr);
    top = buffer.data();
    a = top + "/a";
    b = top + "/b";
    c = top + "/c";
  }

  SavePolicy Policy(const std::vector<std::string>& folders) {
    SavePolicy policy;
    policy.folders = folders;
    policy.notify = [this](const Notice& n) { log.push_back(n); };
    return policy;
  }

  // Writes one part, except in the folders listed in `full`.
  CheckpointSaver::WriteParts Write(const std::string& text = "state") {
    return [this, text](const std::string& directory, std::string* problem) {
      ++writes;
      for (const std::string& folder : full) {
        if (directory.compare(0, folder.size() + 1, folder + "/") == 0) {
          *problem = "no room";
          return Status::kIo;
        }
      }
      WriteText(directory + "/" + PartName(0), text);
      return Status::kOk;
    };
  }

  Status Run(CheckpointSaver* saver, uint64_t step) {
    saved_in.clear();
    why.clear();
    return saver->Save("s" + std::to_string(step), 1, At(step), Write(),
                       &saved_in, &why);
  }

  // The newest checkpoint of one folder, as "name number"; "-" for none.
  static std::string NewestIn(const std::string& folder) {
    FoundCheckpoint found;
    std::string problem;
    if (FindLatest(folder, &found, &problem) != Status::kOk) {
      return problem;
    }
    return found.found ? found.manifest.checkpoint + " " +
                             std::to_string(found.manifest.sequence)
                       : "-";
  }

  int Count(Notice::Level level, const std::string& text) const {
    int n = 0;
    for (const Notice& notice : log) {
      n += notice.level == level && notice.text.find(text) != std::string::npos;
    }
    return n;
  }

  std::string top, a, b, c, saved_in, why;
  std::vector<std::string> full;
  std::vector<Notice> log;
  int writes = 0;
};

TEST_F(Save, TheFirstFolderIsUsedWhileItWorks) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(saver.Start(&why), Status::kOk) << why;
  EXPECT_EQ(Count(Notice::kInfo, "was created"), 2);
  log.clear();
  for (uint64_t step : {1u, 2u}) {
    ASSERT_EQ(Run(&saver, step), Status::kOk) << why;
    EXPECT_EQ(saved_in, a);
  }
  EXPECT_EQ(NewestIn(a), "s2 2");
  EXPECT_EQ(NewestIn(b), "-");
  EXPECT_TRUE(log.empty());
}

// The number goes on in the second folder, and back in the first.
TEST_F(Save, TheNextFolderTakesOverAndTheNumbersGoOn) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  full = {a};
  log.clear();
  ASSERT_EQ(Run(&saver, 3), Status::kOk) << why;
  EXPECT_EQ(saved_in, b);
  EXPECT_EQ(NewestIn(b), "s3 3");
  EXPECT_EQ(NewestIn(a), "s2 2");
  ASSERT_EQ(log.size(), 2u);
  EXPECT_EQ(Count(Notice::kWarning, "could not be saved in " + a +
                                        ": no room. Trying " + b + "."),
            1);
  EXPECT_EQ(Count(Notice::kInfo, "was saved in " + b), 1);
  full.clear();
  ASSERT_EQ(Run(&saver, 4), Status::kOk) << why;
  EXPECT_EQ(saved_in, a);
  EXPECT_EQ(NewestIn(a), "s4 4");
}

TEST_F(Save, TheHighestNumberOfAllFoldersIsFoundAtTheStart) {
  {
    CheckpointSaver saver(Policy({b}));
    for (uint64_t step : {1u, 2u, 3u}) {
      ASSERT_EQ(Run(&saver, step), Status::kOk) << why;
    }
  }
  CheckpointSaver saver(Policy({a, b}));
  log.clear();
  ASSERT_EQ(saver.Start(&why), Status::kOk) << why;
  EXPECT_EQ(Count(Notice::kWarning, "up to number 3 elsewhere"), 1);
  ASSERT_EQ(Run(&saver, 4), Status::kOk) << why;
  EXPECT_EQ(NewestIn(a), "s4 4");
}

TEST_F(Save, WithoutAHookEveryReasonIsReturned) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  full = {a, b};
  log.clear();
  EXPECT_EQ(Run(&saver, 2), Status::kIo);
  EXPECT_EQ(why, "checkpoint s2 could not be saved: " + a + ": no room; " + b +
                     ": no room");
  EXPECT_EQ(saved_in, "");
  EXPECT_EQ(Count(Notice::kError, why), 1);
  EXPECT_EQ(NewestIn(a), "s1 1") << "the one before stays in force";
}

TEST_F(Save, TheHookMakesRoomAndTriesAgain) {
  SavePolicy policy = Policy({a, b});
  std::vector<SaveFailure> asked;
  policy.on_failure = [&](const SaveFailure& failure) {
    asked.push_back(failure);
    if (asked.size() == 2) {
      full = {a};
    }
    SaveAnswer answer;
    answer.what = SaveAnswer::kTryAgain;
    return answer;
  };
  CheckpointSaver saver(policy);
  full = {a, b};
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  EXPECT_EQ(saved_in, b);
  ASSERT_EQ(asked.size(), 2u);
  EXPECT_EQ(asked[1].checkpoint, "s1");
  ASSERT_EQ(asked[1].tried.size(), 2u) << "since it was last asked";
  EXPECT_EQ(asked[1].tried[0].folder, a);
  EXPECT_EQ(asked[1].tried[1].why, "no room");
  EXPECT_EQ(Count(Notice::kError, ""), 0);
}

TEST_F(Save, TheHookNamesAnotherFolderWhichIsFirstFromThenOn) {
  SavePolicy policy = Policy({a, b});
  std::vector<SaveFailure> asked;
  WriteText(top + "/file", "");
  policy.on_failure = [&](const SaveFailure& failure) {
    asked.push_back(failure);
    SaveAnswer answer;
    answer.what = SaveAnswer::kUseFolder;
    answer.folder = asked.size() == 1 ? top + "/file" : c;
    return answer;
  };
  CheckpointSaver saver(policy);
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  full = {a, b};
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  EXPECT_EQ(saved_in, c);
  EXPECT_EQ(NewestIn(c), "s2 2");
  // The file was not a folder: asked again, without trying the others again.
  ASSERT_EQ(asked.size(), 2u);
  ASSERT_EQ(asked[1].tried.size(), 1u);
  EXPECT_EQ(asked[1].tried[0].folder, top + "/file");
  EXPECT_EQ(writes, 4);
  full.clear();
  ASSERT_EQ(Run(&saver, 3), Status::kOk) << why;
  EXPECT_EQ(saved_in, c);
}

// A folder the policy has already, named again: moved first, not added twice,
// and not created if it has gone.
TEST_F(Save, TheHookMayNameAFolderOfThePolicy) {
  SavePolicy policy = Policy({a, b});
  int asked = 0;
  policy.on_failure = [&](const SaveFailure&) {
    SaveAnswer answer;
    answer.what = SaveAnswer::kUseFolder;
    answer.folder = b;
    if (++asked == 2) {
      Move(top + "/unplugged", b);
      full.clear();
    }
    return answer;
  };
  CheckpointSaver saver(policy);
  ASSERT_EQ(saver.Start(&why), Status::kOk) << why;
  Move(b, top + "/unplugged");
  full = {a};
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  EXPECT_EQ(asked, 2);
  EXPECT_EQ(saved_in, b);
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  EXPECT_EQ(saved_in, b);
  EXPECT_EQ(NewestIn(a), "-");
}

TEST_F(Save, AHookThatThrowsGivesUp) {
  SavePolicy policy = Policy({a});
  policy.on_failure = [](const SaveFailure&) -> SaveAnswer {
    throw std::runtime_error("no terminal");
  };
  CheckpointSaver saver(policy);
  full = {a};
  EXPECT_EQ(Run(&saver, 1), Status::kIo);
  EXPECT_NE(why.find("no room"), std::string::npos) << why;
}

TEST_F(Save, AFolderThatHasGoneIsNotCreatedAgain) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  Move(a, top + "/unplugged");
  log.clear();
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  EXPECT_EQ(saved_in, b);
  EXPECT_FALSE(Exists(a));
  EXPECT_EQ(Count(Notice::kWarning, a + ": the folder is missing"), 1);
  EXPECT_EQ(NewestIn(b), "s2 2");

  // What is left when a disk is unmounted: an empty folder of that name.
  ASSERT_EQ(::mkdir(a.c_str(), 0755), 0);
  log.clear();
  ASSERT_EQ(Run(&saver, 3), Status::kOk) << why;
  EXPECT_EQ(saved_in, b);
  EXPECT_EQ(Count(Notice::kWarning,
                  "named checkpoint s1, number 1, and now "
                  "there is none"),
            1);

  // Back again, it is used again, and its numbers do not repeat.
  ASSERT_EQ(::rmdir(a.c_str()), 0);
  Move(top + "/unplugged", a);
  ASSERT_EQ(Run(&saver, 4), Status::kOk) << why;
  EXPECT_EQ(saved_in, a);
  EXPECT_EQ(NewestIn(a), "s4 4");
}

// The same for a folder that held no checkpoint yet: its file `newest` tells.
TEST_F(Save, AFolderNeverUsedIsMissedToo) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  ASSERT_TRUE(Exists(b + "/newest"));
  Move(b, top + "/unplugged");
  ASSERT_EQ(::mkdir(b.c_str(), 0755), 0);
  log.clear();
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  ASSERT_EQ(Run(&saver, 3), Status::kOk) << why;
  EXPECT_EQ(Count(Notice::kWarning, "its file `newest` is gone"), 1)
      << "said once, and before the folder is needed";
  EXPECT_FALSE(Exists(b + "/newest")) << "nothing is written on another disk";
  full = {a};
  EXPECT_EQ(Run(&saver, 4), Status::kIo);
  EXPECT_FALSE(Exists(b + "/s4"));
  // Back again, it is told, and the next loss is said again.
  full.clear();
  ASSERT_EQ(::rmdir(b.c_str()), 0);
  Move(top + "/unplugged", b);
  ASSERT_EQ(Run(&saver, 5), Status::kOk) << why;
  Newest told;
  std::ifstream f(b + "/newest");
  const std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
  ASSERT_EQ(ParseNewest(text.data(), text.size(), &told, &why), Status::kOk);
  EXPECT_EQ(told.checkpoint, "s5");
  EXPECT_EQ(told.folder, FolderText(a));
  EXPECT_EQ(told.folders,
            (std::vector<std::string>{FolderText(a), FolderText(b)}));
  Move(b, top + "/unplugged");
  ASSERT_EQ(Run(&saver, 6), Status::kOk) << why;
  EXPECT_EQ(Count(Notice::kWarning, "could not be told"), 2);
}

// A number given in a folder that has gone is not given twice.
TEST_F(Save, TheNumberGoesOnFromWhatTheFoldersWereTold) {
  {
    CheckpointSaver saver(Policy({a, b}));
    full = {a};
    ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
    ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
    full.clear();
  }
  Move(b, top + "/unplugged");
  CheckpointSaver saver(Policy({a}));
  ASSERT_EQ(Run(&saver, 3), Status::kOk) << why;
  EXPECT_EQ(NewestIn(a), "s3 3");
}

TEST_F(Save, AFolderEmptiedOnPurposeIsTakenAtTheNextStart) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  Move(a, top + "/old");
  ASSERT_EQ(saver.Start(&why), Status::kOk) << why;
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  EXPECT_EQ(saved_in, a);
  EXPECT_EQ(NewestIn(a), "s2 2") << "the count goes on";
}

TEST_F(Save, ADamagedPointerIsRefusedAtTheStartAndPassedOverLater) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  WriteText(a + "/latest", "damaged");
  log.clear();
  ASSERT_EQ(Run(&saver, 2), Status::kOk) << why;
  EXPECT_EQ(saved_in, b);
  EXPECT_EQ(NewestIn(b), "s2 2");
  EXPECT_EQ(Count(Notice::kWarning, "malformed"), 1);

  CheckpointSaver next(Policy({b, a}));
  EXPECT_EQ(next.Start(&why), Status::kCorrupt);
  EXPECT_NE(why.find(a + "/latest"), std::string::npos) << why;
  writes = 0;
  EXPECT_EQ(Run(&next, 3), Status::kCorrupt) << "Save starts it, and refuses";
  EXPECT_EQ(writes, 0);

  // Written by 0.3 to 0.5.2, without a number.
  WriteText(a + "/latest", "{\"abmio_pointer\": 1, \"checkpoint\": \"s1\"}\n");
  EXPECT_EQ(next.Start(&why), Status::kBadHeader);
}

TEST_F(Save, FoldersThatCannotServeAreAllNamedAtTheStart) {
  WriteText(top + "/file", "");
  CheckpointSaver saver(Policy({a, top + "/file", a + "/../a"}));
  EXPECT_NE(saver.Start(&why), Status::kOk);
  EXPECT_NE(why.find("not a directory"), std::string::npos) << why;
  EXPECT_NE(why.find("is the same folder as " + a), std::string::npos) << why;
  CheckpointSaver none(Policy({}));
  EXPECT_EQ(none.Start(&why), Status::kBadSchema);
}

// What would fail in every folder is not tried in every folder.
TEST_F(Save, ARefusalThatIsNotTheFoldersIsReturnedAtOnce) {
  CheckpointSaver saver(Policy({a, b}));
  ASSERT_EQ(Run(&saver, 1), Status::kOk) << why;
  writes = 0;
  EXPECT_EQ(Run(&saver, 1), Status::kBadSchema);
  EXPECT_NE(why.find("already complete"), std::string::npos) << why;
  EXPECT_EQ(saver.Save("../x", 1, At(2), Write(), &saved_in, &why),
            Status::kBadSchema);
  SimulationRecord at = At(2);
  at.time = std::numeric_limits<double>::infinity();
  EXPECT_EQ(saver.Save("s2", 1, at, Write(), &saved_in, &why),
            Status::kBadSchema);
  EXPECT_EQ(writes, 0);
  const auto refuse = [&](const std::string&, std::string* problem) {
    ++writes;
    *problem = "two fields of one name";
    return Status::kBadSchema;
  };
  EXPECT_EQ(saver.Save("s2", 1, At(2), refuse, &saved_in, &why),
            Status::kBadSchema);
  EXPECT_EQ(writes, 1);
  EXPECT_NE(why.find("two fields"), std::string::npos) << why;
  EXPECT_EQ(NewestIn(b), "-");
}

// The pointer cannot be replaced, because a folder stands where it goes. The
// finished part stays, is named, and is written over at the next try.
TEST_F(Save, ACheckpointThatCouldNotBecomeVisibleIsSavedAgain) {
  CheckpointSaver saver(Policy({a}));
  ASSERT_EQ(saver.Start(&why), Status::kOk) << why;
  ASSERT_EQ(::mkdir((a + "/latest.tmp").c_str(), 0755), 0);
  log.clear();
  EXPECT_EQ(Run(&saver, 1), Status::kIo);
  EXPECT_TRUE(Exists(a + "/s1/manifest.json"));
  EXPECT_EQ(Count(Notice::kWarning, "stays in " + a + "/s1 (5 bytes)"), 1);
  EXPECT_TRUE(Exists(a + "/latest.tmp")) << "not ours";
  ASSERT_EQ(::rmdir((a + "/latest.tmp").c_str()), 0);
  ASSERT_EQ(saver.Save("s1", 1, At(1), Write("another state"), &saved_in, &why),
            Status::kOk)
      << why;
  FoundCheckpoint found;
  ASSERT_EQ(FindLatest(a, &found, &why), Status::kOk) << why;
  EXPECT_EQ(found.manifest.parts.at(0).bytes, 13u);
  EXPECT_EQ(found.manifest.sequence, 2u) << "a gap, and no number twice";
}

TEST_F(Save, TwoSimulationsInOneProcessKeepTheirOwnNumbersAndMessages) {
  std::vector<Notice> other;
  SavePolicy policy = Policy({c});
  policy.notify = [&](const Notice& n) { other.push_back(n); };
  CheckpointSaver first(Policy({a, b}));
  CheckpointSaver second(policy);
  ASSERT_EQ(Run(&first, 1), Status::kOk) << why;
  ASSERT_EQ(Run(&second, 1), Status::kOk) << why;
  EXPECT_EQ(NewestIn(c), "s1 1");
  log.clear();
  other.clear();
  full = {c};
  EXPECT_EQ(Run(&second, 2), Status::kIo);
  EXPECT_TRUE(log.empty());
  EXPECT_EQ(other.size(), 1u);
}

}  // namespace
}  // namespace abmio
