/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * RAM-only handoff owned by the dedicated thor BDS, not a hardware detector.
 */
#ifndef THOR_BOOT_H
#define THOR_BOOT_H

#define THOR_BOOT_GUID {0x2a354d8f, 0x932b, 0x43d0, {0x8a,0xf2,0xac,0x7d,0x90,0x5e,0x11,0x65}}
#define THOR_LOADER_FILE_GUID {0x2b114a7c, 0x562a, 0x4bb7, {0xb1,0x71,0xf3,0xc9,0x08,0xc1,0xd0,0x55}}
#define THOR_PAYLOAD_FILE_GUID {0x981b5939, 0x74bf, 0x450d, {0x92,0xcd,0x45,0xb6,0x04,0xa9,0x11,0x70}}
/*
 * The bootloader's splash framebuffer: the reserved splash region, immediately above the XNU
 * window. The panel is 1440x3200 (its DT timings say 0x5a0 x 0xc80), 32 bpp.
 * Left over from the bootloader's own splash, so the kernel can draw text there with no display driver.
 */
#define THOR_VIDEO_BASE 0xB8000000ULL
#define THOR_VIDEO_WIDTH 1440ULL
#define THOR_VIDEO_HEIGHT 3200ULL
#define THOR_VIDEO_STRIDE (THOR_VIDEO_WIDTH * 4)
#define THOR_BOOT_MAGIC 0x544f4f42524f4854ULL
#define THOR_BOOT_OK 0x59414b4f524f4854ULL
#define THOR_PAYLOAD_BASE 0xA8000000ULL
#define THOR_PAYLOAD_CAPACITY 0x02000000ULL
#define THOR_KERNEL_BASE 0xAE000000ULL
#define THOR_KERNEL_SIZE 0x0A000000ULL
#define THOR_STACK_BASE 0xAB800000ULL
#define THOR_STACK_END 0xAB840000ULL
#define THOR_BRINGUP_CHECKPOINT 56
#if THOR_BRINGUP_CHECKPOINT == 60
#define THOR_BOOT_COMMAND "cpus=1 rd=md0 loader_return_after=110"
#elif THOR_BRINGUP_CHECKPOINT == 56
#define THOR_BOOT_COMMAND "cpus=1 rd=md0 ufsprobe=12"
#elif THOR_BRINGUP_CHECKPOINT == 54
/* keep the mount log on the panel long enough to photograph */
#define THOR_BOOT_COMMAND "cpus=1 rd=md0 hold_ms=90000"
#else
#define THOR_BOOT_COMMAND "cpus=1 rd=md0"
#endif
#define THOR_USER_MARKER "THOR EL0: pid=1 uid=0 write=OK\n"
#define THOR_USER_ALIVE_MARKER "THOR EL0: alive 20s\n"
#define THOR_USER_LONG_MARKER "THOR EL0: alive 90s\n"
#define THOR_APFS_MARKER "apfs: volume "
#define THOR_APFS_CHECKPOINT 54
#define THOR_UFS_CHECKPOINT 56
#define THOR_UFS_MARKER "THOR UFS: phy-checked link restarted stopped no-dma\n"
/* Diagnostic builds photograph the log instead of proving the mount. */
#ifndef THOR_APFS_REQUIRE_MOUNT
#define THOR_APFS_REQUIRE_MOUNT 1
#endif
#ifndef THOR_BDS_CHECKPOINT
#define THOR_BDS_CHECKPOINT 0
#endif
/* Diagnostic: on failure freeze with the kernel log still on the panel instead of powering off. */
#ifndef THOR_BDS_HOLD_ON_FAIL
#define THOR_BDS_HOLD_ON_FAIL 0
#endif

struct thor_boot_context {
    unsigned long long magic;
    unsigned int version, bytes;
    unsigned long long payload_base, payload_size, payload_capacity;
    unsigned long long kernel_base, kernel_size, checkpoint;
    volatile unsigned long long stage, result, reason, code;
};

static inline int
thor_context_valid(const struct thor_boot_context *c)
{
    return c && c->magic == THOR_BOOT_MAGIC && c->version == 1 && c->bytes == sizeof(*c) &&
        c->payload_base == THOR_PAYLOAD_BASE && c->payload_capacity == THOR_PAYLOAD_CAPACITY &&
        c->payload_size >= 32 && c->payload_size <= THOR_PAYLOAD_CAPACITY - 0x100000 &&
        c->kernel_base == THOR_KERNEL_BASE && c->kernel_size == THOR_KERNEL_SIZE &&
        c->checkpoint == THOR_BRINGUP_CHECKPOINT;
}

static inline unsigned int
thor_u32(const unsigned char *p)
{
    return (unsigned int)p[0] | (unsigned int)p[1] << 8 |
        (unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

static inline int
thor_name(const unsigned char *p, const char *name)
{
    unsigned int i = 0;
    for (; i < 16 && name[i]; i++) if (p[i] != (unsigned char)name[i]) return 0;
    if (i == 16) return 0;
    for (; i < 16; i++) if (p[i]) return 0;
    return 1;
}

/* The generic payload parser expects C strings; validate this bounded subset first. */
static inline int
thor_payload_valid(const unsigned char *p, unsigned long long size)
{
    unsigned int seen = 0;
    if (!p || size < 32 || size > THOR_PAYLOAD_CAPACITY - 0x100000 ||
        thor_u32(p) != 0x50554e58 || thor_u32(p + 4) != size - 8) return 0;
    for (unsigned long long at = 8; size - at >= 24;) {
        unsigned int n = thor_u32(p + at + 16), bit;
        const unsigned char *data = p + at + 24;
        if (thor_u32(p + at + 20) || n > size - at - 24) return 0;
        if (thor_name(p + at, "")) return n == 0 && at + 24 == size && seen == 15;
        if (thor_name(p + at, "kernel")) {
            bit = 1;
            if (n < 32 || thor_u32(data) != 0xfeedfacf || thor_u32(data + 4) != 0x0100000c) return 0;
        } else if (thor_name(p + at, "ramdisk")) {
            bit = 8;
            /* Either the small open PID-1 Mach-O (mockfs) or a read-only APFS container (a real root). */
            int macho = n >= 32 && n <= 0x20000 && thor_u32(data) == 0xfeedfacf &&
                thor_u32(data + 4) == 0x0100000c && thor_u32(data + 12) == 2;
            int apfs = n >= 4096 && n <= 0x1000000 && (n % 4096) == 0 && thor_u32(data + 32) == 0x4253584eu;
            if (!macho && !apfs) return 0;
        } else if (thor_name(p + at, "cmdline")) {
            static const char command[] = THOR_BOOT_COMMAND;
            bit = 2;
            if (n != sizeof(command)) return 0;
            for (unsigned int i = 0; i < n; i++) if (data[i] != command[i]) return 0;
        } else if (thor_name(p + at, "checkpoint")) {
            unsigned int value = 0;
            bit = 4;
            if (n < 2 || n > 5 || data[n - 1]) return 0;
            for (unsigned int i = 0; i < n - 1; i++) {
                if (data[i] < '0' || data[i] > '9') return 0;
                value = value * 10 + data[i] - '0';
            }
            if (value != THOR_BRINGUP_CHECKPOINT) return 0;
        } else return 0;
        if (seen & bit) return 0;
        seen |= bit;
        unsigned long long padded = ((unsigned long long)n + 15) & ~15ULL;
        if (padded > size - at - 24) return 0;
        at += 24 + padded;
    }
    return 0;
}

/* Offset of text in the log, or -1. Only the kernel-reported log range is searched. */
static inline long long
thor_log_find(const unsigned char *p, unsigned long long size, const char *text)
{
    unsigned int n = 0;
    while (text[n]) n++;
    if (size < n) return -1;
    for (unsigned long long at = 0; at <= size - n; at++) {
        unsigned int i = 0;
        while (i < n && p[at + i] == (unsigned char)text[i]) i++;
        if (i == n) return (long long)at;
    }
    return -1;
}

static inline int
thor_log_contains(const unsigned char *p, unsigned long long size, const char *text)
{
    return thor_log_find(p, size, text) >= 0;
}

static inline int
thor_log_range_valid(const unsigned char *p, unsigned long long address, unsigned long long size)
{
    return p && size && size <= 0x180000 && address >= THOR_KERNEL_BASE &&
        address < THOR_KERNEL_BASE + THOR_KERNEL_SIZE &&
        size <= THOR_KERNEL_BASE + THOR_KERNEL_SIZE - address;
}

static inline int
thor_apfs_log_valid(const unsigned char *p, unsigned long long address, unsigned long long size)
{
    if (!thor_log_range_valid(p, address, size)) return 0;
    return thor_log_contains(p, size, THOR_APFS_MARKER) &&
        thor_log_contains(p, size, " files, ") &&
        !thor_log_contains(p, size, "panic(cpu") &&
        !thor_log_contains(p, size, "--- panic buffer ---");
}

static inline int
thor_ufs_log_valid(const unsigned char *p, unsigned long long address, unsigned long long size)
{
    if (!thor_log_range_valid(p, address, size)) return 0;
    return thor_log_contains(p, size, THOR_UFS_MARKER) &&
        !thor_log_contains(p, size, "panic(cpu") &&
        !thor_log_contains(p, size, "--- panic buffer ---");
}

static inline int
thor_user_log_valid(const unsigned char *p, unsigned long long address, unsigned long long size)
{
    if (!thor_log_range_valid(p, address, size)) return 0;
    long long first = thor_log_find(p, size, THOR_USER_MARKER);
    long long alive = thor_log_find(p, size, THOR_USER_ALIVE_MARKER);
    long long longrun = thor_log_find(p, size, THOR_USER_LONG_MARKER);
    long long timer = thor_log_find(p, size, "\n--- loader_return_after expired ---\n");

    /* They must have been written in this order by the kernel log writer, not merely be present. */
    return first >= 0 && alive > first && longrun > alive && timer > longrun &&
        !thor_log_contains(p, size, "panic(cpu") &&
        !thor_log_contains(p, size, "--- panic buffer ---");
}
#endif
