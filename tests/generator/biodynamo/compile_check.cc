// SPDX-License-Identifier: Apache-2.0
// Compiles abm-gen's description of BioDynaMo's classes against the fork's
// headers (scripts/abm-gen-biodynamo.sh, through the build step in this
// folder's CMakeLists.txt). Nothing is linked.
//
// The generated specialisations of abmio::TypeTraits name private and
// protected members, which compiles only if the fork befriends them (its
// core/util/abmio_friend.h). The fork declares abmio::TypeTraits itself, so
// that it need not depend on abm-io; the script compiles this file twice,
// with abm-io's declaration first (ABMIO_SCHEMA_FIRST) and with the fork's
// first, so that a difference between the two declarations fails here.
// The description includes abmio/biodynamo.h itself, after BioDynaMo's headers.
//
// Writing and reading a table of each agent class instantiates every visit
// function, with abmio/biodynamo.h's declarations of BioDynaMo's types and
// with every behaviour in the list: a member whose type has no shape fails
// here, at the generated line that names it.
#ifdef ABMIO_SCHEMA_FIRST
#include "abmio/schema.h"
#endif
#include "abmio/checkpoint.h"
#include "abmio_descriptions.h"

namespace {

template <class T>
void WriteAndRead(abmio::CheckpointWriter& w, abmio::CheckpointReader& r) {
  T* objects = nullptr;
  auto at = [&objects](uint64_t i) -> T& { return objects[i]; };
  w.WriteTable<T>("agents", 0, at, nullptr);
  r.ReadTable<T>("agents", 0, at, nullptr);
}

}  // namespace

// Never called: it exists to be instantiated.
void Instantiate(abmio::CheckpointWriter& w, abmio::CheckpointReader& r) {
  WriteAndRead<bdm::Cell>(w, r);
  WriteAndRead<bdm::SphericalAgent>(w, r);
  WriteAndRead<bdm::neuroscience::NeuronSoma>(w, r);
  WriteAndRead<bdm::neuroscience::NeuriteElement>(w, r);
}

int main() { return 0; }
