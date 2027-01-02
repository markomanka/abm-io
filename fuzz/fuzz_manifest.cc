// SPDX-License-Identifier: Apache-2.0
// The parsers of a store's small files on arbitrary bytes: they must refuse or
// accept without reading out of bounds, and whatever they accept must come
// back the same through the writer and the parser again.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "abmio/manifest.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const char* text = reinterpret_cast<const char*>(data);
  abmio::Manifest m;
  if (abmio::ParseManifest(text, size, &m, nullptr) == abmio::Status::kOk) {
    const std::string again = abmio::ToJson(m);
    abmio::Manifest back;
    if (abmio::ParseManifest(again.data(), again.size(), &back, nullptr) !=
            abmio::Status::kOk ||
        !(back == m)) {
      std::abort();
    }
  }
  abmio::Pointer pointer;
  if (abmio::ParsePointer(text, size, &pointer, nullptr) ==
      abmio::Status::kOk) {
    const std::string again = abmio::ToJson(pointer);
    abmio::Pointer back;
    if (abmio::ParsePointer(again.data(), again.size(), &back, nullptr) !=
            abmio::Status::kOk ||
        !(back == pointer)) {
      std::abort();
    }
  }
  abmio::Newest newest;
  if (abmio::ParseNewest(text, size, &newest, nullptr) == abmio::Status::kOk) {
    const std::string again = abmio::ToJson(newest);
    abmio::Newest back;
    if (abmio::ParseNewest(again.data(), again.size(), &back, nullptr) !=
            abmio::Status::kOk ||
        !(back == newest)) {
      std::abort();
    }
  }
  return 0;
}
