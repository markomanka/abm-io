// SPDX-License-Identifier: Apache-2.0
// Built through the installed build step, abmio_generate_descriptions: the
// miniature BioDynaMo of tests/generator described by the installed abm-gen,
// as a simulator's build would describe its model. Exits 0 only if the
// descriptions form a valid schema.
#include <cstdio>
#include <string>

#include "abmio_descriptions.h"

int main() {
  using namespace abmio;
  Schema s;
  s.types = {Describe<bdm::Agent>(), Describe<bdm::Cell>(),
             Describe<bdm::Behavior>(), Describe<bdm::GrowthDivision>(),
             Describe<model::MyCell>()};
  std::string why;
  if (Validate(s, &why) != Status::kOk) {
    std::fprintf(stderr,
                 "the generated descriptions are not a valid schema: %s\n",
                 why.c_str());
    return 1;
  }
  if (Describe<model::MyCell>().fields.size() != 3) {
    std::fprintf(stderr, "model::MyCell: expected three fields\n");
    return 1;
  }
  std::printf("abm-gen ran through the installed build step\n");
  return 0;
}
