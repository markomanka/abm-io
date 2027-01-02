// SPDX-License-Identifier: Apache-2.0
// The small files of a store of checkpoints. Two of them make a checkpoint
// visible only when it is complete (docs/INTEGRATION.md, "A checkpoint becomes
// visible only when it is complete"; docs/RATIONALE.md, entry 10): the
// manifest, which lists a checkpoint's parts, and the pointer, which names the
// newest checkpoint of its folder. The third, `newest`, tells a folder where
// the newest checkpoint of the whole run is, when the run saves in several
// (docs/SAVE-FAILURES.md).
//
// All are JSON of a fixed shape, so that `cat` shows them and any language
// reads them. They are read from files that may be damaged or hostile, so
// the parsers accept that shape and nothing else: no unknown or repeated keys,
// no escapes, names only from IsCheckpointName's alphabet, numbers that fit in
// 64 bits, at most kMaxManifestBytes of text. Each carries a format version;
// a file of any other version is refused with the version named. Format 1,
// written until 0.5.2, numbered nothing, so where a run has several folders
// nothing could say which checkpoint was the newest; no simulator had used it,
// and it is not read (docs/SAVE-FAILURES.md).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "abmio/status.h"

namespace abmio {

constexpr uint32_t kManifestFormat = 2;
constexpr uint32_t kPointerFormat = 2;
constexpr uint32_t kNewestFormat = 1;
constexpr std::size_t kMaxManifestBytes = std::size_t{16} << 20;

/// Whether `name` may name a checkpoint or a part: 1 to 128 characters from
/// letters, digits, '.', '_' and '-', not starting with '.', and neither
/// "latest", "newest" nor ending in ".tmp", which the store uses itself. Such a
/// name cannot leave the directory it is joined to.
bool IsCheckpointName(const std::string& name);

struct ManifestPart {
  std::string name;    ///< file name within the checkpoint's directory
  uint64_t bytes = 0;  ///< its size once complete
  bool operator==(const ManifestPart& o) const {
    return name == o.name && bytes == o.bytes;
  }
};

struct Manifest {
  std::string checkpoint;  ///< the checkpoint's name, its directory's name
  uint64_t sequence = 0;   ///< which of the run's checkpoints, from 1
  uint64_t step = 0;       ///< where the simulation had got to, as in
  double time = 0;         ///< records/abmio.Simulation, so that a missing
  std::string time_unit;   ///< checkpoint's distance can be told
  std::vector<ManifestPart> parts;
  bool operator==(const Manifest& o) const {
    return checkpoint == o.checkpoint && sequence == o.sequence &&
           step == o.step && time == o.time && time_unit == o.time_unit &&
           parts == o.parts;
  }
};

/// Whether a manifest can carry this time and unit: a time that is 0 or an
/// ordinary finite number, not NaN, infinite or too small to be exact, and a
/// unit of at most 64 printable ASCII characters other than '"' and '\\'. The
/// unit may be empty.
bool IsManifestTime(double time, const std::string& unit);

/// The manifest as JSON; the same manifest always gives the same text.
std::string ToJson(const Manifest& manifest);
/// Parses a manifest. `why` receives a sentence on failure, here and below.
Status ParseManifest(const char* data, std::size_t size, Manifest* out,
                     std::string* why);

/// The pointer names the newest complete checkpoint. It repeats its number, so
/// that the next one can be numbered even if this one has been deleted.
struct Pointer {
  std::string checkpoint;
  uint64_t sequence = 0;
  bool operator==(const Pointer& o) const {
    return checkpoint == o.checkpoint && sequence == o.sequence;
  }
};

std::string ToJson(const Pointer& pointer);
Status ParsePointer(const char* data, std::size_t size, Pointer* out,
                    std::string* why);

/// What every folder of a run that saves in several is told after each save:
/// which checkpoint of the run is the newest, and where it is.
struct Newest {
  /// The run's folders, as FolderText gives them. For people, and to recognise
  /// a folder that should not be empty; abm-io never opens a path read here.
  std::vector<std::string> folders;
  uint64_t sequence = 0;  ///< 0: no checkpoint yet, and what follows is empty
  std::string folder;     ///< one of `folders`
  std::string checkpoint;
  uint64_t step = 0;
  double time = 0;
  std::string time_unit;
  bool operator==(const Newest& o) const {
    return folders == o.folders && sequence == o.sequence &&
           folder == o.folder && checkpoint == o.checkpoint && step == o.step &&
           time == o.time && time_unit == o.time_unit;
  }
};

/// A folder's path as `newest` carries it: absolute, without "." or repeated
/// or trailing '/', links not followed, and '?' for the characters that JSON
/// would have to escape.
std::string FolderText(const std::string& path);

std::string ToJson(const Newest& newest);
Status ParseNewest(const char* data, std::size_t size, Newest* out,
                   std::string* why);

}  // namespace abmio
