// SPDX-License-Identifier: MIT
/* sha256chk: read a file and compare its SHA-256 with an expected value. For Windows PE, which has no certutil and no findstr.
 *   sha256chk.exe <file> <64 hex digits>     prints the digest it read; exit 0 = equal, 1 = different, 2 = cannot read or bad arguments
 * No C runtime: four functions of kernel32, imported through sha256chk.def. -DSHA256CHK_HOST builds the same code for the host test. */
#include <stdint.h>

#ifdef SHA256CHK_HOST
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#else
typedef void *HANDLE;
__declspec(dllimport) HANDLE CreateFileA(const char *, uint32_t, uint32_t, void *, uint32_t, uint32_t, HANDLE);
__declspec(dllimport) int ReadFile(HANDLE, void *, uint32_t, uint32_t *, void *);
__declspec(dllimport) int WriteFile(HANDLE, const void *, uint32_t, uint32_t *, void *);
__declspec(dllimport) HANDLE GetStdHandle(uint32_t);
__declspec(dllimport) char *GetCommandLineA(void);
__declspec(dllimport) void ExitProcess(uint32_t);
#endif

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t H[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static void block(const uint8_t *p)
{
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] + (ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10));
    for (int i = 0; i < 8; i++) v[i] = H[i];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = v[7] + (ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
        uint32_t t2 = (ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        for (int j = 7; j > 0; j--) v[j] = v[j - 1];
        v[4] += t1;
        v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) H[i] += v[i];
}

#define CHUNK 65536
static uint8_t buf[CHUNK + 128];

/* read(handle) returns the bytes read, 0 at the end, -1 on error. */
static int hash(intptr_t h, int (*rd)(intptr_t, uint8_t *, uint32_t), char *hex)
{
    uint64_t total = 0;
    uint32_t have = 0;
    for (;;) {
        int n = rd(h, buf + have, CHUNK - have);
        if (n < 0) return -1;
        if (n == 0) break;
        total += (uint32_t)n;
        have += (uint32_t)n;
        uint32_t off = 0;
        for (; have - off >= 64; off += 64) block(buf + off);
        for (uint32_t i = 0; i < have - off; i++) buf[i] = buf[off + i];
        have -= off;
    }
    uint32_t end = have < 56 ? 64 : 128;
    buf[have] = 0x80;
    for (uint32_t i = have + 1; i < end; i++) buf[i] = 0;
    for (int i = 0; i < 8; i++) buf[end - 1 - i] = (uint8_t)((total * 8) >> (8 * i));
    for (uint32_t off = 0; off < end; off += 64) block(buf + off);
    for (int i = 0; i < 64; i++) hex[i] = "0123456789abcdef"[(H[i / 8] >> (28 - 4 * (i % 8))) & 15];
    hex[64] = 0;
    return 0;
}

static int same(const char *hex, const char *want)
{
    for (int i = 0; i < 64; i++) {
        char c = want[i];
        if (c >= 'A' && c <= 'F') c = (char)(c - 'A' + 'a');
        if (c != hex[i]) return 0;
    }
    return want[64] == 0;
}

#ifdef SHA256CHK_HOST
static int rd_host(intptr_t fd, uint8_t *p, uint32_t n) { return (int)read((int)fd, p, n); }

int main(int argc, char **argv)
{
    char hex[65];
    int fd = argc == 3 ? open(argv[1], O_RDONLY) : -1;
    if (fd < 0 || hash(fd, rd_host, hex) != 0) return 2;
    if (write(1, hex, 64) != 64) return 2;
    return same(hex, argv[2]) ? 0 : 1;
}
#else
static int rd_win(intptr_t h, uint8_t *p, uint32_t n)
{
    uint32_t got = 0;
    return ReadFile((HANDLE)h, p, n, &got, 0) ? (int)got : -1;
}

static void say(const char *s)
{
    uint32_t n = 0, done;
    while (s[n]) n++;
    WriteFile(GetStdHandle((uint32_t)-11), s, n, &done, 0);
}

/* The next argument of the command line, quotes removed, NUL-terminated in place; 0 when there is none. */
static char *arg(char **p)
{
    char *s = *p, *out;
    int quoted = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return 0;
    out = s;
    char *d = s;
    for (; *s && (quoted || (*s != ' ' && *s != '\t')); s++) {
        if (*s == '"') quoted = !quoted;
        else *d++ = *s;
    }
    *p = *s ? s + 1 : s;
    *d = 0;
    return out;
}

void mainCRTStartup(void)
{
    char *line = GetCommandLineA(), hex[65];
    arg(&line);                                             /* the program name */
    char *file = arg(&line), *want = arg(&line);
    HANDLE h = file && want ? CreateFileA(file, 0x80000000u /* GENERIC_READ */, 1 /* share read */, 0, 3 /* OPEN_EXISTING */, 0, 0) : (HANDLE)-1;
    if (h == (HANDLE)-1 || hash((intptr_t)h, rd_win, hex) != 0) {
        say("sha256chk: cannot read the file\r\n");
        ExitProcess(2);
    }
    say("read     ");
    say(hex);
    say("\r\n");
    ExitProcess(same(hex, want) ? 0 : 1);
}
#endif
