// SPDX-License-Identifier: Apache-2.0
// A disk that fails: a checkpoint that could not be written whole is refused,
// and the previous one stays in force (docs/RATIONALE.md, entry 10).
//
// The failures are the system's own answers. A limit on the size of files
// (RLIMIT_FSIZE) stops writes partway, as a full disk does; it stops every
// file at the same size, so a part can be cut while the small manifest still
// fits, which is the case that matters most. `fsync`, and on Linux `pwrite`,
// which HDF5 writes with, are replaced by this program's own, which fail when
// asked to and otherwise call the system's.
#include <dlfcn.h>
#include <gtest/gtest.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/records.h"
#include "abmio/save.h"
#include "abmio/store.h"
#include "durable.h"

namespace {
// The call that fails, counted from 1; 0 for none. And the calls so far.
int fsync_to_fail = 0, fsync_calls = 0;
int fsync_failures = 1;   // how many in a row, from that one
int fsync_to_die_at = 0;  // the process ends there, as if killed
int pwrite_to_fail = 0, pwrite_calls = 0;
}  // namespace

extern "C" int fsync(int fd) {
  if (++fsync_calls == fsync_to_die_at) {
    ::_exit(99);
  }
  if (fsync_to_fail != 0 && fsync_calls >= fsync_to_fail &&
      fsync_calls < fsync_to_fail + fsync_failures) {
    errno = EIO;
    return -1;
  }
  using F = int (*)(int);
  static const F real = reinterpret_cast<F>(dlsym(RTLD_NEXT, "fsync"));
  return real(fd);
}

#ifdef __linux__
// HDF5 calls one or the other, as it was built; offsets are 64 bits in both.
// They are named by their symbols, since the headers turn one name into the
// other under _FILE_OFFSET_BITS=64, which conda-forge's HDF5 asks for.
static_assert(sizeof(off_t) == 8, "a 64-bit system");
static ssize_t Pwrite(const char* name, int fd, const void* p, size_t n,
                      off_t at) {
  if (++pwrite_calls == pwrite_to_fail) {
    errno = EIO;
    return -1;
  }
  using F = ssize_t (*)(int, const void*, size_t, off_t);
  return reinterpret_cast<F>(dlsym(RTLD_NEXT, name))(fd, p, n, at);
}
extern "C" ssize_t OurPwrite(int, const void*, size_t, off_t) __asm__("pwrite");
extern "C" ssize_t OurPwrite64(int, const void*, size_t,
                               off_t) __asm__("pwrite64");
extern "C" ssize_t OurPwrite(int fd, const void* p, size_t n, off_t at) {
  return Pwrite("pwrite", fd, p, n, at);
}
extern "C" ssize_t OurPwrite64(int fd, const void* p, size_t n, off_t at) {
  return Pwrite("pwrite64", fd, p, n, at);
}
#endif

namespace abmio {
namespace {

struct Cell {
  uint64_t uid = 0;
  double position[3] = {0, 0, 0};
  std::vector<double> history;
};

}  // namespace

template <>
struct TypeTraits<Cell> {
  static constexpr const char* kName = "disk_failure::Cell";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &Cell::uid);
    v(Field("position").Unit("um"), &Cell::position);
    v(Field("history"), &Cell::history);
  }
};

namespace {

const char* const kTable = "agents/disk_failure::Cell";

std::vector<Cell> Cells(uint64_t n, uint64_t step) {
  std::vector<Cell> cells(n);
  uint64_t x = step;
  for (uint64_t i = 0; i < n; ++i) {
    cells[i].uid = i + 1;
    for (double& p : cells[i].position) {
      x = x * 6364136223846793005ULL + 1442695040888963407ULL;
      p = static_cast<double>(x >> 11);  // does not compress
    }
    cells[i].history.assign(i % 3, static_cast<double>(x >> 20));
  }
  return cells;
}

struct Store {
  std::string root;
  uint64_t cells = 0;

  Status WritePart(const std::string& directory, uint64_t step,
                   std::string* why) const {
    std::vector<Cell> state = Cells(cells, step);
    CheckpointWriter writer;
    CheckpointOptions options;
    options.chunk_rows = 1024;
    SimulationRecord sim;
    sim.step = step;
    Status s = writer.Open(directory + "/" + PartName(0), options, why);
    if (s == Status::kOk) {
      s = writer.WriteTable<Cell>(
          kTable, cells, [&](uint64_t i) -> Cell& { return state[i]; }, why);
    }
    if (s == Status::kOk) {
      s = writer.WriteRecord(kSimulationRecord, sim, why);
    }
    if (s == Status::kOk) {
      s = writer.Close(why);
    }
    return s;
  }

  Status Save(uint64_t step, std::string* why) const {
    const std::string name = "step-" + std::to_string(step);
    std::string directory;
    SimulationRecord sim;
    sim.step = step;
    Status s = PrepareCheckpoint(root, name, &directory, why);
    if (s == Status::kOk) {
      s = WritePart(directory, step, why);
    }
    return s == Status::kOk ? CommitCheckpoint(root, name, 1, sim, why) : s;
  }

  // The same by a policy, which chooses the folder.
  Status SaveWith(CheckpointSaver* saver, uint64_t step, std::string* saved_in,
                  std::string* why) const {
    SimulationRecord sim;
    sim.step = step;
    return saver->Save(
        "step-" + std::to_string(step), 1, sim,
        [&](const std::string& directory, std::string* problem) {
          return WritePart(directory, step, problem);
        },
        saved_in, why);
  }

  // The step of the newest checkpoint, read whole and compared; 0 if the
  // store has none, or what it names is not whole.
  uint64_t Latest() const {
    FoundCheckpoint found;
    std::string why;
    CheckpointReader reader;
    SimulationRecord sim;
    std::vector<Cell> back(cells);
    Status s = FindLatest(root, &found, &why);
    if (s == Status::kOk && !found.found) {
      return 0;
    }
    if (s == Status::kOk) {
      s = reader.Open(found.part_paths.at(0), {}, &why);
    }
    if (s == Status::kOk) {
      s = reader.ReadRecord(kSimulationRecord, &sim, &why);
    }
    if (s == Status::kOk) {
      s = reader.ReadTable<Cell>(
          kTable, cells, [&](uint64_t i) -> Cell& { return back[i]; }, &why);
    }
    EXPECT_EQ(s, Status::kOk) << why;
    if (s != Status::kOk) {
      return 0;
    }
    const std::vector<Cell> state = Cells(cells, sim.step);
    for (uint64_t i = 0; i < cells; ++i) {
      if (back[i].uid != state[i].uid ||
          back[i].position[2] != state[i].position[2] ||
          back[i].history != state[i].history) {
        ADD_FAILURE() << "cell " << i << " of step " << sim.step;
        return 0;
      }
    }
    return sim.step;
  }
};

std::string TemporaryRoot() {
  std::string pattern = ::testing::TempDir() + "abmio_disk_failure_XXXXXX";
  std::vector<char> buffer(pattern.begin(), pattern.end());
  buffer.push_back('\0');
  const char* made = ::mkdtemp(buffer.data());
  EXPECT_NE(made, nullptr);
  return made == nullptr ? pattern : std::string(made);
}

uint64_t PartBytes(const Store& store, uint64_t step) {
  struct stat st = {};
  const std::string path =
      store.root + "/step-" + std::to_string(step) + "/" + PartName(0);
  EXPECT_EQ(::stat(path.c_str(), &st), 0);
  return static_cast<uint64_t>(st.st_size);
}

// Calls `f` in a child process and returns the status it ended with. The
// child leaves by _exit: after a write that failed, HDF5 1.10 crashes in its
// own clean-up when a process ends (docs/FINDINGS.md).
Status InChild(const std::function<Status()>& f) {
  const pid_t child = ::fork();
  if (child == 0) {
    ::_exit(static_cast<int>(f()));
  }
  int status = 0;
  EXPECT_EQ(::waitpid(child, &status, 0), child);
  EXPECT_TRUE(WIFEXITED(status)) << "killed by signal " << WTERMSIG(status);
  return static_cast<Status>(WEXITSTATUS(status));
}

void LimitFiles(uint64_t bytes) {
  std::signal(SIGXFSZ, SIG_IGN);  // a failed write, not a killed process
  rlimit limit;
  ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &limit), 0);
  limit.rlim_cur = bytes;
  ASSERT_EQ(::setrlimit(RLIMIT_FSIZE, &limit), 0);
}

std::string Text(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f),
                     std::istreambuf_iterator<char>());
}

bool Exists(const std::string& path) {
  struct stat st = {};
  return ::stat(path.c_str(), &st) == 0;
}

// 200 cells fit in HDF5's memory until the file closes; 20,000 do not.
TEST(DiskFailure, APartCutAnywhereIsRefusedAndThePreviousCheckpointStays) {
  for (uint64_t cells : {200u, 20000u}) {
    Store store{TemporaryRoot(), cells};
    std::string why;
    ASSERT_EQ(store.Save(1, &why), Status::kOk) << why;
    Store elsewhere{TemporaryRoot(), cells};
    ASSERT_EQ(elsewhere.Save(2, &why), Status::kOk) << why;
    const uint64_t whole = PartBytes(elsewhere, 2);
    const uint64_t cuts = 40;
    for (uint64_t cut = 0; cut <= cuts; ++cut) {
      // The last one leaves a single byte out.
      const uint64_t bytes = cut == cuts ? whole - 1 : whole * cut / cuts;
      const Status s = InChild([&] {
        LimitFiles(bytes);
        std::string ignored;
        return store.Save(2, &ignored);
      });
      EXPECT_EQ(s, Status::kIo) << bytes << " of " << whole << " bytes";
      ASSERT_EQ(store.Latest(), 1u) << bytes << " of " << whole << " bytes";
      EXPECT_FALSE(Exists(store.root + "/step-2/" + PartName(0) + ".tmp"))
          << "takes room, cut at " << bytes << " of " << whole << " bytes";
    }
    // With room again, the same checkpoint is written over what was left.
    ASSERT_EQ(store.Save(2, &why), Status::kOk) << why;
    EXPECT_EQ(store.Latest(), 2u);
  }
}

// A simulation goes on after a checkpoint it could not write: the next one,
// in the same process, must not suffer from what HDF5 kept of the failed one.
TEST(DiskFailure, TheNextCheckpointInTheSameProcessIsWritten) {
  for (uint64_t cells : {200u, 20000u}) {
    Store store{TemporaryRoot(), cells};
    std::string why;
    ASSERT_EQ(store.Save(1, &why), Status::kOk) << why;
    const uint64_t half = PartBytes(store, 1) / 2;
    const Status s = InChild([&] {
      rlimit before;
      ::getrlimit(RLIMIT_FSIZE, &before);
      for (uint64_t step : {2u, 3u}) {
        LimitFiles(half);
        std::string ignored;
        if (store.Save(step, &ignored) != Status::kIo) {
          return Status::kCorrupt;  // anything but kOk and kIo
        }
        ::setrlimit(RLIMIT_FSIZE, &before);
        const Status next = store.Save(step + 10, &ignored);
        if (next != Status::kOk) {
          return next;
        }
      }
      return Status::kOk;
    });
    EXPECT_EQ(s, Status::kOk);
    EXPECT_EQ(store.Latest(), 13u);
  }
}

// What "try again" rests on: the same checkpoint, saved again by the same
// process once there is room, and HDF5 not keeping the failed file open, which
// would keep its room too.
TEST(DiskFailure, TheSameCheckpointIsSavedAgainInTheSameProcess) {
  for (uint64_t cells : {200u, 20000u}) {
    Store store{TemporaryRoot(), cells};
    std::string why;
    ASSERT_EQ(store.Save(1, &why), Status::kOk) << why;
    const uint64_t whole = PartBytes(store, 1);
    const Status s = InChild([&] {
      rlimit before;
      ::getrlimit(RLIMIT_FSIZE, &before);
      std::string ignored;
      for (uint64_t cut = 0; cut < 10; ++cut) {
        const int free_before = ::dup(0);
        ::close(free_before);
        LimitFiles(whole * cut / 10);
        if (store.Save(2 + cut, &ignored) != Status::kIo) {
          return Status::kCorrupt;
        }
        ::setrlimit(RLIMIT_FSIZE, &before);
        // The lowest free descriptor is the same: nothing was left open.
        const int free_after = ::dup(0);
        ::close(free_after);
        if (free_after != free_before) {
          return Status::kBadIndex;
        }
        const Status again = store.Save(2 + cut, &ignored);
        if (again != Status::kOk) {
          return again;
        }
      }
      return Status::kOk;
    });
    EXPECT_EQ(s, Status::kOk) << ToString(s);
    EXPECT_EQ(store.Latest(), 11u);
  }
}

TEST(DiskFailure, OneFailedWriteIsRefusedWhicheverItIs) {
#ifndef __linux__
  GTEST_SKIP() << "HDF5's calls cannot be replaced from here";
#endif
  Store store{TemporaryRoot(), 3000};
  std::string why;
  pwrite_calls = 0;
  ASSERT_EQ(store.Save(1, &why), Status::kOk) << why;
  const int writes = pwrite_calls;
  if (writes == 0) {
    GTEST_SKIP() << "this HDF5 does not write with pwrite";
  }
  for (int k = 1; k <= writes; ++k) {
    const Status s = InChild([&] {
      pwrite_calls = 0;
      pwrite_to_fail = k;
      std::string ignored;
      return store.Save(2, &ignored);
    });
    EXPECT_EQ(s, Status::kIo) << "write " << k << " of " << writes;
    ASSERT_EQ(store.Latest(), 1u) << "write " << k << " of " << writes;
    EXPECT_FALSE(Exists(store.root + "/step-2/" + PartName(0) + ".tmp"))
        << "write " << k << " of " << writes;
  }
}

TEST(DiskFailure, AFailedFlushIsRefusedAndTheStoreStaysWhole) {
  // Six flushes: the part, the manifest and the pointer, each followed by its
  // directory. The pointer has moved by the sixth, to a checkpoint that is
  // whole: the refusal then says that it might not survive a power cut.
  for (int k = 1; k <= 6; ++k) {
    Store store{TemporaryRoot(), 100};
    std::string why;
    ASSERT_EQ(store.Save(1, &why), Status::kOk) << why;
    fsync_calls = 0;
    fsync_to_fail = k;
    EXPECT_EQ(store.Save(2, &why), Status::kIo) << "flush " << k;
    fsync_to_fail = 0;
    EXPECT_EQ(fsync_calls, k);
    EXPECT_NE(why.find("cannot flush"), std::string::npos) << why;
    EXPECT_EQ(store.Latest(), k == 6 ? 2u : 1u) << "flush " << k;
    // From the second on the part has its name, and is not deleted.
    const std::string part = store.root + "/step-2/" + PartName(0);
    EXPECT_FALSE(Exists(part + ".tmp")) << "flush " << k;
    EXPECT_EQ(Exists(part), k >= 2) << "flush " << k;
    // Once the disk answers again, committing again is enough if the part
    // had taken its name.
    if (k >= 2) {
      EXPECT_EQ(CommitCheckpoint(store.root, "step-2", 1, {}, &why),
                Status::kOk)
          << why;
      EXPECT_EQ(store.Latest(), 2u);
    }
  }
}

// The save policy on failures of the system's own, each write and each flush in
// turn: the checkpoint is always saved, whole, in the folder named.
struct TwoFolders {
  Store first, second;
  std::vector<Notice> log;
  CheckpointSaver saver;

  explicit TwoFolders(uint64_t cells)
      : first{TemporaryRoot(), cells},
        second{TemporaryRoot(), cells},
        saver(Policy()) {}

  SavePolicy Policy() {
    SavePolicy policy;
    policy.folders = {first.root, second.root};
    policy.notify = [this](const Notice& n) { log.push_back(n); };
    return policy;
  }
};

// A run killed at any of a save's flushes, and started again: it finds a whole
// checkpoint, does not wait for anything, and can save the same step again.
// Between the manifest and the pointer that step was refused until 0.6.0, as
// already complete (docs/SAVE-FAILURES.md, decision 11).
TEST(DiskFailure, ARunKilledAtAnyFlushCanSaveThatStepAgain) {
  for (uint64_t saved : {0u, 1u}) {  // also when it is the first checkpoint
    int again = 0;
    for (int k = 1; k <= 10; ++k) {
      Store store{TemporaryRoot(), 100};
      const std::string other = TemporaryRoot();
      std::vector<Notice> log;
      SavePolicy policy;
      policy.folders = {store.root, other};
      policy.notify = [&](const Notice& n) { log.push_back(n); };
      std::string saved_in, why;
      const pid_t child = ::fork();
      if (child == 0) {
        CheckpointSaver saver(policy);
        if (saver.Start(&why) != Status::kOk ||
            (saved == 1 &&
             store.SaveWith(&saver, 1, &saved_in, &why) != Status::kOk)) {
          ::_exit(1);
        }
        fsync_calls = 0;
        fsync_to_die_at = k;
        store.SaveWith(&saver, 2, &saved_in, &why);
        ::_exit(2);  // more flushes expected than there are
      }
      int status = 0;
      ASSERT_EQ(::waitpid(child, &status, 0), child);
      ASSERT_TRUE(WIFEXITED(status));
      ASSERT_EQ(WEXITSTATUS(status), 99) << "flush " << k;

      FoundCheckpoint found;
      ASSERT_EQ(FindNewest(policy, &found, nullptr, &why), Status::kOk) << why;
      EXPECT_TRUE(log.empty()) << log[0].text;
      const uint64_t step = found.found ? found.manifest.step : 0;
      EXPECT_EQ(step, k >= 6 ? 2u : saved) << "flush " << k;
      if (step == 2) {
        continue;  // it was visible before the end
      }
      CheckpointSaver saver(policy);
      ASSERT_EQ(store.SaveWith(&saver, 2, &saved_in, &why), Status::kOk)
          << "flush " << k << ": " << why;
      EXPECT_EQ(saved_in, store.root);
      EXPECT_EQ(store.Latest(), 2u);
      ASSERT_EQ(FindNewest(policy, &found, nullptr, &why), Status::kOk) << why;
      EXPECT_EQ(found.manifest.sequence, saved + 1);
      for (const Notice& n : log) {
        again += n.text.find("is written again") != std::string::npos;
      }
    }
    EXPECT_EQ(again, 2) << "killed at the flushes 4 and 5";
  }
}

TEST(DiskFailure, WithTwoFoldersAFailedFlushLosesNothing) {
  // One failure: of the part's two flushes, which sends the save to the second
  // folder; or of the four of the manifest and the pointer, after which
  // committing once more in the first is enough.
  for (int k = 1; k <= 6; ++k) {
    TwoFolders two(100);
    std::string saved_in, why;
    ASSERT_EQ(two.first.SaveWith(&two.saver, 1, &saved_in, &why), Status::kOk)
        << why;
    fsync_calls = 0;
    fsync_to_fail = k;
    const Status s = two.first.SaveWith(&two.saver, 2, &saved_in, &why);
    fsync_to_fail = 0;
    ASSERT_EQ(s, Status::kOk) << "flush " << k << ": " << why;
    EXPECT_EQ(saved_in, k <= 2 ? two.second.root : two.first.root) << k;
    EXPECT_EQ((k <= 2 ? two.second : two.first).Latest(), 2u) << k;
    FoundCheckpoint found;
    ASSERT_EQ(FindNewest(two.Policy(), &found, nullptr, &why), Status::kOk);
    EXPECT_EQ(found.manifest.step, 2u) << k;
    int told = 0;
    for (const Notice& n : two.log) {
      told += n.text.find("stays in " + two.first.root) != std::string::npos;
    }
    EXPECT_EQ(told, k == 2 ? 1 : 0) << "the part had its name at flush 2";
    for (const Store* store : {&two.first, &two.second}) {
      for (const char* left : {"/latest.tmp", "/step-2/manifest.json.tmp"}) {
        EXPECT_FALSE(Exists(store->root + left)) << "flush " << k;
      }
    }
  }
}

// From the k-th flush on the disk of the first folder is gone for good: the
// second then takes the checkpoint, under a number of its own.
TEST(DiskFailure, WithTwoFoldersALateFailureLeavesTwoNumbers) {
  for (int k = 3; k <= 6; ++k) {
    TwoFolders two(100);
    std::string saved_in, why;
    ASSERT_EQ(two.first.SaveWith(&two.saver, 1, &saved_in, &why), Status::kOk)
        << why;
    fsync_calls = 0;
    fsync_to_fail = k;
    fsync_failures = 2;
    // The second attempt begins with the manifest again, whose first flush
    // is the next call.
    const Status s = two.first.SaveWith(&two.saver, 2, &saved_in, &why);
    fsync_to_fail = 0;
    fsync_failures = 1;
    ASSERT_EQ(s, Status::kOk) << "flush " << k << ": " << why;
    EXPECT_EQ(saved_in, two.second.root) << k;
    EXPECT_EQ(two.second.Latest(), 2u) << k;
    EXPECT_EQ(two.first.Latest(), k == 6 ? 2u : 1u) << k;
    FoundCheckpoint found;
    ASSERT_EQ(FindLatest(two.second.root, &found, &why), Status::kOk) << why;
    EXPECT_EQ(found.manifest.sequence, 3u) << k;
    for (const char* left : {"/latest.tmp", "/step-2/manifest.json.tmp"}) {
      EXPECT_FALSE(Exists(two.first.root + left)) << "flush " << k;
    }
    int told = 0;
    for (const Notice& n : two.log) {
      told +=
          n.text.find(k == 6 ? "is whole in" : "stays in") != std::string::npos;
    }
    EXPECT_EQ(told, 1) << "flush " << k;
  }
}

TEST(DiskFailure, WithTwoFoldersAFailedWriteLosesNothing) {
#ifndef __linux__
  GTEST_SKIP() << "HDF5's calls cannot be replaced from here";
#endif
  std::string saved_in, why;
  Store alone{TemporaryRoot(), 3000};
  pwrite_calls = 0;
  ASSERT_EQ(alone.Save(1, &why), Status::kOk) << why;
  const int writes = pwrite_calls;
  for (int k = 1; k <= writes; ++k) {
    TwoFolders two(3000);
    const Status s = InChild([&] {
      pwrite_calls = 0;
      pwrite_to_fail = k;
      return two.first.SaveWith(&two.saver, 2, &saved_in, &why);
    });
    EXPECT_EQ(s, Status::kOk) << "write " << k << " of " << writes;
    EXPECT_EQ(two.first.Latest(), 0u) << "write " << k;
    ASSERT_EQ(two.second.Latest(), 2u) << "write " << k << " of " << writes;
    FoundCheckpoint found;
    ASSERT_EQ(FindNewest(two.Policy(), &found, nullptr, &why), Status::kOk);
    EXPECT_EQ(found.directory, two.second.root + "/step-2");
  }
}

// The disk is full for both folders until the hook makes room.
TEST(DiskFailure, TheHookMakesRoomAndTheSameSaveGoesThrough) {
  for (uint64_t cells : {200u, 20000u}) {
    Store store{TemporaryRoot(), cells};
    std::string why;
    ASSERT_EQ(store.Save(1, &why), Status::kOk) << why;
    const uint64_t half = PartBytes(store, 1) / 2;
    const Status s = InChild([&] {
      rlimit before;
      ::getrlimit(RLIMIT_FSIZE, &before);
      SavePolicy policy;
      policy.folders = {store.root, TemporaryRoot()};
      policy.notify = [](const Notice&) {};
      policy.on_failure = [&](const SaveFailure& failure) {
        ::setrlimit(RLIMIT_FSIZE, &before);
        SaveAnswer answer;
        answer.what = failure.tried.size() == 2 ? SaveAnswer::kTryAgain
                                                : SaveAnswer::kGiveUp;
        return answer;
      };
      CheckpointSaver saver(policy);
      LimitFiles(half);
      std::string saved_in, ignored;
      return store.SaveWith(&saver, 2, &saved_in, &ignored);
    });
    EXPECT_EQ(s, Status::kOk) << ToString(s);
    EXPECT_EQ(store.Latest(), 2u);
  }
}

TEST(DiskFailure, AFileThatDoesNotFitLeavesTheOldOne) {
  const std::string path = TemporaryRoot() + "/file";
  std::string why;
  ASSERT_EQ(durable::WriteFile(path, "old", &why), Status::kOk) << why;
  rlimit before;
  ASSERT_EQ(::getrlimit(RLIMIT_FSIZE, &before), 0);
  LimitFiles(10);
  const Status s = durable::WriteFile(path, std::string(100, 'x'), &why);
  ASSERT_EQ(::setrlimit(RLIMIT_FSIZE, &before), 0);
  EXPECT_EQ(s, Status::kIo);
  EXPECT_NE(why.find("cannot write"), std::string::npos) << why;
  EXPECT_EQ(Text(path), "old");
}

// Directories where files should go: refused whoever runs the test, where a
// read-only directory would not stop root.
TEST(DiskFailure, WhatStandsInTheWayIsNamed) {
  const std::string root = TemporaryRoot();
  std::string why;
  ASSERT_EQ(durable::MakeDirectories(root + "/a.tmp", &why), Status::kOk);
  EXPECT_EQ(durable::WriteFile(root + "/a", "x", &why), Status::kIo);
  EXPECT_NE(why.find("cannot create " + root + "/a.tmp"), std::string::npos)
      << why;

  ASSERT_EQ(durable::MakeDirectories(root + "/b/c", &why), Status::kOk);
  EXPECT_EQ(durable::WriteFile(root + "/b", "x", &why), Status::kIo);
  EXPECT_NE(why.find("cannot rename"), std::string::npos) << why;

  std::string text;
  bool missing = false;
  EXPECT_EQ(durable::ReadFile(root + "/b", 100, &text, &missing, &why),
            Status::kIo);
  EXPECT_FALSE(missing);
  uint64_t bytes = 0;
  EXPECT_EQ(durable::SizeOf(root + "/b", &bytes, &missing, &why),
            Status::kCorrupt);
  EXPECT_NE(why.find("not a regular file"), std::string::npos) << why;

  ASSERT_EQ(durable::WriteFile(root + "/f", "12345", &why), Status::kOk);
  EXPECT_EQ(durable::ReadFile(root + "/f", 5, &text, &missing, &why),
            Status::kOk);
  EXPECT_EQ(durable::ReadFile(root + "/f", 4, &text, &missing, &why),
            Status::kCorrupt);
  EXPECT_NE(why.find("larger"), std::string::npos) << why;
  EXPECT_EQ(durable::MakeDirectories(root + "/f/g", &why), Status::kIo);
  EXPECT_NE(why.find("cannot create the directory"), std::string::npos) << why;
  EXPECT_EQ(durable::MakeDirectories(root + "/f", &why), Status::kIo);
}

}  // namespace
}  // namespace abmio
