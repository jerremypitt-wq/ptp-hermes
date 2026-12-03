#pragma once
// readExact is unused in this warm-store harness. The protobuf harness instead
// uses the real nanopb runtime and firmware descriptors.
#include <cstddef>
struct pb_istream_t { void *state; };
