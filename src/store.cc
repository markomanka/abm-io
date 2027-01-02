// SPDX-License-Identifier: Apache-2.0
#include "abmio/store.h"

#include <cstdio>

#include "durable.h"
#include "store_internal.h"

namespace abmio {
namespace {

Status Fail(Status s, std::string* why, const std::string& message) {
  if (why != nullptr) {
    *why = message;
  }
  return s;
}

Status CheckName(const std::string& checkpoint, std::string* why) {
  return IsCheckpointName(checkpoint)
             ? Status::kOk
             : Fail(Status::kBadSchema, why,
                    "\"" + checkpoint + "\" cannot name a checkpoint");
}

}  // namespace

std::string PartName(uint32_t part) {
  char digits[16];
  std::snprintf(digits, sizeof digits, "%05u", static_cast<unsigned>(part));
  return std::string("part-") + digits + ".h5";
}

namespace store {

const char* const kManifest = "manifest.json";
const char* const kPointer = "latest";
const char* const kNewest = "newest";

std::string Join(const std::string& directory, const std::string& name) {
  if (directory.empty()) {
    return name;
  }
  return directory.back() == '/' ? directory + name : directory + "/" + name;
}

Status ReadPointer(const std::string& root, Pointer* out, bool* missing,
                   std::string* why) {
  std::string text;
  Status s = durable::ReadFile(Join(root, kPointer), kMaxManifestBytes, &text,
                               missing, why);
  if (s != Status::kOk || *missing) {
    return s;
  }
  std::string problem;
  s = ParsePointer(text.data(), text.size(), out, &problem);
  return s == Status::kOk ? s
                          : Fail(s, why, Join(root, kPointer) + ": " + problem);
}

Status ReadNewest(const std::string& root, Newest* out, bool* missing,
                  std::string* why) {
  std::string text;
  Status s = durable::ReadFile(Join(root, kNewest), kMaxManifestBytes, &text,
                               missing, why);
  if (s != Status::kOk || *missing) {
    return s;
  }
  std::string problem;
  s = ParseNewest(text.data(), text.size(), out, &problem);
  return s == Status::kOk ? s
                          : Fail(s, why, Join(root, kNewest) + ": " + problem);
}

Status ReadManifest(const std::string& root, const std::string& checkpoint,
                    Manifest* out, bool* missing, std::string* why) {
  std::string text;
  const Status s = durable::ReadFile(Join(Join(root, checkpoint), kManifest),
                                     kMaxManifestBytes, &text, missing, why);
  if (s != Status::kOk || *missing) {
    return s;
  }
  return ParseManifest(text.data(), text.size(), out, why);
}

namespace {

// Whether a checkpoint that has a manifest was never visible in this folder:
// the run was killed, or the disk failed, between the manifest and the
// pointer. Numbers only go up, so the pointer has then not reached this one's.
// A folder that has no pointer has either never had a visible checkpoint or
// lost the pointer. `newest` tells these apart, since it is written before the
// first checkpoint and after each; without it nothing is assumed.
Status NeverVisible(const std::string& root, const std::string& checkpoint,
                    const Pointer& latest, bool* never, std::string* why) {
  *never = false;
  Manifest manifest;
  bool missing = false;
  Status s = ReadManifest(root, checkpoint, &manifest, &missing, why);
  if (s == Status::kIo) {
    return s;
  }
  if (s != Status::kOk || missing || manifest.checkpoint != checkpoint) {
    return Status::kOk;  // not one this abm-io wrote here: left alone
  }
  if (latest.sequence != 0) {
    *never =
        latest.checkpoint != checkpoint && manifest.sequence >= latest.sequence;
    return Status::kOk;
  }
  Newest newest;
  s = ReadNewest(root, &newest, &missing, why);
  if (s == Status::kIo) {
    return s;
  }
  *never = s == Status::kOk && !missing && manifest.sequence > newest.sequence;
  return Status::kOk;
}

}  // namespace

Status PrepareIn(const std::string& root, const std::string& checkpoint,
                 bool reopen, std::string* directory, bool* again,
                 std::string* why) {
  *again = false;
  Status s = CheckName(checkpoint, why);
  if (s != Status::kOk) {
    return s;
  }
  Pointer latest;
  bool missing = false;
  s = ReadPointer(root, &latest, &missing, why);
  if (s != Status::kOk) {
    return s;
  }
  const std::string d = Join(root, checkpoint);
  s = durable::MakeDirectory(d, why);
  if (s != Status::kOk) {
    return s;
  }
  uint64_t bytes = 0;
  s = durable::SizeOf(Join(d, kManifest), &bytes, &missing, why);
  if (s != Status::kOk) {
    return s;
  }
  if (!missing) {
    *again = reopen && latest.checkpoint != checkpoint;
    if (!*again) {
      s = NeverVisible(root, checkpoint, latest, again, why);
      if (s != Status::kOk) {
        return s;
      }
    }
    if (!*again) {
      return Fail(Status::kBadSchema, why,
                  "checkpoint " + checkpoint + " is already complete");
    }
  }
  *directory = d;
  return Status::kOk;
}

Status CommitAs(const std::string& root, const std::string& checkpoint,
                uint32_t parts, const SimulationRecord& at, uint64_t sequence,
                std::string* why) {
  const std::string d = Join(root, checkpoint);
  Manifest manifest;
  manifest.checkpoint = checkpoint;
  manifest.sequence = sequence;
  manifest.step = at.step;
  manifest.time = at.time;
  manifest.time_unit = at.time_unit;
  for (uint32_t i = 0; i < parts; ++i) {
    ManifestPart part;
    part.name = PartName(i);
    bool missing = false;
    const Status s =
        durable::SizeOf(Join(d, part.name), &part.bytes, &missing, why);
    if (s != Status::kOk) {
      return s;
    }
    if (missing) {
      return Fail(Status::kIo, why,
                  "checkpoint " + checkpoint + " is not complete: " +
                      part.name + " has not been closed");
    }
    manifest.parts.push_back(part);
  }
  const Status s =
      durable::WriteFile(Join(d, kManifest), ToJson(manifest), why);
  if (s != Status::kOk) {
    return s;
  }
  return durable::WriteFile(Join(root, kPointer),
                            ToJson(Pointer{checkpoint, manifest.sequence}),
                            why);
}

}  // namespace store

Status PrepareCheckpoint(const std::string& root, const std::string& checkpoint,
                         std::string* directory, std::string* why) {
  // The name and the pointer are checked before anything is created.
  Status s = CheckName(checkpoint, why);
  Pointer latest;
  bool missing = false;
  if (s == Status::kOk) {
    s = store::ReadPointer(root, &latest, &missing, why);
  }
  if (s == Status::kOk) {
    s = durable::MakeDirectories(root.empty() ? "." : root, why);
  }
  bool again = false;
  return s == Status::kOk
             ? store::PrepareIn(root, checkpoint, false, directory, &again, why)
             : s;
}

Status CommitCheckpoint(const std::string& root, const std::string& checkpoint,
                        uint32_t parts, const SimulationRecord& at,
                        std::string* why) {
  Status s = CheckName(checkpoint, why);
  if (s != Status::kOk) {
    return s;
  }
  if (!IsManifestTime(at.time, at.time_unit)) {
    return Fail(Status::kBadSchema, why,
                "checkpoint " + checkpoint +
                    " has a time or a unit of time that a manifest cannot "
                    "carry");
  }
  // The number comes from the pointer and not from the manifest of the
  // checkpoint before, which may have been deleted to make room.
  Pointer latest;
  bool first = false;
  s = store::ReadPointer(root, &latest, &first, why);
  if (s != Status::kOk) {
    return s;
  }
  if (latest.sequence == UINT64_MAX) {
    return Fail(Status::kCorrupt, why,
                "no number is left after that of " + latest.checkpoint);
  }
  return store::CommitAs(
      root, checkpoint, parts, at,
      latest.sequence + (latest.checkpoint == checkpoint ? 0 : 1), why);
}

Status FindLatest(const std::string& root, FoundCheckpoint* out,
                  std::string* why) {
  *out = FoundCheckpoint();
  Pointer latest;
  bool missing = false;
  Status s = store::ReadPointer(root, &latest, &missing, why);
  if (s != Status::kOk || missing) {
    return s;
  }
  const std::string& checkpoint = latest.checkpoint;
  const std::string d = store::Join(root, checkpoint);
  Manifest manifest;
  s = store::ReadManifest(root, checkpoint, &manifest, &missing, why);
  if (s != Status::kOk) {
    return s;
  }
  if (missing) {
    return Fail(Status::kCorrupt, why,
                "the pointer names checkpoint " + checkpoint +
                    ", which has no manifest");
  }
  if (manifest.checkpoint != checkpoint) {
    return Fail(
        Status::kCorrupt, why,
        "the manifest of " + checkpoint + " names " + manifest.checkpoint);
  }
  if (manifest.sequence != latest.sequence) {
    return Fail(Status::kCorrupt, why,
                "the manifest of " + checkpoint + " says it is number " +
                    std::to_string(manifest.sequence) + ", the pointer " +
                    std::to_string(latest.sequence));
  }
  std::vector<std::string> paths;
  for (const ManifestPart& part : manifest.parts) {
    const std::string path = store::Join(d, part.name);
    uint64_t bytes = 0;
    s = durable::SizeOf(path, &bytes, &missing, why);
    if (s != Status::kOk) {
      return s;
    }
    if (missing || bytes != part.bytes) {
      return Fail(Status::kCorrupt, why,
                  "checkpoint " + checkpoint + " lists " + part.name +
                      (missing ? ", which is missing"
                               : ", whose size differs from the manifest's"));
    }
    paths.push_back(path);
  }
  out->found = true;
  out->directory = d;
  out->manifest = std::move(manifest);
  out->part_paths = std::move(paths);
  return Status::kOk;
}

}  // namespace abmio
