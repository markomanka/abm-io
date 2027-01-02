// SPDX-License-Identifier: Apache-2.0
#include "abmio/save.h"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <utility>

#include "abmio/store.h"
#include "durable.h"
#include "store_internal.h"
#include "tell.h"

namespace abmio {
namespace {

Status Fail(Status s, std::string* why, const std::string& message) {
  if (why != nullptr) {
    *why = message;
  }
  return s;
}

bool IsMissing(const std::string& path) {
  struct stat st;
  return ::stat(path.c_str(), &st) != 0 && errno == ENOENT;
}

// Two paths to one folder would be a fallback that falls back on nothing.
bool SameFolder(const std::string& a, const std::string& b) {
  struct stat x, y;
  return ::stat(a.c_str(), &x) == 0 && ::stat(b.c_str(), &y) == 0 &&
         x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}

std::string Reasons(const std::vector<FolderFailure>& failures) {
  std::string all;
  for (const FolderFailure& f : failures) {
    all += (all.empty() ? "" : "; ") + f.folder + ": " + f.why;
  }
  return all;
}

}  // namespace

CheckpointSaver::CheckpointSaver(SavePolicy policy)
    : policy_(std::move(policy)) {
  for (const std::string& path : policy_.folders) {
    Folder folder;
    folder.path = path;
    folders_.push_back(std::move(folder));
  }
}

Status CheckpointSaver::Open(const std::string& path, Folder* folder,
                             bool* created, std::string* why) const {
  *created = IsMissing(path);
  Newest told;
  Status s = durable::MakeDirectories(path, why);
  Pointer latest;
  bool missing = false;
  if (s == Status::kOk) {
    s = store::ReadPointer(path, &latest, &missing, why);
  }
  if (s == Status::kOk) {
    s = store::ReadNewest(path, &told, &missing, why);
  }
  if (s == Status::kOk) {
    folder->path = path;
    folder->latest = latest;
    folder->told = told;
    folder->marked = !missing;
    folder->lost = false;
  }
  return s;
}

Status CheckpointSaver::Start(std::string* why) {
  started_ = false;
  if (folders_.empty()) {
    return Fail(Status::kBadSchema, why, "the save policy has no folder");
  }
  Status first = Status::kOk;
  std::vector<FolderFailure> failures;
  std::vector<std::string> created;
  for (std::size_t i = 0; i < folders_.size(); ++i) {
    Folder& folder = folders_[i];
    std::string problem;
    bool is_new = false;
    Status s = Open(folder.path, &folder, &is_new, &problem);
    for (std::size_t k = 0; k < i && s == Status::kOk; ++k) {
      if (SameFolder(folder.path, folders_[k].path)) {
        s = Status::kBadSchema;
        problem = "is the same folder as " + folders_[k].path;
      }
    }
    if (s != Status::kOk) {
      failures.push_back({folder.path, problem});
      first = first == Status::kOk ? s : first;
      continue;
    }
    highest_ =
        std::max({highest_, folder.latest.sequence, folder.told.sequence});
    if (folder.told.sequence > newest_.sequence) {
      newest_ = folder.told;
    }
    if (is_new) {
      created.push_back(folder.path);
    }
  }
  for (const std::string& path : created) {
    if (highest_ == 0) {
      Tell(policy_.notify, Notice::kInfo,
           "The folder " + path + " was created.");
    } else {
      Tell(policy_.notify, Notice::kWarning,
           "The folder " + path +
               " did not exist and was created, although this run has "
               "checkpoints up to number " +
               std::to_string(highest_) +
               " elsewhere. If it is on a disk that is not connected, stop, "
               "connect the disk and start again.");
    }
  }
  if (first != Status::kOk) {
    return Fail(first, why,
                "checkpoints cannot be saved as asked: " + Reasons(failures));
  }
  // A folder used without this class, or whose file `newest` could not be
  // written, may hold a newer one than any folder was told of.
  for (const Folder& folder : folders_) {
    Manifest manifest;
    bool missing = false;
    if (folder.latest.sequence > newest_.sequence &&
        store::ReadManifest(folder.path, folder.latest.checkpoint, &manifest,
                            &missing, nullptr) == Status::kOk &&
        !missing && manifest.sequence == folder.latest.sequence) {
      newest_.sequence = manifest.sequence;
      newest_.checkpoint = manifest.checkpoint;
      newest_.step = manifest.step;
      newest_.time = manifest.time;
      newest_.time_unit = manifest.time_unit;
      newest_.folder = FolderText(folder.path);
    }
  }
  started_ = true;
  TellFolders();
  return Status::kOk;
}

// Writes `newest` in every folder that is still the one it was. Warns once of
// each that cannot be told, until it can again.
void CheckpointSaver::TellFolders() {
  newest_.folders.clear();
  for (const Folder& folder : folders_) {
    newest_.folders.push_back(FolderText(folder.path));
  }
  for (Folder& folder : folders_) {
    std::string why;
    Status s = Check(&folder, &why);
    if (s == Status::kOk && !(folder.marked && folder.told == newest_)) {
      const std::string path = store::Join(folder.path, store::kNewest);
      s = durable::WriteFile(path, ToJson(newest_), &why);
      if (s == Status::kOk) {
        folder.told = newest_;
        folder.marked = true;
      } else {
        DeleteTemporary(path + ".tmp");
      }
    }
    if (s != Status::kOk && !folder.lost) {
      Tell(policy_.notify, Notice::kWarning,
           "The folder " + folder.path +
               " could not be told which checkpoint is the newest: " + why +
               ". Checkpoints may not be saved there either.");
    }
    folder.lost = s != Status::kOk;
  }
}

// Whether the folder is still the one it was. It may have a newer `latest`
// than we wrote, if the simulator commits there by itself, but not an older one
// and not none. If it had none yet, its file `newest` tells it from the empty
// folder that stays when a disk is unmounted.
Status CheckpointSaver::Check(Folder* folder, std::string* why) {
  if (IsMissing(folder->path)) {
    return Fail(Status::kIo, why, "the folder is missing");
  }
  Pointer now;
  bool missing = false;
  const Status s = store::ReadPointer(folder->path, &now, &missing, why);
  if (s != Status::kOk) {
    return s;
  }
  if (now.sequence < folder->latest.sequence) {
    return Fail(Status::kIo, why,
                "the folder is not as it was: its `latest` named checkpoint " +
                    folder->latest.checkpoint + ", number " +
                    std::to_string(folder->latest.sequence) + ", and now " +
                    (missing ? "there is none"
                             : "names " + now.checkpoint + ", number " +
                                   std::to_string(now.sequence)));
  }
  if (missing && folder->marked) {
    uint64_t bytes = 0;
    bool no_mark = false;
    const Status m = durable::SizeOf(store::Join(folder->path, store::kNewest),
                                     &bytes, &no_mark, why);
    if (m != Status::kOk) {
      return m;
    }
    if (no_mark) {
      return Fail(Status::kIo, why,
                  "the folder is not as it was: its file `newest` is gone");
    }
  }
  folder->latest = now;
  highest_ = std::max(highest_, now.sequence);
  return Status::kOk;
}

void CheckpointSaver::DeleteTemporary(const std::string& path) const {
  uint64_t bytes = 0;
  bool missing = false;
  std::string why;
  const Status s = durable::Remove(path, &bytes, &missing, &why);
  if (s == Status::kOk && !missing) {
    Tell(policy_.notify, Notice::kInfo,
         "The unfinished file " + path + " (" + std::to_string(bytes) +
             " bytes) was deleted.");
  } else if (s == Status::kIo) {
    Tell(policy_.notify, Notice::kWarning,
         "The unfinished file " + path + " could not be deleted: " + why +
             ". It may be deleted by hand.");
  }  // Otherwise it is not there, or not a file, and so not ours.
}

Status CheckpointSaver::Commit(Folder* folder, const std::string& checkpoint,
                               uint32_t parts, const SimulationRecord& at,
                               std::string* why) {
  if (folder->sequence == 0) {
    // A number of its own in each folder, so that no two copies share one.
    if (highest_ == UINT64_MAX) {
      return Fail(Status::kCorrupt, why, "no number is left for a checkpoint");
    }
    folder->sequence = ++highest_;
  }
  Status s = store::CommitAs(folder->path, checkpoint, parts, at,
                             folder->sequence, why);
  if (s != Status::kOk) {
    // The parts are whole, and only small files are missing: once more here
    // costs nothing beside writing everything again elsewhere.
    const std::string before = why == nullptr ? "" : *why;
    s = store::CommitAs(folder->path, checkpoint, parts, at, folder->sequence,
                        why);
    if (s == Status::kOk) {
      Tell(policy_.notify, Notice::kInfo,
           "Checkpoint " + checkpoint + " was completed in " + folder->path +
               " at the second attempt; the first failed: " + before + ".");
    }
  }
  if (s == Status::kOk) {
    folder->latest = Pointer{checkpoint, folder->sequence};
    folder->unfinished.erase(checkpoint);
    return s;
  }
  folder->unfinished.insert(checkpoint);
  DeleteTemporary(store::Join(store::Join(folder->path, checkpoint),
                              std::string(store::kManifest) + ".tmp"));
  DeleteTemporary(
      store::Join(folder->path, std::string(store::kPointer) + ".tmp"));
  // If only the last flush failed the pointer has moved, and the parts must
  // not be written over; otherwise they are written again the next time.
  Pointer now;
  bool missing = false;
  std::string ignored;
  folder->written = store::ReadPointer(folder->path, &now, &missing,
                                       &ignored) == Status::kOk &&
                    now.checkpoint == checkpoint;
  return s;
}

// `hopeless` is set if no other folder would do either.
Status CheckpointSaver::TryIn(Folder* folder, const std::string& checkpoint,
                              uint32_t parts, const SimulationRecord& at,
                              const WriteParts& write, bool* hopeless,
                              std::string* why) {
  Status s = Check(folder, why);
  if (s != Status::kOk) {
    return s;
  }
  if (!folder->written) {
    std::string directory;
    bool again = false;
    s = store::PrepareIn(folder->path, checkpoint,
                         folder->unfinished.count(checkpoint) != 0, &directory,
                         &again, why);
    if (s == Status::kBadSchema) {
      *hopeless = true;
      return s;
    }
    if (s != Status::kOk) {
      return s;
    }
    if (again && folder->unfinished.count(checkpoint) == 0) {
      Tell(policy_.notify, Notice::kInfo,
           "Checkpoint " + checkpoint + " in " + folder->path +
               " was left unfinished by a run that stopped, and is written "
               "again.");
    }
    folder->attempted = true;
    s = write(directory, why);
    if (s != Status::kOk) {
      *hopeless = s != Status::kIo;
      return s;
    }
    folder->written = true;
  }
  return Commit(folder, checkpoint, parts, at, why);
}

// The folder the hook named, put first if it can be used.
Status CheckpointSaver::UseFirst(const std::string& path, std::string* why) {
  for (const Folder& known : folders_) {
    if (known.path == path && IsMissing(path)) {
      return Fail(Status::kIo, why, "the folder is missing");
    }
  }
  Folder folder;
  bool created = false;
  const Status s = Open(path, &folder, &created, why);
  if (s != Status::kOk) {
    return s;
  }
  if (created) {
    Tell(policy_.notify, Notice::kInfo, "The folder " + path + " was created.");
  }
  highest_ = std::max({highest_, folder.latest.sequence, folder.told.sequence});
  for (std::size_t i = 0; i < folders_.size(); ++i) {
    if (SameFolder(path, folders_[i].path)) {
      // Known already, and named on purpose: taken as it is now.
      folders_[i].latest = folder.latest;
      folders_[i].told = folder.told;
      folders_[i].marked = folder.marked;
      std::rotate(folders_.begin(), folders_.begin() + std::ptrdiff_t(i),
                  folders_.begin() + std::ptrdiff_t(i) + 1);
      return s;
    }
  }
  folders_.insert(folders_.begin(), std::move(folder));
  return s;
}

void CheckpointSaver::TellWhatStays(const std::string& checkpoint,
                                    uint32_t parts,
                                    const std::string& saved_in) const {
  for (const Folder& folder : folders_) {
    if (!folder.attempted || folder.path == saved_in) {
      continue;
    }
    const std::string directory = store::Join(folder.path, checkpoint);
    if (folder.written) {
      Tell(policy_.notify, Notice::kWarning,
           "Checkpoint " + checkpoint + " is whole in " + directory +
               " too, as number " + std::to_string(folder.sequence) +
               ", but it may not survive a power cut.");
      continue;
    }
    uint64_t total = 0;
    for (uint32_t i = 0; i < parts; ++i) {
      uint64_t bytes = 0;
      bool missing = false;
      if (durable::SizeOf(store::Join(directory, PartName(i)), &bytes, &missing,
                          nullptr) == Status::kOk &&
          !missing) {
        total += bytes;
      }
    }
    if (total != 0) {
      Tell(policy_.notify, Notice::kWarning,
           "What was written of checkpoint " + checkpoint + " stays in " +
               directory + " (" + std::to_string(total) +
               " bytes). It is not a checkpoint, and may be deleted by hand.");
    }
  }
}

Status CheckpointSaver::Save(const std::string& checkpoint, uint32_t parts,
                             const SimulationRecord& at,
                             const WriteParts& write, std::string* saved_in,
                             std::string* why) {
  // What no folder would accept is refused before the state is written.
  if (!IsCheckpointName(checkpoint)) {
    return Fail(Status::kBadSchema, why,
                "\"" + checkpoint + "\" cannot name a checkpoint");
  }
  if (!IsManifestTime(at.time, at.time_unit)) {
    return Fail(Status::kBadSchema, why,
                "checkpoint " + checkpoint +
                    " has a time or a unit of time that a manifest cannot "
                    "carry");
  }
  if (!started_) {
    const Status s = Start(why);
    if (s != Status::kOk) {
      return s;
    }
  }
  for (Folder& folder : folders_) {
    folder.attempted = false;
    folder.written = false;
    folder.sequence = 0;
  }
  SaveFailure failure;
  failure.checkpoint = checkpoint;
  bool failed = false;
  bool try_folders = true;
  for (;;) {
    for (std::size_t i = 0; try_folders && i < folders_.size(); ++i) {
      Folder& folder = folders_[i];
      std::string problem;
      bool hopeless = false;
      const Status s =
          TryIn(&folder, checkpoint, parts, at, write, &hopeless, &problem);
      if (s == Status::kOk) {
        if (failed) {
          Tell(policy_.notify, Notice::kInfo,
               "Checkpoint " + checkpoint + " was saved in " + folder.path +
                   ".");
        }
        TellWhatStays(checkpoint, parts, folder.path);
        newest_.sequence = folder.sequence;
        newest_.folder = FolderText(folder.path);
        newest_.checkpoint = checkpoint;
        newest_.step = at.step;
        newest_.time = at.time;
        newest_.time_unit = at.time_unit;
        const std::string path = folder.path;
        TellFolders();
        if (saved_in != nullptr) {
          *saved_in = path;
        }
        return s;
      }
      if (hopeless) {
        TellWhatStays(checkpoint, parts, "");
        return Fail(s, why, folder.path + ": " + problem);
      }
      failed = true;
      folder.lost = true;  // said below, or in the answer
      failure.tried.push_back({folder.path, problem});
      if (i + 1 < folders_.size()) {
        Tell(policy_.notify, Notice::kWarning,
             "Checkpoint " + checkpoint + " could not be saved in " +
                 folder.path + ": " + problem + ". Trying " +
                 folders_[i + 1].path + ".");
      }
    }
    SaveAnswer answer;
    if (policy_.on_failure) {
      try {
        answer = policy_.on_failure(failure);
      } catch (...) {
        answer = SaveAnswer();  // nobody to ask is the same as giving up
      }
    }
    if (answer.what == SaveAnswer::kGiveUp) {
      const std::string message =
          "checkpoint " + checkpoint +
          " could not be saved: " + Reasons(failure.tried);
      TellWhatStays(checkpoint, parts, "");
      Tell(policy_.notify, Notice::kError, message + ".");
      return Fail(Status::kIo, why, message);
    }
    failure.tried.clear();
    try_folders = true;
    if (answer.what == SaveAnswer::kUseFolder) {
      std::string problem;
      if (UseFirst(answer.folder, &problem) != Status::kOk) {
        // Ask again at once: the others have only just failed.
        failure.tried.push_back({answer.folder, problem});
        try_folders = false;
      }
    }
  }
}

}  // namespace abmio
