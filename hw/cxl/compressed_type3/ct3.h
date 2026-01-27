/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Copyright (c) 2026 Meta Technologies Inc.
 *
 * CXL Compressed Type3 Memory Device
 */

#ifndef CXL_COMPRESSED_CT3_H
#define CXL_COMPRESSED_CT3_H

#include "hw/cxl/cxl_device.h"

/*
 * MSI-X vectors for the compressed type3 device.
 *
 * The parent CXL type3 device allocates vectors for indices 0-11.
 * We extend with two additional vectors for watermark notifications:
 * one for the low threshold crossing and one for the high threshold.
 * Watermark interrupts are injected externally via QMP commands.
 */
enum CXL_CT3_MSIX {
    CXL_CT3_MSIX_LTHRESH   = 12,  /* low threshold crossed */
    CXL_CT3_MSIX_HTHRESH   = 13,  /* high threshold crossed */
    CXL_CT3_MSIX_VECTOR_NR = 14,
};

typedef struct CXLCT3State {
    /* Private - must be first field for QOM */
    CXLType3Dev ct3d;

    /* Properties */
    uint32_t ct3_ratio;

    /* Cached size of volatile memory */
    uint64_t vmem_size;
} CXLCT3State;

typedef struct CXLCT3Class {
    /* Private */
    CXLType3Class parent_class;
} CXLCT3Class;

#endif /* CXL_COMPRESSED_CT3_H */
