// SPDX-License-Identifier: Apache-2.0
// BioDynaMo's own member types, declared once for abm-io: the abm-io half of
// the BioDynaMo adapter (issue #19, decision 15 of docs/RATIONALE.md).
//
// Included by the header abm-gen writes for a BioDynaMo model, after
// BioDynaMo's headers; it needs them and BioDynaMo's compile definitions,
// and nothing else of abm-io's but abmio/schema.h. The runtime glue (which
// tables a checkpoint holds, the order of restoring, the substance table)
// lives in the fork. Tested against the fork's headers at the commit in
// tests/generator/biodynamo/FORK_COMMIT (docs/GENERATOR.md).
//
// Two of these declarations look objects up when they are written back:
//  - AgentPointer<T>, in BioDynaMo's direct mode, resolves the agent through
//    the active simulation, so the agents it names must exist first;
//  - DiffusionGrid*, ScalarField*, VectorField* and Continuum*, stored as the
//    continuum's identifier, resolve it through the active simulation's
//    resource manager, so the continua must exist first, under the identifiers
//    they had when written. What a continuum holds is not stored with them.
// They look up only when the stored value differs from the member's, so that
// writing a checkpoint, which calls Store(m, Load(m)), looks nothing up.
#pragma once

#include <cstddef>
#include <cstdint>

#include "abmio/schema.h"
#include "core/agent/agent_pointer.h"
#include "core/agent/agent_uid.h"
#include "core/container/inline_vector.h"
#include "core/container/math_array.h"
#include "core/diffusion/continuum_interface.h"
#include "core/diffusion/diffusion_grid.h"
#include "core/resource_manager.h"
#include "core/simulation.h"
#include "core/util/log.h"
#ifdef USE_BOOST
#include <boost/numeric/ublas/vector.hpp>
#endif

namespace abmio {

// Real3 and other fixed-size arrays: their elements.
template <class T, std::size_t N>
struct FieldTraits<bdm::MathArray<T, N>> {
  static constexpr Kind kKind = Kind::kArray;
  using Element = T;
  static constexpr uint32_t kCount = N;
  static T& At(bdm::MathArray<T, N>& m, std::size_t i) { return m[i]; }
};

// An agent's identifier: index in the low 32 bits, reuse counter in the high
// ones, as BioDynaMo's own conversion to uint64_t; the null identifier is all
// ones.
template <>
struct FieldTraits<bdm::AgentUid> {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = uint64_t;
  static constexpr bool kReference = true;
  static uint64_t Load(const bdm::AgentUid& u) { return u; }
  static void Store(bdm::AgentUid& u, uint64_t id) {
    u = bdm::AgentUid(static_cast<bdm::AgentUid::Index_t>(id),
                      static_cast<bdm::AgentUid::Reused_t>(id >> 32));
  }
};

// A pointer to an agent, as the identifier of the agent it points to; null as
// the null identifier.
template <class T>
struct FieldTraits<bdm::AgentPointer<T>> {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = uint64_t;
  static constexpr bool kReference = true;
  static uint64_t Load(const bdm::AgentPointer<T>& p) {
    return p.GetUidAsUint64();
  }
  static void Store(bdm::AgentPointer<T>& p, uint64_t id) {
    if (Load(p) == id) {
      return;
    }
    bdm::AgentUid uid;
    FieldTraits<bdm::AgentUid>::Store(uid, id);
    p = bdm::AgentPointer<T>(uid);
  }
};

// An agent's behaviours: a list of objects of the described types deriving
// from bdm::Behavior, which the agent owns. N has the type BioDynaMo gives it:
// with another, Clang finds this specialisation and GCC does not.
template <class T, uint16_t N>
struct FieldTraits<bdm::InlineVector<T*, N>> {
  static constexpr Kind kKind = Kind::kPolymorphicList;
  using Element = T;
  static std::size_t Size(const bdm::InlineVector<T*, N>& l) {
    return l.size();
  }
  static T* At(bdm::InlineVector<T*, N>& l, std::size_t i) {
    return l[static_cast<uint16_t>(i)];
  }
  static void Append(bdm::InlineVector<T*, N>& l, T* e) { l.push_back(e); }
};

// The diffusion grid a behaviour acts on, as its continuum identifier; null as
// -1. Not a reference: grids are not agents.
template <>
struct FieldTraits<bdm::DiffusionGrid*> {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = int32_t;
  static int32_t Load(bdm::DiffusionGrid* const& g) {
    return g != nullptr ? static_cast<int32_t>(g->GetContinuumId()) : -1;
  }
  static void Store(bdm::DiffusionGrid*& g, int32_t id) {
    if (Load(g) == id) {
      return;
    }
    g = id < 0 ? nullptr
               : bdm::Simulation::GetActive()
                     ->GetResourceManager()
                     ->GetDiffusionGrid(static_cast<std::size_t>(id));
  }
};

// The other continua a behaviour may act on, by the same identifiers: the base
// classes of BioDynaMo's interface, since a model's own continuum is reached
// through one of them. An identifier that names a continuum of another class
// gives null, with an error in BioDynaMo's log, as GetDiffusionGrid does.
namespace biodynamo {
template <class C>
struct ContinuumPointer {
  static constexpr Kind kKind = Kind::kScalar;
  using Element = int32_t;
  static int32_t Load(C* const& c) {
    return c != nullptr ? static_cast<int32_t>(c->GetContinuumId()) : -1;
  }
  static void Store(C*& c, int32_t id) {
    if (Load(c) == id) {
      return;
    }
    c = nullptr;
    if (id < 0) {
      return;
    }
    bdm::Continuum* found =
        bdm::Simulation::GetActive()->GetResourceManager()->GetContinuum(
            static_cast<std::size_t>(id));
    c = dynamic_cast<C*>(found);
    if (found != nullptr && c == nullptr) {
      bdm::Log::Error("abmio::FieldTraits", "The continuum with identifier ",
                      id, " is not of the class of the member restored.");
    }
  }
};
}  // namespace biodynamo

template <>
struct FieldTraits<bdm::ScalarField*>
    : biodynamo::ContinuumPointer<bdm::ScalarField> {};
template <>
struct FieldTraits<bdm::VectorField*>
    : biodynamo::ContinuumPointer<bdm::VectorField> {};
template <>
struct FieldTraits<bdm::Continuum*>
    : biodynamo::ContinuumPointer<bdm::Continuum> {};

#ifdef USE_BOOST
// The species of RegulatoryNetwork: a variable number of elements.
template <class T, class A>
struct FieldTraits<boost::numeric::ublas::vector<T, A>> {
  using Vector = boost::numeric::ublas::vector<T, A>;
  static constexpr Kind kKind = Kind::kVector;
  using Element = T;
  static std::size_t Size(const Vector& v) { return v.size(); }
  static T& At(Vector& v, std::size_t i) { return v(i); }
  static void Resize(Vector& v, std::size_t n) { v.resize(n, false); }
};
#endif

}  // namespace abmio
