// SPDX-License-Identifier: Apache-2.0
// Compiles abm-gen's description of BioDynaMo's classes against the fork's
// headers (scripts/abm-gen-biodynamo.sh): the generated specialisations of
// abmio::TypeTraits name private and protected members, which compiles only if
// the fork befriends them (its core/util/abmio_friend.h). The fork declares
// abmio::TypeTraits itself, so that it need not depend on abm-io; the script
// compiles this file twice, with abm-io's declaration first
// (ABMIO_SCHEMA_FIRST) and with the fork's first, so that a difference
// between the two declarations fails here.
#ifdef ABMIO_SCHEMA_FIRST
#include "abmio/schema.h"
#endif
#include ABMIO_GENERATED_HEADER

int main() { return 0; }
