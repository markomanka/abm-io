// SPDX-License-Identifier: Apache-2.0
// Links abm-io as an installed package and calls into it: the codec, which
// needs LZ4, and, where the package was built with HDF5, the LZ4 filter's
// registration, which needs HDF5. Exits 0 only if both work.
#include <cstdio>
#include <vector>
#include "abmio/codec.h"
#include "abmio/status.h"
#ifdef CONSUMER_HDF5
#include "abmio/h5lz4.h"
#endif

int main() {
  std::vector<char> data(4096);
  for (std::size_t i = 0; i < data.size(); ++i) {
    data[i] = static_cast<char>(i % 7);
  }
  const std::vector<char> frame =
      abmio::EncodeDelta(data.data(), data.size(), nullptr, true);
  std::vector<char> back;
  if (abmio::DecodeDelta(frame.data(), frame.size(), nullptr, 0, back) !=
          abmio::Status::kOk ||
      back != data) {
    std::fprintf(stderr, "codec round trip failed\n");
    return 1;
  }
#ifdef CONSUMER_HDF5
  if (!abmio::RegisterLz4Filter() || !abmio::Lz4FilterAvailable()) {
    std::fprintf(stderr, "LZ4 filter not registered with HDF5\n");
    return 1;
  }
#endif
  std::printf("abm-io found and working\n");
  return 0;
}
