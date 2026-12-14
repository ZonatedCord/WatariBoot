/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host fake register file for WATARI_MMIO_OPS: a small sparse array of (address, value) cells and an ordered write log. */
#ifndef FAKE_MMIO_H_
#define FAKE_MMIO_H_

#include <stdint.h>
#include <Library/WatariUsbPlatformLib.h>

#define FAKE_CELLS     16u
#define FAKE_LOG_SIZE  8u

typedef struct { uintptr_t Addr; uint32_t Val; } FAKE_WRITE;

extern const WATARI_MMIO_OPS  FakeOps;

void     FakeReset (void);
void     FakeSet (uintptr_t Addr, uint32_t Val);                 /* preload a cell; returns silently if the table is full */
unsigned FakeWriteCount (void);                                  /* all writes, also those past the log size */
int      FakeLogOverflow (void);                                 /* more writes than FAKE_LOG_SIZE */
const FAKE_WRITE *FakeLogAt (unsigned I);                        /* NULL past min(count, FAKE_LOG_SIZE) */
unsigned FakeReadCount (void);
unsigned FakeUnmappedReads (void);                               /* reads of a cell nobody set or wrote (they return 0) */
uint64_t FakeDelayTotalUs (void);
int      FakeCellsFull (void);                                   /* a write found no free cell: the value was logged but not stored */

#endif
