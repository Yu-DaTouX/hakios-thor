/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Dedicated headless bring-up entry: reuse the checked Mach-O/DT/return code,
 * never enter the reference platform's device detection, USB or storage paths.
 */
#include "thor_boot.h"
#define THOR_BRINGUP 1
#define PAYLOAD_BASE THOR_PAYLOAD_BASE
#define PAYLOAD_MAX_SIZE THOR_PAYLOAD_CAPACITY
#define efi_main reference_efi_main
#include "loader.c"
#undef efi_main

static const struct platform platform_thor = {
    .name = "thor", .io_base = 0x00400000, .io_size = 0x3FC00000,
    .gic_dist = 0x17100000, .gic_redist = 0x17180000,
    .gic_redist_size = 0x200000, .gic_redist_stride = 0x40000,
    .uart = 0, .psci_hvc = 0, .cores = 1, .core_shift = 8,
    .timer_freq_fallback = 19200000,
};

efi_status EFIAPI
efi_main(efi_handle image, efi_system_table *st)
{
    static const efi_guid guid = THOR_BOOT_GUID;
    struct thor_boot_context *ctx = NULL;
    struct payload_info pi;
    _Static_assert(sizeof(struct thor_boot_context) == 96, "thor handoff ABI drift");

    if (!st || !st->bs || st->nr_tables > 128) return EFI_UNSUPPORTED;
    for (uint64_t i = 0; st->tables && i < st->nr_tables; i++) {
        if (memcmp(&st->tables[i].guid, &guid, sizeof(guid)) == 0) {
            if (ctx) return EFI_UNSUPPORTED;
            ctx = st->tables[i].table;
        }
    }
    if (!thor_context_valid(ctx)) return EFI_UNSUPPORTED;
    ctx->stage = 1;
    ctx->result = 0;
    if (READ_SYSREG(CurrentEL) != 4) return EFI_UNSUPPORTED;
    ST = st;
    BS = st->bs;
    IMAGE = image;
    PLAT = &platform_thor;
    GOP = NULL;
    memset(&SCREEN, 0, sizeof(SCREEN));
    if (EFI_ERROR(BS->set_watchdog_timer(0, 0, 0, NULL))) return EFI_UNSUPPORTED;

    if (!thor_payload_valid((const void *)PAYLOAD_BASE, ctx->payload_size)) return EFI_UNSUPPORTED;
    const struct payload_header *ph = (const void *)PAYLOAD_BASE;
    if (ph->magic != PAYLOAD_MAGIC || ph->size != ctx->payload_size - sizeof(*ph) ||
        !parse_payload(&pi, 0) || !pi.kernel || !pi.ramdisk || pi.resident || pi.resident_rd ||
        pi.forced_base || pi.usb_mode || pi.checkpoint != ctx->checkpoint || !str_eq(pi.cmdline, THOR_BOOT_COMMAND)) {
        return EFI_UNSUPPORTED;
    }
    ctx->stage = 2;
    if (ctx->checkpoint == 998) {
        ctx->result = THOR_BOOT_OK;
        return 0;
    }
    // The BDS/MMU HOB reserves this entire window as EfiLoaderData, not free RAM.
    win_base = ctx->kernel_base;
    win_size = ctx->kernel_size;
    ctx->stage = 3;
    int ran = run_kernel(1, ctx->checkpoint);
    ctx->reason = loader_ctx[CTX_REASON];
    ctx->code = loader_ctx[CTX_ESR];
    if (!ran) return EFI_UNSUPPORTED;
    if (ctx->checkpoint == CHECKPOINT_SELFTEST) {
        if (!starts_with(last_result, "selftest-ok ")) return EFI_UNSUPPORTED;
    } else if (ctx->checkpoint == THOR_UFS_CHECKPOINT) {
        // PHY check, one link startup and final stop must all pass; no DMA submission.
        if (ctx->reason != 2 || ctx->code != THOR_UFS_CHECKPOINT ||
            !thor_ufs_log_valid((const unsigned char *)loader_ctx[CTX_LOG_PA],
                loader_ctx[CTX_LOG_PA], loader_ctx[CTX_LOG_LEN])) return EFI_UNSUPPORTED;
    } else if (ctx->checkpoint == THOR_APFS_CHECKPOINT) {
        // An APFS container as the RAM root: the kernel must have mounted a volume from it.
        if (ctx->reason != 2 || ctx->code != THOR_APFS_CHECKPOINT) return EFI_UNSUPPORTED;
#if THOR_APFS_REQUIRE_MOUNT
        if (!thor_apfs_log_valid((const unsigned char *)loader_ctx[CTX_LOG_PA],
                loader_ctx[CTX_LOG_PA], loader_ctx[CTX_LOG_LEN])) return EFI_UNSUPPORTED;
#endif
    } else if (ctx->checkpoint == 60) {
        if (ctx->reason != 0 || ctx->code != 0 ||
            !thor_user_log_valid((const unsigned char *)loader_ctx[CTX_LOG_PA],
                loader_ctx[CTX_LOG_PA], loader_ctx[CTX_LOG_LEN])) return EFI_UNSUPPORTED;
    } else if (ctx->reason != 2 || ctx->code != ctx->checkpoint) {
        return EFI_UNSUPPORTED;
    }
    ctx->stage = 4;
    ctx->result = THOR_BOOT_OK;
    return 0;
}
