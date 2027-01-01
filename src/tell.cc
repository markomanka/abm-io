// SPDX-License-Identifier: Apache-2.0
#include "tell.h"

#include <cstdio>

namespace abmio {

void Tell(const Notify& notify, Notice::Level level, const std::string& text) {
  if (notify) {
    try {
      Notice notice;
      notice.level = level;
      notice.text = text;
      notify(notice);
      return;
    } catch (...) {
      // A log that fails must not stop a run; the message goes on below.
    }
  }
  if (level != Notice::kInfo) {
    std::fprintf(stderr, "abm-io: %s: %s\n",
                 level == Notice::kError ? "error" : "warning", text.c_str());
  }
}

}  // namespace abmio
