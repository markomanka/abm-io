// SPDX-License-Identifier: Apache-2.0
// Does not compile, on purpose: the test schema.unknown_type_is_named builds it
// and looks for abm-io's own words. The member is an object of a class abm-io
// knows nothing of, and that is no container, as a histogram was in one of the
// BioDynaMo fork's demos (2 January 2027).
#include "abmio/schema.h"

struct Histogram {
  explicit Histogram(int bins) : bins_(bins) {}
  int bins_;
};
struct Cell {
  Histogram histogram{3};
};

template <>
struct abmio::TypeTraits<Cell> {
  static constexpr const char* kName = "Cell";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("histogram"), &Cell::histogram);
  }
};

abmio::TypeDescription Use() { return abmio::Describe<Cell>(); }
