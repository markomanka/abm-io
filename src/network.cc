// SPDX-License-Identifier: Apache-2.0
#include "abmio/network.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace abmio {

std::string NetworkNodeSpace(const std::string& name) {
  return "structures/" + name + "/nodes";
}

std::string NetworkSegmentSpace(const std::string& name) {
  return "structures/" + name + "/segments";
}

void NetworkCheck::Reserve(uint64_t nodes, uint64_t segments) {
  nodes_.reserve(nodes);
  segments_.reserve(segments);
  ends_.reserve(segments);
}

void NetworkCheck::AddNode(AgentId uid) {
  nodes_.push_back({uid, nodes_.size()});
}

void NetworkCheck::AddSegment(AgentId uid, AgentId end0, AgentId end1) {
  segments_.push_back({uid, segments_.size()});
  ends_.push_back({{end0, end1}});
}

Status NetworkCheck::Finish(AgentId next_node, AgentId next_segment,
                            std::string* problem) {
  // Sorted by identifier, then row: zeros come first, repeats are adjacent.
  std::sort(nodes_.begin(), nodes_.end());
  std::sort(segments_.begin(), segments_.end());
  std::string p;
  auto identifiers = [&p](const std::vector<Row>& rows, const char* kind) {
    uint64_t first = UINT64_MAX;  // the earliest row with a problem
    for (std::size_t i = 0; i < rows.size(); ++i) {
      const bool zero = rows[i].uid == kNoAgent;
      const bool again = i > 0 && rows[i].uid == rows[i - 1].uid;
      if ((zero || again) && rows[i].row < first) {
        first = rows[i].row;
        p = std::string(kind) + " " + std::to_string(rows[i].row) +
            (zero ? " has identifier 0"
                  : " repeats identifier " + std::to_string(rows[i].uid));
      }
    }
  };
  identifiers(nodes_, "node");
  if (p.empty()) {
    identifiers(segments_, "segment");
  }
  if (p.empty()) {
    // segments_ is sorted; its rows index ends_.
    std::vector<AgentId> uid_of(ends_.size());
    for (const Row& r : segments_) {
      uid_of[r.row] = r.uid;
    }
    auto known = [this](AgentId id) {
      auto it = std::lower_bound(nodes_.begin(), nodes_.end(), Row{id, 0});
      return it != nodes_.end() && it->uid == id;
    };
    auto which = [&uid_of](uint64_t row) {
      return "segment " + std::to_string(row) + " (identifier " +
             std::to_string(uid_of[row]) + ")";
    };
    for (uint64_t row = 0; row < ends_.size() && p.empty(); ++row) {
      for (AgentId end : ends_[row].end) {
        if (p.empty() && (end == kNoAgent || !known(end))) {
          p = which(row) + " ends at " + std::to_string(end) +
              ", which is no node of the network";
        }
      }
      if (p.empty() && ends_[row].end[0] == ends_[row].end[1]) {
        p = which(row) + " has both ends at node " +
            std::to_string(ends_[row].end[0]);
      }
    }
  }
  const AgentId largest_node = nodes_.empty() ? 0 : nodes_.back().uid;
  const AgentId largest_segment = segments_.empty() ? 0 : segments_.back().uid;
  if (p.empty() && next_node == kNoAgent) {
    p = "no next identifier is recorded for its nodes";
  } else if (p.empty() && next_segment == kNoAgent) {
    p = "no next identifier is recorded for its segments";
  } else if (p.empty() && next_node <= largest_node) {
    p = "the next node identifier, " + std::to_string(next_node) +
        ", is not beyond node " + std::to_string(largest_node);
  } else if (p.empty() && next_segment <= largest_segment) {
    p = "the next segment identifier, " + std::to_string(next_segment) +
        ", is not beyond segment " + std::to_string(largest_segment);
  }
  if (p.empty()) {
    return Status::kOk;
  }
  if (problem != nullptr) {
    *problem = p;
  }
  return Status::kCorrupt;
}

namespace {

bool HasIdentifiers(const std::vector<FieldDescription>& columns,
                    const char* name, uint32_t count) {
  for (const FieldDescription& f : columns) {
    if (f.name == name) {
      return (f.kind == Kind::kScalar || f.kind == Kind::kArray) &&
             f.element == ElementType::kAgentId && f.count == count;
    }
  }
  return false;
}

}  // namespace

Status CheckNetworkTypes(const std::vector<FieldDescription>& node_columns,
                         const std::vector<FieldDescription>& segment_columns,
                         std::string* problem) {
  std::string p;
  if (!HasIdentifiers(node_columns, "uid", 1)) {
    p = "its node type has no field uid holding one agent identifier";
  } else if (!HasIdentifiers(segment_columns, "uid", 1)) {
    p = "its segment type has no field uid holding one agent identifier";
  } else if (!HasIdentifiers(segment_columns, "nodes", 2)) {
    p = "its segment type has no field nodes holding two agent identifiers";
  }
  if (p.empty()) {
    return Status::kOk;
  }
  if (problem != nullptr) {
    *problem = p;
  }
  return Status::kBadSchema;
}

}  // namespace abmio
