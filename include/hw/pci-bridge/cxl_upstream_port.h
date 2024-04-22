
#ifndef CXL_USP_H
#define CXL_USP_H
#include "hw/pci/pcie.h"
#include "hw/pci/pcie_port.h"
#include "hw/cxl/cxl.h"
#include "include/hw/cxl/cxl_device.h"

typedef struct CXLUpstreamPort {
    /*< private >*/
    PCIEPort parent_obj;

    /*< public >*/
    CXLComponentState cxl_cstate;
    CXLCCI swcci;
    CXLCCI mctpcci;

    MemoryRegion bar;
    CPMUState cpmu;
    MemoryRegion cpmu_registers;

    PCIExpLinkSpeed speed;
    PCIExpLinkWidth width;
    bool flitmode;

    DOECap doe_cdat;
    uint64_t sn;

    /* physical ports information */
    struct {
        uint8_t num_ports;
        uint8_t active_port_bitmask[CXL_MAX_PHY_PORTS / BITS_PER_BYTE];
        CXLPhyPortInfo pport_info[CXL_MAX_PHY_PORTS];
        CXLPhyPortPerst perst[CXL_MAX_PHY_PORTS];
    } pports;
} CXLUpstreamPort;

#endif /* CXL_SUP_H */
