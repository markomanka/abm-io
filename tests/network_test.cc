// SPDX-License-Identifier: Apache-2.0
// Networks in a checkpoint (docs/INTEGRATION.md, "Structures") and the next
// identifiers that keep a restart from issuing an identifier twice: what is
// written comes back exactly, a malformed network is refused on writing and
// on reading with the row named, and a file without next identifiers falls
// back to the rule of 0.4.
#include <gtest/gtest.h>

#include <hdf5.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "abmio/checkpoint.h"
#include "abmio/network.h"
#include "abmio/records.h"

namespace net_test {

struct Node {
  uint64_t uid = 0;
  double position[3] = {0, 0, 0};
};

struct Segment {
  uint64_t uid = 0;
  uint64_t nodes[2] = {0, 0};
  double radius = 0;
};

struct NoEnds {  // a segment type without "nodes"
  uint64_t uid = 0;
  double radius = 0;
};

}  // namespace net_test

namespace abmio {

template <>
struct TypeTraits<net_test::Node> {
  static constexpr const char* kName = "test::Node";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &net_test::Node::uid);
    v(Field("position").Unit("um"), &net_test::Node::position);
  }
};

template <>
struct TypeTraits<net_test::Segment> {
  static constexpr const char* kName = "test::Segment";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &net_test::Segment::uid);
    v(Field("nodes").Reference(), &net_test::Segment::nodes);
    v(Field("radius").Unit("um"), &net_test::Segment::radius);
  }
};

template <>
struct TypeTraits<net_test::NoEnds> {
  static constexpr const char* kName = "test::NoEnds";
  static constexpr uint32_t kVersion = 1;
  using Base = void;
  template <class V>
  static void Visit(V& v) {
    v(Field("uid").Reference(), &net_test::NoEnds::uid);
    v(Field("radius").Unit("um"), &net_test::NoEnds::radius);
  }
};

namespace {

using net_test::Node;
using net_test::Segment;

std::string Path(const std::string& name) {
  return ::testing::TempDir() + "abmio_network_" + name + ".h5";
}

// Four nodes in a square and its two diagonals' worth of history: segment 3
// was cut before the checkpoint, so the largest identifier left is not the
// newest issued.
std::vector<Node> Nodes() {
  return {{10, {0, 0, 0}}, {11, {1, 0, 0}}, {12, {1, 1, 0}}, {13, {0, 1, 0}}};
}
std::vector<Segment> Segments() {
  return {{1, {10, 11}, 0.5}, {2, {11, 12}, 0.5}, {4, {12, 13}, 0.25}};
}

Status Write(const std::string& path, const std::vector<Node>& nodes,
             const std::vector<Segment>& segments, AgentId next_node,
             AgentId next_segment, std::string* why) {
  CheckpointWriter writer;
  Status s = writer.Open(path, CheckpointOptions(), why);
  std::vector<Node> n = nodes;
  std::vector<Segment> g = segments;
  if (s == Status::kOk) {
    s = writer.WriteNetwork<Node, Segment>(
        "matrix", n.size(), [&n](uint64_t i) -> Node& { return n[i]; },
        g.size(), [&g](uint64_t i) -> Segment& { return g[i]; }, next_node,
        next_segment, why);
  }
  if (s == Status::kOk) {
    s = writer.SetNextIdentifier(kAgentSpace, 1001, why);
  }
  if (s == Status::kOk) {
    s = writer.Close(why);
  }
  return s;
}

Status Read(const std::string& path, std::vector<Node>* nodes,
            std::vector<Segment>* segments, std::string* why) {
  CheckpointReader reader;
  Status s = reader.Open(path, CheckpointOptions(), why);
  uint64_t n = 0, g = 0;
  if (s == Status::kOk) {
    s = reader.NetworkRows<Node, Segment>("matrix", &n, &g, why);
  }
  if (s == Status::kOk) {
    nodes->resize(n);
    segments->resize(g);
    s = reader.ReadNetwork<Node, Segment>(
        "matrix", n, [nodes](uint64_t i) -> Node& { return (*nodes)[i]; }, g,
        [segments](uint64_t i) -> Segment& { return (*segments)[i]; }, why);
  }
  return s;
}

TEST(NetworkCheck, AcceptsAWellFormedNetwork) {
  NetworkCheck check;
  check.AddNode(1);
  check.AddNode(2);
  check.AddSegment(7, 1, 2);
  std::string problem;
  EXPECT_EQ(check.Finish(3, 8, &problem), Status::kOk) << problem;
}

TEST(NetworkCheck, NamesTheFirstProblem) {
  struct Case {
    std::vector<AgentId> nodes;
    std::vector<std::vector<AgentId>> segments;
    AgentId next_node, next_segment;
    const char* expected;
  };
  const std::vector<Case> cases = {
      {{1, 0}, {}, 5, 5, "node 1 has identifier 0"},
      {{1, 2, 1}, {}, 5, 5, "node 2 repeats identifier 1"},
      {{1, 2}, {{0, 1, 2}}, 5, 5, "segment 0 has identifier 0"},
      {{1, 2}, {{3, 1, 2}, {3, 2, 1}}, 5, 5, "segment 1 repeats identifier 3"},
      {{1, 2}, {{3, 1, 9}}, 5, 5, "ends at 9, which is no node"},
      {{1, 2}, {{3, 2, 2}}, 5, 5, "has both ends at node 2"},
      {{1, 2}, {{3, 1, 2}}, 0, 5, "no next identifier is recorded for its n"},
      {{1, 2}, {{3, 1, 2}}, 2, 5, "next node identifier, 2, is not beyond"},
      {{1, 2}, {{3, 1, 2}}, 3, 3, "next segment identifier, 3, is not"},
  };
  for (const Case& c : cases) {
    NetworkCheck check;
    for (AgentId n : c.nodes) {
      check.AddNode(n);
    }
    for (const auto& g : c.segments) {
      check.AddSegment(g[0], g[1], g[2]);
    }
    std::string problem;
    EXPECT_EQ(check.Finish(c.next_node, c.next_segment, &problem),
              Status::kCorrupt)
        << c.expected;
    EXPECT_NE(problem.find(c.expected), std::string::npos)
        << problem << " / " << c.expected;
  }
}

TEST(Network, ComesBackExactlyWithItsNextIdentifiers) {
  const std::string path = Path("round_trip");
  std::string why;
  ASSERT_EQ(Write(path, Nodes(), Segments(), 14, 5, &why), Status::kOk) << why;
  std::vector<Node> nodes;
  std::vector<Segment> segments;
  ASSERT_EQ(Read(path, &nodes, &segments, &why), Status::kOk) << why;
  ASSERT_EQ(nodes.size(), 4u);
  ASSERT_EQ(segments.size(), 3u);
  for (size_t i = 0; i < nodes.size(); ++i) {
    EXPECT_EQ(nodes[i].uid, Nodes()[i].uid);
    EXPECT_EQ(nodes[i].position[1], Nodes()[i].position[1]);
  }
  for (size_t i = 0; i < segments.size(); ++i) {
    EXPECT_EQ(segments[i].uid, Segments()[i].uid);
    EXPECT_EQ(segments[i].nodes[0], Segments()[i].nodes[0]);
    EXPECT_EQ(segments[i].nodes[1], Segments()[i].nodes[1]);
  }
  CheckpointReader reader;
  ASSERT_EQ(reader.Open(path, CheckpointOptions(), &why), Status::kOk) << why;
  AgentId next = 0;
  ASSERT_EQ(reader.NextIdentifier(NetworkSegmentSpace("matrix"), &next, &why),
            Status::kOk);
  EXPECT_EQ(next, 5u);  // not 4 + 1: segment 4 was the newest kept, 5 is next
  ASSERT_EQ(reader.NextIdentifier(kAgentSpace, &next, &why), Status::kOk);
  EXPECT_EQ(next, 1001u);
  ASSERT_EQ(reader.NextIdentifier("nothing", &next, &why), Status::kOk);
  EXPECT_EQ(next, 0u);
}

TEST(Network, AMalformedNetworkIsNeverWritten) {
  const std::string path = Path("malformed_write");
  std::string why;
  std::vector<Segment> dangling = Segments();
  dangling[1].nodes[1] = 99;
  EXPECT_EQ(Write(path, Nodes(), dangling, 14, 5, &why), Status::kBadSchema);
  EXPECT_NE(why.find("segment 1 (identifier 2) ends at 99"), std::string::npos)
      << why;
  EXPECT_EQ(Write(path, Nodes(), Segments(), 14, 4, &why), Status::kBadSchema);
  EXPECT_NE(why.find("not beyond segment 4"), std::string::npos) << why;

  CheckpointWriter writer;
  ASSERT_EQ(writer.Open(path, CheckpointOptions(), &why), Status::kOk);
  std::vector<Node> n = Nodes();
  std::vector<net_test::NoEnds> g(1);
  EXPECT_EQ(
      (writer.WriteNetwork<Node, net_test::NoEnds>(
          "matrix", n.size(), [&n](uint64_t i) -> Node& { return n[i]; },
          g.size(), [&g](uint64_t i) -> net_test::NoEnds& { return g[i]; }, 14,
          5, &why)),
      Status::kBadSchema);
  EXPECT_NE(why.find("no field nodes"), std::string::npos) << why;
  EXPECT_EQ((writer.WriteNetwork<Node, Segment>(
                "a/b", 0, [&n](uint64_t i) -> Node& { return n[i]; }, 0,
                [](uint64_t) -> Segment& {
                  static Segment s;
                  return s;
                },
                1, 1, &why)),
            Status::kBadSchema);
  EXPECT_EQ(writer.SetNextIdentifier(kAgentSpace, 0, &why), Status::kBadSchema);
  EXPECT_EQ(writer.SetNextIdentifier(kAgentSpace, 7, &why), Status::kOk);
  EXPECT_EQ(writer.SetNextIdentifier(kAgentSpace, 8, &why), Status::kBadSchema);
}

// A file changed after writing, as a tool outside abm-io could change it.
TEST(Network, AMalformedNetworkIsRefusedOnReading) {
  const std::string path = Path("malformed_read");
  std::string why;
  ASSERT_EQ(Write(path, Nodes(), Segments(), 14, 5, &why), Status::kOk) << why;
  {
    hid_t file = H5Fopen(path.c_str(), H5F_ACC_RDWR, H5P_DEFAULT);
    ASSERT_GE(file, 0);
    hid_t set = H5Dopen2(file, "structures/matrix/segments/nodes", H5P_DEFAULT);
    ASSERT_GE(set, 0);
    const uint64_t ends[6] = {10, 11, 11, 77, 12, 13};
    ASSERT_GE(
        H5Dwrite(set, H5T_NATIVE_UINT64, H5S_ALL, H5S_ALL, H5P_DEFAULT, ends),
        0);
    H5Dclose(set);
    H5Fclose(file);
  }
  std::vector<Node> nodes;
  std::vector<Segment> segments;
  EXPECT_EQ(Read(path, &nodes, &segments, &why), Status::kCorrupt);
  EXPECT_NE(why.find("the network matrix is malformed: segment 1"),
            std::string::npos)
      << why;

  CheckpointReader reader;
  ASSERT_EQ(reader.Open(path, CheckpointOptions(), &why), Status::kOk);
  uint64_t n = 0, g = 0;
  EXPECT_EQ((reader.NetworkRows<Node, Segment>("vessels", &n, &g, &why)),
            Status::kBadSchema);
  EXPECT_NE(why.find("no structure vessels"), std::string::npos) << why;
}

TEST(NextIdentifiers, AFileWithoutThemFallsBackToTheRuleOf04) {
  const std::string path = Path("no_identifiers");
  std::string why;
  {
    CheckpointWriter writer;
    ASSERT_EQ(writer.Open(path, CheckpointOptions(), &why), Status::kOk);
    std::vector<Node> agents = {{3, {0, 0, 0}}, {8, {0, 0, 0}}};
    ASSERT_EQ(writer.WriteTable<Node>(
                  "agents/test::Node", agents.size(),
                  [&agents](uint64_t i) -> Node& { return agents[i]; }, &why),
              Status::kOk)
        << why;
    ASSERT_EQ(writer.Close(&why), Status::kOk) << why;
  }
  CheckpointReader reader;
  ASSERT_EQ(reader.Open(path, CheckpointOptions(), &why), Status::kOk);
  AgentId recorded = 99;
  ASSERT_EQ(reader.NextIdentifier(kAgentSpace, &recorded, &why), Status::kOk);
  EXPECT_EQ(recorded, kNoAgent);
  EXPECT_EQ(FirstAfterRestart(recorded, 8), 9u);
  EXPECT_EQ(FirstAfterRestart(12, 8), 12u);

  // Two processes each record their allocator's Peek(); a restart on three
  // takes the larger, and issues nothing either had issued.
  AgentIdAllocator a(0, 2, 1), b(1, 2, 1);
  std::vector<AgentId> issued;
  for (int i = 0; i < 5; ++i) {
    issued.push_back(a.Next());
  }
  issued.push_back(b.Next());
  const AgentId first = FirstAfterRestart(std::max(a.Peek(), b.Peek()), 0);
  for (uint32_t r = 0; r < 3; ++r) {
    AgentIdAllocator c(r, 3, first);
    for (int i = 0; i < 10; ++i) {
      const AgentId id = c.Next();
      EXPECT_EQ(std::count(issued.begin(), issued.end(), id), 0) << id;
    }
  }
}

}  // namespace
}  // namespace abmio
