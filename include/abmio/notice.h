// SPDX-License-Identifier: Apache-2.0
// What abm-io tells the simulator's user while it works, beside the answer a
// call returns (docs/SAVE-FAILURES.md, "How the user is told").
//
// A simulator connects these messages to its own log by giving a function to
// each object that may speak, in CheckpointOptions for a writer or a reader and
// in SavePolicy for an object that saves (abmio/save.h).
// There is no function for the whole process: one process may hold several
// simulations, each with a log of its own.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace abmio {

/// One message. It informs and expects no answer.
struct Notice {
  enum Level : uint8_t { kInfo, kWarning, kError };
  Level level = kInfo;
  std::string text;  ///< whole sentences, with the file or folder concerned
};

/// Receives the messages of the object it was given to. It is called on the
/// thread that uses that object, so a function shared by objects used from
/// several threads must allow that. It may be called while an object is being
/// destroyed, and must not use that object. An exception it throws is dropped,
/// since a message must not stop a run, and the message is then treated as if
/// no function had been given.
///
/// Without a function, warnings and errors go to the standard error stream and
/// information is dropped.
using Notify = std::function<void(const Notice&)>;

}  // namespace abmio
