// SPDX-License-Identifier: Apache-2.0
#include "find_newest.h"

#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <locale>
#include <set>
#include <sstream>
#include <thread>

#include "store_internal.h"
#include "tell.h"

namespace abmio {
namespace {

using std::chrono::milliseconds;
using std::chrono::seconds;

Status Fail(Status s, std::string* why, const std::string& message) {
  if (why != nullptr) {
    *why = message;
  }
  return s;
}

struct Seen {
  std::string path;
  std::string text;     // as `newest` names it
  std::string problem;  // why it cannot be read
  bool empty = false;   // neither `latest` nor `newest`
  Pointer latest;
  Newest newest;
};

// What the folders say at one moment.
struct Look {
  std::vector<Seen> folders;
  std::vector<FolderFailure> suspects;  // may hold a newer one than `here`
  const Seen* here = nullptr;  // has the newest checkpoint that can be read
  Newest newest;               // the newest heard of

  uint64_t Here() const { return here == nullptr ? 0 : here->latest.sequence; }
  bool Settled() const { return suspects.empty() && newest.sequence <= Here(); }
};

// A folder that cannot be read now has `problem` set. One that will not be
// readable by waiting, its files being damaged, is refused.
Status LookIn(Seen* seen, std::string* why) {
  struct stat st;
  if (::stat(seen->path.c_str(), &st) != 0) {
    seen->problem = errno == ENOENT ? "it is missing" : std::strerror(errno);
    return Status::kOk;
  }
  if (!S_ISDIR(st.st_mode)) {
    return Fail(Status::kBadSchema, why, seen->path + " is not a folder");
  }
  std::string problem;
  bool no_latest = false, no_newest = false;
  Status s =
      store::ReadPointer(seen->path, &seen->latest, &no_latest, &problem);
  if (s == Status::kOk) {
    s = store::ReadNewest(seen->path, &seen->newest, &no_newest, &problem);
  }
  if (s == Status::kIo) {
    seen->problem = problem;
    return Status::kOk;
  }
  if (s != Status::kOk) {
    return Fail(s, why, problem);
  }
  seen->empty = no_latest && no_newest;
  return s;
}

Status LookInAll(const std::vector<std::string>& paths, Look* look,
                 std::string* why) {
  for (const std::string& path : paths) {
    Seen seen;
    seen.path = path;
    seen.text = FolderText(path);
    const Status s = LookIn(&seen, why);
    if (s != Status::kOk) {
      return s;
    }
    look->folders.push_back(std::move(seen));
  }
  std::set<std::string> used;  // the folders the run has used, if anyone knows
  for (const Seen& seen : look->folders) {
    if (!seen.problem.empty()) {
      continue;
    }
    if (seen.latest.sequence > look->Here()) {
      look->here = &seen;
    }
    if (seen.newest.sequence > look->newest.sequence) {
      look->newest = seen.newest;
    }
    used.insert(seen.newest.folders.begin(), seen.newest.folders.end());
  }
  // Every folder the run has used has been read: then one that is missing and
  // not among them is new, and can hold nothing.
  const bool all_read =
      !used.empty() &&
      std::all_of(used.begin(), used.end(), [&](const std::string& text) {
        for (const Seen& seen : look->folders) {
          if (seen.text == text) {
            return seen.problem.empty() && !seen.empty;
          }
        }
        return false;
      });
  for (const Seen& seen : look->folders) {
    if (!seen.problem.empty()) {
      if (!all_read) {
        look->suspects.push_back({seen.path, seen.problem});
      }
    } else if (seen.empty && used.count(seen.text) != 0) {
      look->suspects.push_back(
          {seen.path, "it is empty, as when its disk is not mounted"});
    }
  }
  return Status::kOk;
}

std::string Duration(seconds time) {
  const auto n = time.count();
  const bool minutes = n >= 120 && n % 60 == 0;
  const auto shown = minutes ? n / 60 : n;
  return std::to_string(shown) + (minutes ? " minute" : " second") +
         (shown == 1 ? "" : "s");
}

std::string ClockTimeIn(seconds time) {
  const std::time_t then = std::chrono::system_clock::to_time_t(
      std::chrono::system_clock::now() + time);
  std::tm local = {};
  char text[16] = "";
  if (::localtime_r(&then, &local) != nullptr) {
    std::strftime(text, sizeof text, "%H:%M", &local);
  }
  return text;
}

std::string Where(uint64_t number, uint64_t step, double time,
                  const std::string& unit, const std::string& folder) {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "number " << number << ", at step " << step << " and time " << time
      << (unit.empty() ? "" : " ") << unit << ", in " << folder;
  return out.str();
}

// What is known, in whole sentences.
std::string Describe(const Look& look) {
  std::string text;
  for (const FolderFailure& f : look.suspects) {
    text += "The folder " + f.folder + " cannot be read: " + f.why + ". ";
  }
  const Newest& n = look.newest;
  if (n.sequence > look.Here()) {
    text += "The newest checkpoint is " +
            Where(n.sequence, n.step, n.time, n.time_unit, n.folder) + ". ";
    if (look.suspects.empty()) {
      const bool listed =
          std::any_of(look.folders.begin(), look.folders.end(),
                      [&](const Seen& seen) { return seen.text == n.folder; });
      text += listed ? "That folder can be read, but the checkpoint is no "
                       "longer its newest. "
                     : "That folder is not among those to look in. ";
    }
  } else if (look.here != nullptr) {
    text += "Whether a newer checkpoint is there is not known. ";
  }
  if (look.here == nullptr) {
    return text + (n.sequence == 0
                       ? "No checkpoint is known. If this run never saved one, "
                         "there is none to restart from."
                       : "No checkpoint can be read.");
  }
  Manifest m;
  bool missing = false;
  const Pointer& latest = look.here->latest;
  const bool known = store::ReadManifest(look.here->path, latest.checkpoint, &m,
                                         &missing, nullptr) == Status::kOk &&
                     !missing;
  return text + "The newest that can be read is " +
         (known ? Where(latest.sequence, m.step, m.time, m.time_unit,
                        look.here->path)
                : "number " + std::to_string(latest.sequence) + ", in " +
                      look.here->path) +
         ".";
}

// What a person can do once the restart has stopped.
std::string Advice(const Look& look) {
  std::string text;
  if (!look.suspects.empty()) {
    text =
        " Connect the folder and start again; if it will not come back, take "
        "it out of the list of folders.";
  } else {
    text = " Add the folder that has it to the list, if it still exists.";
  }
  std::string files;
  for (const Seen& seen : look.folders) {
    if (seen.problem.empty() && seen.newest.sequence > look.Here()) {
      files += (files.empty() ? "" : " and ") +
               store::Join(seen.path, store::kNewest);
    }
  }
  if (look.here != nullptr && !files.empty()) {
    text += " To go on from the older checkpoint instead, also delete " +
            files + ".";
  }
  return text;
}

Status Take(const Look& look, FoundCheckpoint* out, std::string* why) {
  if (look.here == nullptr) {
    return Status::kOk;
  }
  std::string problem;
  const Status s = FindLatest(look.here->path, out, &problem);
  return s == Status::kOk ? s : Fail(s, why, look.here->path + ": " + problem);
}

}  // namespace

Status FindNewestBy(const Clock& clock, const SavePolicy& policy,
                    FoundCheckpoint* out, std::vector<std::string>* unreachable,
                    std::string* why) {
  *out = FoundCheckpoint();
  if (unreachable != nullptr) {
    unreachable->clear();
  }
  std::vector<std::string> paths = policy.folders;
  if (paths.empty()) {
    return Fail(Status::kBadSchema, why, "the save policy has no folder");
  }
  const seconds limit = std::max(policy.wait_for_folders, seconds(0));
  const seconds remind = std::max(limit / 10, seconds(60));
  const std::string option = "`" + policy.wait_option_name + "`";
  bool waiting = false;
  auto deadline = clock.now();
  auto reminder = deadline;
  for (bool first = true;; first = false) {
    Look look;
    Status s = LookInAll(paths, &look, why);
    if (s != Status::kOk) {
      return s;
    }
    if (look.Settled()) {
      if (waiting) {
        Tell(policy.notify, Notice::kInfo,
             "Every folder needed can now be read. The restart goes on.");
      }
      return Take(look, out, why);
    }
    const bool useful = !look.suspects.empty() && limit > seconds(0);
    const auto now = clock.now();
    const bool over = !useful || (waiting && now >= deadline);
    const std::string known = Describe(look);
    const auto waits = [&] {
      return " Waiting for " + Duration(limit) + " at most, until " +
             ClockTimeIn(limit) +
             "; then the restart stops, and nothing is lost. To wait longer, "
             "or not at all, change " +
             option + " (now " + Duration(limit) + ").";
    };
    if (first && !over) {
      Tell(policy.notify, Notice::kWarning, known + waits());
    }
    if (first || over) {
      MissingAnswer answer;
      answer.what = over ? MissingAnswer::kStop : MissingAnswer::kWait;
      if (policy.on_missing) {
        MissingFolders missing;
        missing.folders = look.suspects;
        missing.newest = look.newest;
        missing.here = look.here == nullptr ? Pointer() : look.here->latest;
        missing.wait = over ? seconds(0) : limit;
        missing.message = known;
        try {
          answer = policy.on_missing(missing);
        } catch (...) {  // the same as no hook
        }
      }
      if (answer.what == MissingAnswer::kGoOn) {
        if (unreachable != nullptr) {
          for (const FolderFailure& f : look.suspects) {
            unreachable->push_back(f.folder);
          }
          if (look.suspects.empty()) {
            unreachable->push_back(look.newest.folder);
          }
        }
        Tell(policy.notify, Notice::kWarning,
             known + " The restart goes on without it, as asked.");
        return Take(look, out, why);
      }
      if (answer.what == MissingAnswer::kStop) {
        std::string message = known;
        if (!look.suspects.empty()) {
          message += waiting && over
                         ? " The restart stopped after waiting for " +
                               Duration(limit) + " (" + option + ")."
                     : over ? " The restart stopped without waiting (" +
                                  option + " is 0)."
                            : " The restart was stopped, as asked.";
        }
        message += Advice(look);
        Tell(policy.notify, Notice::kError, message);
        return Fail(Status::kIo, why, message);
      }
      if (answer.what == MissingAnswer::kUseFolder) {
        paths.push_back(answer.folder);
      } else if (useful && waiting) {
        Tell(policy.notify, Notice::kWarning, known + waits());
      }
      // The hook may have taken its time; the wait begins when it has answered.
      deadline = clock.now() + limit;
      reminder = clock.now() + remind;
      waiting = waiting || useful;
    } else if (now >= reminder) {
      const auto left = std::chrono::duration_cast<seconds>(deadline - now +
                                                            milliseconds(999));
      Tell(policy.notify, Notice::kWarning,
           known + " Still waiting, for " + Duration(left) + " more at most (" +
               option + ").");
      reminder = now + remind;
    }
    clock.sleep(seconds(1));
  }
}

Status FindNewest(const SavePolicy& policy, FoundCheckpoint* out,
                  std::vector<std::string>* unreachable, std::string* why) {
  Clock clock;
  clock.now = [] { return std::chrono::steady_clock::now(); };
  clock.sleep = [](milliseconds time) { std::this_thread::sleep_for(time); };
  return FindNewestBy(clock, policy, out, unreachable, why);
}

}  // namespace abmio
