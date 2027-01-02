// SPDX-License-Identifier: Apache-2.0
// The store of checkpoints: a part appears only when closed, a checkpoint
// only when committed, and a reader that follows the pointer finds the newest
// complete checkpoint or refuses with what is wrong.
#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/records.h"
#include "abmio/store.h"

namespace abmio {
namespace {

bool Exists(const std::string& path) {
  struct stat st;
  return ::stat(path.c_str(), &st) == 0;
}

void WriteText(const std::string& path, const std::string& text) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  f << text;
}

std::string ReadText(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f),
                     std::istreambuf_iterator<char>());
}

// A fresh directory for each test.
std::string Root(const std::string& name) {
  std::string pattern =
      ::testing::TempDir() + "abmio_store_" + name + "_XXXXXX";
  std::vector<char> buffer(pattern.begin(), pattern.end());
  buffer.push_back('\0');
  const char* made = ::mkdtemp(buffer.data());
  EXPECT_NE(made, nullptr);
  return made == nullptr ? pattern : std::string(made);
}

// Writes part `part` of a checkpoint whose Simulation record holds `step`.
Status WritePart(const std::string& directory, uint32_t part, uint64_t step,
                 std::string* why) {
  CheckpointWriter writer;
  Status s = writer.Open(directory + "/" + PartName(part), {}, why);
  SimulationRecord sim;
  sim.step = step;
  sim.time_unit = "min";
  if (s == Status::kOk) {
    s = writer.WriteRecord("records/abmio.Simulation", sim, why);
  }
  if (s == Status::kOk) {
    s = writer.Close(why);
  }
  return s;
}

SimulationRecord At(uint64_t step) {
  SimulationRecord at;
  at.step = step;
  at.time = 0.1 * static_cast<double>(step);
  at.time_unit = "min";
  return at;
}

void Save(const std::string& root, uint64_t step) {
  const std::string name = "step-" + std::to_string(step);
  std::string directory, why;
  ASSERT_EQ(PrepareCheckpoint(root, name, &directory, &why), Status::kOk)
      << why;
  ASSERT_EQ(WritePart(directory, 0, step, &why), Status::kOk) << why;
  ASSERT_EQ(CommitCheckpoint(root, name, 1, At(step), &why), Status::kOk)
      << why;
}

Manifest Newest(const std::string& root) {
  FoundCheckpoint found;
  std::string why;
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kOk) << why;
  EXPECT_TRUE(found.found);
  return found.manifest;
}

TEST(CheckpointStore, PartNames) {
  EXPECT_EQ(PartName(0), "part-00000.h5");
  EXPECT_EQ(PartName(123456), "part-123456.h5");
}

TEST(CheckpointStore, APartAppearsUnderItsNameOnlyWhenClosed) {
  const std::string root = Root("part");
  std::string directory, why;
  ASSERT_EQ(PrepareCheckpoint(root, "step-1", &directory, &why), Status::kOk)
      << why;
  const std::string path = directory + "/" + PartName(0);
  CheckpointWriter writer;
  ASSERT_EQ(writer.Open(path, {}, &why), Status::kOk) << why;
  SimulationRecord sim;
  ASSERT_EQ(writer.WriteRecord("records/abmio.Simulation", sim, &why),
            Status::kOk);
  EXPECT_FALSE(Exists(path));
  EXPECT_TRUE(Exists(path + ".tmp"));
  ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
  EXPECT_TRUE(Exists(path));
  EXPECT_FALSE(Exists(path + ".tmp"));
}

TEST(CheckpointStore, ACommittedCheckpointIsFoundWithItsParts) {
  const std::string root = Root("commit");
  std::string why;
  FoundCheckpoint found;
  ASSERT_EQ(FindLatest(root, &found, &why), Status::kOk) << why;
  EXPECT_FALSE(found.found) << "nothing written yet";

  for (uint64_t step : {10u, 20u}) {
    const std::string name = "step-" + std::to_string(step);
    std::string directory;
    ASSERT_EQ(PrepareCheckpoint(root, name, &directory, &why), Status::kOk)
        << why;
    for (uint32_t part = 0; part < 3; ++part) {
      ASSERT_EQ(WritePart(directory, part, step, &why), Status::kOk) << why;
    }
    ASSERT_EQ(CommitCheckpoint(root, name, 3, At(step), &why), Status::kOk)
        << why;
    ASSERT_EQ(FindLatest(root, &found, &why), Status::kOk) << why;
    ASSERT_TRUE(found.found);
    EXPECT_EQ(found.manifest.checkpoint, name);
    ASSERT_EQ(found.part_paths.size(), 3u);
    for (const std::string& path : found.part_paths) {
      CheckpointReader reader;
      ASSERT_EQ(reader.Open(path, {}, &why), Status::kOk) << why;
      SimulationRecord sim;
      ASSERT_EQ(reader.ReadRecord("records/abmio.Simulation", &sim, &why),
                Status::kOk)
          << why;
      EXPECT_EQ(sim.step, step);
    }
  }
  std::string again;
  EXPECT_EQ(PrepareCheckpoint(root, "step-10", &again, &why),
            Status::kBadSchema);
  EXPECT_NE(why.find("already complete"), std::string::npos) << why;
}

TEST(CheckpointStore, AnUnfinishedCheckpointLeavesThePreviousOneVisible) {
  const std::string root = Root("unfinished");
  std::string directory, why;
  ASSERT_EQ(PrepareCheckpoint(root, "step-1", &directory, &why), Status::kOk);
  ASSERT_EQ(WritePart(directory, 0, 1, &why), Status::kOk) << why;
  ASSERT_EQ(CommitCheckpoint(root, "step-1", 1, At(1), &why), Status::kOk)
      << why;

  // The next checkpoint stops after one of its two parts.
  ASSERT_EQ(PrepareCheckpoint(root, "step-2", &directory, &why), Status::kOk);
  ASSERT_EQ(WritePart(directory, 0, 2, &why), Status::kOk) << why;
  EXPECT_EQ(CommitCheckpoint(root, "step-2", 2, At(2), &why), Status::kIo);
  EXPECT_NE(why.find("part-00001.h5"), std::string::npos) << why;

  FoundCheckpoint found;
  ASSERT_EQ(FindLatest(root, &found, &why), Status::kOk) << why;
  ASSERT_TRUE(found.found);
  EXPECT_EQ(found.manifest.checkpoint, "step-1");
}

TEST(CheckpointStore, ADamagedStoreIsRefusedWithWhatIsWrong) {
  const std::string root = Root("damaged");
  std::string directory, why;
  ASSERT_EQ(PrepareCheckpoint(root, "step-1", &directory, &why), Status::kOk);
  ASSERT_EQ(WritePart(directory, 0, 1, &why), Status::kOk) << why;
  ASSERT_EQ(CommitCheckpoint(root, "step-1", 1, At(1), &why), Status::kOk)
      << why;
  const std::string part = directory + "/" + PartName(0);
  FoundCheckpoint found;

  // A part whose size no longer matches the manifest.
  {
    std::ofstream f(part, std::ios::binary | std::ios::app);
    f << "x";
  }
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kCorrupt);
  EXPECT_NE(why.find("size differs"), std::string::npos) << why;
  EXPECT_FALSE(found.found);

  // A missing part.
  ASSERT_EQ(std::remove(part.c_str()), 0);
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kCorrupt);
  EXPECT_NE(why.find("missing"), std::string::npos) << why;

  // A pointer to a checkpoint with no manifest.
  WriteText(root + "/latest", ToJson(Pointer{"step-9", 1}));
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kCorrupt);
  EXPECT_NE(why.find("no manifest"), std::string::npos) << why;

  // A pointer that tries to leave the directory.
  WriteText(
      root + "/latest",
      "{\"abmio_pointer\": 2, \"checkpoint\": \"../etc\", \"sequence\": 1}");
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kCorrupt);

  // A manifest that names another checkpoint.
  WriteText(root + "/latest", ToJson(Pointer{"step-1", 1}));
  Manifest other;
  other.checkpoint = "step-2";
  other.sequence = 1;
  WriteText(directory + "/manifest.json", ToJson(other));
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kCorrupt);
  EXPECT_NE(why.find("names step-2"), std::string::npos) << why;

  // A manifest with another number than the pointer's.
  other.checkpoint = "step-1";
  other.sequence = 7;
  WriteText(directory + "/manifest.json", ToJson(other));
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kCorrupt);
  EXPECT_NE(why.find("number 7"), std::string::npos) << why;
}

// docs/SAVE-FAILURES.md, decision 11. What a run killed just before the pointer
// was replaced leaves is a whole checkpoint that nobody could see.
TEST(CheckpointStore, OnlyWhatWasNeverVisibleIsWrittenOver) {
  const std::string root = Root("never_visible");
  std::string directory, why;
  auto save = [&](const std::string& name) {
    Status s = PrepareCheckpoint(root, name, &directory, &why);
    return s == Status::kOk ? CommitCheckpoint(root, name, 0, {}, &why) : s;
  };
  ASSERT_EQ(save("s1"), Status::kOk) << why;
  ASSERT_EQ(save("s2"), Status::kOk) << why;
  const std::string pointer = ReadText(root + "/latest");
  ASSERT_EQ(save("s3"), Status::kOk) << why;
  WriteText(root + "/latest", pointer);  // as it was when the run was killed
  EXPECT_EQ(save("s3"), Status::kOk) << why;
  FoundCheckpoint found;
  ASSERT_EQ(FindLatest(root, &found, &why), Status::kOk) << why;
  EXPECT_EQ(found.manifest.checkpoint, "s3");
  EXPECT_EQ(found.manifest.sequence, 3u);

  // Another name saved first takes the number: still never visible.
  WriteText(root + "/latest", pointer);
  ASSERT_EQ(save("s2b"), Status::kOk) << why;
  EXPECT_EQ(save("s3"), Status::kOk) << why;

  for (const char* seen : {"s1", "s2", "s2b", "s3"}) {
    EXPECT_EQ(save(seen), Status::kBadSchema) << seen;
  }
  // Without a pointer there is no telling, and nothing is written over.
  std::remove((root + "/latest").c_str());
  EXPECT_EQ(save("s3"), Status::kBadSchema);
  // Nor is a manifest that cannot be read, or that names another.
  WriteText(root + "/latest", pointer);
  WriteText(root + "/s3/manifest.json", "{}");
  EXPECT_EQ(save("s3"), Status::kBadSchema);
  WriteText(root + "/s3/manifest.json", ReadText(root + "/s2b/manifest.json"));
  EXPECT_EQ(save("s3"), Status::kBadSchema);
}

TEST(CheckpointStore, NumbersGoUpEvenWhenStepsGoBack) {
  const std::string root = Root("numbers");
  uint64_t number = 0;
  // Resumed from step 10 after 30, and saved again at 15.
  for (uint64_t step : {10u, 20u, 30u, 15u}) {
    Save(root, step);
    const Manifest m = Newest(root);
    EXPECT_EQ(m.sequence, ++number);
    EXPECT_EQ(m.step, step);
    EXPECT_EQ(m.time, At(step).time) << "to the bit";
    EXPECT_EQ(m.time_unit, "min");
  }
  // The newest one, committed again, is the same checkpoint.
  std::string why;
  ASSERT_EQ(CommitCheckpoint(root, "step-15", 1, At(15), &why), Status::kOk)
      << why;
  EXPECT_EQ(Newest(root).sequence, 4u);
}

// A simulator may delete the checkpoint before to make room for the next.
TEST(CheckpointStore, TheNumberSurvivesTheCheckpointBefore) {
  const std::string root = Root("deleted");
  Save(root, 1);
  Save(root, 2);
  for (const char* name : {"/manifest.json", "/part-00000.h5", ""}) {
    ASSERT_EQ(std::remove((root + "/step-2" + name).c_str()), 0) << name;
  }
  Save(root, 3);
  EXPECT_EQ(Newest(root).sequence, 3u);
}

// What 0.3 to 0.5.2 wrote: refused by name, and before a new checkpoint is
// written beside it.
TEST(CheckpointStore, AStoreWithoutNumbersIsRefused) {
  const std::string root = Root("format1");
  WriteText(root + "/latest",
            "{\"abmio_pointer\": 1, \"checkpoint\": \"step-1\"}\n");
  FoundCheckpoint found;
  std::string directory, why;
  EXPECT_EQ(FindLatest(root, &found, &why), Status::kBadHeader);
  EXPECT_NE(why.find(root + "/latest"), std::string::npos) << why;
  EXPECT_NE(why.find("format 1, which has no sequence number"),
            std::string::npos)
      << why;
  EXPECT_EQ(PrepareCheckpoint(root, "step-2", &directory, &why),
            Status::kBadHeader);
  EXPECT_FALSE(Exists(root + "/step-2"));
  EXPECT_EQ(CommitCheckpoint(root, "step-2", 0, At(2), &why),
            Status::kBadHeader);
}

TEST(CheckpointStore, ATimeThatCannotBeRecordedIsRefused) {
  const std::string root = Root("time");
  std::string directory, why;
  ASSERT_EQ(PrepareCheckpoint(root, "a", &directory, &why), Status::kOk);
  SimulationRecord at;
  at.time = std::nan("");
  EXPECT_EQ(CommitCheckpoint(root, "a", 0, at, &why), Status::kBadSchema);
  at.time = 0;
  at.time_unit = "a \"minute\"";
  EXPECT_EQ(CommitCheckpoint(root, "a", 0, at, &why), Status::kBadSchema);
  EXPECT_NE(why.find("unit of time"), std::string::npos) << why;
}

TEST(CheckpointStore, NamesThatCouldEscapeAreRefused) {
  const std::string root = Root("names");
  std::string directory, why;
  for (const char* bad : {"..", "a/b", "latest", "x.tmp", ""}) {
    EXPECT_EQ(PrepareCheckpoint(root, bad, &directory, &why),
              Status::kBadSchema)
        << bad;
    EXPECT_EQ(CommitCheckpoint(root, bad, 0, {}, &why), Status::kBadSchema)
        << bad;
  }
}

}  // namespace
}  // namespace abmio
