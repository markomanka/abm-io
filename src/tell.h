// SPDX-License-Identifier: Apache-2.0
// Sending a message (abmio/notice.h). Internal to the library.
#pragma once
#include <string>

#include "abmio/notice.h"

namespace abmio {

/// Hands a message to `notify`. If that is empty or throws, a warning or an
/// error goes to the standard error stream and information is dropped. Never
/// throws what `notify` throws.
void Tell(const Notify& notify, Notice::Level level, const std::string& text);

}  // namespace abmio
