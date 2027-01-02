# reference — what was looked up, kept for the next time

Everything researched for this project is kept here (since 2026-12-27): the source
itself where it could be fetched, and notes that say what it was read for, with the
passages that mattered quoted and their page given.

* `papers/` holds the fetched files. It is **not in git** (`.gitignore`): the papers are
  their publishers' and authors', and this repository may be published. The table below
  says where each came from, so a missing file can be fetched again.
* One notes file per question, named after the question, in this directory. Notes are in
  git. A note separates three things: what a source says (quoted, with the page), what
  was only seen in a search result or recalled and not read, and what we concluded for
  this kernel.

## Sources

| File in `papers/` | What it is | Fetched from | On |
|---|---|---|---|
| `engler-1995-exokernel-sosp.pdf` | Engler, Kaashoek, O'Toole: *Exokernel: An Operating System Architecture for Application-Level Resource Management*, SOSP 1995 | https://pdos.csail.mit.edu/6.1810/2019/readings/engler95exokernel.pdf | 2026-12-27 |
| `lyons-2018-scheduling-context-capabilities-eurosys.pdf` | Lyons, McLeod, Almatary, Heiser: *Scheduling-Context Capabilities: A Principled, Light-Weight Operating-System Mechanism for Managing Time*, EuroSys 2018 | https://sel4.systems/Research/pdfs/scheduling-context-capabilities.pdf | 2026-12-27 |

| `qemu-9.2.0-docs-system-arm-virt.rst` | QEMU's page on the ARM `virt` machine (its options, and where a guest finds the device tree) | https://gitlab.com/qemu-project/qemu/-/raw/v9.2.0/docs/system/arm/virt.rst | 2026-12-27 |
| `linux-6.6-arm64-booting.rst` | Linux's boot protocol for 64-bit ARM (the state a kernel is entered in, the `Image` header) | https://raw.githubusercontent.com/torvalds/linux/v6.6/Documentation/arch/arm64/booting.rst | 2026-12-27 |
| `consoles/helenos_console.c` | HelenOS's console server (BSD 3-Clause): a picture and an input queue for each console, the switch caught on the key | https://raw.githubusercontent.com/HelenOS/helenos/master/uspace/srv/hid/console/console.c | 2026-12-28 |
| `consoles/minix_console.c` | MINIX 3's console driver: each console in a part of the adapter's memory, switched by the adapter's start address | https://raw.githubusercontent.com/Stichting-MINIX-Research-Foundation/minix/master/minix/drivers/tty/tty/arch/i386/console.c | 2026-12-28 |
| `consoles/linux_vt.c`, `consoles/linux_keyboard.c` | Linux's virtual terminals and the key that switches them (GPL-2.0: read, nothing copied) | https://raw.githubusercontent.com/torvalds/linux/master/drivers/tty/vt/vt.c and `.../keyboard.c` | 2026-12-28 |
| `consoles/fuchsia_virtcon_README.md` | Fuchsia's virtual console, its README (says nothing on switching) | https://fuchsia.googlesource.com/fuchsia/+/refs/heads/main/src/bringup/bin/virtcon/README.md | 2026-12-28 |
| `dma/qemu_options.hx`, `dma/qemu_arm_virt.rst`, `dma/qemu_riscv_iommu.rst`, `dma/qemu_riscv_virt.rst`, `dma/qemu_bypass_iommu.txt` | QEMU 11.1.0's own word on which machine takes which IOMMU and what it covers | https://gitlab.com/qemu-project/qemu/-/raw/v11.1.0/ (`qemu-options.hx`, `docs/system/arm/virt.rst`, `docs/specs/riscv-iommu.rst`, `docs/bypass-iommu.txt`; the RISC-V machine's page from `master`) | 2026-12-29 |
| `dma/qemu_hw_*.c` (ten files) | QEMU 11.1.0's code (GPL-2.0-or-later: read, nothing copied): where a virtio device takes its view of memory from, and where each machine writes `iommu-map` | https://gitlab.com/qemu-project/qemu/-/raw/v11.1.0/hw/ (`virtio/virtio-iommu.c`, `virtio-iommu-pci.c`, `virtio-mmio.c`, `virtio-bus.c`, `virtio-pci.c`, `arm/virt.c`, `riscv/virt.c`, `acpi/viot.c`, `i386/pc_q35.c`, `i386/pc_piix.c`) | 2026-12-29 |
| `dma/virtio_v1.3_csd01.html` | VIRTIO 1.3: the IOMMU device (5.13) and VIRTIO_F_ACCESS_PLATFORM (6) | https://docs.oasis-open.org/virtio/virtio/v1.3/csd01/virtio-v1.3-csd01.html | 2026-12-29 |
| `quotas/sel4-manual-latest.pdf` | The seL4 reference manual (the version served on the day): kernel memory from untyped capabilities (2.4), endpoints without a queue (2.2, 2.3) | https://sel4.systems/Info/Docs/seL4-manual-latest.pdf | 2026-12-29 |
| `quotas/shapiro-1999-eros-sosp.pdf` | Shapiro, Smith, Farber: *EROS: a fast capability system*, SOSP 1999 (the space bank, 5.1) | https://www.princeton.edu/~rblee/ELE572Papers/Fall04Readings/Eros.pdf | 2026-12-29 |
| `quotas/genode-25.05-resource-trading.html` | *Genode Foundations* 25.05, "Resource trading": accounts, and clients that pay their servers | https://genode.org/documentation/genode-foundations/25.05/architecture/Resource_trading.html | 2026-12-29 |
| `quotas/genode-release-notes-17.05.html` | Genode's release notes 17.05: "Assignment and trading of capability quota" | https://genode.org/documentation/release-notes/17.05 | 2026-12-29 |
| `quotas/fuchsia-ipc-limits.md` | Fuchsia's page on what Zircon does when a queue of messages is full | https://fuchsia.googlesource.com/fuchsia/+/main/docs/concepts/kernel/ipc_limits.md | 2026-12-29 |
| `driver-restart/herder-2007-dsn-paper.pdf` | Herder, Bos, Gras, Homburg, Tanenbaum: *Failure Resilience for Device Drivers*, DSN 2007 (how a defect is seen, 5.1; backoff before a restart, 5.2; names after a restart, 5.3; recovering a block driver, 6.2, and a character driver, 6.3) | https://minix3.org/docs/jorrit-herder/dsn-dccs07.pdf | 2026-12-29 |
| `driver-restart/herder-2007-dsn-talk.pdf`, `herder-2007-login-roadmap.pdf`, `herder-2006-eurosys-reincarnation.pdf` | The same group's talk and two shorter papers on restarting drivers (fetched, not quoted) | https://minix3.org/docs/jorrit-herder/dsn-dccs07-talk.pdf, https://www.usenix.net/system/files/login/articles/618-herder.pdf, https://minix3.org/docs/jorrit-herder/eurosys-aw06-abstract.pdf | 2026-12-29 |
| `driver-restart/sddf-design.pdf` | Heiser and others: *sDDF Design*, release 0.7: seL4's device driver framework (the threat model, chapter 2; who sees the data, 4.2) | https://trustworthy.systems/projects/drivers/sddf-design.pdf | 2026-12-29 |
| `driver-restart/genode-25.05-init.html`, `genode-20.05-recursive.html` | *Genode Foundations*: the init component's session routing and health monitoring | https://genode.org/documentation/genode-foundations/25.05/system_configuration/The_init_component.html, https://genode.org/documentation/genode-foundations/20.05/architecture/Recursive_system_structure.html | 2026-12-29 |
| `driver-restart/qemu_hw_input_virtio-input.c` | QEMU 11.1.0's virtio input device (GPL-2.0-or-later: read, nothing copied): when it throws an event away (the device not yet started by its driver, or no buffer for the report) | https://gitlab.com/qemu-project/qemu/-/raw/v11.1.0/hw/input/virtio-input.c | 2026-12-29 |
| `driver-restart/qemu_hw_block_virtio-blk.c` | QEMU 11.1.0's virtio block device (GPL-2.0-or-later: read, nothing copied): what it does with its write cache when the flush feature is not taken | https://gitlab.com/qemu-project/qemu/-/raw/v11.1.0/hw/block/virtio-blk.c | 2026-12-29 |
| `syscall-fuzzing/internals.md`, `syscall_descriptions.md` | syzkaller's own documents: an input is a sequence of syscalls; a resource one call returns is passed to a later one | https://raw.githubusercontent.com/google/syzkaller/master/docs/internals.md, .../syscall_descriptions.md | 2026-12-29 |
| `syscall-fuzzing/structure-aware-fuzzing.md` | *Structure-Aware Fuzzing with libFuzzer* (google/fuzzing): why mutation alone stops at the first check, and what to do about it | https://raw.githubusercontent.com/google/fuzzing/master/docs/structure-aware-fuzzing.md | 2026-12-29 |
| `sign-in/linux-6.6-sak.rst` | Linux's secure attention key: a key no program can take, pressed before a password is typed | https://raw.githubusercontent.com/torvalds/linux/v6.6/Documentation/security/sak.rst | 2026-12-29 |
| `sign-in/nist-sp800-63b.html` | NIST SP 800-63B, *Digital Identity Guidelines: Authentication*: how a password's verifier is kept (5.1.1.2) | https://pages.nist.gov/800-63-3/sp800-63b.html | 2026-12-29 |
| `sign-in/rfc8018.txt`, `rfc7914.txt` | RFC 8018 (PBKDF2, 5.2) and RFC 7914 (test vectors for PBKDF2 with HMAC-SHA-256, section 11) | https://www.rfc-editor.org/rfc/rfc8018.txt, https://www.rfc-editor.org/rfc/rfc7914.txt | 2026-12-29 |
| `dma/linux_virtio_mmio.yaml`, `dma/linux_virtio_pci_iommu.yaml` | Linux's device-tree bindings for a virtio device and a virtio IOMMU | https://raw.githubusercontent.com/torvalds/linux/master/Documentation/devicetree/bindings/virtio/ | 2026-12-29 |
| `dma/sel4_faq.html`, `dma/sel4_manual.pdf` | seL4 on DMA: what its proof assumes, and its IOMMU support (manual 17.0.0) | https://sel4.systems/About/FAQ.html, https://sel4.systems/Info/Docs/seL4-manual-latest.pdf | 2026-12-29 |
| `dma/minix_herder_dsn2009.pdf` | Herder, Bos, Gras, Homburg, Tanenbaum: "Fault isolation for device drivers" (DSN 2009): MINIX 3's trusted IOMMU driver | https://www.cs.vu.nl/~ast/Publications/Papers/dsn-2009.pdf | 2026-12-29 |
| `dma/nova_eurosys2010.pdf` | Steinberg and Kauer: "NOVA: a microhypervisor-based secure virtualization architecture" (EuroSys 2010) | https://hypervisor.org/eurosys2010.pdf | 2026-12-29 |
| `dma/genode_device_drivers.html`, `dma/genode_base_nova.html`, `dma/genode_release_23_11.html` | Genode on device drivers and DMA, and where its IOMMU driver lives | https://genode.org/documentation/genode-foundations/26.05/, https://genode.org/documentation/release-notes/23.11 | 2026-12-29 |
| `linux-6.6-uapi-psci.h` | The PSCI function numbers and results, as Linux has them | https://raw.githubusercontent.com/torvalds/linux/v6.6/include/uapi/linux/psci.h | 2026-12-27 |

Read on the web and not kept as a file:

| What | Where | On |
|---|---|---|
| seL4 MCS tutorial (scheduling contexts, `SchedControl`, passive servers, `YieldTo`) | https://docs.sel4.systems/Tutorials/mcs.html | 2026-12-27 |
| FreeBSD's kernel message buffer (`sys/kern/subr_msgbuf.c`, BSD-2-Clause) | https://raw.githubusercontent.com/freebsd/freebsd-src/main/sys/kern/subr_msgbuf.c | 2026-12-27 |
| Linux's printk ring buffer, the overview comment (`kernel/printk/printk_ringbuffer.c`, GPL-2.0: read, nothing copied) | https://raw.githubusercontent.com/torvalds/linux/master/kernel/printk/printk_ringbuffer.c | 2026-12-27 |

Fetched and kept in git, because their own terms allow copying:

| File | What it is | Fetched from | On |
|---|---|---|---|
| `../LICENSE` | The PolyForm Strict License 1.0.0, the terms this project is published under since 2026-12-29. Byte for byte the official text (sha256 `e2361f52ad5be22b937a6e983c824a534c5cffa454b6c34af2f8ce0c2cdf7c1a`); the same 562 words, wrapped differently, as `PolyForm-Strict-1.0.0.md` at tag `1.0.0` of github.com/polyformproject/polyform-licenses. Until that day it was the PolyForm Noncommercial License 1.0.0 (sha256 `ffcca38841adb694b6f380647e15f17c446a4d1656fed51a1e2041d064c94cc8`, https://polyformproject.org/licenses/noncommercial/1.0.0.txt, fetched 2026-12-27). | https://polyformproject.org/licenses/strict/1.0.0.txt | 2026-12-29 |
| `licences/polyform-licence-texts-terms.md` | The terms the PolyForm licence texts themselves are under (`LICENSE.md` of that repository): they may be copied; a changed text must drop the PolyForm name. | https://raw.githubusercontent.com/polyformproject/polyform-licenses/1.0.0/LICENSE.md | 2026-12-27 |

## Notes

| File | Question |
|---|---|
| `cpu-time.md` | How have other kernels handed CPU time to programs as something they hold, and what does a directed yield donate? |
| `licence.md` | Which licence lets anyone use the system for free and makes commercial use something to pay for? |
| `trace.md` | How do other kernels keep a record of what they did (FreeBSD's KTR, Linux's ring buffer, Zircon's ktrace), and why is this one's a single ring under the kernel lock? |
| `console-log.md` | How do other kernels keep their console's text for reading back (FreeBSD's message buffer, Linux's printk ring), and why is this one's a ring of tagged characters written without a lock? |
| `arm64-port.md` | What are the rules of QEMU's 64-bit ARM machine that a port must not guess: entry, other CPUs, interrupts, page tables, the user-access window, randomness? With the probe it was measured by, in `arm64-probe/`. |
| `table-commit.md` | Is writing a new table over the copy that is not live a known design, and what does making it asynchronous rest on? |
| `dma.md` | How is a task that drives a device kept from making the device read or write memory it was never given: what seL4, NOVA, Genode and MINIX 3 do, and which IOMMU the emulator offers on each machine and for which devices? |
| `quotas.md` | How much may one task use up, and who decides: what seL4, EROS, Genode, the exokernel paper and Zircon do about memory, capabilities and a receiver's queue, what this kernel counted before (nothing), and what was built |
| `driver-restart.md` | A disk's driver as a task, and what happens when it dies: who keeps a request (MINIX 3), who sees the data (seL4's driver framework), how a service is named (Genode), what a write is without the flush feature (VIRTIO, QEMU), and what this kernel has |
| `syscall-fuzzing.md` | How is a fuzzer given something as stateful as a kernel's calls (syzkaller: a sequence of calls that pass results on), why mutation alone stops at the first check (libFuzzer's authors), what this kernel's syscall layer needs to run on the host, and what the fuzz target built from that can and cannot find | 2026-12-29 |
| `sign-in.md` | Signing in at the console and telling the kernel's text from a program's: a key no program can take (Linux's SAK), a verifier that is expensive to guess (NIST SP 800-63B, PBKDF2), and what this kernel has |
| `program-limits.md` | What keeps programs small here (image, stack, floating point, files), who loads a program elsewhere, and what a large one costs the capability table and the filesystem's checksum |
| `qemu-mips/*` (QEMU's files, each name the path in its tree with `_` for `/`) | QEMU 11.1.4's Malta board, its devices and its MIPS CPUs (GPL-2.0-or-later: read, nothing copied) | https://raw.githubusercontent.com/qemu/qemu/v11.1.4/ | 2027-01-02 |
| `qemu-mips/linux_*` | Linux's code for the same board and for its processors' start (GPL-2.0: read, nothing copied) | https://raw.githubusercontent.com/torvalds/linux/master/arch/mips/ | 2027-01-02 |
