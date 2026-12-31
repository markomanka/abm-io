// SPDX-License-Identifier: Apache-2.0
#include "abmio/store.h"

#include <cstdio>

#include "durable.h"

namespace abmio {
namespace {

Status Fail(Status s, std::string* why, const std::string& message) {
  if (why != nullptr) {
    *why = message;
  }
  return s;
}

std::string Join(const std::string& directory, const std::string& name) {
  if (directory.empty()) {
    return name;
  }
  return directory.back() == '/' ? directory + name : directory + "/" + name;
}

const char* const kManifest = "manifest.json";
const char* const kPointer = "latest";

// What <root>/latest says; `missing` when there is none.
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

}  // namespace

std::string PartName(uint32_t part) {
  char digits[16];
  std::snprintf(digits, sizeof digits, "%05u", static_cast<unsigned>(part));
  return std::string("part-") + digits + ".h5";
}

Status PrepareCheckpoint(const std::string& root, const std::string& checkpoint,
                         std::string* directory, std::string* why) {
  if (!IsCheckpointName(checkpoint)) {
    return Fail(Status::kBadSchema, why,
                "\"" + checkpoint + "\" cannot name a checkpoint");
  }
  Pointer latest;
  bool missing = false;
  Status s = ReadPointer(root, &latest, &missing, why);
  if (s != Status::kOk) {
    return s;
  }
  const std::string d = Join(root, checkpoint);
  s = durable::MakeDirectories(d, why);
  if (s != Status::kOk) {
    return s;
  }
  uint64_t bytes = 0;
  s = durable::SizeOf(Join(d, kManifest), &bytes, &missing, why);
  if (s != Status::kOk) {
    return s;
  }
  if (!missing) {
    return Fail(Status::kBadSchema, why,
                "checkpoint " + checkpoint + " is already complete");
  }
  *directory = d;
  return Status::kOk;
}

Status CommitCheckpoint(const std::string& root, const std::string& checkpoint,
                        uint32_t parts, const SimulationRecord& at,
                        std::string* why) {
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
  // The number comes from the pointer and not from the manifest of the
  // checkpoint before, which may have been deleted to make room.
  Pointer latest;
  bool first = false;
  Status s = ReadPointer(root, &latest, &first, why);
  if (s != Status::kOk) {
    return s;
  }
  if (latest.sequence == UINT64_MAX) {
    return Fail(Status::kCorrupt, why,
                "no number is left after that of " + latest.checkpoint);
  }
  const std::string d = Join(root, checkpoint);
  Manifest manifest;
  manifest.checkpoint = checkpoint;
  manifest.sequence =
      latest.sequence + (latest.checkpoint == checkpoint ? 0 : 1);
  manifest.step = at.step;
  manifest.time = at.time;
  manifest.time_unit = at.time_unit;
  for (uint32_t i = 0; i < parts; ++i) {
    ManifestPart part;
    part.name = PartName(i);
    bool missing = false;
    s = durable::SizeOf(Join(d, part.name), &part.bytes, &missing, why);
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
  s = durable::WriteFile(Join(d, kManifest), ToJson(manifest), why);
  if (s != Status::kOk) {
    return s;
  }
  return durable::WriteFile(Join(root, kPointer),
                            ToJson(Pointer{checkpoint, manifest.sequence}),
                            why);
}

Status FindLatest(const std::string& root, FoundCheckpoint* out,
                  std::string* why) {
  *out = FoundCheckpoint();
  Pointer latest;
  bool missing = false;
  Status s = ReadPointer(root, &latest, &missing, why);
  if (s != Status::kOk || missing) {
    return s;
  }
  const std::string& checkpoint = latest.checkpoint;
  std::string text;
  const std::string d = Join(root, checkpoint);
  s = durable::ReadFile(Join(d, kManifest), kMaxManifestBytes, &text, &missing,
                        why);
  if (s != Status::kOk) {
    return s;
  }
  if (missing) {
    return Fail(Status::kCorrupt, why,
                "the pointer names checkpoint " + checkpoint +
                    ", which has no manifest");
  }
  Manifest manifest;
  s = ParseManifest(text.data(), text.size(), &manifest, why);
  if (s != Status::kOk) {
    return s;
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
    const std::string path = Join(d, part.name);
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
