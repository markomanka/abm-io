// SPDX-License-Identifier: Apache-2.0
// The steps of abmio/store.h that the save policy (abmio/save.h) takes one by
// one. Internal to the library.
#pragma once
#include <cstdint>
#include <string>

#include "abmio/manifest.h"
#include "abmio/records.h"
#include "abmio/status.h"

namespace abmio {
namespace store {

extern const char* const kManifest;
extern const char* const kPointer;
extern const char* const kNewest;

std::string Join(const std::string& directory, const std::string& name);

/// What <root>/latest says; `missing` when there is none.
Status ReadPointer(const std::string& root, Pointer* out, bool* missing,
                   std::string* why);

/// What <root>/newest says; `missing` when there is none.
Status ReadNewest(const std::string& root, Newest* out, bool* missing,
                  std::string* why);

/// The manifest of one checkpoint; `missing` when there is none.
Status ReadManifest(const std::string& root, const std::string& checkpoint,
                    Manifest* out, bool* missing, std::string* why);

/// PrepareCheckpoint in a root that must exist. A checkpoint that has a
/// manifest may be written again if it never became visible, and then
/// `again` is set: known from its number (docs/SAVE-FAILURES.md, decision 11),
/// or because the caller says so with `reopen`, and the pointer does not name
/// it.
Status PrepareIn(const std::string& root, const std::string& checkpoint,
                 bool reopen, std::string* directory, bool* again,
                 std::string* why);

/// CommitCheckpoint with a number chosen by the caller.
Status CommitAs(const std::string& root, const std::string& checkpoint,
                uint32_t parts, const SimulationRecord& at, uint64_t sequence,
                std::string* why);

}  // namespace store
}  // namespace abmio
