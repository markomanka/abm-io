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

std::string Join(const std::string& directory, const std::string& name);

/// What <root>/latest says; `missing` when there is none.
Status ReadPointer(const std::string& root, Pointer* out, bool* missing,
                   std::string* why);

/// PrepareCheckpoint in a root that must exist. `reopen` allows a checkpoint
/// that has a manifest to be written again, unless the pointer names it.
Status PrepareIn(const std::string& root, const std::string& checkpoint,
                 bool reopen, std::string* directory, std::string* why);

/// CommitCheckpoint with a number chosen by the caller.
Status CommitAs(const std::string& root, const std::string& checkpoint,
                uint32_t parts, const SimulationRecord& at, uint64_t sequence,
                std::string* why);

}  // namespace store
}  // namespace abmio
