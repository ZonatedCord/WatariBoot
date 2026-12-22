// SPDX-License-Identifier: MIT
// usb-g5-stub.c: BENCH ONLY stand-in for a boot manager (run-usb-g5.sh, U-39). Freestanding PE/COFF UEFI application, no EDK2 headers;
// the few structure offsets are those of the UEFI Specification [verified: UEFI 2.10 tables 4.3, 4.4, 4.5, 9.1; bench U-39].
// It prints through the layer's console hypercall (el2/include/wel2_hvc.h, WEL2_CONSOLE_WRITE), which works before and after
// ExitBootServices. Default build: prints "G5STUB BOOTED source=<usb|ramdisk|other> file=<path>" and resets the system.
// -DG5_EBS: prints that line, reads USBCMD/USBSTS of the modelled xHCI, calls ExitBootServices, reads them again and spins.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

static char line[160];
static u64 len;

static void hvc_write(const char *p, u64 n)
{
    register u64 x0 __asm__("x0") = 0xC6000004ULL;
    register u64 x1 __asm__("x1") = (u64)p;
    register u64 x2 __asm__("x2") = n;
    register u64 x3 __asm__("x3") = 0;
    __asm__ volatile("dsb sy\n hvc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
                     :: "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory", "cc");
}
static void s(const char *t) { while (*t && len < sizeof line - 2) line[len++] = *t++; }
static void hex(u64 v)
{
    s("0x");
    for (int i = 28; i >= 0; i -= 4) { char c[2] = { "0123456789abcdef"[(v >> i) & 0xf], 0 }; s(c); }
}
static void nl(void) { line[len++] = '\r'; line[len++] = '\n'; hvc_write(line, len); len = 0; }

#define SLOT(table, off) (*(void **)((u8 *)(table) + (off)))
typedef u64 (*handle_protocol_t)(void *, const void *, void **);
typedef u64 (*get_map_t)(u64 *, void *, u64 *, u64 *, u32 *);
typedef u64 (*exit_bs_t)(void *, u64);
typedef void (*reset_t)(u32, u64, u64, void *);

static const u8 loaded_image_guid[16] = { 0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xd2, 0x11, 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B };
static const u8 device_path_guid[16]  = { 0x91, 0x6e, 0x57, 0x09, 0x3f, 0x6d, 0xd2, 0x11, 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b };

static void report(void *image, void *bs)
{
    void *li = 0;
    u8 *dp = 0, *fp = 0;
    const char *src = "other";
    handle_protocol_t hp = (handle_protocol_t)SLOT(bs, 152);
    if (hp(image, loaded_image_guid, &li) == 0 && li) {
        fp = SLOT(li, 32);
        if (hp(SLOT(li, 24), device_path_guid, (void **)&dp) != 0) dp = 0;
    }
    for (int i = 0; dp && i < 32 && dp[0] != 0x7f; i++, dp += dp[2] | (dp[3] << 8)) {
        if (dp[0] == 3 && dp[1] == 5) src = "usb";          /* messaging / USB */
        if (dp[0] == 4 && dp[1] == 9) src = "ramdisk";      /* media / RAM disk */
        if ((dp[2] | (dp[3] << 8)) < 4) break;
    }
#ifdef G5_DISK2
    s("G5STUB SECOND-DISK ");                                /* the disk swapped in after the decision (g5-toolate) */
#endif
    s("G5STUB BOOTED source="); s(src); s(" file=");
    if (fp && fp[0] == 4 && fp[1] == 4) {                    /* media / file path: CHAR16 string */
        const u8 *p = fp + 4;
        while ((p[0] | p[1]) && len < sizeof line - 3) { line[len++] = (char)p[0]; p += 2; }
    }
    nl();
}

#ifdef G5_EBS
#define USBCMD (*(volatile u32 *)0x382280040ULL)     /* the modelled controller: DWC3 window + CAPLENGTH 0x40 */
#define USBSTS (*(volatile u32 *)0x382280044ULL)
static u8 map[0x10000];
static void regs(const char *when) { u32 c = USBCMD, t = USBSTS; s("G5STUB "); s(when); s(" usbcmd="); hex(c); s(" usbsts="); hex(t); nl(); }
#endif

u64 efi_main(void *image, void *st)
{
    void *bs = SLOT(st, 96);
    report(image, bs);
#ifdef G5_EBS
    u64 st_ebs = 1;
    regs("pre-ebs");
    for (int i = 0; i < 3 && st_ebs != 0; i++) {
        u64 size = sizeof map, key = 0, dsize = 0;
        u32 dver = 0;
        if (((get_map_t)SLOT(bs, 56))(&size, map, &key, &dsize, &dver) == 0) st_ebs = ((exit_bs_t)SLOT(bs, 232))(image, key);
    }
    regs("post-ebs");
    s("G5STUB EBS done status="); hex(st_ebs); nl();
    for (;;) __asm__ volatile("wfe");
#else
    void *rt = SLOT(st, 88);
    ((reset_t)SLOT(rt, 104))(0, 0, 0, 0);
#endif
    return 0;
}
