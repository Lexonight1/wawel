"""Broken versions of how the MIPS board's disks are found.

Run it: python3 tests/broken_versions.py tests/broken_versions/mips_storage.py"""
TARGET = "test-mips-storage"
STORAGE = 'adapters/arch/mips_common/storage.c'
BROKEN = [
    (STORAGE, 'a bridge is passed over', 'class >> 8 == 0x0604', 'class >> 8 == 0x0605'),
    (STORAGE, 'a USB controller is passed over', 'class >> 8 == 0x0C03', 'class >> 8 == 0x0C04'),
    (STORAGE, 'a USB controller of a later kind is passed over', 'class >> 8 == 0x0C03', 'class == 0x0C0300'),
    (STORAGE, 'every storage controller but IDE is passed over', 'class >> 16 == 0x01', 'class >> 8 == 0x0101'),
    (STORAGE, 'a second IDE controller is taken for the first', '!ide && class >> 8 == 0x0101', 'class >> 8 == 0x0101'),
    (STORAGE, 'any storage controller is taken for IDE', '!ide && class >> 8 == 0x0101 && ', '!ide && '),
    (STORAGE, 'an IDE controller at other ports is taken', ' && !(class & 0x05)', ''),
    (STORAGE, 'one whose second channel is at other ports is taken', '!(class & 0x05)', '!(class & 0x01)'),
    (STORAGE, 'a controller that does not turn on is taken', 'return pci_read(device, function, PCI_COMMAND) & PCI_COMMAND_PORTS;', 'return true;'),
    (STORAGE, 'the controller is not told to answer', ' & 0xFFFFU) | PCI_COMMAND_PORTS);', ' & 0xFFFFU));'),
    (STORAGE, 'its channels are not turned on', ' | IDE_TIMING_DECODE);', ');'),
    (STORAGE, 'only one of its channels is', '0x80008000U', '0x00008000U'),
    (STORAGE, 'its status is cleared on the way', '(pci_read(device, function, PCI_COMMAND) & 0xFFFFU)', '(pci_read(device, function, PCI_COMMAND))'),
    (STORAGE, 'the last device is not looked at', 'device < 32', 'device < 31'),
    (STORAGE, 'the last function is not looked at', 'function < 8', 'function < 7'),
    (STORAGE, 'the search ends at the first empty place', '== 0xFFFFU) continue;', '== 0xFFFFU) break;'),
    (STORAGE, 'the disks are looked for without a controller', '    if (ide) ata_pio_probe_candidates();', '    ata_pio_probe_candidates();\n    if (ide) return;'),
    (STORAGE, 'nothing is reported', '    block_report_uninspectable();\n', ''),
]
