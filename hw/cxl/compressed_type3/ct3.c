/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Copyright (c) 2026 Meta Technologies Inc.
 *
 * CXL Compressed Type3 Memory Device
 *
 * Extends the base CXL type3 device with simulated memory compression.
 * Overrides the standard media operations handler to perform synchronous
 * zeroing (avoiding multi-second background delays), and provides QMP
 * commands to inject watermark interrupts for driver testing.
 */

#include "qemu/osdep.h"
#include "hw/core/qdev-properties.h"
#include "migration/vmstate.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-cxl.h"
#include "hw/cxl/cxl.h"
#include "hw/cxl/cxl_mailbox.h"
#include "hw/cxl/cxl_device.h"
#include "hw/pci/pcie.h"
#include "hw/pci/pcie_port.h"
#include "hw/pci/msix.h"
#include "system/hostmem.h"
#include "ct3.h"

#define TYPE_CXL_CT3 "cxl-ct3"
OBJECT_DECLARE_TYPE(CXLCT3State, CXLCT3Class, CXL_CT3)

/*
 * Synchronous Media Operations handler.
 *
 * Overrides the base CXL type3 async media operations handler to perform
 * zeroing synchronously.  This avoids the multi-second background operation
 * delay that the standard handler introduces via get_sanitize_duration().
 *
 * Supported operations:
 *   Class 0 / Subclass 0: Discovery — delegated to base handler
 *   Class 1 / Subclass 0: Sanitize  — synchronous fill with 0xF
 *   Class 1 / Subclass 1: Zero      — synchronous fill with 0x0
 */
static CXLRetCode cmd_ct3_media_operations(const struct cxl_cmd *cmd,
                                           uint8_t *payload_in,
                                           size_t len_in,
                                           uint8_t *payload_out,
                                           size_t *len_out,
                                           CXLCCI *cci)
{
    CXLType3Dev *ct3d = CXL_TYPE3(cci->d);
    MemTxAttrs mem_attrs = {};

    struct QEMU_PACKED {
        uint8_t media_operation_class;
        uint8_t media_operation_subclass;
        uint8_t rsvd[2];
        uint32_t dpa_range_count;
        struct {
            uint64_t starting_dpa;
            uint64_t length;
        } dpa_range_list[];
    } *input = (void *)payload_in;

    uint8_t op_class, op_subclass;
    uint32_t dpa_range_count;
    uint8_t fill_value;
    uint64_t vmr_size;

    if (len_in < sizeof(*input)) {
        return CXL_MBOX_INVALID_PAYLOAD_LENGTH;
    }

    op_class = input->media_operation_class;
    op_subclass = input->media_operation_subclass;
    dpa_range_count = input->dpa_range_count;

    /* Discovery: return unsupported (optional, driver doesn't need it) */
    if (op_class == 0x00 && op_subclass == 0x00) {
        return CXL_MBOX_UNSUPPORTED;
    }

    /* Only handle sanitize class */
    if (op_class != 0x01) {
        return CXL_MBOX_UNSUPPORTED;
    }

    switch (op_subclass) {
    case 0x00: /* Sanitize */
        fill_value = 0xF;
        break;
    case 0x01: /* Zero */
        fill_value = 0x0;
        break;
    default:
        return CXL_MBOX_UNSUPPORTED;
    }

    if (dpa_range_count == 0) {
        *len_out = 0;
        return CXL_MBOX_SUCCESS;
    }

    if (len_in < sizeof(*input) + dpa_range_count * sizeof(input->dpa_range_list[0])) {
        return CXL_MBOX_INVALID_PAYLOAD_LENGTH;
    }

    vmr_size = 0;
    if (ct3d->hostvmem) {
        MemoryRegion *mr = host_memory_backend_get_memory(ct3d->hostvmem);
        vmr_size = memory_region_size(mr);
    }

    for (uint32_t i = 0; i < dpa_range_count; i++) {
        uint64_t dpa = input->dpa_range_list[i].starting_dpa;
        uint64_t length = input->dpa_range_list[i].length;

        if (dpa + length > vmr_size) {
            return CXL_MBOX_INVALID_PA;
        }

        address_space_set(&ct3d->hostvmem_as, dpa, fill_value,
                          length, mem_attrs);
    }

    *len_out = 0;
    return CXL_MBOX_SUCCESS;
}

static const struct cxl_cmd cxl_cmd_set_ct3[256][256] = {
    [SANITIZE][MEDIA_OPERATIONS] = {
        "MEDIA_OPERATIONS", cmd_ct3_media_operations, ~0, 0
    },
};

static const Property cxl_ct3_props[] = {
    DEFINE_PROP_UINT32("ct3-ratio", CXLCT3State, ct3_ratio, ~(0)),
};

static void cxl_ct3_realize(PCIDevice *pci_dev, Error **errp)
{
    ERRP_GUARD();
    CXLCT3State *s = CXL_CT3(pci_dev);
    MemoryRegion *mr;

    /* Compressed device requires volatile memory */
    if (!s->ct3d.hostvmem) {
        error_setg(errp, "CXL CT3 device requires volatile memory backend "
                   "(volatile-memdev property)");
        return;
    }

    /* Let the parent type3 device set up everything (incl. MSI-X) */
    ct3_realize(pci_dev, errp);
    if (*errp) {
        return;
    }

    mr = host_memory_backend_get_memory(s->ct3d.hostvmem);
    s->vmem_size = memory_region_size(mr);
}

static void cxl_ct3_reset(DeviceState *d)
{
    CXLCT3State *s = CXL_CT3(d);

    ct3d_reset(d);
    cxl_add_cci_commands(&s->ct3d.cci, cxl_cmd_set_ct3, 512);
}

static void cxl_ct3_exit(PCIDevice *pci_dev)
{
    ct3_exit(pci_dev);
}

static void cxl_ct3_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    PCIDeviceClass *pc = PCI_DEVICE_CLASS(klass);
    CXLType3Class *cvc = CXL_TYPE3_CLASS(klass);

    pc->realize = cxl_ct3_realize;
    pc->exit = cxl_ct3_exit;
    device_class_set_legacy_reset(dc, cxl_ct3_reset);
    device_class_set_props(dc, cxl_ct3_props);
    cvc->msix_vector_nr = CXL_CT3_MSIX_VECTOR_NR;
}

static const TypeInfo cxl_ct3_info = {
    .name = TYPE_CXL_CT3,
    .parent = TYPE_CXL_TYPE3,
    .class_size = sizeof(struct CXLCT3Class),
    .class_init = cxl_ct3_class_init,
    .instance_size = sizeof(CXLCT3State),
    .interfaces = (InterfaceInfo[]) {
        { INTERFACE_CXL_DEVICE },
        { INTERFACE_PCIE_DEVICE },
        {}
    },
};

static void cxl_ct3_register_types(void)
{
    type_register_static(&cxl_ct3_info);
}

type_init(cxl_ct3_register_types)

/*
 * QMP command handlers for watermark interrupt injection.
 *
 * These allow external test harnesses to simulate the device crossing
 * its memory pressure thresholds, causing the driver to receive
 * separate MSI-X interrupts for low and high threshold events.
 */

void qmp_cxl_inject_ct3_hthresh_watermark(const char *path, Error **errp)
{
    Object *obj = object_resolve_path(path, NULL);
    PCIDevice *pdev;

    if (!obj) {
        error_setg(errp, "Unable to resolve path");
        return;
    }
    if (!object_dynamic_cast(obj, TYPE_CXL_CT3)) {
        error_setg(errp, "Path does not point to a CXL CT3 device");
        return;
    }

    pdev = PCI_DEVICE(obj);

    if (msix_enabled(pdev)) {
        msix_notify(pdev, CXL_CT3_MSIX_HTHRESH);
    } else {
        error_setg(errp, "MSI-X is not enabled on this device");
    }
}

void qmp_cxl_inject_ct3_lthresh_watermark(const char *path, Error **errp)
{
    Object *obj = object_resolve_path(path, NULL);
    PCIDevice *pdev;

    if (!obj) {
        error_setg(errp, "Unable to resolve path");
        return;
    }
    if (!object_dynamic_cast(obj, TYPE_CXL_CT3)) {
        error_setg(errp, "Path does not point to a CXL CT3 device");
        return;
    }

    pdev = PCI_DEVICE(obj);

    if (msix_enabled(pdev)) {
        msix_notify(pdev, CXL_CT3_MSIX_LTHRESH);
    } else {
        error_setg(errp, "MSI-X is not enabled on this device");
    }
}
