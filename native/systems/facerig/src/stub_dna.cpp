// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
// There is no .dna reader: the owner decided (2026-12-11) that AGES ships the
// evaluation code only. dna_cook therefore refuses every file.
#include "internal.hpp"

ages_result ages_facerig_epic_dna_parse(const ages_host_api*, const void*, uint64_t,
                                        const ages_facerig_dna_options*, ages_facerig_epic_parsed*)
{
    return AGES_ERR_UNSUPPORTED;
}

void ages_facerig_epic_dna_free(const ages_host_api*, ages_facerig_epic_parsed*) {}
