// SPDX-License-Identifier: Apache-2.0
// Saving a checkpoint when a disk is full or a folder has gone
// (docs/SAVE-FAILURES.md): folders tried in order, a hook that may ask the
// user when all of them have failed, and messages for the simulator's log.
//
// And restarting from the newest checkpoint of all those folders, which may
// have to wait for one that is missing: FindNewest first, then a
// CheckpointSaver to go on saving.
//
// For a run of a single process.
#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "abmio/manifest.h"
#include "abmio/notice.h"
#include "abmio/records.h"
#include "abmio/status.h"
#include "abmio/store.h"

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

/// What the restart hook is told.
struct MissingFolders {
  /// The folders that cannot be read, or are empty and should not be. None, if
  /// every folder can be read and the newest checkpoint is in none of them.
  std::vector<FolderFailure> folders;
  Newest newest;  ///< the newest checkpoint heard of; sequence 0: none
  Pointer here;   ///< the newest that can be read; sequence 0: none
  /// How long abm-io goes on waiting if the answer is kWait. 0 if the limit has
  /// been reached, or is 0, or if waiting cannot help.
  std::chrono::seconds wait{0};
  std::string message;  ///< all of it in sentences, to show to a person
};

/// What the restart hook answers.
struct MissingAnswer {
  enum What : uint8_t {
    kStop,      ///< stop the restart
    kWait,      ///< look again, and wait; at the limit, as long once more
    kGoOn,      ///< restart from the newest that can be read
    kUseFolder  ///< look in `folder` too
  };
  What what = kStop;
  std::string folder;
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

  /// At a restart, how long to wait for a folder that cannot be read. Waiting
  /// uses up an allocation on a cluster. 0: do not wait.
  std::chrono::seconds wait_for_folders{600};
  /// What the simulator's users call that limit, for the messages.
  std::string wait_option_name = "wait_for_folders";
  /// Called at a restart when a folder is missing: once before waiting, and at
  /// the limit. Empty: wait, and stop at the limit. An exception it throws
  /// counts as having no hook. While it runs, abm-io does not look again.
  std::function<MissingAnswer(const MissingFolders&)> on_missing = nullptr;
};

/// Saves the checkpoints of one simulation by a policy, and remembers between
/// one save and the next what the folders cannot be asked when they are gone:
/// the highest number given. One object for each simulation, used by one thread
/// at a time.
///
/// After each save it also tells every folder it can reach which checkpoint is
/// now the newest and where, in the small file <folder>/newest. FindNewest
/// reads it. Where it cannot be written a warning says so, once, and the save
/// has succeeded all the same.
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
  /// such folder. Called again, it takes the folders as they are then. It also
  /// writes the file `newest` in each, by which a folder that is later found
  /// empty, its disk unmounted, is told from one never used.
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
  ///
  /// A checkpoint of this name that a killed run left behind, and that was
  /// never visible, is written over, with a message.
  Status Save(const std::string& checkpoint, uint32_t parts,
              const SimulationRecord& at, const WriteParts& write,
              std::string* saved_in, std::string* why);

 private:
  struct Folder {
    std::string path;
    Pointer latest;       // as last read there; number 0 if there was none
    Newest told;          // its file `newest`, as last read or written
    bool marked = false;  // whether it has that file
    bool lost = false;    // a warning has said that it cannot be used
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
  void TellFolders();
  Status UseFirst(const std::string& path, std::string* why);
  void TellWhatStays(const std::string& checkpoint, uint32_t parts,
                     const std::string& saved_in) const;
  void DeleteTemporary(const std::string& path) const;

  SavePolicy policy_;
  std::vector<Folder> folders_;
  Newest newest_;         // what the folders are told
  uint64_t highest_ = 0;  // the highest number seen or given
  bool started_ = false;
};

/// Finds the newest checkpoint of all the policy's folders, to restart a run.
/// To be called when a restart is wanted, before CheckpointSaver::Start, which
/// creates folders; this creates and changes nothing. kOk with out->found
/// false means that every folder can be read and the run has no checkpoint.
///
/// If a folder cannot be read, or is empty although the run has used it, or if
/// another folder was told of a newer checkpoint than any that can be read, the
/// restart does not quietly go on from an older one. It warns, asks the hook
/// `on_missing` if there is one, and waits for the folder up to
/// `wait_for_folders`; then it stops with kIo. Only the hook can make it go on,
/// and `unreachable` then lists what was left out; empty otherwise. It may be
/// null. A folder that cannot be read and that the run has never used is not
/// waited for, if the others know all the folders the run has used.
///
/// A folder whose `latest` or `newest` is damaged, and a newest checkpoint that
/// is not whole, are refused at once.
Status FindNewest(const SavePolicy& policy, FoundCheckpoint* out,
                  std::vector<std::string>* unreachable, std::string* why);

}  // namespace abmio
