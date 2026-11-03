/*
 * The display controller of the Xiaomi 12S Ultra (thor), as the boot loader leaves it: how often the panel is really
 * refreshed. Only with boot-arg thor_dpu=1; reads only, unless thor_dpu_ar=N asks for one write (below).
 *
 * The panel is a command-mode one with DSC (the Android command line: msm_drm.dsi_display0=
 * qcom,mdss_dsi_l1_38_0c_0a_dsc_cmd). A command-mode panel keeps its own copy of the picture and gets a new one only
 * when the display controller sends it: on every CTL_START, or by itself on every Nth tearing signal of the panel when
 * the boot loader has turned "autorefresh" on. Nothing here writes CTL_START, so what the panel shows is as fresh as
 * the autorefresh rate makes it, whatever rate the frames are drawn at.
 *
 * Where the numbers come from: Linux drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_8_1_sm8450.h (the DPU at 0x0ae01000;
 * CTL_0..5 at +0x15000.., PINGPONG_0..3 at +0x69000.., INTF_1 at +0x35000 and INTF_2 at +0x36000, DSI, with their
 * tearing checks) and dpu_hw_intf.c (INTF_FRAME_COUNT 0x0ac, INTF_TEAR_* 0x280..0x2b4, AUTOREFRESH_CONFIG = BIT(31) |
 * the number of tearing signals per refresh).
 *
 * thor_dpu_ar=N (1..16): AUTOREFRESH_CONFIG of the interface that has autorefresh on is set to BIT(31) | N, and the
 * refresh measured again. thor_dpu_delay=S: when to look (default 20 s after the driver starts).
 *
 * Status: written for the lag hunt of 3 November 2026.
 */
#include <stdint.h>
#include <kern/clock.h>
#include <kern/startup.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/systm.h>

extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern void loader_log_putc(char c);

static int say(const char *format, ...) __printflike(1, 2);

static int
say(const char *format, ...)
{
	char line[256];
	va_list list;

	va_start(list, format);
	vsnprintf(line, sizeof(line), format, list);
	va_end(list);
	for (const char *c = line; *c != 0; c++) {
		loader_log_putc(*c);
	}
	return printf("%s", line);
}

#define DPU_PHYS                0x0ae01000UL
#define DPU_SIZE                0x8f000UL
#define CTL(n)                  (0x15000UL + 0x1000UL * (n))
#define PP(n)                   (0x69000UL + 0x1000UL * (n))
#define INTF(n)                 (0x34000UL + 0x1000UL * (n))
#define INTF_TIMING_ENGINE_EN   0x000
#define INTF_FRAME_COUNT        0x0ac
#define INTF_LINE_COUNT         0x0b0
#define INTF_TEAR_TEAR_CHECK_EN 0x284
#define INTF_TEAR_SYNC_CONFIG_VSYNC 0x288
#define INTF_TEAR_LINE_COUNT    0x2b0
#define INTF_TEAR_AUTOREFRESH_CONFIG 0x2b4

static vm_offset_t dpu;
static uint32_t ar_wanted, delay_s = 20;

static inline uint32_t
rd(vm_offset_t offset)
{
	return *(volatile uint32_t *)(dpu + offset);
}

/* the words of a block that are not zero, a line of up to 6 */
static void
dump(const char *name, vm_offset_t base, uint32_t length)
{
	char line[200];
	int at = 0, shown = 0;

	for (uint32_t off = 0; off < length; off += 4) {
		uint32_t value = rd(base + off);

		if (value == 0) {
			continue;
		}
		at += snprintf(line + at, sizeof(line) - at, " %03x=%08x", off, value);
		if (++shown % 6 == 0) {
			say("dpu: %s%s\n", name, line);
			at = 0;
		}
	}
	if (at != 0 || shown == 0) {
		say("dpu: %s%s\n", name, shown ? line : " (all zero)");
	}
}

/* how the tearing line counter and the frame counter of INTF n move over a second */
static void
measure(unsigned n, const char *when)
{
	uint32_t frames0, frames1, wraps = 0, last, now, lowest = ~0u, highest = 0;
	uint64_t start = mach_absolute_time(), ns;

	frames0 = rd(INTF(n) + INTF_FRAME_COUNT);
	last = rd(INTF(n) + INTF_TEAR_LINE_COUNT) & 0xffff;
	for (int i = 0; i < 20000; i++) {             /* about a second, every 50 us */
		now = rd(INTF(n) + INTF_TEAR_LINE_COUNT) & 0xffff;
		if (now + 64 < last) {
			wraps++;
		}
		lowest = now < lowest ? now : lowest;
		highest = now > highest ? now : highest;
		last = now;
		delay_for_interval(50, NSEC_PER_USEC);
	}
	frames1 = rd(INTF(n) + INTF_FRAME_COUNT);
	absolutetime_to_nanoseconds(mach_absolute_time() - start, &ns);
	say("dpu: %s: INTF_%u over %llu ms: frame counter +%u, tearing line counter wrapped %u times (lines %u..%u); "
	    "autorefresh %#x\n", when, n, ns / 1000000, frames1 - frames0, wraps, lowest, highest,
	    rd(INTF(n) + INTF_TEAR_AUTOREFRESH_CONFIG));
}

static void
dpu_thread(__unused void *parameter, __unused wait_result_t result)
{
	unsigned use = 1;

	delay_for_interval(delay_s, NSEC_PER_SEC);
	say("dpu: thor display controller at %#lx\n", DPU_PHYS);
	dump("top", 0, 0x100);
	for (unsigned c = 0; c < 3; c++) {
		char name[8];

		snprintf(name, sizeof(name), "ctl%u", c);
		dump(name, CTL(c), 0x100);
	}
	for (unsigned p = 0; p < 4; p++) {
		char name[8];

		snprintf(name, sizeof(name), "pp%u", p);
		dump(name, PP(p), 0x80);
	}
	for (unsigned i = 1; i <= 2; i++) {
		char name[8];

		snprintf(name, sizeof(name), "intf%u", i);
		dump(name, INTF(i), 0x100);
		snprintf(name, sizeof(name), "te%u", i);
		dump(name, INTF(i) + 0x280, 0x40);
	}
	if (!(rd(INTF(1) + INTF_TEAR_AUTOREFRESH_CONFIG) & (1u << 31)) &&
	    (rd(INTF(2) + INTF_TEAR_AUTOREFRESH_CONFIG) & (1u << 31))) {
		use = 2;
	}
	measure(1, "as found");
	measure(2, "as found");
	if (ar_wanted >= 1 && ar_wanted <= 16) {
		uint32_t before = rd(INTF(use) + INTF_TEAR_AUTOREFRESH_CONFIG);

		if (!(before & (1u << 31))) {
			say("dpu: autorefresh is off on INTF_1 and INTF_2 (%#x, %#x): not touched\n",
			    rd(INTF(1) + INTF_TEAR_AUTOREFRESH_CONFIG), rd(INTF(2) + INTF_TEAR_AUTOREFRESH_CONFIG));
			return;
		}
		*(volatile uint32_t *)(dpu + INTF(use) + INTF_TEAR_AUTOREFRESH_CONFIG) = (1u << 31) | ar_wanted;
		say("dpu: INTF_%u autorefresh %#x -> %#x\n", use, before, rd(INTF(use) + INTF_TEAR_AUTOREFRESH_CONFIG));
		delay_for_interval(200, NSEC_PER_MSEC);
		measure(use, "after");
	}
	for (;;) {
		delay_for_interval(60, NSEC_PER_SEC);
		measure(use, "a minute later");
	}
}

static void
dpu_start(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	thread_t thread;

	if (kernel_thread_start(dpu_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

__startup_func
static void
thordpu_init(void)
{
	uint32_t enabled = 0;

	if (!PE_parse_boot_argn("thor_dpu", &enabled, sizeof(enabled)) || !enabled) {
		return;
	}
	PE_parse_boot_argn("thor_dpu_ar", &ar_wanted, sizeof(ar_wanted));
	PE_parse_boot_argn("thor_dpu_delay", &delay_s, sizeof(delay_s));
	if (delay_s > 600) {
		delay_s = 600;
	}
	dpu = ml_io_map(DPU_PHYS, DPU_SIZE);
	if (dpu == 0) {
		say("dpu: could not map the display controller\n");
		return;
	}
	thread_call_enter(thread_call_allocate(dpu_start, NULL));
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, thordpu_init);
