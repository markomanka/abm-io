// SPDX-License-Identifier: Apache-2.0
// A substance on a grid attached to tissue that grows, in toy form and one
// dimension (docs/STRUCTURES.md, "What continuum fields must leave room for").
// The grid is regular when it is made; growth then stretches it, and it is made
// again when a voxel has stretched too far. A run stopped and started again
// must equal one never stopped, whether the checkpoint falls right after a new
// grid or between two.
//
// The order within a step is the model's: cells read and act; the wall moves,
// and the grid is made again if needed; the substance diffuses for the whole
// step; the checkpoint is written.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/schema.h"

namespace tissue_grid {

// The grid as it was when it was made.
struct Grid {
  uint64_t hour = 0;  // of the run, now
  double origin = 0;
  double spacing = 2;
};

// The map: where each corner of the grid's voxels is now. How far a voxel has
// stretched follows from its two corners.
struct Corner {
  double now = 0;
};

struct Voxel {
  double concentration = 0;  // per length of the tissue as it is now
};

struct Cell {
  double position = 0;
  double taken_up = 0;
};

struct Tissue {
  Grid grid;
  std::vector<Corner> corners;
  std::vector<Voxel> voxels;
  std::vector<Cell> cells;
};

}  // namespace tissue_grid

namespace abmio {

template <>
struct TypeTraits<tissue_grid::Grid> {
  static constexpr const char* kName = "tissue_grid::Grid";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("hour"), &tissue_grid::Grid::hour);
    v(Field("origin").Unit("um").Doc("when the grid was made"),
      &tissue_grid::Grid::origin);
    v(Field("spacing").Unit("um").Doc("when the grid was made"),
      &tissue_grid::Grid::spacing);
  }
};
template <>
struct TypeTraits<tissue_grid::Corner> {
  static constexpr const char* kName = "tissue_grid::Corner";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("now").Unit("um").Doc("where this corner of the grid is now"),
      &tissue_grid::Corner::now);
  }
};
template <>
struct TypeTraits<tissue_grid::Voxel> {
  static constexpr const char* kName = "tissue_grid::Voxel";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("concentration").Doc("per length of the tissue as it is now"),
      &tissue_grid::Voxel::concentration);
  }
};
template <>
struct TypeTraits<tissue_grid::Cell> {
  static constexpr const char* kName = "tissue_grid::Cell";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("position").Unit("um"), &tissue_grid::Cell::position);
    v(Field("taken_up"), &tissue_grid::Cell::taken_up);
  }
};

}  // namespace abmio

namespace {

using namespace tissue_grid;  // NOLINT(google-build-using-namespace)
using abmio::Status;

constexpr double kBlood = 1;  // the concentration at the lumen, corner 0

uint64_t Bits(double x) {
  uint64_t b;
  std::memcpy(&b, &x, sizeof(b));
  return b;
}

double Length(const Tissue& t, std::size_t i) {
  return t.corners[i + 1].now - t.corners[i].now;
}

double Amount(const Tissue& t) {
  double sum = 0;
  for (std::size_t i = 0; i < t.voxels.size(); ++i) {
    sum += t.voxels[i].concentration * Length(t, i);
  }
  return sum;
}

std::size_t VoxelAt(const Tissue& t, double x) {
  std::size_t i = 0;
  while (i + 1 < t.voxels.size() && t.corners[i + 1].now <= x) {
    ++i;
  }
  return i;
}

Tissue Start() {
  Tissue t;
  for (int i = 0; i <= 10; ++i) {
    t.corners.push_back({t.grid.spacing * i});
  }
  t.voxels.resize(10);
  t.cells = {{1.5, 0}, {7.25, 0}, {16, 0}};
  return t;
}

// A new regular grid on the tissue as it is now. Each old voxel is cut, and its
// pieces are handed to the new ones, so amounts are kept.
void MakeGrid(Tissue* t) {
  const double first = t->corners.front().now;
  const double length = t->corners.back().now - first;
  const auto n = static_cast<std::size_t>(std::lround(length / 2));
  Tissue made;
  made.grid = {t->grid.hour, first, length / static_cast<double>(n)};
  for (std::size_t i = 0; i <= n; ++i) {
    made.corners.push_back(
        {i == n ? t->corners.back().now
                : first + made.grid.spacing * static_cast<double>(i)});
  }
  made.voxels.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    double amount = 0;
    for (std::size_t k = 0; k < t->voxels.size(); ++k) {
      const double from = std::max(made.corners[i].now, t->corners[k].now);
      const double to =
          std::min(made.corners[i + 1].now, t->corners[k + 1].now);
      amount += std::max(0.0, to - from) * t->voxels[k].concentration;
    }
    made.voxels[i].concentration = amount / Length(made, i);
  }
  t->grid = made.grid;
  t->corners = made.corners;
  t->voxels = made.voxels;
}

void Diffuse(Tissue* t) {
  const std::size_t n = t->voxels.size();
  for (int step = 0; step < 100; ++step) {
    std::vector<double> flux(n + 1, 0.0);  // into voxel i through corner i
    flux[0] = 5 * (kBlood - t->voxels[0].concentration) / (Length(*t, 0) / 2);
    for (std::size_t i = 1; i < n; ++i) {
      flux[i] = 5 *
                (t->voxels[i - 1].concentration - t->voxels[i].concentration) /
                ((Length(*t, i - 1) + Length(*t, i)) / 2);
    }
    for (std::size_t i = 0; i < n; ++i) {
      t->voxels[i].concentration +=
          0.01 * (flux[i] - flux[i + 1] - 0.05 * t->voxels[i].concentration) /
          Length(*t, i);
    }
  }
}

// Steps of one hour until `until`. Returns the hours in which a grid was made.
std::vector<uint64_t> Simulate(Tissue* t, uint64_t until) {
  std::vector<uint64_t> made;
  while (t->grid.hour < until) {
    ++t->grid.hour;
    // 1. Cells read the concentration where they are, and act: they take some
    // up, and tissue grows around them.
    std::vector<double> stretch(t->voxels.size(), 1.0);
    for (Cell& cell : t->cells) {
      const std::size_t i = VoxelAt(*t, cell.position);
      const double read = t->voxels[i].concentration;
      cell.taken_up += read;
      stretch[i] += 0.02 * read;
    }
    // 2. The wall moves, cells and grid with it. Amounts are kept, so the
    // concentration falls where tissue was added.
    const std::vector<Corner> before = t->corners;
    for (std::size_t i = 0; i < t->voxels.size(); ++i) {
      const double length = before[i + 1].now - before[i].now;
      t->corners[i + 1].now = t->corners[i].now + length * stretch[i];
      t->voxels[i].concentration *= length / Length(*t, i);
    }
    for (Cell& cell : t->cells) {
      std::size_t i = 0;
      while (i + 1 < t->voxels.size() && before[i + 1].now <= cell.position) {
        ++i;
      }
      const double part =
          (cell.position - before[i].now) / (before[i + 1].now - before[i].now);
      cell.position = t->corners[i].now + part * Length(*t, i);
    }
    // The grid is made again once a voxel is twice as long as it was made.
    for (std::size_t i = 0; i < t->voxels.size(); ++i) {
      if (Length(*t, i) > 2 * t->grid.spacing) {
        MakeGrid(t);
        made.push_back(t->grid.hour);
        break;
      }
    }
    // 3. The substance diffuses for the whole step.
    Diffuse(t);
  }
  return made;
}

template <class T>
void Write(abmio::CheckpointWriter* writer, const char* path,
           std::vector<T>* in) {
  std::string why;
  EXPECT_EQ(
      writer->WriteTable<T>(
          path, in->size(), [in](uint64_t i) -> T& { return (*in)[i]; }, &why),
      Status::kOk)
      << why;
}

template <class T>
void Read(abmio::CheckpointReader* reader, const char* path,
          std::vector<T>* out) {
  std::string why;
  uint64_t rows = 0;
  ASSERT_EQ(reader->Rows<T>(path, &rows, &why), Status::kOk) << why;
  out->resize(rows);
  ASSERT_EQ(
      reader->ReadTable<T>(
          path, rows, [out](uint64_t i) -> T& { return (*out)[i]; }, &why),
      Status::kOk)
      << why;
}

Tissue ThroughACheckpoint(Tissue t) {
  // Named after the test: CTest may run several at once, each a process.
  const std::string path =
      testing::TempDir() + "tissue_grid_" +
      testing::UnitTest::GetInstance()->current_test_info()->name() + ".h5";
  std::string why;
  abmio::CheckpointWriter writer;
  EXPECT_EQ(writer.Open(path, {}, &why), Status::kOk) << why;
  EXPECT_EQ(writer.WriteRecord("records/grid", t.grid, &why), Status::kOk)
      << why;
  Write(&writer, "wall/corners", &t.corners);
  Write(&writer, "wall/voxels", &t.voxels);
  Write(&writer, "wall/cells", &t.cells);
  EXPECT_EQ(writer.Close(&why), Status::kOk) << why;

  Tissue back;
  abmio::CheckpointReader reader;
  EXPECT_EQ(reader.Open(path, {}, &why), Status::kOk) << why;
  EXPECT_EQ(reader.ReadRecord("records/grid", &back.grid, &why), Status::kOk)
      << why;
  Read(&reader, "wall/corners", &back.corners);
  Read(&reader, "wall/voxels", &back.voxels);
  Read(&reader, "wall/cells", &back.cells);
  return back;
}

void ExpectSame(const Tissue& a, const Tissue& b) {
  EXPECT_EQ(a.grid.hour, b.grid.hour);
  EXPECT_EQ(Bits(a.grid.origin), Bits(b.grid.origin));
  EXPECT_EQ(Bits(a.grid.spacing), Bits(b.grid.spacing));
  ASSERT_EQ(a.corners.size(), b.corners.size());
  for (std::size_t i = 0; i < a.corners.size(); ++i) {
    EXPECT_EQ(Bits(a.corners[i].now), Bits(b.corners[i].now)) << i;
  }
  ASSERT_EQ(a.voxels.size(), b.voxels.size());
  for (std::size_t i = 0; i < a.voxels.size(); ++i) {
    EXPECT_EQ(Bits(a.voxels[i].concentration), Bits(b.voxels[i].concentration))
        << i;
  }
  ASSERT_EQ(a.cells.size(), b.cells.size());
  for (std::size_t i = 0; i < a.cells.size(); ++i) {
    EXPECT_EQ(Bits(a.cells[i].position), Bits(b.cells[i].position)) << i;
    EXPECT_EQ(Bits(a.cells[i].taken_up), Bits(b.cells[i].taken_up)) << i;
  }
}

constexpr uint64_t kEnd = 300;

void ExpectARestartChangesNothing(uint64_t stop) {
  Tissue whole = Start();
  const std::vector<uint64_t> expected = Simulate(&whole, kEnd);
  Tissue first = Start();
  std::vector<uint64_t> made = Simulate(&first, stop);
  Tissue second = ThroughACheckpoint(first);
  for (const uint64_t hour : Simulate(&second, kEnd)) {
    made.push_back(hour);
  }
  EXPECT_EQ(made, expected) << "grids made at other hours";
  ExpectSame(second, whole);
}

TEST(TissueGrid, ARestartRightAfterANewGridChangesNothing) {
  Tissue t = Start();
  const std::vector<uint64_t> made = Simulate(&t, kEnd);
  ASSERT_GE(made.size(), 3u);
  ASSERT_LT(made[1], made[2]);
  ExpectARestartChangesNothing(made[1]);
}

TEST(TissueGrid, ARestartBetweenTwoNewGridsChangesNothing) {
  Tissue t = Start();
  const std::vector<uint64_t> made = Simulate(&t, kEnd);
  ASSERT_GE(made.size(), 3u);
  const uint64_t stop = (made[1] + made[2]) / 2;
  ASSERT_GT(stop, made[1]);
  ASSERT_LT(stop, made[2]);
  // There the grid is no longer regular, so the map is needed.
  Tissue between = Start();
  Simulate(&between, stop);
  double longest = 0;
  for (std::size_t i = 0; i < between.voxels.size(); ++i) {
    longest = std::max(longest, Length(between, i));
  }
  ASSERT_GT(longest, 1.2 * between.grid.spacing);
  ExpectARestartChangesNothing(stop);
}

// Origin, spacing and values alone describe where the tissue was: the restart
// goes ahead, and gives another run.
TEST(TissueGrid, WithoutTheMapTheRunIsAnother) {
  Tissue whole = Start();
  const std::vector<uint64_t> made = Simulate(&whole, kEnd);
  ASSERT_GE(made.size(), 3u);
  Tissue first = Start();
  Simulate(&first, (made[1] + made[2]) / 2);
  Tissue second = ThroughACheckpoint(first);
  for (std::size_t i = 0; i < second.corners.size(); ++i) {
    second.corners[i].now =
        second.grid.origin + second.grid.spacing * static_cast<double>(i);
  }
  Simulate(&second, kEnd);
  EXPECT_NE(Bits(second.cells[0].taken_up), Bits(whole.cells[0].taken_up));
}

// The toy's own step, so that the tests above say something: a new grid keeps
// the amount.
TEST(TissueGrid, ANewGridKeepsTheAmount) {
  Tissue t = Start();
  Simulate(&t, 20);
  const double before = Amount(t);
  ASSERT_GT(before, 0);
  MakeGrid(&t);
  EXPECT_NEAR(Amount(t), before, 1e-12 * before);
}

}  // namespace
