// SPDX-License-Identifier: Apache-2.0
// Saving a checkpoint when a disk is full or a folder has gone
// (docs/SAVE-FAILURES.md): folders tried in order, a hook that may ask the
// user when all of them have failed, and messages for the simulator's log.
//
// For a run of a single process. Until abm-io can look for the newest
// checkpoint in several folders (FindNewest in that note, not built yet), a
// run restarted after saving in a second folder has to be pointed at it.
#pragma once
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "abmio/manifest.h"
#include "abmio/notice.h"
#include "abmio/records.h"
#include "abmio/status.h"

namespace abmio {

struct FolderFailure {
  std::string folder;
  std::string why;
};

/// What the hook is told: every folder tried since it was last asked.
struct SaveFailure {
  std::string checkpoint;
  std::vector<FolderFailure> tried;
};

/// What the hook answers.
struct SaveAnswer {
  enum What : uint8_t { kGiveUp, kTryAgain, kUseFolder };
  What what = kGiveUp;
  std::string folder;  ///< for kUseFolder; tried first from then on
};

/// The simulator's choices, made before the run.
struct SavePolicy {
  /// The folders a checkpoint may be saved in, in the order they are tried at
  /// every save. Each is a root as in abmio/store.h, used by one run only.
  std::vector<std::string> folders;
  /// Called when a save has failed in every folder. It may take its time, for
  /// instance to ask the user. Empty: give up. So does an exception it throws.
  /// It must not call the object that called it.
  std::function<SaveAnswer(const SaveFailure&)> on_failure = nullptr;
  Notify notify = nullptr;  ///< where messages go (abmio/notice.h)
};

/// Saves the checkpoints of one simulation by a policy, and remembers between
/// one save and the next what the folders cannot be asked when they are gone:
/// the highest number given. One object for each simulation, used by one thread
/// at a time.
class CheckpointSaver {
 public:
  /// Writes this process's parts into `directory`, part i as PartName(i),
  /// each closed. It may be called more than once for one checkpoint and must
  /// write the same state each time. kIo means that the folder failed and
  /// another may do; any other failure ends the save.
  using WriteParts =
      std::function<Status(const std::string& directory, std::string* why)>;

  explicit CheckpointSaver(SavePolicy policy);
  CheckpointSaver(const CheckpointSaver&) = delete;
  CheckpointSaver& operator=(const CheckpointSaver&) = delete;

  /// Checks every folder, and creates those that do not exist: to be called
  /// before the simulation starts, when a refusal costs least. Refused if any
  /// folder cannot be used, or has a `latest` that cannot be read or has no
  /// number, since checkpoints could then not be numbered. `why` names every
  /// such folder. Called again, it takes the folders as they are then.
  Status Start(std::string* why);

  /// Saves a checkpoint of `parts` parts in the first folder that takes it,
  /// and sets `saved_in` to that folder. Calls Start if that has not succeeded.
  ///
  /// A folder that fails is left for the next one, with a warning: also one
  /// that has gone since Start, or lost its `latest`, or whose `latest` cannot
  /// be read. No folder is created here, since a missing one may be a disk
  /// that is no longer connected. If all fail, the hook decides; given up,
  /// the answer is kIo and `why` has every folder's reason. A checkpoint or a
  /// time that no folder would accept is refused at once, and so is a name
  /// that a folder already has.
  ///
  /// Numbers go up from one folder to another, and may leave gaps. A folder
  /// that failed late may keep a finished part, or even a whole checkpoint;
  /// a warning says so, and abm-io deletes neither.
  Status Save(const std::string& checkpoint, uint32_t parts,
              const SimulationRecord& at, const WriteParts& write,
              std::string* saved_in, std::string* why);

 private:
  struct Folder {
    std::string path;
    Pointer latest;  // as last read there; number 0 if there was none
    std::set<std::string> unfinished;  // ours, whose commit failed
    bool attempted = false;            // the save under way has written here
    bool written = false;              // the save under way has its parts here
    uint64_t sequence = 0;             // and this number here, once it has one
  };

  Status Open(const std::string& path, Folder* folder, bool* created,
              std::string* why) const;
  Status Check(Folder* folder, std::string* why);
  Status TryIn(Folder* folder, const std::string& checkpoint, uint32_t parts,
               const SimulationRecord& at, const WriteParts& write,
               bool* hopeless, std::string* why);
  Status Commit(Folder* folder, const std::string& checkpoint, uint32_t parts,
                const SimulationRecord& at, std::string* why);
  Status UseFirst(const std::string& path, std::string* why);
  void TellWhatStays(const std::string& checkpoint, uint32_t parts,
                     const std::string& saved_in) const;
  void DeleteTemporary(const std::string& path) const;

  SavePolicy policy_;
  std::vector<Folder> folders_;
  uint64_t highest_ = 0;  // the highest number seen or given
  bool started_ = false;
};

}  // namespace abmio
