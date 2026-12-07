// SPDX-License-Identifier: Apache-2.0
// How much a step loses to its slowest worker (docs/LATENCY.md, experiment 1).
//
// W workers each pack their own population every step, then wait for each
// other, as threads or ranks do between the operations of a simulation step.
// A step lasts as long as its slowest worker, so what is measured is the
// distribution of each worker's own time and of the per-step maximum. The
// ideal is every worker at its median: "loss" is how much the mean step
// exceeds the median worker time. The barrier's own cost is reported apart.
//
// Optionally one more thread compresses continuously, standing in for a
// checkpoint written behind the simulation, pinned to a given CPU or left to
// the scheduler. Pinning uses sched affinity only: nothing here needs root.
//
// Prints JSON with the environment it ran in, since a timing without its
// machine's state is not a finding. Usage:
//   straggler_bench [--workers W] [--agents N] [--steps S] [--pin]
//                   [--noise-cpu C | --noise-unpinned] [--quick]
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "abmio/codec.h"
#include "abmio/exchange.h"
#include "test_util.h"

namespace {

using Clock = std::chrono::steady_clock;

double Micros(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double, std::micro>(b - a).count();
}

// Sense-reversing barrier that spins, then yields: close to what OpenMP does
// between the operations of a step, and with no sleep/wake cost of its own.
class SpinBarrier {
 public:
  explicit SpinBarrier(int n) : n_(n), left_(n) {}
  void Wait() {
    const bool sense = !sense_.load(std::memory_order_relaxed);
    if (left_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      left_.store(n_, std::memory_order_relaxed);
      sense_.store(sense, std::memory_order_release);
      return;
    }
    for (int spins = 0; sense_.load(std::memory_order_acquire) != sense;
         ++spins)
      if (spins > 4096)
        std::this_thread::yield();
  }

 private:
  const int n_;
  std::atomic<int> left_;
  std::atomic<bool> sense_{false};
};

// Linux only; elsewhere pinning is reported as failed rather than faked.
bool Pin(int cpu) {
#ifdef __linux__
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu, &set);
  return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0;
#else
  (void)cpu;
  return false;
#endif
}

double Quantile(std::vector<double> v, double q) {
  if (v.empty())
    return 0;
  std::sort(v.begin(), v.end());
  const size_t i = static_cast<size_t>(q * static_cast<double>(v.size() - 1));
  return v[i];
}

double Mean(const std::vector<double>& v) {
  double s = 0;
  for (double x : v)
    s += x;
  return v.empty() ? 0 : s / static_cast<double>(v.size());
}

std::string ReadLine(const char* path) {
  std::ifstream f(path);
  std::string s;
  if (!f || !std::getline(f, s))
    return "unknown";
  return s;
}

int CountNumaNodes() {
  int n = 0;
  for (int i = 0; i < 1024; ++i) {
    const std::string p =
        "/sys/devices/system/node/node" + std::to_string(i) + "/cpulist";
    if (ReadLine(p.c_str()) == "unknown")
      break;
    ++n;
  }
  return n;
}

void PrintStats(const char* name, const std::vector<double>& v, bool comma) {
  std::printf(
      "    \"%s\": {\"p50_us\": %.2f, \"p99_us\": %.2f, \"p999_us\": %.2f, "
      "\"max_us\": %.2f, \"mean_us\": %.2f}%s\n",
      name, Quantile(v, 0.5), Quantile(v, 0.99), Quantile(v, 0.999),
      Quantile(v, 1.0), Mean(v), comma ? "," : "");
}

}  // namespace

int main(int argc, char** argv) {
  const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
  int workers = static_cast<int>(std::min(4u, hw));
  size_t agents = 20000;
  int steps = 2000;
  bool pin = false;
  int noise_cpu = -2;  // -2: no noise thread; -1: unpinned; >= 0: that CPU
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](const char* what) -> const char* {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", what);
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--workers")
      workers = std::atoi(next("--workers"));
    else if (a == "--agents")
      agents = static_cast<size_t>(std::atoll(next("--agents")));
    else if (a == "--steps")
      steps = std::atoi(next("--steps"));
    else if (a == "--pin")
      pin = true;
    else if (a == "--noise-cpu")
      noise_cpu = std::atoi(next("--noise-cpu"));
    else if (a == "--noise-unpinned")
      noise_cpu = -1;
    else if (a == "--quick") {
      workers = 2;
      agents = 2000;
      steps = 200;
    } else {
      std::fprintf(stderr, "unknown argument %s\n", a.c_str());
      return 2;
    }
  }
  if (workers < 1 || steps < 1 || agents < 1) {
    std::fprintf(stderr, "workers, agents and steps must be positive\n");
    return 2;
  }

  // Populations are built by their own worker, so that first touch places
  // them on that worker's NUMA node, as a pinned simulation would.
  std::vector<std::vector<double>> own(workers, std::vector<double>(steps));
  std::vector<double> wall(steps);
  SpinBarrier barrier(workers);
  std::atomic<bool> stop{false};
  std::atomic<uint64_t> noise_bytes{0};
  std::atomic<bool> pin_failed{false};

  std::thread noise;
  if (noise_cpu >= -1) {
    noise = std::thread([&] {
      if (noise_cpu >= 0 && !Pin(noise_cpu))
        pin_failed = true;
      auto pop = abmio::test::MakePopulation(agents, 7);
      std::vector<char> buf;
      const uint64_t n = abmio::Pack(pop.ptrs, abmio::Layout::kColumns, buf);
      while (!stop.load(std::memory_order_relaxed)) {
        const auto frame = abmio::EncodeDelta(buf.data(), n, nullptr, true);
        noise_bytes += n;
        if (frame.empty())
          break;
      }
    });
  }

  std::vector<std::thread> pool;
  for (int w = 0; w < workers; ++w) {
    pool.emplace_back([&, w] {
      if (pin && !Pin(w % static_cast<int>(hw)))
        pin_failed = true;
      auto pop = abmio::test::MakePopulation(agents, 42 + w);
      std::vector<char> buf;
      abmio::Pack(pop.ptrs, abmio::Layout::kColumns, buf);  // warm up
      barrier.Wait();
      for (int s = 0; s < steps; ++s) {
        const auto a = Clock::now();
        abmio::Pack(pop.ptrs, abmio::Layout::kColumns, buf);
        const auto b = Clock::now();
        own[w][s] = Micros(a, b);
        barrier.Wait();
        if (w == 0)
          wall[s] = Micros(a, Clock::now());
      }
    });
  }
  for (auto& t : pool)
    t.join();
  stop = true;
  if (noise.joinable())
    noise.join();

  std::vector<double> all, step_max(steps);
  for (int s = 0; s < steps; ++s) {
    double m = 0;
    for (int w = 0; w < workers; ++w) {
      all.push_back(own[w][s]);
      m = std::max(m, own[w][s]);
    }
    step_max[s] = m;
  }
  const double ideal = Quantile(all, 0.5);
  const double loss = ideal > 0 ? Mean(step_max) / ideal - 1 : 0;

  char host[256] = "unknown";
  gethostname(host, sizeof(host) - 1);
  utsname u{};
  uname(&u);
  double load[1] = {0};
  if (getloadavg(load, 1) != 1)
    load[0] = -1;

  std::printf("{\n  \"schema\": 1,\n  \"host\": \"%s\",\n", host);
  std::printf(
      "  \"environment\": {\"kernel\": \"%s\", \"cpus\": %u, \"numa_nodes\": "
      "%d, \"smt_active\": \"%s\", \"governor_cpu0\": \"%s\", "
      "\"loadavg_1min\": %.2f},\n",
      u.release, hw, CountNumaNodes(),
      ReadLine("/sys/devices/system/cpu/smt/active").c_str(),
      ReadLine("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor").c_str(),
      load[0]);
  std::printf(
      "  \"config\": {\"workers\": %d, \"agents_per_worker\": %zu, \"steps\": "
      "%d, \"pinned\": %s, \"noise\": \"%s\", \"pin_failed\": %s},\n",
      workers, agents, steps, pin ? "true" : "false",
      noise_cpu == -2   ? "none"
      : noise_cpu == -1 ? "unpinned"
                        : ("cpu" + std::to_string(noise_cpu)).c_str(),
      pin_failed ? "true" : "false");
  std::printf("  \"results\": {\n");
  PrintStats("worker", all, true);
  PrintStats("step_max", step_max, true);
  PrintStats("step_wall", wall, true);
  std::printf("    \"loss_vs_median\": %.4f,\n", loss);
  std::printf("    \"noise_mb\": %.1f\n  }\n}\n",
              static_cast<double>(noise_bytes.load()) / 1e6);
  return 0;
}
