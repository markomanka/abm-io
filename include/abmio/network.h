// SPDX-License-Identifier: Apache-2.0
// Networks: nodes with identifiers, and segments joining two of them by
// identifier (docs/INTEGRATION.md, "Structures"). What the contract asks of
// one is checked here, as its rows go by, the same way on writing and on
// reading; this file needs no HDF5.
#pragma once
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "abmio/schema.h"
#include "abmio/status.h"
#include "abmio/visit.h"

namespace abmio {

/// Where a network's identifiers are counted, in the table of next
/// identifiers: "structures/<name>/nodes" and "structures/<name>/segments".
std::string NetworkNodeSpace(const std::string& name);
std::string NetworkSegmentSpace(const std::string& name);

/// Checks a network's rows: every node, then every segment. Problems are
/// reported in a fixed order, nodes before segments, each naming its row.
class NetworkCheck {
 public:
  void Reserve(uint64_t nodes, uint64_t segments);
  void AddNode(AgentId uid);
  void AddSegment(AgentId uid, AgentId end0, AgentId end1);
  /// kOk, or kCorrupt with `problem` naming the first thing wrong: an
  /// identifier that is 0 or repeated, an end that names no node or both ends
  /// the same node, a next identifier that is 0 (not recorded) or not beyond
  /// every identifier of its kind.
  Status Finish(AgentId next_node, AgentId next_segment, std::string* problem);

 private:
  struct Row {
    AgentId uid;
    uint64_t row;
    bool operator<(const Row& o) const {
      return uid < o.uid || (uid == o.uid && row < o.row);
    }
  };
  struct Ends {
    AgentId end[2];
  };
  std::vector<Row> nodes_;
  std::vector<Row> segments_;
  std::vector<Ends> ends_;  // by segment row
};

/// Refuses, naming what is missing, a node type without a field "uid" or a
/// segment type without "uid" and "nodes", the first an agent identifier and
/// the second two, each with the checkpoint role.
Status CheckNetworkTypes(const std::vector<FieldDescription>& node_columns,
                         const std::vector<FieldDescription>& segment_columns,
                         std::string* problem);

namespace detail {

/// Takes the first two elements of the field called `name` from an object,
/// as 64-bit identifiers: a node's "uid", a segment's "uid" and "nodes".
class TakeIdentifiers {
 public:
  explicit TakeIdentifiers(std::string_view name) : name_(name) {}

  template <class M>
  void operator()(const Field& field, M& member) {
    if (field.name != name_) {
      return;
    }
    Collect collect{this};
    PerElement<Collect> per_element(collect);
    per_element(field, member);
  }

  /// Element i, or kNoAgent if the field has fewer.
  AgentId at(std::size_t i) const { return i < count_ ? values_[i] : kNoAgent; }

 private:
  struct Collect {
    TakeIdentifiers* self;
    template <class X>
    void operator()(X& x) {
      if constexpr (std::is_integral_v<X>) {
        if (self->count_ < 2) {
          self->values_[self->count_] = static_cast<AgentId>(x);
        }
        ++self->count_;
      }
    }
  };
  std::string_view name_;
  AgentId values_[2] = {kNoAgent, kNoAgent};
  std::size_t count_ = 0;
};

template <class Node>
AgentId NodeUid(Node& node) {
  TakeIdentifiers take("uid");
  VisitFields<Node>(take, node, Role::kCheckpoint);
  return take.at(0);
}

template <class Segment>
void AddSegmentTo(NetworkCheck* check, Segment& segment) {
  TakeIdentifiers uid("uid");
  TakeIdentifiers ends("nodes");
  VisitFields<Segment>(uid, segment, Role::kCheckpoint);
  VisitFields<Segment>(ends, segment, Role::kCheckpoint);
  check->AddSegment(uid.at(0), ends.at(0), ends.at(1));
}

}  // namespace detail
}  // namespace abmio
