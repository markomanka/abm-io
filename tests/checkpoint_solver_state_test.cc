// SPDX-License-Identifier: Apache-2.0
// What a simulator keeps between two calls of an outside solver, in tables of
// its own types: a growing vessel wall in toy form (docs/STRUCTURES.md, "A
// first case: the wall of an artery"). A run stopped between two solutions
// must call the solver again at the same hours, and so end the same. The delay
// between shear and stretch is not stored: their first harmonics are, and the
// delay computed from them is the same after a restart. And a value that is not
// defined, a NaN, comes back as one.
#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/schema.h"

namespace solver_state {

// The first harmonic of a signal over one beat: x is its mean, plus
// c cos(2 pi t / T) + s sin(2 pi t / T), plus faster parts.
struct Harmonic {
  double c = 0;
  double s = 0;
};

// One place on the lumen, with the last summary of the heartbeat.
struct Place {
  double area = 100;              // now
  double area_at_solution = 100;  // when the solver last ran
  double healthy_shear = 0.4;     // solved with the same mesh and settings
  double mean_shear = 0.4;        // signed: negative where the flow turns back
  double cyclic_stretch = 0;
  Harmonic shear;
  Harmonic stretch;
};

// Tissue of one kind added at one place.
struct Growth {
  uint64_t place = 0;
  std::string tissue;
  double total = 0;
  double not_applied = 0;
  double removed = 0;  // the other side of the ledger
};

// One limit of the rule: a table, so that another can be added.
struct Limit {
  std::string quantity;
  double value = 0;
};

// What a stored quantity means, in words, for whoever opens the file.
struct Definition {
  std::string quantity;
  std::string text;
};

// The rest: when the solver ran, and the wall as labelled voxels.
struct Wall {
  uint64_t hour = 0;
  uint64_t hour_of_solution = 0;
  int32_t shape[3] = {2, 2, 2};
  std::vector<uint8_t> labels = {0, 1, 1, 2, 0, 1, 1, 2};
};

struct Vessel {
  std::vector<Place> places;
  std::vector<Growth> growth;
  std::vector<Limit> limits;
  std::vector<Definition> definitions;
  Wall wall;
};

}  // namespace solver_state

namespace abmio {

template <>
struct TypeTraits<solver_state::Harmonic> {
  static constexpr const char* kName = "solver_state::Harmonic";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("c"), &solver_state::Harmonic::c);
    v(Field("s"), &solver_state::Harmonic::s);
  }
};
template <>
struct TypeTraits<solver_state::Definition> {
  static constexpr const char* kName = "solver_state::Definition";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("quantity"), &solver_state::Definition::quantity);
    v(Field("text"), &solver_state::Definition::text);
  }
};
template <>
struct TypeTraits<solver_state::Place> {
  static constexpr const char* kName = "solver_state::Place";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    using P = solver_state::Place;
    v(Field("area").Unit("um2"), &P::area);
    v(Field("area_at_solution").Unit("um2"), &P::area_at_solution);
    v(Field("healthy_shear").Unit("Pa"), &P::healthy_shear);
    v(Field("mean_shear").Unit("Pa"), &P::mean_shear);
    v(Field("cyclic_stretch"), &P::cyclic_stretch);
    v(Field("shear"), &P::shear);
    v(Field("stretch"), &P::stretch);
  }
};
template <>
struct TypeTraits<solver_state::Growth> {
  static constexpr const char* kName = "solver_state::Growth";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    using G = solver_state::Growth;
    v(Field("place"), &G::place);
    v(Field("tissue"), &G::tissue);
    v(Field("total").Unit("um2"), &G::total);
    v(Field("not_applied").Unit("um2"), &G::not_applied);
    v(Field("removed").Unit("um2"), &G::removed);
  }
};
template <>
struct TypeTraits<solver_state::Limit> {
  static constexpr const char* kName = "solver_state::Limit";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("quantity"), &solver_state::Limit::quantity);
    v(Field("value"), &solver_state::Limit::value);
  }
};
template <>
struct TypeTraits<solver_state::Wall> {
  static constexpr const char* kName = "solver_state::Wall";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    using W = solver_state::Wall;
    v(Field("hour"), &W::hour);
    v(Field("hour_of_solution"), &W::hour_of_solution);
    v(Field("shape"), &W::shape);
    v(Field("labels"), &W::labels);
  }
};

}  // namespace abmio

namespace {

using namespace solver_state;  // NOLINT(google-build-using-namespace)
using abmio::Status;

uint64_t Bits(double x) {
  uint64_t b;
  std::memcpy(&b, &x, sizeof(b));
  return b;
}

constexpr double kPi = 3.14159265358979323846;

// The first harmonic of mean + size cos(2 pi t / T - angle), from equally
// spaced samples of one beat; the last is not a repeat of the first.
Harmonic FirstHarmonic(double mean, double size, double angle_degrees) {
  constexpr int kSamples = 100;
  Harmonic h;
  for (int k = 0; k < kSamples; ++k) {
    const double t = 2 * kPi * k / kSamples;
    const double x = mean + size * std::cos(t - angle_degrees * kPi / 180);
    h.c += 2.0 / kSamples * x * std::cos(t);
    h.s += 2.0 / kSamples * x * std::sin(t);
  }
  return h;
}

// The angle of shear minus that of stretch, from -180 to 180 degrees: negative
// when stretch peaks after shear. No value where either hardly beats.
double Delay(const Place& p) {
  if (p.cyclic_stretch < 0.01 ||
      std::hypot(p.shear.c, p.shear.s) < 0.05 * std::fabs(p.mean_shear)) {
    return std::numeric_limits<double>::quiet_NaN();
  }
  const double degrees = (std::atan2(p.shear.s, p.shear.c) -
                          std::atan2(p.stretch.s, p.stretch.c)) *
                         180 / kPi;
  return std::remainder(degrees, 360);
}

Vessel Start() {
  Vessel v;
  v.places.resize(3);
  for (uint64_t p = 0; p < v.places.size(); ++p) {
    v.growth.push_back({p, "cells", 0, 0, 0});
    v.growth.push_back({p, "matrix", 0, 0, 0});
  }
  v.limits = {{"lumen area, relative", 0.03}, {"hours", 72}};
  v.definitions = {
      {"shear.c",
       "(2/T) integral over the beat of x(t) cos(2 pi t / T) dt; t "
       "= 0 at the lowest pressure at the inlet"},
      {"mean_shear", "positive from the heart to the head"}};
  return v;
}

// Cells add tissue every hour and the wall stays still. Once a limit is
// reached, the growth is applied and the "solver" runs. Returns the hours at
// which it ran.
std::vector<uint64_t> Simulate(Vessel* v, uint64_t until) {
  std::vector<uint64_t> solutions;
  while (v->wall.hour < until) {
    const uint64_t hour = ++v->wall.hour;
    std::vector<double> waiting(v->places.size(), 0.0);
    for (Growth& g : v->growth) {
      const double shear = v->places[g.place].mean_shear;
      const double added = 0.01 * static_cast<double>(g.place + 1) *
                           (1.8 - shear) * (hour > 150 ? 3 : 1);
      g.total += added;
      g.not_applied += added;
      waiting[g.place] += g.not_applied;
    }
    bool due = static_cast<double>(hour - v->wall.hour_of_solution) >=
               v->limits[1].value;
    for (std::size_t p = 0; p < v->places.size(); ++p) {
      due = due ||
            waiting[p] >= v->limits[0].value * v->places[p].area_at_solution;
    }
    if (!due) {
      continue;
    }
    for (Growth& g : v->growth) {
      v->places[g.place].area -= g.not_applied;
      g.not_applied = 0;
    }
    for (std::size_t p = 0; p < v->places.size(); ++p) {
      Place& at = v->places[p];
      at.area_at_solution = at.area;
      at.mean_shear = 40 / at.area;
      at.shear = FirstHarmonic(at.mean_shear, 0.2, 30);
      // Place 0 lies inside a rigid collar, where nothing stretches. In the
      // others stretch peaks 18 degrees after shear.
      if (p != 0) {
        at.cyclic_stretch = at.area / 1000;
        at.stretch = FirstHarmonic(1, at.cyclic_stretch / 2, 48);
      }
    }
    v->wall.labels[hour % v->wall.labels.size()] = 2;
    v->wall.hour_of_solution = hour;
    solutions.push_back(hour);
  }
  return solutions;
}

template <class T>
Status Read(abmio::CheckpointReader* reader, const char* path,
            std::vector<T>* out, std::string* why) {
  uint64_t rows = 0;
  Status s = reader->Rows<T>(path, &rows, why);
  if (s != Status::kOk) {
    return s;
  }
  out->resize(rows);
  return reader->ReadTable<T>(
      path, rows, [out](uint64_t i) -> T& { return (*out)[i]; }, why);
}

template <class T>
Status Write(abmio::CheckpointWriter* writer, const char* path,
             std::vector<T>* in, std::string* why) {
  return writer->WriteTable<T>(
      path, in->size(), [in](uint64_t i) -> T& { return (*in)[i]; }, why);
}

Vessel ThroughACheckpoint(Vessel v, bool lz4) {
  const std::string path =
      testing::TempDir() + "solver_state_" + (lz4 ? "lz4" : "plain") + ".h5";
  abmio::CheckpointOptions options;
  options.lz4 = lz4;
  std::string why;
  abmio::CheckpointWriter writer;
  EXPECT_EQ(writer.Open(path, options, &why), Status::kOk) << why;
  EXPECT_EQ(Write(&writer, "wall/places", &v.places, &why), Status::kOk) << why;
  EXPECT_EQ(Write(&writer, "wall/growth", &v.growth, &why), Status::kOk) << why;
  EXPECT_EQ(Write(&writer, "wall/limits", &v.limits, &why), Status::kOk) << why;
  EXPECT_EQ(Write(&writer, "wall/definitions", &v.definitions, &why),
            Status::kOk)
      << why;
  EXPECT_EQ(writer.WriteRecord("records/wall", v.wall, &why), Status::kOk)
      << why;
  EXPECT_EQ(writer.Close(&why), Status::kOk) << why;

  Vessel back;
  back.wall.labels.clear();
  abmio::CheckpointReader reader;
  EXPECT_EQ(reader.Open(path, options, &why), Status::kOk) << why;
  EXPECT_EQ(Read(&reader, "wall/places", &back.places, &why), Status::kOk)
      << why;
  EXPECT_EQ(Read(&reader, "wall/growth", &back.growth, &why), Status::kOk)
      << why;
  EXPECT_EQ(Read(&reader, "wall/limits", &back.limits, &why), Status::kOk)
      << why;
  EXPECT_EQ(Read(&reader, "wall/definitions", &back.definitions, &why),
            Status::kOk)
      << why;
  EXPECT_EQ(reader.ReadRecord("records/wall", &back.wall, &why), Status::kOk)
      << why;
  return back;
}

void ExpectSame(const Vessel& a, const Vessel& b) {
  ASSERT_EQ(a.places.size(), b.places.size());
  for (std::size_t i = 0; i < a.places.size(); ++i) {
    EXPECT_EQ(Bits(a.places[i].area), Bits(b.places[i].area));
    EXPECT_EQ(Bits(a.places[i].area_at_solution),
              Bits(b.places[i].area_at_solution));
    EXPECT_EQ(Bits(a.places[i].healthy_shear), Bits(b.places[i].healthy_shear));
    EXPECT_EQ(Bits(a.places[i].mean_shear), Bits(b.places[i].mean_shear));
    EXPECT_EQ(Bits(a.places[i].cyclic_stretch),
              Bits(b.places[i].cyclic_stretch));
    EXPECT_EQ(Bits(a.places[i].shear.c), Bits(b.places[i].shear.c));
    EXPECT_EQ(Bits(a.places[i].shear.s), Bits(b.places[i].shear.s));
    EXPECT_EQ(Bits(a.places[i].stretch.c), Bits(b.places[i].stretch.c));
    EXPECT_EQ(Bits(a.places[i].stretch.s), Bits(b.places[i].stretch.s));
  }
  ASSERT_EQ(a.growth.size(), b.growth.size());
  for (std::size_t i = 0; i < a.growth.size(); ++i) {
    EXPECT_EQ(a.growth[i].tissue, b.growth[i].tissue);
    EXPECT_EQ(Bits(a.growth[i].total), Bits(b.growth[i].total));
    EXPECT_EQ(Bits(a.growth[i].not_applied), Bits(b.growth[i].not_applied));
  }
  EXPECT_EQ(a.wall.labels, b.wall.labels);
  ASSERT_EQ(a.definitions.size(), b.definitions.size());
  for (std::size_t i = 0; i < a.definitions.size(); ++i) {
    EXPECT_EQ(a.definitions[i].text, b.definitions[i].text);
  }
}

TEST(SolverState, ARunStoppedBetweenTwoSolutionsCallsTheSolverAtTheSameHours) {
  Vessel whole = Start();
  std::vector<uint64_t> expected = Simulate(&whole, 300);
  ASSERT_GT(expected.size(), 3u);

  for (const bool lz4 : {true, false}) {
    Vessel first = Start();
    std::vector<uint64_t> hours = Simulate(&first, 100);
    ASSERT_NE(first.wall.hour_of_solution, 100u) << "stop between two";
    ASSERT_GT(first.growth[0].not_applied, 0) << "with growth waiting";
    Vessel second = ThroughACheckpoint(first, lz4);
    for (const uint64_t h : Simulate(&second, 300)) {
      hours.push_back(h);
    }
    EXPECT_EQ(hours, expected);
    ExpectSame(second, whole);
  }
}

// Why the growth not yet applied has to be saved: without it the run is
// another one, and nothing says so.
TEST(SolverState, WithoutTheGrowthNotYetAppliedTheRunIsAnother) {
  Vessel whole = Start();
  Simulate(&whole, 300);
  Vessel first = Start();
  Simulate(&first, 100);
  Vessel second = ThroughACheckpoint(first, true);
  for (Growth& g : second.growth) {
    g.not_applied = 0;
  }
  Simulate(&second, 300);
  EXPECT_NE(Bits(second.places[0].area), Bits(whole.places[0].area));
}

TEST(SolverState, TheDelayIsComputedFromTheHarmonicsNotStored) {
  Vessel v = Start();
  Simulate(&v, 100);
  const Vessel back = ThroughACheckpoint(v, true);
  // Inside the collar: no value, never 0, which would mean "in step".
  EXPECT_TRUE(std::isnan(Delay(back.places[0])));
  EXPECT_NEAR(Delay(back.places[1]), -18, 1e-9);
  EXPECT_EQ(Bits(Delay(back.places[1])), Bits(Delay(v.places[1])));

  // Taken around the circle: from 170 to -170 is 20 degrees.
  Place p = back.places[1];
  p.shear = FirstHarmonic(p.mean_shear, 0.2, -170);
  p.stretch = FirstHarmonic(1, 0.05, 170);
  EXPECT_NEAR(Delay(p), 20, 1e-9);
}

TEST(SolverState, AValueThatIsNotDefinedComesBackAsOne) {
  Vessel v = Start();
  Simulate(&v, 100);
  v.places[0].cyclic_stretch = std::numeric_limits<double>::quiet_NaN();
  for (const bool lz4 : {true, false}) {
    const Vessel back = ThroughACheckpoint(v, lz4);
    EXPECT_TRUE(std::isnan(back.places[0].cyclic_stretch));
    EXPECT_EQ(Bits(back.places[1].cyclic_stretch),
              Bits(v.places[1].cyclic_stretch));
  }
}

}  // namespace
