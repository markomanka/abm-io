// SPDX-License-Identifier: Apache-2.0
// Experiment 5 of docs/LATENCY.md (see README.md): an abm-io checkpoint file
// as VeloC's payload, against abm-io's own store. Each rank writes one part.
//
//   veloc_trial veloc  CFG    AGENTS STEPS EVERY WORK [UNTIL]
//   veloc_trial direct ROOT   AGENTS STEPS EVERY WORK [UNTIL]
//
// A run resumes from the newest checkpoint if there is one, steps to UNTIL
// (default STEPS) checkpointing every EVERY steps (0: never), and prints, on
// rank 0, one line per checkpoint with the slowest rank's times, the step
// times, and a hash of the whole state. With ABANDON set in the environment,
// it does not wait for the last checkpoint's flush.
#include <mpi.h>
#include <veloc.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/records.h"
#include "abmio/store.h"

namespace trial {
struct Cell {
  uint64_t uid = 0;
  double position[3] = {0, 0, 0};
  double velocity[3] = {0, 0, 0};
  double diameter = 1;
  int32_t divisions = 0;
};
}  // namespace trial

namespace abmio {
template <>
struct TypeTraits<trial::Cell> {
  static constexpr const char* kName = "trial::Cell";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &trial::Cell::uid);
    v(Field("position").Unit("um"), &trial::Cell::position);
    v(Field("velocity").Unit("um/min"), &trial::Cell::velocity);
    v(Field("diameter").Unit("um"), &trial::Cell::diameter);
    v(Field("divisions"), &trial::Cell::divisions);
  }
};
}  // namespace abmio

namespace {

using abmio::Status;
using trial::Cell;
using Clock = std::chrono::steady_clock;

int rank = 0, ranks = 1;

double Since(Clock::time_point t) {
  return std::chrono::duration<double>(Clock::now() - t).count();
}

double Slowest(double x) {
  double y = 0;
  MPI_Reduce(&x, &y, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);
  return y;
}

void Fail(const char* what, const std::string& why) {
  std::fprintf(stderr, "rank %d: %s: %s\n", rank, what, why.c_str());
  MPI_Abort(MPI_COMM_WORLD, 2);
}

struct State {
  abmio::SimulationRecord sim;
  abmio::RandomStreamRecord stream;  // this rank's
  std::vector<Cell> cells;           // this rank's
};

double Uniform(abmio::RandomStreamRecord& s) {
  uint64_t z = s.key + 0x9e3779b97f4a7c15ULL * (++s.counter);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
  z ^= z >> 31;
  return static_cast<double>(z >> 11) * 0x1.0p-53;
}

State Start(uint64_t n) {
  State s;
  s.sim.time_unit = "min";
  s.stream = {"rank " + std::to_string(rank), 11 + 2 * uint64_t(rank), 0};
  s.cells.resize(n);
  for (uint64_t i = 0; i < n; ++i) {
    Cell& c = s.cells[i];
    c.uid = uint64_t(rank) * n + i;
    c.position[0] = double(i % 1000);
    c.position[1] = double(i / 1000);
    c.diameter = 1 + 1e-6 * double(i);
  }
  return s;
}

// WORK repeats the update, standing in for a step's computation.
void Step(State& s, int work) {
  for (Cell& c : s.cells) {
    for (int w = 0; w < work; ++w) {
      for (int k = 0; k < 3; ++k) {
        c.velocity[k] = 0.9 * c.velocity[k] + (Uniform(s.stream) - 0.5);
        c.position[k] += 0.1 * c.velocity[k];
      }
    }
    if (Uniform(s.stream) < 0.01) {
      ++c.divisions;
      c.diameter *= 0.8;
    }
  }
  ++s.sim.step;
  s.sim.time += 0.5;
}

uint64_t Hash(const State& s) {
  uint64_t h = 1469598103934665603ULL;
  auto add = [&h](const void* p, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (std::size_t i = 0; i < n; ++i)
      h = (h ^ b[i]) * 1099511628211ULL;
  };
  for (const Cell& c : s.cells) {
    add(&c.uid, 8);
    add(c.position, 24);
    add(c.velocity, 24);
    add(&c.diameter, 8);
    add(&c.divisions, 4);
  }
  add(&s.stream.counter, 8);
  add(&s.sim.step, 8);
  add(&s.sim.time, 8);
  return h;
}

std::vector<abmio::ComponentRecord> Components() {
  return {{"veloc-trial", "1", "simulator", "", true, ""}};
}

Status WritePart(const std::string& path, State& s, std::string* why) {
  abmio::CheckpointWriter writer;
  Status st = writer.Open(path, {}, why);
  if (st == Status::kOk) {
    st = writer.WriteTable<Cell>(
        "agents/trial::Cell", s.cells.size(),
        [&s](uint64_t i) -> Cell& { return s.cells[i]; }, why);
  }
  if (st == Status::kOk) {
    st = writer.WriteRecord("records/abmio.RandomStream", s.stream, why);
  }
  if (st == Status::kOk) {
    st = writer.WriteRecord(abmio::kSimulationRecord, s.sim, why);
  }
  if (st == Status::kOk && rank == 0) {
    auto components = Components();
    st = writer.WriteTable<abmio::ComponentRecord>(
        abmio::kComponentsTable, components.size(),
        [&components](uint64_t i) -> abmio::ComponentRecord& {
          return components[i];
        },
        why);
    std::vector<abmio::LineageRecord> none;
    if (st == Status::kOk) {
      st = writer.WriteTable<abmio::LineageRecord>(
          abmio::kLineageTable, 0,
          [&none](uint64_t i) -> abmio::LineageRecord& { return none[i]; },
          why);
    }
  }
  return st == Status::kOk ? writer.Close(why) : st;
}

Status ReadPart(const std::string& path, State* s, std::string* why) {
  abmio::CheckpointReader reader;
  Status st = reader.Open(path, {}, why);
  if (st == Status::kOk && rank == 0) {
    std::vector<abmio::LineageRecord> lineage;
    st = reader.CheckResume(Components(), {}, &lineage, why);
  }
  if (st == Status::kOk) {
    st = reader.ReadRecord(abmio::kSimulationRecord, &s->sim, why);
  }
  uint64_t rows = 0;
  if (st == Status::kOk) {
    st = reader.Rows<Cell>("agents/trial::Cell", &rows, why);
  }
  if (st == Status::kOk) {
    s->cells.resize(rows);
    st = reader.ReadTable<Cell>(
        "agents/trial::Cell", rows,
        [s](uint64_t i) -> Cell& { return s->cells[i]; }, why);
  }
  if (st == Status::kOk) {
    st = reader.ReadRecord("records/abmio.RandomStream", &s->stream, why);
  }
  return st;
}

// The file VeloC copies a checkpoint to; persistent/ gets a link to it.
std::string Original(int version) {
  return "out/trial_" + std::to_string(version) + "_" + std::to_string(rank) +
         ".h5";
}

}  // namespace

int main(int argc, char** argv) {
  int provided = 0;
  MPI_Init_thread(&argc, &argv, MPI_THREAD_MULTIPLE, &provided);
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &ranks);
  if (argc < 7) {
    if (rank == 0)
      std::fprintf(stderr, "usage: see the head of the source\n");
    MPI_Finalize();
    return 1;
  }
  const bool veloc = std::strcmp(argv[1], "veloc") == 0;
  const std::string where = argv[2];
  const uint64_t agents = std::strtoull(argv[3], nullptr, 10);
  const uint64_t steps = std::strtoull(argv[4], nullptr, 10);
  const uint64_t every = std::strtoull(argv[5], nullptr, 10);
  const int work = std::atoi(argv[6]);
  const uint64_t until = argc > 7 ? std::strtoull(argv[7], nullptr, 10) : steps;
  std::string why;

  if (veloc && VELOC_Init(MPI_COMM_WORLD, where.c_str()) != VELOC_SUCCESS) {
    Fail("VELOC_Init", where);
  }

  State s = Start(agents);
  auto t = Clock::now();
  if (veloc) {
    const int v = VELOC_Restart_test("trial", 0);
    if (v > 0) {
      char routed[VELOC_MAX_NAME];
      if (VELOC_Restart_begin("trial", v) != VELOC_SUCCESS ||
          VELOC_Route_file(Original(v).c_str(), routed) != VELOC_SUCCESS) {
        Fail("VeloC restart", std::to_string(v));
      }
      const Status st = ReadPart(routed, &s, &why);
      VELOC_Restart_end(st == Status::kOk);
      if (st != Status::kOk)
        Fail("read", why);
    }
  } else {
    abmio::FoundCheckpoint found;
    if (abmio::FindLatest(where, &found, &why) != Status::kOk) {
      Fail("FindLatest", why);
    }
    if (found.found) {
      if (found.part_paths.size() != std::size_t(ranks))
        Fail("parts", "");
      if (ReadPart(found.part_paths[rank], &s, &why) != Status::kOk) {
        Fail("read", why);
      }
    }
  }
  const double restore = Slowest(Since(t));
  if (rank == 0 && s.sim.step == 0)
    std::printf("no checkpoint: from step 0\n");
  if (rank == 0 && s.sim.step > 0) {
    std::printf("restored step=%llu restore_s=%.4f\n",
                (unsigned long long)s.sim.step, restore);
  }

  std::vector<double> step_times;
  while (s.sim.step < until) {
    t = Clock::now();
    Step(s, work);
    MPI_Barrier(MPI_COMM_WORLD);  // a step is as slow as its slowest rank
    step_times.push_back(Since(t));
    if (every == 0 || s.sim.step % every != 0)
      continue;

    const int version = int(s.sim.step);
    double wait = 0, write = 0;
    t = Clock::now();
    if (veloc) {
      auto w = Clock::now();
      // The previous one, if still flushing; its result is the only report
      // of a failed flush in VeloC's asynchronous modes.
      if (VELOC_Checkpoint_wait() != VELOC_SUCCESS) {
        Fail("VELOC_Checkpoint_wait", "the previous checkpoint's flush failed");
      }
      wait = Since(w);
      char routed[VELOC_MAX_NAME];
      if (VELOC_Checkpoint_begin("trial", version) != VELOC_SUCCESS ||
          VELOC_Route_file(Original(version).c_str(), routed) !=
              VELOC_SUCCESS) {
        Fail("VeloC checkpoint", std::to_string(version));
      }
      w = Clock::now();
      const Status st = WritePart(routed, s, &why);
      write = Since(w);
      if (VELOC_Checkpoint_end(st == Status::kOk) != VELOC_SUCCESS ||
          st != Status::kOk) {
        Fail("checkpoint", why);
      }
    } else {
      const std::string name = "step-" + std::to_string(version);
      std::string directory;
      if (rank == 0 && abmio::PrepareCheckpoint(where, name, &directory,
                                                &why) != Status::kOk) {
        Fail("prepare", why);
      }
      MPI_Barrier(MPI_COMM_WORLD);
      directory = where + "/" + name;
      auto w = Clock::now();
      if (WritePart(directory + "/" + abmio::PartName(uint32_t(rank)), s,
                    &why) != Status::kOk) {
        Fail("write", why);
      }
      write = Since(w);
      MPI_Barrier(MPI_COMM_WORLD);
      if (rank == 0 && abmio::CommitCheckpoint(where, name, uint32_t(ranks),
                                               s.sim, &why) != Status::kOk) {
        Fail("commit", why);
      }
    }
    MPI_Barrier(MPI_COMM_WORLD);
    const double block = Slowest(Since(t));
    wait = Slowest(wait);
    write = Slowest(write);
    if (rank == 0) {
      std::printf("checkpoint step=%d wait_s=%.4f write_s=%.4f block_s=%.4f\n",
                  version, wait, write, block);
    }
  }
  // ABANDON=1: leave without waiting for the last flush, as a killed job
  // would; the script then kills VeloC's backend at once.
  const bool abandon = std::getenv("ABANDON") != nullptr;
  double final_wait = 0;
  if (veloc && !abandon) {
    t = Clock::now();
    if (VELOC_Checkpoint_wait() != VELOC_SUCCESS) {
      Fail("VELOC_Checkpoint_wait", "the last checkpoint's flush failed");
    }
    final_wait = Slowest(Since(t));
  }

  std::vector<double> sorted = step_times;
  std::sort(sorted.begin(), sorted.end());
  uint64_t h = Hash(s);
  std::vector<uint64_t> all(std::size_t(ranks), 0);
  MPI_Gather(&h, 1, MPI_UINT64_T, all.data(), 1, MPI_UINT64_T, 0,
             MPI_COMM_WORLD);
  if (rank == 0) {
    uint64_t combined = 0;
    for (uint64_t x : all)
      combined = combined * 1099511628211ULL ^ x;
    double sum = 0;
    for (double x : step_times)
      sum += x;
    std::printf(
        "end step=%llu steps_run=%zu step_mean_s=%.4f step_median_s=%.4f "
        "step_max_s=%.4f final_wait_s=%.4f state=%016llx\n",
        (unsigned long long)s.sim.step, step_times.size(),
        step_times.empty() ? 0 : sum / double(step_times.size()),
        sorted.empty() ? 0 : sorted[sorted.size() / 2],
        sorted.empty() ? 0 : sorted.back(), final_wait,
        (unsigned long long)combined);
  }
  if (veloc)
    VELOC_Finalize(0);  // keep every file
  MPI_Finalize();
  return 0;
}
