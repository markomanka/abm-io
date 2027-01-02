// SPDX-License-Identifier: Apache-2.0
// FindNewest (abmio/save.h) with a clock that a test can replace. Internal to
// the library.
#pragma once
#include <chrono>
#include <functional>
#include <string>
#include <vector>

#include "abmio/save.h"

namespace abmio {

struct Clock {
  std::function<std::chrono::steady_clock::time_point()> now;
  std::function<void(std::chrono::milliseconds)> sleep;
};

Status FindNewestBy(const Clock& clock, const SavePolicy& policy,
                    FoundCheckpoint* out, std::vector<std::string>* unreachable,
                    std::string* why);

}  // namespace abmio
