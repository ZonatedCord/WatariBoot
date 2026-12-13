<!-- SPDX-License-Identifier: MIT -->
# DESIGN-IN-THE-SMALL: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Marking: **[verified: source]** / **[hypothesis]**. Register facts come from `re/usb-route.md` (`usb-route`) and `re/m3b-usb-display-windows.md` (`m3b-usb`); xHCI register positions come from the xHCI specification (public, not re-read today: [hypothesis] until the implementer reads the spec section named in the table). **No register sequence is copied from Linux, Asahi, m1n1 >= 2.0, KVM or NTASP**: the implementer writes from the facts below, the public DWC3 documentation and the xHCI specification (only facts and ordering, ADR-0007), and cites the fact, not the code.
- These are interface sketches for review, not implementation. Types follow EDK2 (`UINT32`, `EFI_STATUS`).

## 1. Conventions

**Naming.** EDK2 modules and library functions: `Watari<Module><Verb>` (`WatariDartProbe`). Protocol GUIDs: `gWatari<Thing>ProtocolGuid`. Layer (C11, freestanding): `usb_windows_<verb>`, constants `WEL2_USB_*`. Host tool: `snake_case`. Register-offset constants: `<BLOCK>_<REG>` (`DART_CONFIG`, `DWC3_GCTL`, `XHCI_USBSTS`) in one header `WatariUsbRegs.h`, each with a source tag in a comment. Panel/result lines: `USB: <module> <step> <ok|FAIL reason> [k=v ...]`, at most 80 characters (a photo of the panel is the evidence).

**Errors.** DXE functions return `EFI_STATUS` from a closed set:

| Status | Meaning in this subsystem | Panel string |
|---|---|---|
| `EFI_SUCCESS` | step done and read back | `ok` |
| `EFI_NOT_FOUND` | no `/watari-usb` node, or a window missing | `no-node` |
| `EFI_UNSUPPORTED` | the hardware lacks a needed feature (no bypass in PARAMS2, wrong GSNPSID family) | `unsupported` |
| `EFI_ACCESS_DENIED` | DART locked (CONFIG bit 15) or a stage-2 write fault was reported | `locked` / `denied` |
| `EFI_NOT_READY` | a prerequisite step did not run (no route protocol in mode `dma`) | `not-ready` |
| `EFI_TIMEOUT` | a read-back did not reach its value in the allowed time | `timeout <reg>` |
| `EFI_DEVICE_ERROR` | an unexpected register value, an error flag (DART `ERROR` bit 31) | `devfault <reg>=<val>` |
| `EFI_INVALID_PARAMETER` | a caller bug (null table, alignment) | `badparam` |

No function loops forever, retries more than once, or calls `ASSERT` on a hardware value (an `ASSERT` in a runtime driver is a silent no-op [verified: R: `edk2-apple/WatariM1Pkg/README.md` hypercall console section]; hardware values are checked with `if`). Errors are printed once by the function that detects them.

**Mode** (shared by the layer and EDK2): `0 off, 1 probe (reads), 2 host (DWC3 writes, no DMA), 3 dma (DART bypass writes, xHCI may run)`. A function that writes checks the mode first and returns `EFI_ACCESS_DENIED` if it is too low (a second check behind the stage-2 permission).

## 2. Layer interface (`el2/boot/usb_windows.c`)

```c
enum wel2_usb_mode { WEL2_USB_OFF, WEL2_USB_PROBE, WEL2_USB_HOST, WEL2_USB_DMA };

/* Parse "wel2.usb=off|probe|host|dma" and "wel2.usb.ctl=0|1". Unknown value -> fatal_msg (never guess). */
enum wel2_usb_mode usb_windows_parse(const char *cmdline, unsigned *ctl_out);

/* Map every window of the mode into guest stage 2.  Pre: s2 initialised; mode != OFF.
 * Post: each window is Device-nGnRnE, 16 KB aligned, S2AP per the table of ARCHITECTURE 4.
 * Returns 0, or a negative WEL2_E_* (alignment, overlap with guest RAM, table full). */
int usb_windows_map(struct s2 *s2, enum wel2_usb_mode mode, unsigned ctl);

/* Fill the USB part of the guest-FDT input.  The guest FDT is built whole by guest_fdt_build() from
 * struct wel2_gfdt_in [verified: per the review, el2/include/wel2_fdt_build.h:100-102 and
 * el2/vgic/fdt_build.c:359,392]; the USB node is a new member `usb` of that struct, and a member with
 * size 0 (mode off) yields a byte-identical blob (the precedent of the ramdisk and pmlog members).
 * Post: reg list (absolute PA + length from the table), watari,mode, watari,ctl, watari,gsiv = <809>,
 * watari,dma-type, watari,route = "bypass", watari,powered = <mask>.  Returns 0 or a negative WEL2_E_*. */
int usb_windows_gfdt_fill(struct wel2_gfdt_usb *out, enum wel2_usb_mode mode, unsigned ctl, unsigned powered_mask);
```
Errors: a mapping failure is **fatal at boot** with a named message (`wel2.usb: window dwc3 not 16 KB aligned`); the layer never continues with a half-mapped USB. Mode `off` never calls the other functions and leaves the stage-2 tables byte-equal.

Example (loader command line): `wel2.usb=probe wel2.usb.ctl=0`. For `host` the command line also carries `wel2.usb.gate=G2` and the loader is called with `--gate G2` (for `dma`: `G3`). The loader scans the whole boot-argument string, raw `--args` included, and exits before sending anything if a write mode lacks its flag; `usb_windows_parse` is fatal if `host|dma` lacks the matching `wel2.usb.gate=` token. Both checks guard against accidents; the mode is the gate.

## 3. EDK2 interfaces

### 3.1 `WatariUsbPlatformLib`
```c
typedef struct {
  UINT32 (*Read32)  (IN UINTN Address);
  VOID   (*Write32) (IN UINTN Address, IN UINT32 Value);
  VOID   (*DelayUs) (IN UINTN Microseconds);
} WATARI_MMIO_OPS;

typedef struct {
  UINT32 Mode;            /* 0..3 as above */
  UINT32 Ctl;             /* 0 or 1 */
  UINT64 Dwc3Base;        UINT32 Dwc3Len;
  UINT64 DartBase[2];     /* stream 0 and stream 1 */
  UINT32 Gsiv;            /* 809, from watari,gsiv */
  UINT32 PoweredMask;     /* bit per window, from watari,powered; a clear bit = the DXE must not read it */
  BOOLEAN DmaCoherent;
  BOOLEAN RouteIsLayer;
} WATARI_USB_NODE;

EFI_STATUS WatariUsbGetNode (OUT WATARI_USB_NODE *Node);   /* EFI_NOT_FOUND if the node is absent */
CONST WATARI_MMIO_OPS *WatariUsbRealOps (VOID);            /* volatile MMIO with a DSB after each write */
```
Pre: FDT client available. Post: `Node` filled only on `EFI_SUCCESS`. `WatariUsbRealOps` never returns NULL.

### 3.2 `WatariDartDxe`
```c
typedef struct {
  UINT32 Params1, Params2, Config, StreamsEnable, Error;
  UINT32 Tcr[2];          /* TCR of the two streams this controller uses (stream id 0 and 1) */
  UINT32 Ttbr0[2];        /* TTBR(sid,0) of the same two streams */
} WATARI_DART_SNAPSHOT;   /* one per DART instance; two instances per controller */

typedef enum {
  DartVerdictAlreadyBypass,    /* both TCR bypass bits already set, translate bit 7 clear */
  DartVerdictCanSetBypass,     /* unlocked, bypass supported, no error pending */
  DartVerdictLockedTranslating,/* CONFIG bit 15 set and not in bypass: no write is allowed */
  DartVerdictNoBypassSupport,  /* PARAMS2 bit 0 = 0 */
  DartVerdictErrorPending,     /* ERROR bit 31 set: report, do not write */
  DartVerdictNoEnabledStream,  /* unlocked and able, but neither stream 0 nor 1 is set in STREAMS_ENABLE: a write limited to enabled streams changes nothing; list enabled streams above 1 in the detail */
  DartVerdictRouteIsLayer      /* node says route = layer: this driver writes nothing */
} WATARI_DART_VERDICT;

/* Read-only.  Pre: mode >= probe.  Post: snapshot of one instance; no register written. */
EFI_STATUS WatariDartProbe (IN CONST WATARI_MMIO_OPS *Io, IN UINT64 Base, OUT WATARI_DART_SNAPSHOT *Snap);

/* Pure function, no I/O: decision for the two snapshots of one controller. */
WATARI_DART_VERDICT WatariDartDecide (IN CONST WATARI_DART_SNAPSHOT Snap[2], IN BOOLEAN RouteIsLayer);

/* Writes only the TCR bypass bits (DART_TCR_BYPASS_DART bit 8, DART_TCR_BYPASS_DAPF bit 12) of the enabled
 * streams, then reads back and issues a TLB invalidate through STREAM_COMMAND.
 * Pre: mode == dma; Verdict == CanSetBypass.  Post: Tcr read back equals the wanted value on both instances.
 * Errors: ACCESS_DENIED (mode too low or a locked verdict), DEVICE_ERROR (read-back differs: a write was ignored),
 * TIMEOUT (STREAM_COMMAND BUSY bit 2 stays set). */
EFI_STATUS WatariDartApplyBypass (IN CONST WATARI_MMIO_OPS *Io, IN CONST WATARI_USB_NODE *Node, IN WATARI_DART_VERDICT V);
```
Register offsets (all [verified: usb-route 2.1, from Linux `apple-dart.c` as a fact source]): `PARAMS1` 0x00, `PARAMS2` 0x04 (bit 0 = bypass supported), `STREAM_COMMAND` 0x20 (BUSY bit 2, INVALIDATE bit 20), `STREAM_SELECT` 0x34, `ERROR` 0x40 (flag bit 31), `ERROR_ADDR_LO/HI` 0x50/0x54, `CONFIG` 0x60 (LOCK bit 15), `STREAMS_ENABLE` 0xfc, `TCR(sid)` 0x100 + 4*sid (translate bit 7, bypass-DART bit 8, bypass-DAPF bit 12), `TTBR(sid,i)` 0x200 + 16*sid + 4*i.

Rules that the table test of `WatariDartDecide` pins:
1. `CONFIG` bit 15 set and not already bypass -> `LockedTranslating`; **no function writes**.
2. `ERROR` flag set -> `ErrorPending` (print `ERROR` and `ERROR_ADDR`, do not write).
3. `PARAMS2` bit 0 clear -> `NoBypassSupport`.
4. Only streams whose bit is set in `STREAMS_ENABLE` are written; **a stream not enabled is left alone** [hypothesis: NTASP writes every stream; we write the minimum].
5. No stream 0/1 enabled (and rules 1-3 do not apply) -> `NoEnabledStream`, never `CanSetBypass`; `ehw3` reports it and lists enabled streams above 1.
6. Never write `TTBR`, never write `CONFIG`, never touch `STREAM_SELECT` outside the invalidate.

Example: both instances read `Config = 0x0`, `Params2 = 0x1`, `Tcr = 0x00001100` (bits 8 and 12, hypothetical values) -> `AlreadyBypass`; printed `USB: dart verdict already-bypass tcr=00001100,00001100`.

Protocol published after the decision (all modes, even when nothing is written):
```c
typedef struct { WATARI_DART_VERDICT Verdict; UINT32 StreamMask; EFI_STATUS Status; BOOLEAN BypassActive; } WATARI_DMA_ROUTE_PROTOCOL;
```

### 3.3 `WatariDwc3HostDxe`
```c
typedef struct { UINT32 Reg; UINT32 Mask; UINT32 Want; UINT32 TimeoutUs; CONST CHAR8 *Name; } WATARI_DWC3_WAIT;

EFI_STATUS WatariDwc3HostInit (IN CONST WATARI_MMIO_OPS *Io, IN CONST WATARI_USB_NODE *Node, OUT WATARI_USB_HOST_READY *Out);
EFI_STATUS WatariDwc3Quiesce  (IN CONST WATARI_MMIO_OPS *Io, IN CONST WATARI_USB_NODE *Node);   /* halt + reset, idempotent */

typedef struct {
  EFI_STATUS Status;
  UINT16 HciVersion;       /* xHCI HCIVERSION */
  BOOLEAN Ac64;            /* HCCPARAMS1 bit 0 */
  BOOLEAN DebugCap;        /* xHCI extended capability walk found the debug capability */
  UINT8  PortCount;        /* HCSPARAMS1 bits 31:24 */
  UINT32 Gsnpsid;
  UINT32 PortSc[4];        /* first ports, raw, for the panel line */
} WATARI_USB_HOST_READY;
```
`WatariDwc3HostInit` pre: mode >= host; in mode `dma` the route protocol must exist and report `BypassActive` or `RouteIsLayer`. Post on success: PRTCAPDIR = host (read back), `USBSTS.HCH = 1`, `CNR = 0`, `USBCMD.INTE = 0`, no ring programmed; the ready protocol is published with the fields above. It **never** sets `USBCMD.R/S` in any mode; in mode `host` nothing else sets it either: the NonDiscoverable xHCI that lets the stock `XhciDxe` bind is registered only in mode `dma` (FR-7), where `XhciDxe` sets Run/Stop; Windows does in its own stage. If the verdict is `AlreadyBypass` the DMA exposure exists from G2 on (ADR bypass-isolation) and the G2 approval must say so.

The step table (names fixed here, register positions read from the public sources at implementation and marked there):

| # | Step | Read-back wait | Fail panel string |
|---|---|---|---|
| 1 | read `GSNPSID` (offset 0xc120 [verified: m3b-usb 2.4]); require a known family in the top 16 bits: 0x5533 (DWC_usb3), 0x3331 (DWC_usb31), 0x3332 (DWC_usb32) [hypothesis: Synopsys id convention]; the M1 reads 0x33313130, family 0x3331 [verified: docs/sessions/2026-12-11-ciani-01.md]; the result line prints the value and the family, e.g. `gsnpsid=0x33313130 usb31` | none | `unsupported gsnpsid=<v>` |
| 2 | soft reset of the core and of the PHY [hypothesis: GCTL bit 11 CORESOFTRESET, PHYSOFTRST bit 31 of GUSB2PHYCFG / GUSB3PIPECTL and the assert / settle / release order; newer cores use DCTL.CSFTRST, so on the M1 a `timeout dwc3-reset` or a no-op reset is possible], with the 100 ms settle that the precedent uses [verified: usb-route 1.1 row "DWC3 core"] | reset bit clears | `timeout dwc3-reset gctl=<v> u2=<v> u3=<v>` (the last values read); any fail after step 3 appends ` prtcapdir=host-left` |
| 3 | clean up `GCTL` (offset 0xc110 [verified]) and set PRTCAPDIR = host | field reads host | `devfault gctl` |
| 4 | frame-length adjust, bus-config (`GSBUSCFG`), early SUSPHY | none (write-only configuration, then step 5 proves it) | |
| 5 | wait for `USBSTS.HCH = 1` and `CNR = 0` | both | `timeout xhci-ready` |
| 6 | read `CAPLENGTH`, `HCIVERSION`, `HCSPARAMS1`, `HCCPARAMS1` (AC64), walk the extended capabilities (debug capability id) | none | |
| 7 | publish the ready protocol and print one summary line | | |

If step 2 or 3 times out, the controller state is unknown: the driver does **not** continue, publishes the protocol with the error, and the SSDT is not installed.

Example summary line (mode `host`, device plugged): `USB: dwc3 host ok ver=0110 ac64=1 dbg=0 ports=2 portsc0=000002a0`  [illustrative values, not a prediction].

### 3.4 `WatariUsbSsdtDxe`
No public function. At `EndOfDxe`: `LocateProtocol(gWatariUsbHostReadyProtocolGuid)`; if absent or `Status != EFI_SUCCESS` print `USB: ssdt skipped (<reason>)` and return; else instantiate the template with `Ac64`, `DebugCap`, the node's `DmaCoherent` and install through `EFI_ACPI_TABLE_PROTOCOL`. Error: install failure prints `USB: ssdt install FAIL <status>`; the boot continues.

## 4. Host tool `ehw3.py`
```
ehw3.py --step M0|M1|M2|M3|M4|M5|M6|M7|M8 [--ctl 0|1] [--dry-run]
```
Contract: `--dry-run` prints the rows it would read and reads nothing (used in host tests against a fake proxy). Step `M0` derives **one power gate per block** from the ADT clock-gate/power-domain properties of `usb-drd<N>`, `dart-usb<N>` and `atc-phy<N>` (the `ps_atc<N>_usb`, `_usb_aon` and `ps_atc<N>_common` domains; the PMGR offsets 0x98/0x88/0xa0 are only a cross-check [verified: usb-route 1.1, from the Linux PMGR dtsi]), with the same method as `tools/m3a/ehw2.py` (`gate_from_adt`, and `gate_ok` requiring ACTIVE [verified: per the review, ehw2.py lines ~190 and ~256-264]). Every later read is guarded by **its own block's** gate (DART reads by the dart-usb gate, DWC3/xHCI by usb-drd, the pipehandler M6 by atc-phy/common); refusal policy (hybrid): a block that is merely not ACTIVE (or whose gate word has PARENT_OFF/DEV_DISABLE set) is skipped and the other powered blocks are still read, exit 2 at the end; a gate that cannot be derived, an untrusted PMGR table or an ADT address mismatch (DART addresses must be among the `dart-usb<N>` reg entries, the pipehandler must be usb-drd<N> reg[3] with size >= 0x24) is a hard stop: no further hardware read, only M0, M7 and M8 still run, exit 2. The module exposes **no function that writes**; a test asserts the proxy object it uses is wrapped by a class whose write methods raise.

Output row: `M1 DART0 CONFIG @0x3_82f0_0060 = 0x00000000 [HW] lock=0`. The step names M0..M8 are those of usb-route 6.1 plus M0 (the power gates). **Order inside the DWC3 steps:** M5 first (`GCTL`/PRTCAPDIR and `GSNPSID`); the xHCI capability and operational reads of M4 run only if PRTCAPDIR says host, otherwise the tool records `not valid in device mode` for them (the xHCI register file is not meaningful while the core is in device mode [hypothesis]).

## 5. Diagnostics and failure vocabulary (NFR-7)
- Every module prints through the existing hypercall console; the production console is the panel band ticker, the final screen is held by `wel2.hold=1` for the photo [verified: R: `docs/STATUS.md` M3a night 3].
- First failing step stops the module; nothing is retried; the next module sees the missing protocol and reports `not-ready` once.
- A DART error seen at any later checkpoint (`ERROR` bit 31) prints `USB: dart ERROR code=<v> sid=<v> addr=<hi:lo>` and the test build stops the USB test (no recovery attempt).
- The layer prints `USB win ...` lines at boot and counts denied-line fires (existing guard counters).

## 6. Worked example: mode `probe` on the bench, a locked DART
1. Loader: `wel2.usb=probe`. Layer maps DWC3 (RO), DART0/1 (RO); FDT node with `watari,mode = "probe"`.
2. `WatariDartProbe` reads both instances: `Config = 0x8000` (bit 15), `Tcr(0) = 0x80` (translate), `Params2 = 1`.
3. `WatariDartDecide` -> `LockedTranslating`. Prints `USB: dart verdict locked cfg=00008000 tcr0=00000080`.
4. Protocol published with `Status = EFI_ACCESS_DENIED`. `WatariDwc3HostInit` in mode `probe` returns `EFI_ACCESS_DENIED` at its first write (mode too low) and the test expects exactly that. No write reached hardware: the DART window is read-only in stage 2 and the DXE check fired first.
