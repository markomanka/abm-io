// SPDX-License-Identifier: Apache-2.0
// Checkpoints written on the simulation's path, or behind it from a copy
// (docs/LATENCY.md, experiment 3).
//
// W workers step a population of N cells, each cell from its own state alone
// and random numbers drawn by identifier and step, so the result does not
// depend on W. Every `--every` steps a checkpoint is asked for, and is written
// through abm-io's own writer and store (durable.h's fsync included):
//
//   --mode none    never: what the run costs without checkpoints
//   --mode sync    by the simulation, which waits until it is published
//   --mode behind  the state is copied at the step boundary, and one more
//                  thread writes and publishes the copy while the simulation
//                  goes on; if the previous checkpoint is still being written,
//                  the simulation waits for it first, so that one copy, never
//                  more, exists at a time
//
// A run ends only when its last checkpoint is published. With
// `--die-after-last-request` it ends at once instead, as a killed job would,
// and leaves a store in which the last checkpoint is whole or not visible.
//
// Afterwards the newest checkpoint is restored, compared with a hash taken of
// the simulation's state at the step the checkpoint names, and stepped to the
// end, where it must match the uninterrupted run. `--resume-only` does this
// part alone, on the store a killed run left.
//
// The copy is of the objects, workers copying their own share. What a copy of
// the checkpoint's columns instead would cost, which is what a library can do
// for any described type, is timed once at the end by the writer's own
// collector on one thread ("columns_copy").
//
// `--pin` (Linux) keeps worker w on CPU w and the writing thread on the CPU
// after the last worker's, or on the last worker's where there is none.
// "stolen_s" is the CPU time the hypervisor gave to other machines meanwhile.
//
// Prints one JSON object. Timings mean something on a dedicated machine only.
// The store is `write_behind_store` in the working directory, which must not
// hold one yet: run it from a directory on the disk to be measured.
// Usage: write_behind [--mode M] [--agents N] [--steps S] [--every E]
//                     [--workers W] [--work K] [--no-lz4] [--quick]
//                     [--die-after-last-request] [--resume-only] [--pin]
#include <hdf5.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/records.h"
#include "abmio/store.h"

namespace write_behind {

struct Cell {
  uint64_t uid = 0;
  double position[3] = {0, 0, 0};
  double velocity[3] = {0, 0, 0};
  double diameter = 10;
  int32_t divisions = 0;
  std::vector<uint64_t> neighbours;
};

}  // namespace write_behind

template <>
struct abmio::TypeTraits<write_behind::Cell> {
  static constexpr const char* kName = "write_behind::Cell";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    using write_behind::Cell;
    v(Field("uid").Reference(), &Cell::uid);
    v(Field("position").Unit("um"), &Cell::position);
    v(Field("velocity").Unit("um/min"), &Cell::velocity);
    v(Field("diameter").Unit("um"), &Cell::diameter);
    v(Field("divisions"), &Cell::divisions);
    v(Field("neighbours").Reference(), &Cell::neighbours);
  }
};

namespace {

using abmio::Status;
using write_behind::Cell;
using Clock = std::chrono::steady_clock;

const char* const kTable = "agents/write_behind::Cell";
const char* const kStore = "write_behind_store";

double Seconds(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double>(b - a).count();
}

[[noreturn]] void Die(const std::string& message) {
  std::fprintf(stderr, "write_behind: %s\n", message.c_str());
  std::exit(1);
}

struct Options {
  std::string mode = "sync";
  uint64_t agents = 1000000;
  uint64_t steps = 60;
  uint64_t every = 10;
  unsigned workers = 1;
  unsigned work = 4;
  bool lz4 = true;
  bool die = false;
  bool resume_only = false;
  bool pin = false;
};

struct State {
  uint64_t step = 0;
  std::vector<Cell> cells;
};

uint64_t Mix(uint64_t z) {
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  return z ^ (z >> 31);
}

double Uniform(uint64_t uid, uint64_t step, uint64_t draw) {
  const uint64_t key = Mix(uid + 0x9e3779b97f4a7c15ULL * (step + 1));
  return static_cast<double>(Mix(key + draw) >> 11) * 0x1.0p-53;
}

/// Keeps the calling thread on one CPU; false where that cannot be done.
bool Pin(unsigned cpu) {
#ifdef __linux__
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu, &set);
  return pthread_setaffinity_np(pthread_self(), sizeof set, &set) == 0;
#else
  (void)cpu;
  return false;
#endif
}

/// Seconds of CPU time stolen by the hypervisor since boot; 0 if unknown.
double Stolen() {
  std::ifstream f("/proc/stat");
  std::string name;
  uint64_t v[8] = {};
  f >> name;
  for (uint64_t& x : v) {
    f >> x;
  }
  return f ? static_cast<double>(v[7]) /
                 static_cast<double>(sysconf(_SC_CLK_TCK))
           : 0;
}

/// Calls `f(first, last)` on `workers` threads, each with its share of n.
template <class F>
void InParallel(const Options& o, uint64_t n, F&& f) {
  const unsigned workers = o.workers;
  std::vector<std::thread> pool;
  for (unsigned w = 1; w < workers; ++w) {
    pool.emplace_back([&f, &o, w, workers, n] {
      if (o.pin) {
        Pin(w);
      }
      f(n * w / workers, n * (w + 1) / workers);
    });
  }
  f(0, n / workers);
  for (std::thread& t : pool) {
    t.join();
  }
}

void Start(const Options& o, State* s) {
  s->step = 0;
  s->cells.resize(o.agents);
  InParallel(o, o.agents, [s](uint64_t first, uint64_t last) {
    for (uint64_t i = first; i < last; ++i) {
      Cell& c = s->cells[i];
      c.uid = i + 1;
      for (uint64_t k = 0; k < 3; ++k) {
        c.position[k] = 1000 * Uniform(c.uid, 0, k);
      }
      c.neighbours.resize(4 + i % 5);
      for (uint64_t k = 0; k < c.neighbours.size(); ++k) {
        c.neighbours[k] = 1 + (i + k + 1) % s->cells.size();
      }
    }
  });
}

void Step(const Options& o, State* s) {
  const uint64_t step = s->step + 1;
  InParallel(o, s->cells.size(), [&o, s, step](uint64_t first, uint64_t last) {
    for (uint64_t i = first; i < last; ++i) {
      Cell& c = s->cells[i];
      for (unsigned r = 0; r < o.work; ++r) {
        for (uint64_t k = 0; k < 3; ++k) {
          c.velocity[k] =
              0.9 * c.velocity[k] + Uniform(c.uid, step, 3 * r + k) - 0.5;
          c.position[k] += 0.1 * c.velocity[k];
        }
      }
      const double u = Uniform(c.uid, step, 1000);
      if (u < 0.05) {
        ++c.divisions;
        c.diameter *= 0.99;
        c.neighbours[step % c.neighbours.size()] = 1 + i / 2;
      }
    }
  });
  s->step = step;
}

uint64_t HashOf(const State& s) {
  uint64_t h = Mix(s.step + 1);
  const auto add = [&h](const void* p, std::size_t bytes) {
    const char* c = static_cast<const char*>(p);
    for (; bytes >= 8; bytes -= 8, c += 8) {
      uint64_t x;
      std::memcpy(&x, c, 8);
      h = Mix(h ^ x) + 0x9e3779b97f4a7c15ULL;
    }
  };
  for (const Cell& c : s.cells) {
    add(&c.uid, 8);
    add(c.position, 24);
    add(c.velocity, 24);
    add(&c.diameter, 8);
    const uint64_t rest[2] = {static_cast<uint64_t>(c.divisions),
                              c.neighbours.size()};
    add(rest, 16);
    add(c.neighbours.data(), 8 * c.neighbours.size());
  }
  return h;
}

/// Assigns, so that a second copy reuses the memory of the first.
void Copy(const Options& o, const State& from, State* to) {
  to->step = from.step;
  to->cells.resize(from.cells.size());
  InParallel(o, from.cells.size(), [&from, to](uint64_t first, uint64_t last) {
    std::copy(from.cells.begin() + static_cast<std::ptrdiff_t>(first),
              from.cells.begin() + static_cast<std::ptrdiff_t>(last),
              to->cells.begin() + static_cast<std::ptrdiff_t>(first));
  });
}

void Save(const Options& o, State* s) {
  const std::string name = "step-" + std::to_string(s->step);
  std::string directory, why;
  abmio::CheckpointWriter writer;
  abmio::CheckpointOptions options;
  options.lz4 = o.lz4;
  abmio::SimulationRecord sim;
  sim.step = s->step;
  Status st = abmio::PrepareCheckpoint(kStore, name, &directory, &why);
  if (st == Status::kOk) {
    st = writer.Open(directory + "/" + abmio::PartName(0), options, &why);
  }
  if (st == Status::kOk) {
    st = writer.WriteTable<Cell>(
        kTable, s->cells.size(),
        [s](uint64_t i) -> Cell& { return s->cells[i]; }, &why);
  }
  if (st == Status::kOk) {
    st = writer.WriteRecord(abmio::kSimulationRecord, sim, &why);
  }
  if (st == Status::kOk) {
    st = writer.SetNextIdentifier(abmio::kAgentSpace, o.agents + 1, &why);
  }
  if (st == Status::kOk) {
    st = writer.Close(&why);
  }
  if (st == Status::kOk) {
    st = abmio::CommitCheckpoint(kStore, name, 1, sim, &why);
  }
  if (st != Status::kOk) {
    Die("saving " + name + ": " + why);
  }
}

/// Restores the newest checkpoint; false if the store holds none.
bool Restore(State* s, uint64_t* file_bytes) {
  abmio::FoundCheckpoint found;
  std::string why;
  Status st = abmio::FindLatest(kStore, &found, &why);
  if (st == Status::kOk && !found.found) {
    return false;
  }
  abmio::CheckpointReader reader;
  abmio::SimulationRecord sim;
  uint64_t rows = 0;
  if (st == Status::kOk) {
    *file_bytes = found.manifest.parts.at(0).bytes;
    st = reader.Open(found.part_paths.at(0), {}, &why);
  }
  if (st == Status::kOk) {
    st = reader.ReadRecord(abmio::kSimulationRecord, &sim, &why);
  }
  if (st == Status::kOk) {
    st = reader.Rows<Cell>(kTable, &rows, &why);
  }
  if (st == Status::kOk) {
    s->cells.assign(rows, Cell());
    st = reader.ReadTable<Cell>(
        kTable, rows, [s](uint64_t i) -> Cell& { return s->cells[i]; }, &why);
  }
  if (st != Status::kOk) {
    Die("restoring: " + why);
  }
  s->step = sim.step;
  return true;
}

/// One thread that writes the copy it is given; at most one at a time.
class Behind {
 public:
  explicit Behind(const Options& o) : o_(o), thread_([this] { Run(); }) {}
  ~Behind() {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      changed_.wait(lock, [this] { return !full_; });
      stop_ = true;
    }
    changed_.notify_all();
    thread_.join();
  }

  /// Waits until no checkpoint is being written.
  void Wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait(lock, [this] { return !full_; });
  }
  bool Busy() {
    std::lock_guard<std::mutex> lock(mutex_);
    return full_;
  }
  /// The copy to fill, between Wait and Give.
  State* copy() { return &copy_; }
  void Give(Clock::time_point asked) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      asked_ = asked;
      full_ = true;
    }
    changed_.notify_all();
  }
  /// After Wait only.
  const std::vector<double>& writing() const { return writing_; }
  const std::vector<double>& published() const { return published_; }

 private:
  void Run() {
    if (o_.pin) {
      const unsigned cpus = std::max(1u, std::thread::hardware_concurrency());
      Pin(std::min(o_.workers, cpus - 1));
    }
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      changed_.wait(lock, [this] { return full_ || stop_; });
      if (stop_) {
        return;
      }
      lock.unlock();
      const auto a = Clock::now();
      Save(o_, &copy_);
      const auto b = Clock::now();
      lock.lock();
      writing_.push_back(Seconds(a, b));
      published_.push_back(Seconds(asked_, b));
      full_ = false;
      changed_.notify_all();
    }
  }

  const Options& o_;
  State copy_;
  std::mutex mutex_;
  std::condition_variable changed_;
  bool full_ = false;
  bool stop_ = false;
  Clock::time_point asked_;
  std::vector<double> writing_, published_;
  std::thread thread_;  // last: it uses everything above
};

double Quantile(std::vector<double> v, double q) {
  if (v.empty()) {
    return 0;
  }
  std::sort(v.begin(), v.end());
  return v[static_cast<std::size_t>(q * static_cast<double>(v.size() - 1))];
}

void PrintTimes(const char* name, const std::vector<double>& v) {
  std::printf(
      "  \"%s\": {\"n\": %zu, \"p50_s\": %.4f, \"p99_s\": %.4f, "
      "\"max_s\": %.4f},\n",
      name, v.size(), Quantile(v, 0.5), Quantile(v, 0.99), Quantile(v, 1));
}

double PeakMiB() {
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
#ifdef __APPLE__
  return static_cast<double>(u.ru_maxrss) / (1024 * 1024);
#else
  return static_cast<double>(u.ru_maxrss) / 1024;
#endif
}

uint64_t BytesOf(const std::vector<abmio::detail::ColumnBuffer>& block) {
  uint64_t bytes = 0;
  for (const auto& c : block) {
    bytes += c.bytes.size() + 8 * c.lengths.size();
  }
  return bytes;
}

/// Copies every checkpoint column of `s` as the writer's collector does, a
/// chunk at a time, keeping all of them; twice, the second into the memory of
/// the first, as every checkpoint after the first would.
void TimeColumns(State* s, double* first_s, double* again_s, uint64_t* bytes) {
  const abmio::detail::TableSpec spec = abmio::detail::SpecOf<Cell>();
  const uint64_t chunk = abmio::CheckpointOptions().chunk_rows;
  const uint64_t n = s->cells.size();
  std::vector<std::vector<abmio::detail::ColumnBuffer>> blocks((n + chunk - 1) /
                                                               chunk);
  for (auto& b : blocks) {
    abmio::detail::AllocateBlock(spec, &b);
  }
  for (double* out : {first_s, again_s}) {
    const auto a = Clock::now();
    for (uint64_t b = 0; b < blocks.size(); ++b) {
      abmio::detail::ClearBlock(&blocks[b]);
      abmio::detail::BlockCollector collect(&blocks[b]);
      for (uint64_t i = b * chunk; i < std::min(n, (b + 1) * chunk); ++i) {
        collect.NextObject();
        abmio::VisitFields<Cell>(collect, s->cells[i],
                                 abmio::Role::kCheckpoint);
      }
    }
    *out = Seconds(a, Clock::now());
  }
  *bytes = 0;
  for (const auto& b : blocks) {
    *bytes += BytesOf(b);
  }
}

Options Parse(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const auto value = [&]() -> std::string {
      if (++i >= argc) {
        Die(a + " needs a value");
      }
      return argv[i];
    };
    if (a == "--mode") {
      o.mode = value();
    } else if (a == "--agents") {
      o.agents = std::strtoull(value().c_str(), nullptr, 10);
    } else if (a == "--steps") {
      o.steps = std::strtoull(value().c_str(), nullptr, 10);
    } else if (a == "--every") {
      o.every = std::strtoull(value().c_str(), nullptr, 10);
    } else if (a == "--workers") {
      o.workers = static_cast<unsigned>(std::atoi(value().c_str()));
    } else if (a == "--work") {
      o.work = static_cast<unsigned>(std::atoi(value().c_str()));
    } else if (a == "--no-lz4") {
      o.lz4 = false;
    } else if (a == "--die-after-last-request") {
      o.die = true;
    } else if (a == "--pin") {
      o.pin = true;
    } else if (a == "--resume-only") {
      o.resume_only = true;
    } else if (a == "--quick") {
      o.agents = 20000;
      o.steps = 13;  // one after the last checkpoint, to continue with
      o.every = 3;
    } else {
      Die("unknown argument " + a);
    }
  }
  if (o.mode != "none" && o.mode != "sync" && o.mode != "behind") {
    Die("--mode is none, sync or behind");
  }
  if (o.pin && !Pin(0)) {
    Die("--pin: this thread cannot be kept on CPU 0");
  }
  if (o.agents == 0 || o.steps == 0 || o.every == 0 || o.workers == 0) {
    Die("agents, steps, every and workers are positive");
  }
  return o;
}

}  // namespace

int main(int argc, char** argv) {
  const Options o = Parse(argc, argv);
  State s;
  Start(o, &s);

  if (o.resume_only) {
    // The uninterrupted run is recomputed, so nothing is trusted to the store.
    State restored;
    uint64_t bytes = 0;
    if (!Restore(&restored, &bytes)) {
      std::printf("{\"restored_step\": null}\n");
      return 0;
    }
    while (s.step < restored.step) {
      Step(o, &s);
    }
    const bool same = HashOf(s) == HashOf(restored);
    std::printf("{\"restored_step\": %llu, \"restored_identical\": %s}\n",
                static_cast<unsigned long long>(restored.step),
                same ? "true" : "false");
    return same ? 0 : 1;
  }

  if (o.mode != "none" && access(kStore, F_OK) == 0) {
    Die(std::string(kStore) + " exists already; remove it first");
  }
  std::vector<double> quiet, during;  // steps with no writing, and with
  std::vector<double> boundary;       // what the simulation waits per request
  std::vector<double> waited, copied, writing, published;
  uint64_t hash_at_last = 0, last_requested = 0;
  double hashing = 0, last_wait = 0;
  const double stolen = Stolen();
  const auto begin = Clock::now();
  {
    Behind* behind = o.mode == "behind" ? new Behind(o) : nullptr;
    while (s.step < o.steps) {
      const bool busy = behind != nullptr && behind->Busy();
      const auto a = Clock::now();
      Step(o, &s);
      const auto b = Clock::now();
      const bool still = behind != nullptr && behind->Busy();
      if (busy && still) {
        during.push_back(Seconds(a, b));
      } else if (!busy) {
        quiet.push_back(Seconds(a, b));
      }  // a step the writing ended in belongs to neither
      if (s.step % o.every != 0 || o.mode == "none") {
        continue;
      }
      const auto asked = Clock::now();
      if (behind == nullptr) {
        Save(o, &s);
        writing.push_back(Seconds(asked, Clock::now()));
        published.push_back(writing.back());
      } else {
        behind->Wait();
        const auto free = Clock::now();
        Copy(o, s, behind->copy());
        const auto done = Clock::now();
        behind->Give(asked);
        waited.push_back(Seconds(asked, free));
        copied.push_back(Seconds(free, done));
      }
      const auto c = Clock::now();
      boundary.push_back(Seconds(asked, c));
      last_requested = s.step;
      if (o.die && s.step + o.every > o.steps) {
        _exit(0);  // no destructor, no flush: the job is gone
      }
      if (s.step + o.every > o.steps) {
        hash_at_last = HashOf(s);
        hashing += Seconds(c, Clock::now());
      }
    }
    if (behind != nullptr) {
      const auto a = Clock::now();
      behind->Wait();
      last_wait = Seconds(a, Clock::now());
      writing = behind->writing();
      published = behind->published();
      delete behind;
    }
  }
  const double wall = Seconds(begin, Clock::now()) - hashing;
  const double stolen_meanwhile = Stolen() - stolen;
  const double peak = PeakMiB();

  bool identical = true, continued = true, is_last = true;
  uint64_t file_bytes = 0;
  if (last_requested != 0) {
    State restored;
    is_last =
        Restore(&restored, &file_bytes) && restored.step == last_requested;
    identical = is_last && HashOf(restored) == hash_at_last;
    while (restored.step < s.step) {
      Step(o, &restored);
    }
    continued = HashOf(restored) == HashOf(s);
  }

  double columns_first = 0, columns_again = 0, busy = 0;
  uint64_t column_bytes = 0;
  TimeColumns(&s, &columns_first, &columns_again, &column_bytes);
  for (double w : writing) {
    busy += w;
  }
  hbool_t threadsafe = 0;
  H5is_library_threadsafe(&threadsafe);
  utsname u{};
  uname(&u);

  std::printf(
      "{\n  \"schema\": 1, \"kernel\": \"%s\", \"cpus\": %u, "
      "\"hdf5\": \"%d.%d.%d\", \"hdf5_threadsafe\": %s,\n",
      u.release, std::thread::hardware_concurrency(), H5_VERS_MAJOR,
      H5_VERS_MINOR, H5_VERS_RELEASE, threadsafe ? "true" : "false");
  std::printf(
      "  \"mode\": \"%s\", \"agents\": %llu, \"steps\": %llu, \"every\": "
      "%llu, \"workers\": %u, \"work\": %u, \"lz4\": %s, \"pinned\": %s,\n",
      o.mode.c_str(), static_cast<unsigned long long>(o.agents),
      static_cast<unsigned long long>(o.steps),
      static_cast<unsigned long long>(o.every), o.workers, o.work,
      o.lz4 ? "true" : "false", o.pin ? "true" : "false");
  PrintTimes("step_quiet", quiet);
  PrintTimes("step_while_writing", during);
  PrintTimes("boundary", boundary);
  PrintTimes("boundary_waiting_for_previous", waited);
  PrintTimes("boundary_copy", copied);
  PrintTimes("writing", writing);
  PrintTimes("request_to_published", published);
  std::printf(
      "  \"wall_s\": %.3f, \"wait_at_exit_s\": %.3f, \"writer_busy\": %.3f, "
      "\"stolen_s\": %.2f, \"peak_mib\": %.0f, \"file_mb\": %.1f,\n",
      wall, last_wait, busy / wall, stolen_meanwhile, peak,
      static_cast<double>(file_bytes) / 1e6);
  std::printf(
      "  \"columns_copy\": {\"first_s\": %.4f, \"again_s\": %.4f, \"mb\": "
      "%.1f},\n",
      columns_first, columns_again, static_cast<double>(column_bytes) / 1e6);
  std::printf(
      "  \"last_published\": %s, \"restored_identical\": %s, "
      "\"continued_identical\": %s\n}\n",
      is_last ? "true" : "false", identical ? "true" : "false",
      continued ? "true" : "false");
  return is_last && identical && continued ? 0 : 1;
}
