#include "arch_init.h"
#include "console.h"
#include "inbound/first_task.h"
#include "pc/pc_devices.h"
#include "user/drivers/init_task.h"
#ifdef EXO_AHCI_PROBE_TEST
#include "sched/sched.h"
#include "user/drivers/ahci_probe.h"
#endif
#ifdef EXO_AHCI_MSI_TEST
#include "ahci_dma.h"
#endif

/* A PC boots with one task, init, which is handed the machine; its disk capability names
 * the ATA ports. Two test builds start something more. */
const char *arch_boot_tasks_start(void) {
#ifdef EXO_AHCI_MSI_TEST
    if (!ahci_msi_test_start()) kprint("[AHCI MSI TEST] Could not start.\n");
#endif

    const char *error = exo_first_task_start(init_task, PC_ATA_PRIMARY_PORTS);
    if (error) return error;

#ifdef EXO_AHCI_PROBE_TEST
    exo_task_t probe_tid = sched_create_user_task("ahci_probe", ahci_probe_task, 0);
    cap_id_t pci_cap = exo_cap_mint(0, CAP_PCI_CONFIG, 0, CAP_RIGHT_READ | CAP_RIGHT_GRANT);
    if (!probe_tid || sched_slice_take(probe_tid) == EXO_INVALID_CAP ||
        !exo_delegate_cap(probe_tid, pci_cap, CAP_RIGHT_READ))
        return "[AHCI PROBE] ERROR: Could not delegate PCI authority.\n";
#endif
    return 0;
}
