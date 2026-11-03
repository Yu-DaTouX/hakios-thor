/*
 * The touch screen of the Xiaomi 12S Ultra (thor): an STMicroelectronics FingerTip (FTM5 family) on the SPI bus of
 * the SoC's serial engine 4 (QUP wrap 0), as a source of touches for /dev/hakios-touch (sys/hakios.input.h). Only with
 * boot-arg fts_touch=1 (not touchscreen=1: that starts the POCO X5 Pro's driver, whose pins and bus are not this phone's).
 *
 * As drivers/input/hakios.goodix.c does for its phone, this driver does everything itself, polled, no interrupt:
 *   power    vdd 1.8 V = PM8350C LDO2 ("ldoc2"), avdd 3.3 V = PM8350C LDO9 ("ldoc9"), through RPMh (cmd-db names)
 *   clocks   QUP wrap 0: its AHB and core clocks and serial engine 4, by vote in the global clock controller
 *   pins     GPIO16..19 = MISO, MOSI, CLK, CS (function 1, "qup4"); GPIO20 reset (low = in reset), GPIO21 interrupt
 *            (low = an event is waiting)
 *   SPI      the serial engine in FIFO mode, mode 0; or, without SPI firmware in the engine, the four pins by hand
 *   chip     FTM5 over SPI: hardware register read 0xFB + 4-byte address (one dummy byte back first), write 0xFA +
 *            address + data, FIFO read 0x87 (one dummy byte, then 8-byte events), scan mode 0xA0 mode settings
 *
 * Where the numbers come from: the phone's Android device tree (spi@990000 / fts@0 "st,spi": irq gpio 21, reset gpio
 * 20, avdd pm8350c_l9 3.3 V, vdd pm8350c_l2 1.8 V, x-max 14400, y-max 32000; qupv3_se4_spi_active: gpio16-19 "qup4";
 * rsc@17a00000 drv-2 at 0x17a20000, tcs-offset 0xd00), Linux drivers/clk/qcom/gcc-sm8450.c (QUP wrap 0 votes at
 * 0x62008: m_ahb bit 6, s_ahb 7, core 8, core_2x 9, s4 14; s4 branch 0x274dc, RCG 0x274e4; m/s ahb branches 0x27004,
 * 0x27008), drivers/pinctrl/qcom/pinctrl-sm8450.c (gpio16-19: qup4 is function 1), and ST's FTM5 library as Xiaomi
 * ships it (fts_lib/ftsHardware.h, ftsSoftware.h, ftsIO.c, ftsCore.c: the opcodes, ADDR_DCHIP_ID 0x20000000,
 * ADDR_SYSTEM_RESET 0x20000024, ADDR_IER 0x20000029 = 0x41, ADDR_ICR 0x2000002D SPI4 bit 0x02, events 0x03 controller
 * ready, 0x13 enter, 0x23 motion, 0x33 leave, 0xF3 error).
 *
 * The coordinates: FTM5's event carries 12-bit x/y (x = (e3 & 0xf) << 8 | e2, y = e4 << 4 | e3 >> 4); this panel's
 * firmware reports "super resolution" (14400 x 32000 in the device tree) which does not fit 12 bits, so the layout is
 * a boot-arg (fts_layout=0 the 12-bit one, 1 16-bit little-endian e2..e3 / e4..e5) and the first events are logged raw.
 * fts_xmax= / fts_ymax= give the range (default 1440 x 3200 for layout 0, 14400 x 32000 for layout 1).
 *
 * Status: written, being tried on the phone.
 */
#include <stdint.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/startup.h>
#include <kern/thread.h>
#include <kern/thread_call.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/hakios.input.h>
#include <sys/systm.h>

extern vm_offset_t ml_io_map(vm_offset_t phys_addr, vm_size_t size);
extern vm_offset_t ml_io_map_wcomb(vm_offset_t phys_addr, vm_size_t size);
extern kern_return_t thread_terminate(thread_t thread);
extern void loader_log_putc(char c);

/* RPMh's command slots of the application processor: every driver that writes them takes this lock */
extern lck_mtx_t hakios_rsc_lock;

static int say(const char *format, ...) __printflike(1, 2);

/* a line into the kernel's log and the loader's (which the host can read while the kernel runs: xl log) */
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

static vm_offset_t tlmm, gcc, se, rsc, cmd_db;

static inline uint32_t
rd(vm_offset_t address)
{
	return *(volatile uint32_t *)address;
}

static inline void
wr(vm_offset_t address, uint32_t value)
{
	*(volatile uint32_t *)address = value;
}

static void
sleep_us(uint32_t us)
{
	delay_for_interval(us, NSEC_PER_USEC);
}

static void
sleep_ms(uint32_t ms)
{
	delay_for_interval(ms, NSEC_PER_MSEC);
}

/* ---- pins (TLMM) ------------------------------------------------------------------------------- */

#define TLMM_PHYS               0x0f100000UL
#define TLMM_SIZE               0x100000UL
#define GPIO_CFG(n)             (tlmm + 0x1000UL * (n))         /* [1:0] pull, [5:2] function, [8:6] drive, [9] output */
#define GPIO_IO(n)              (tlmm + 0x1000UL * (n) + 4)     /* bit 0 in, bit 1 out */
#define PULL_NONE               0
#define PULL_DOWN               1
#define PULL_UP                 3

#define PIN_MISO                16
#define PIN_MOSI                17
#define PIN_CLK                 18
#define PIN_CS                  19
#define PIN_RESET               20      /* low = in reset */
#define PIN_INT                 21      /* low = an event waits in the FIFO */
#define PIN_FUNCTION_SPI        1       /* "qup4" */

static void
gpio_configure(unsigned pin, unsigned function, unsigned pull, unsigned ma, bool output)
{
	wr(GPIO_CFG(pin), pull | function << 2 | (ma / 2 - 1) << 6 | (output ? 1u << 9 : 0));
}

static void
gpio_set(unsigned pin, bool high)
{
	wr(GPIO_IO(pin), high ? 2 : 0);
}

static bool
gpio_get(unsigned pin)
{
	return rd(GPIO_IO(pin)) & 1;
}

static void
gpio_output(unsigned pin, bool high, unsigned pull, unsigned ma)
{
	gpio_set(pin, high);            /* the level first, so that the pin never drives the wrong one */
	gpio_configure(pin, 0, pull, ma, true);
}

/* ---- the supplies (RPMh) ------------------------------------------------------------------------- */

#define CMD_DB_PHYS             0x80860000UL    /* aop_cmd_db_region */
#define CMD_DB_SIZE             0x20000UL
#define RSC_PHYS                0x17a20000UL    /* apps_rsc drv-2 */
#define RSC_SIZE                0x10000UL
#define TCS(reg)                (rsc + 0xd00 + (reg))           /* command slot set 0, an "active" one (tcs-config) */
#define TCS_IRQ_ENABLE          0x00
#define TCS_IRQ_STATUS          0x04
#define TCS_IRQ_CLEAR           0x08
#define TCS_WAIT_FOR_COMPLETION 0x10
#define TCS_CONTROL             0x14
#define TCS_CONTROL_ENABLE      (1u << 16)
#define TCS_CONTROL_TRIGGER     (1u << 24)
#define TCS_STATUS              0x18            /* 0 while busy */
#define TCS_CMD_ENABLE          0x1c
#define TCS_CMD_MSGID(n)        (0x30 + 20 * (n))
#define TCS_CMD_ADDR(n)         (0x34 + 20 * (n))
#define TCS_CMD_DATA(n)         (0x38 + 20 * (n))
#define MSGID_WRITE_4_BYTES     0x10008
#define MSGID_RESPONSE          0x100

#define VRM_VOLTAGE             0               /* a regulator's registers, from its address: millivolts */
#define VRM_ENABLE              4
#define VRM_MODE                8
#define VRM_MODE_LDO_HPM        7

struct cmd_db_slave {
	uint16_t id, header_offset, data_offset, count, version, reserved[3];
};
struct cmd_db_header {
	uint32_t version;
	uint8_t magic[4];
	struct cmd_db_slave slave[8];
	uint32_t checksum, reserved;
	uint8_t data[];
};
struct cmd_db_entry {
	char id[8];
	uint32_t priority[2];
	uint32_t address;
	uint16_t length, offset;
};

/* The RPMh address of a resource by its name in the command database the boot loader left; 0 = none. */
static uint32_t
rpmh_address(const char *name)
{
	const struct cmd_db_header *db = (const struct cmd_db_header *)cmd_db;
	char id[8] = { 0 };

	if (db->magic[0] != 0xdb || db->magic[1] != 0x30 || db->magic[2] != 0x03 || db->magic[3] != 0x0c) {
		say("fts: no command database (magic %02x %02x %02x %02x)\n", db->magic[0], db->magic[1], db->magic[2],
		    db->magic[3]);
		return 0;
	}
	strlcpy(id, name, sizeof(id));
	for (unsigned s = 0; s < 8; s++) {
		const struct cmd_db_slave *slave = &db->slave[s];
		const struct cmd_db_entry *entry = (const struct cmd_db_entry *)(db->data + slave->header_offset);

		if (slave->id == 0 || slave->header_offset >= CMD_DB_SIZE - 0x1000 || slave->count > 512) {
			continue;
		}
		for (unsigned i = 0; i < slave->count; i++) {
			if (memcmp(entry[i].id, id, sizeof(id)) == 0) {
				return entry[i].address;
			}
		}
	}
	return 0;
}

static bool
rpmh_wait(uint32_t reg, uint32_t mask, uint32_t value, const char *what)
{
	for (int i = 0; i < 2000; i++) {
		if ((rd(TCS(reg)) & mask) == value) {
			return true;
		}
		sleep_us(100);
	}
	say("fts: RPMh: timeout waiting for %s (register %#x = %#x)\n", what, reg, rd(TCS(reg)));
	return false;
}

/* Send up to three register writes to RPMh and wait until they are done (hakios.goodix.c's, the same slot set). */
static bool
rpmh_write(const uint32_t *address, const uint32_t *data, unsigned count)
{
	uint32_t irq_enable;
	bool done;

	lck_mtx_lock(&hakios_rsc_lock);
	irq_enable = rd(TCS(TCS_IRQ_ENABLE));
	for (int i = 0; rd(TCS(TCS_STATUS)) == 0; i++) {
		if (i > 2000) {
			say("fts: RPMh: the command slots stay busy\n");
			lck_mtx_unlock(&hakios_rsc_lock);
			return false;
		}
		sleep_us(100);
	}
	wr(TCS(TCS_CONTROL), rd(TCS(TCS_CONTROL)) & ~TCS_CONTROL_TRIGGER);
	wr(TCS(TCS_CONTROL), rd(TCS(TCS_CONTROL)) & ~TCS_CONTROL_ENABLE);
	wr(TCS(TCS_IRQ_CLEAR), 1);
	for (unsigned i = 0; i < count; i++) {
		wr(TCS(TCS_CMD_MSGID(i)), MSGID_WRITE_4_BYTES | MSGID_RESPONSE);
		wr(TCS(TCS_CMD_ADDR(i)), address[i]);
		wr(TCS(TCS_CMD_DATA(i)), data[i]);
	}
	wr(TCS(TCS_WAIT_FOR_COMPLETION), (1u << count) - 1);
	wr(TCS(TCS_CMD_ENABLE), (1u << count) - 1);
	wr(TCS(TCS_IRQ_ENABLE), irq_enable | 1);
	wr(TCS(TCS_CONTROL), TCS_CONTROL_ENABLE);
	wr(TCS(TCS_CONTROL), TCS_CONTROL_ENABLE | TCS_CONTROL_TRIGGER);

	done = rpmh_wait(TCS_IRQ_STATUS, 1, 1, "the request");
	wr(TCS(TCS_CONTROL), rd(TCS(TCS_CONTROL)) & ~TCS_CONTROL_TRIGGER);
	wr(TCS(TCS_CONTROL), rd(TCS(TCS_CONTROL)) & ~TCS_CONTROL_ENABLE);
	wr(TCS(TCS_CMD_ENABLE), 0);
	wr(TCS(TCS_WAIT_FOR_COMPLETION), 0);
	wr(TCS(TCS_IRQ_CLEAR), 1);
	wr(TCS(TCS_IRQ_ENABLE), irq_enable);
	lck_mtx_unlock(&hakios_rsc_lock);
	return done;
}

/* An LDO of the PM8350C on, at `mv`, in high-power mode. */
static bool
ldo_on(const char *name, uint32_t mv)
{
	uint32_t base = rpmh_address(name);
	uint32_t address[3] = { base + VRM_VOLTAGE, base + VRM_ENABLE, base + VRM_MODE };
	uint32_t data[3] = { mv, 1, VRM_MODE_LDO_HPM };

	/* addresses of regulators ("VRM") have 4 in bits 19:16; anything else is not what we are looking for */
	if (base == 0 || (base >> 16 & 0xf) != 4) {
		say("fts: RPMh: no regulator \"%s\" (address %#x)\n", name, base);
		return false;
	}
	if (!rpmh_write(address, data, 3)) {
		say("fts: RPMh: %s (%#x) did not take the request\n", name, base);
		return false;
	}
	say("fts: %s on, %u mV (RPMh %#x)\n", name, mv, base);
	return true;
}

/* ---- clocks (GCC, gcc-sm8450.c) ------------------------------------------------------------------- */

#define GCC_PHYS                0x00100000UL
#define GCC_SIZE                0x1f0000UL
#define GCC_VOTE                (gcc + 0x62008)         /* the application processor's votes */
#define VOTE_QUP0_M_AHB         (1u << 6)
#define VOTE_QUP0_S_AHB         (1u << 7)
#define VOTE_QUP0_CORE          (1u << 8)
#define VOTE_QUP0_CORE_2X       (1u << 9)
#define VOTE_QUP0_SE4           (1u << 14)
#define GCC_QUP0_M_AHB_CBCR     (gcc + 0x27004)         /* bit 31: the clock is off */
#define GCC_QUP0_S_AHB_CBCR     (gcc + 0x27008)
#define GCC_QUP0_SE4_CBCR       (gcc + 0x274dc)
#define GCC_QUP0_SE4_CMD        (gcc + 0x274e4)         /* bit 0: take the new configuration */
#define GCC_QUP0_SE4_CFG        (gcc + 0x274e8)         /* [4:0] 2*divider-1, [10:8] source, [13:12] mode */
#define GCC_QUP0_SE4_DFSR       (gcc + 0x274f8)         /* bit 0: the engine chooses among preset rates itself */
#define GCC_QUP0_SE4_PERF_CFG(l) (gcc + 0x27500 + 4 * (l))
#define GCC_QUP0_SE4_PERF_M(l)  (gcc + 0x27540 + 4 * (l))
#define GCC_QUP0_SE4_PERF_N(l)  (gcc + 0x27580 + 4 * (l))
#define CLOCK_OFF               (1u << 31)
#define XO_HZ                   19200000

static uint32_t se_source_hz, se_clock_select;

static uint32_t
rcg_rate(uint32_t cfg, uint32_t m, uint32_t not_n_minus_m)
{
	/* gcc_parent_map_0: 0 the crystal, 1 GPLL0 (600 MHz), 6 GPLL0 out even (300 MHz) */
	static const uint32_t parent[8] = { XO_HZ, 600000000, 0, 0, 0, 0, 300000000, 0 };
	uint64_t hz = parent[cfg >> 8 & 7];
	uint32_t divider = cfg & 0x1f, mode = cfg >> 12 & 3;

	if (divider) {
		hz = hz * 2 / (divider + 1);
	}
	if (mode) {
		uint32_t n = (~not_n_minus_m & 0xffff) + (m & 0xffff);

		if (n) {
			hz = hz * (m & 0xffff) / n;
		}
	}
	return (uint32_t)hz;
}

static bool
clocks_on(void)
{
	wr(GCC_VOTE, rd(GCC_VOTE) | VOTE_QUP0_CORE_2X | VOTE_QUP0_CORE | VOTE_QUP0_M_AHB | VOTE_QUP0_S_AHB);
	if (rd(GCC_QUP0_SE4_DFSR) & 1) {
		/* preset rates: the lowest that is at least 4 MHz */
		for (uint32_t level = 0; level < 8; level++) {
			uint32_t hz = rcg_rate(rd(GCC_QUP0_SE4_PERF_CFG(level)), rd(GCC_QUP0_SE4_PERF_M(level)),
			    rd(GCC_QUP0_SE4_PERF_N(level)));

			if (hz >= 4000000 && (se_source_hz == 0 || hz < se_source_hz)) {
				se_source_hz = hz;
				se_clock_select = level;
			}
		}
		if (se_source_hz == 0) {
			say("fts: no usable preset clock rate\n");
			return false;
		}
	} else {
		/* the crystal, undivided: nothing else has to be running */
		wr(GCC_QUP0_SE4_CFG, (rd(GCC_QUP0_SE4_CFG) & ~0x371fu) | 1);
		wr(GCC_QUP0_SE4_CMD, rd(GCC_QUP0_SE4_CMD) | 1);
		for (int i = 0; i < 500 && (rd(GCC_QUP0_SE4_CMD) & 1); i++) {
			sleep_us(10);
		}
		if (rd(GCC_QUP0_SE4_CMD) & 1) {
			say("fts: the serial engine's clock does not take its configuration (%#x)\n", rd(GCC_QUP0_SE4_CMD));
			return false;
		}
		se_source_hz = XO_HZ;
		se_clock_select = 0;
	}
	wr(GCC_VOTE, rd(GCC_VOTE) | VOTE_QUP0_SE4);
	for (int i = 0; i < 1000; i++) {
		if (!((rd(GCC_QUP0_M_AHB_CBCR) | rd(GCC_QUP0_S_AHB_CBCR) | rd(GCC_QUP0_SE4_CBCR)) & CLOCK_OFF)) {
			return true;
		}
		sleep_us(10);
	}
	say("fts: clocks stay off: %#x %#x %#x\n", rd(GCC_QUP0_M_AHB_CBCR), rd(GCC_QUP0_S_AHB_CBCR), rd(GCC_QUP0_SE4_CBCR));
	return false;
}

/* ---- SPI through the serial engine (GENI), hakios.goodix.c's ---------------------------------------- */

#define SE_PHYS                 0x00990000UL    /* QUP wrap 0, serial engine 4 */
#define SE_SIZE                 0x4000UL
#define GENI_FORCE_DEFAULT      (se + 0x020)
#define GENI_OUTPUT_CTRL        (se + 0x024)
#define GENI_CGC_CTRL           (se + 0x028)
#define GENI_STATUS             (se + 0x040)
#define GENI_SER_M_CLK_CFG      (se + 0x048)
#define GENI_IF_DISABLE_RO      (se + 0x064)
#define GENI_FW_REVISION_RO     (se + 0x068)    /* [15:8] protocol: 1 = SPI */
#define GENI_CLK_SEL            (se + 0x07c)
#define SPI_CPHA                (se + 0x224)
#define SPI_LOOPBACK            (se + 0x22c)
#define SPI_CPOL                (se + 0x230)
#define SPI_DEMUX_OUTPUT_INV    (se + 0x24c)
#define SPI_DEMUX_SEL           (se + 0x250)
#define GENI_BYTE_GRAN          (se + 0x254)
#define GENI_DMA_MODE_EN        (se + 0x258)
#define SPI_TRANS_CFG           (se + 0x25c)
#define GENI_TX_PACKING_CFG0    (se + 0x260)
#define GENI_TX_PACKING_CFG1    (se + 0x264)
#define SPI_WORD_LEN            (se + 0x268)
#define SPI_TX_TRANS_LEN        (se + 0x26c)
#define SPI_RX_TRANS_LEN        (se + 0x270)
#define SPI_DELAY_COUNTERS      (se + 0x278)
#define GENI_RX_PACKING_CFG0    (se + 0x284)
#define GENI_RX_PACKING_CFG1    (se + 0x288)
#define GENI_M_CMD0             (se + 0x600)
#define GENI_M_CMD_CTRL         (se + 0x604)
#define GENI_M_IRQ_STATUS       (se + 0x610)
#define GENI_M_IRQ_EN           (se + 0x614)
#define GENI_M_IRQ_CLEAR        (se + 0x618)
#define GENI_S_IRQ_CLEAR        (se + 0x648)
#define GENI_TX_FIFO            (se + 0x700)
#define GENI_RX_FIFO            (se + 0x780)
#define GENI_TX_FIFO_STATUS     (se + 0x800)
#define GENI_RX_FIFO_STATUS     (se + 0x804)
#define GENI_TX_WATERMARK       (se + 0x80c)
#define GENI_RX_WATERMARK       (se + 0x810)
#define GENI_RX_RFR_WATERMARK   (se + 0x814)
#define SE_DMA_TX_IRQ_CLR       (se + 0xc44)
#define SE_DMA_RX_IRQ_CLR       (se + 0xd44)
#define SE_GSI_EVENT_EN         (se + 0xe18)
#define SE_IRQ_EN               (se + 0xe1c)
#define SE_HW_PARAM_0           (se + 0xe24)    /* [21:16] FIFO depth in words */
#define SE_DMA_GENERAL_CFG      (se + 0xe30)

#define M_CMD_DONE              (1u << 0)
#define M_CMD_CANCEL            (1u << 4)
#define M_CMD_ABORT             (1u << 5)
#define M_ERRORS                ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 24) | (1u << 25) | (1u << 28) | (1u << 29))
#define SPI_FULL_DUPLEX         (3u << 27)

static uint32_t fifo_depth;

/* NULL = ready; otherwise why the engine cannot be used */
static const char *
geni_spi_init(uint32_t hz)
{
	uint32_t divider;

	if ((rd(GENI_FW_REVISION_RO) >> 8 & 0xff) != 1) {
		return "the serial engine has no SPI firmware";
	}
	if (rd(GENI_IF_DISABLE_RO) & 1) {
		return "the serial engine's FIFO interface is disabled";
	}
	fifo_depth = rd(SE_HW_PARAM_0) >> 16 & 0x3f;
	if (fifo_depth < 4) {
		return "the serial engine reports no FIFO";
	}
	wr(SE_GSI_EVENT_EN, 0);
	wr(GENI_M_IRQ_CLEAR, 0xffffffff);
	wr(GENI_S_IRQ_CLEAR, 0xffffffff);
	wr(SE_DMA_TX_IRQ_CLR, 0xffffffff);
	wr(SE_DMA_RX_IRQ_CLR, 0xffffffff);
	wr(GENI_CGC_CTRL, rd(GENI_CGC_CTRL) | 0x7f);
	wr(SE_DMA_GENERAL_CFG, rd(SE_DMA_GENERAL_CFG) | 0xf);
	wr(GENI_OUTPUT_CTRL, 0x7f);
	wr(GENI_FORCE_DEFAULT, 1);
	wr(GENI_DMA_MODE_EN, rd(GENI_DMA_MODE_EN) & ~1u);
	wr(GENI_RX_WATERMARK, fifo_depth - 3);
	wr(GENI_RX_RFR_WATERMARK, fifo_depth - 2);
	wr(GENI_TX_WATERMARK, 0);
	wr(SE_IRQ_EN, rd(SE_IRQ_EN) | 0xf);
	wr(GENI_M_IRQ_EN, rd(GENI_M_IRQ_EN) | 0x7fc0007f);

	/* mode 0, chip select 0, 8 bits, most significant first, four bytes in a FIFO word */
	wr(SPI_LOOPBACK, 0);
	wr(SPI_DEMUX_SEL, 0);
	wr(SPI_CPHA, 0);
	wr(SPI_CPOL, 0);
	wr(SPI_DEMUX_OUTPUT_INV, 0);
	wr(SPI_TRANS_CFG, rd(SPI_TRANS_CFG) & ~2u);
	wr(SPI_DELAY_COUNTERS, 0);
	wr(GENI_TX_PACKING_CFG0, 0x0007f8fe);
	wr(GENI_TX_PACKING_CFG1, 0x000ffefe);
	wr(GENI_RX_PACKING_CFG0, 0x0007f8fe);
	wr(GENI_RX_PACKING_CFG1, 0x000ffefe);
	wr(GENI_BYTE_GRAN, 0);
	wr(SPI_WORD_LEN, 8 - 4);

	divider = (se_source_hz + hz - 1) / hz;
	wr(GENI_CLK_SEL, se_clock_select & 7);
	wr(GENI_SER_M_CLK_CFG, (divider ? divider : 1) << 4 | 1);
	return NULL;
}

static void
geni_drain(uint8_t *rx, uint32_t length, uint32_t *received)
{
	uint32_t status = rd(GENI_RX_FIFO_STATUS), words = status & 0x01ffffff, bytes = words * 4;

	if (status & 0x80000000u) {
		uint32_t valid = status >> 28 & 7;

		if (valid && valid < 4) {
			bytes -= 4 - valid;
		}
	}
	for (uint32_t i = 0; i < words; i++) {
		uint32_t word = rd(GENI_RX_FIFO);

		for (int j = 0; j < 4 && bytes; j++, bytes--) {
			if (*received < length) {
				if (rx) {
					rx[*received] = (uint8_t)(word >> (8 * j));
				}
				(*received)++;
			}
		}
	}
}

static void
geni_recover(void)
{
	wr(GENI_M_CMD_CTRL, 1u << 2);
	for (int i = 0; i < 2000 && !(rd(GENI_M_IRQ_STATUS) & M_CMD_CANCEL); i++) {
		sleep_us(100);
	}
	if (!(rd(GENI_M_IRQ_STATUS) & M_CMD_CANCEL)) {
		wr(GENI_M_CMD_CTRL, 1u << 1);
		for (int i = 0; i < 2000 && !(rd(GENI_M_IRQ_STATUS) & M_CMD_ABORT); i++) {
			sleep_us(100);
		}
	}
	for (int i = 0; i < 64 && (rd(GENI_RX_FIFO_STATUS) & 0x01ffffff); i++) {
		(void)rd(GENI_RX_FIFO);
	}
	wr(GENI_M_IRQ_CLEAR, 0xffffffff);
}

/* One transfer with the chip selected throughout: `length` bytes out (zeros without tx) and as many in. */
static bool
geni_transfer(const uint8_t *tx, uint8_t *rx, uint32_t length)
{
	static unsigned complaints;
	uint32_t sent = 0, received = 0, status = 0;
	uint64_t deadline;

	for (int i = 0; rd(GENI_STATUS) & 1; i++) {
		if (i > 2000) {
			geni_recover();
			break;
		}
		sleep_us(100);
	}
	wr(GENI_M_IRQ_CLEAR, 0xffffffff);
	wr(SPI_TX_TRANS_LEN, length);
	wr(SPI_RX_TRANS_LEN, length);
	wr(GENI_M_CMD0, SPI_FULL_DUPLEX);
	clock_interval_to_deadline(200, NSEC_PER_MSEC, &deadline);
	while (mach_absolute_time() < deadline) {
		while (sent < length && (rd(GENI_TX_FIFO_STATUS) & 0x0fffffff) + 1 < fifo_depth) {
			uint32_t word = 0;

			for (int j = 0; j < 4 && sent < length; j++, sent++) {
				word |= (uint32_t)(tx ? tx[sent] : 0) << (8 * j);
			}
			wr(GENI_TX_FIFO, word);
		}
		status = rd(GENI_M_IRQ_STATUS);
		geni_drain(rx, length, &received);
		if (status & M_ERRORS) {
			break;
		}
		if (status & M_CMD_DONE) {
			geni_drain(rx, length, &received);
			wr(GENI_M_IRQ_CLEAR, status);
			if (received == length) {
				return true;
			}
			break;
		}
	}
	if (complaints++ < 8) {
		say("fts: SPI transfer of %u bytes failed: status %#x, sent %u, received %u\n", length, status, sent, received);
	}
	geni_recover();
	return false;
}

/* ---- SPI by hand, on the same pins ----------------------------------------------------------------- */

static unsigned bitbang_in = PIN_MISO, bitbang_out = PIN_MOSI;

static void
bitbang_init(void)
{
	gpio_output(PIN_CS, true, PULL_NONE, 6);
	gpio_output(PIN_CLK, false, PULL_NONE, 6);
	gpio_output(bitbang_out, false, PULL_NONE, 6);
	gpio_configure(bitbang_in, 0, PULL_NONE, 2, false);
}

static bool
bitbang_transfer(const uint8_t *tx, uint8_t *rx, uint32_t length)
{
	gpio_set(PIN_CS, false);
	sleep_us(2);
	for (uint32_t i = 0; i < length; i++) {
		uint8_t out = tx ? tx[i] : 0, in = 0;

		for (int bit = 7; bit >= 0; bit--) {
			gpio_set(bitbang_out, out >> bit & 1);
			gpio_set(PIN_CLK, true);
			in = (uint8_t)(in << 1 | gpio_get(bitbang_in));
			gpio_set(PIN_CLK, false);
		}
		if (rx) {
			rx[i] = in;
		}
	}
	sleep_us(10);            /* SPI_DELAY_CS */
	gpio_set(PIN_CS, true);
	return true;
}

static bool (*spi_transfer)(const uint8_t *tx, uint8_t *rx, uint32_t length);

/* ---- the FTM5 chip ---------------------------------------------------------------------------------- */

#define FTS_CMD_HW_REG_R        0xfb
#define FTS_CMD_HW_REG_W        0xfa
#define FTS_CMD_FIFO_READ       0x87            /* FIFO_CMD_READONE over SPI */
#define FTS_CMD_SCAN_MODE       0xa0
#define SCAN_MODE_ACTIVE        0x00
#define ADDR_DCHIP_ID           0x20000000u
#define ADDR_DCHIP_FW_VER       0x20000004u
#define ADDR_SYSTEM_RESET       0x20000024u
#define ADDR_IER                0x20000029u
#define ADDR_ICR                0x2000002du
#define SYSTEM_RESET_VALUE      0x81
#define IER_ENABLE              0x41
#define SPI4_MASK               0x02
#define FIFO_EVENT_SIZE         8
#define FIFO_DEPTH              32
#define EVT_ID_CONTROLLER_READY 0x03
#define EVT_ID_ENTER_POINT      0x13
#define EVT_ID_MOTION_POINT     0x23
#define EVT_ID_LEAVE_POINT      0x33
#define EVT_ID_ERROR            0xf3
#define FTS_MAX_TOUCHES         10

static uint8_t spi_tx[64], spi_rx[64];

/* hardware register read: 0xFB, the address (most significant byte first), then a dummy byte and `length` bytes */
static bool
fts_reg_read(uint32_t address, uint8_t *data, uint32_t length)
{
	uint32_t head = 5 + 1;

	if (length > sizeof(spi_tx) - head) {
		return false;
	}
	memset(spi_tx, 0, head + length);
	spi_tx[0] = FTS_CMD_HW_REG_R;
	spi_tx[1] = (uint8_t)(address >> 24);
	spi_tx[2] = (uint8_t)(address >> 16);
	spi_tx[3] = (uint8_t)(address >> 8);
	spi_tx[4] = (uint8_t)address;
	if (!spi_transfer(spi_tx, spi_rx, head + length)) {
		return false;
	}
	memcpy(data, spi_rx + head, length);
	return true;
}

static bool
fts_reg_write(uint32_t address, const uint8_t *data, uint32_t length)
{
	if (length > sizeof(spi_tx) - 5) {
		return false;
	}
	spi_tx[0] = FTS_CMD_HW_REG_W;
	spi_tx[1] = (uint8_t)(address >> 24);
	spi_tx[2] = (uint8_t)(address >> 16);
	spi_tx[3] = (uint8_t)(address >> 8);
	spi_tx[4] = (uint8_t)address;
	memcpy(spi_tx + 5, data, length);
	return spi_transfer(spi_tx, NULL, 5 + length);
}

static bool
fts_command(const uint8_t *command, uint32_t length)
{
	if (length > sizeof(spi_tx)) {
		return false;
	}
	memcpy(spi_tx, command, length);
	return spi_transfer(spi_tx, NULL, length);
}

/* one event from the FIFO (all zeros when it is empty) */
static bool
fts_read_event(uint8_t *event)
{
	memset(spi_tx, 0, 2 + FIFO_EVENT_SIZE);
	spi_tx[0] = FTS_CMD_FIFO_READ;
	if (!spi_transfer(spi_tx, spi_rx, 2 + FIFO_EVENT_SIZE)) {
		return false;
	}
	memcpy(event, spi_rx + 2, FIFO_EVENT_SIZE);
	return true;
}

static uint32_t layout, max_x, max_y, flip, raw_left = 60;
static struct {
	uint32_t polls, events, touches, bad, last_x, last_y;
} seen;
static struct {
	bool down;
	uint32_t x, y;
} contact[FTS_MAX_TOUCHES];

static void
fts_point(const uint8_t *e)
{
	uint32_t id = e[1] >> 4, type = e[1] & 0xf, x, y;

	if (layout == 1) {
		x = (uint32_t)e[2] | (uint32_t)e[3] << 8;
		y = (uint32_t)e[4] | (uint32_t)e[5] << 8;
	} else {
		x = ((uint32_t)e[3] & 0xf) << 8 | e[2];
		y = (uint32_t)e[4] << 4 | e[3] >> 4;
	}
	if (id >= FTS_MAX_TOUCHES) {
		return;
	}
	seen.touches++;
	seen.last_x = x;
	seen.last_y = y;
	x = x >= max_x ? 65535 : x * 65535 / max_x;
	y = y >= max_y ? 65535 : y * 65535 / max_y;
	if (flip & 1) {
		x = 65535 - x;
	}
	if (flip & 2) {
		y = 65535 - y;
	}
	if (e[0] == EVT_ID_LEAVE_POINT) {
		/* the finger's last place: a leave event's own coordinates may be zeros (FTM5 library; spec by GPT, 3 November) */
		if (contact[id].down) {
			contact[id].down = false;
			hakios_touch_post(HAKIOS_TOUCH_UP, id, contact[id].x, contact[id].y);
		}
		return;
	}
	(void)type;
	if (!contact[id].down) {
		hakios_touch_post(HAKIOS_TOUCH_DOWN, id, x, y);
	} else if (contact[id].x != x || contact[id].y != y) {
		hakios_touch_post(HAKIOS_TOUCH_MOVE, id, x, y);
	}
	contact[id].down = true;
	contact[id].x = x;
	contact[id].y = y;
}

/* Everything that waits in the FIFO; false if the bus failed. */
static bool
fts_drain(const char *when)
{
	uint8_t e[FIFO_EVENT_SIZE];

	for (int i = 0; i < FIFO_DEPTH; i++) {
		if (!fts_read_event(e)) {
			return false;
		}
		if (e[0] == 0) {
			return true;
		}
		seen.events++;
		if (raw_left) {
			raw_left--;
			say("fts: %s event %02x %02x %02x %02x %02x %02x %02x %02x\n", when, e[0], e[1], e[2], e[3], e[4], e[5], e[6],
			    e[7]);
		}
		switch (e[0]) {
		case EVT_ID_ENTER_POINT:
		case EVT_ID_MOTION_POINT:
		case EVT_ID_LEAVE_POINT:
			fts_point(e);
			break;
		case EVT_ID_ERROR:
			seen.bad++;
			break;
		default:
			break;
		}
	}
	return true;
}

static void
show_state(const char *when)
{
	say("fts: %s: votes %#x, clocks %#x %#x %#x, rate cfg %#x dfs %#x; se fw %#x if %#x; pins miso/mosi/clk/cs %#x %#x %#x "
	    "%#x, reset %#x/%u, int %#x/%u\n", when, rd(GCC_VOTE), rd(GCC_QUP0_M_AHB_CBCR), rd(GCC_QUP0_S_AHB_CBCR),
	    rd(GCC_QUP0_SE4_CBCR), rd(GCC_QUP0_SE4_CFG), rd(GCC_QUP0_SE4_DFSR),
	    (rd(GCC_QUP0_SE4_CBCR) & CLOCK_OFF) ? 0xdeadu : rd(GENI_FW_REVISION_RO),
	    (rd(GCC_QUP0_SE4_CBCR) & CLOCK_OFF) ? 0xdeadu : rd(GENI_IF_DISABLE_RO), rd(GPIO_CFG(PIN_MISO)),
	    rd(GPIO_CFG(PIN_MOSI)), rd(GPIO_CFG(PIN_CLK)), rd(GPIO_CFG(PIN_CS)), rd(GPIO_CFG(PIN_RESET)),
	    rd(GPIO_IO(PIN_RESET)) & 1, rd(GPIO_CFG(PIN_INT)), rd(GPIO_IO(PIN_INT)) & 1);
}

/* reset, the 4-wire interface, the "controller ready" event, the chip's identity */
static bool
chip_probe(void)
{
	uint8_t id[8], spi4 = SPI4_MASK, e[FIFO_EVENT_SIZE];
	bool ready = false;

	gpio_output(PIN_RESET, false, PULL_UP, 8);
	sleep_ms(10);
	gpio_set(PIN_RESET, true);
	sleep_ms(50);
	fts_reg_write(ADDR_ICR, &spi4, 1);
	for (int i = 0; i < 100 && !ready; i++) {
		if (!fts_read_event(e)) {
			break;
		}
		if (e[0] != 0) {
			say("fts: after reset: event %02x %02x %02x %02x %02x %02x %02x %02x\n", e[0], e[1], e[2], e[3], e[4], e[5],
			    e[6], e[7]);
		}
		ready = e[0] == EVT_ID_CONTROLLER_READY;
		if (!ready) {
			sleep_ms(10);
		}
	}
	if (!fts_reg_read(ADDR_DCHIP_ID, id, sizeof(id))) {
		return false;
	}
	say("fts: chip id %02x %02x, fw %02x %02x, then %02x %02x %02x %02x (controller ready: %s)\n", id[0], id[1], id[4],
	    id[5], id[2], id[3], id[6], id[7], ready ? "seen" : "not seen");
	return id[0] == 0x36;
}

static bool
bring_up(void)
{
	const char *problem = "its clocks cannot be turned on";
	uint32_t spi_hz = 1000000;

	show_state("as found");
	gpio_output(PIN_RESET, false, PULL_UP, 8);
	gpio_configure(PIN_INT, 0, PULL_UP, 8, false);
	/* the I/O rail first, then the analog one (the vendor driver's order) */
	if (!ldo_on("ldoc2", 1800)) {
		say("fts: vdd is not on; the chip is left alone\n");
		return false;
	}
	sleep_ms(3);
	if (!ldo_on("ldoc9", 3300)) {
		say("fts: avdd is not on; the chip is left alone\n");
		return false;
	}
	sleep_ms(15);
	if (clocks_on()) {
		say("fts: serial engine: firmware %#x, interface %#x, parameters %#x, source clock %u Hz (select %u)\n",
		    rd(GENI_FW_REVISION_RO), rd(GENI_IF_DISABLE_RO), rd(SE_HW_PARAM_0), se_source_hz, se_clock_select);
		/* boot-arg fts_spi_hz=N (the device tree allows the chip 12 MHz; 1 MHz to begin with) */
		PE_parse_boot_argn("fts_spi_hz", &spi_hz, sizeof(spi_hz));
		if (spi_hz < 100000 || spi_hz > 12000000) {
			spi_hz = 1000000;
		}
		problem = geni_spi_init(spi_hz);
	}
	if (problem == NULL) {
		gpio_configure(PIN_MISO, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
		gpio_configure(PIN_MOSI, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
		gpio_configure(PIN_CLK, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
		gpio_configure(PIN_CS, PIN_FUNCTION_SPI, PULL_NONE, 6, false);
		spi_transfer = geni_transfer;
		show_state("powered, on the serial engine");
		say("fts: the bus at %u Hz\n", spi_hz);
		if (chip_probe()) {
			return true;
		}
		say("fts: no FTM5 answer through the serial engine; trying the pins by hand\n");
	} else {
		say("fts: %s; driving the pins by hand\n", problem);
	}
	spi_transfer = bitbang_transfer;
	for (int attempt = 0; attempt < 2; attempt++) {
		bitbang_in = attempt == 0 ? PIN_MISO : PIN_MOSI;
		bitbang_out = attempt == 0 ? PIN_MOSI : PIN_MISO;
		bitbang_init();
		if (chip_probe()) {
			say("fts: the chip answers on pins driven by hand (data in on gpio%u)\n", bitbang_in);
			return true;
		}
	}
	show_state("no answer");
	return false;
}

static void
fts_thread(__unused void *parameter, __unused wait_result_t result)
{
	static const uint8_t sense_off[3] = { FTS_CMD_SCAN_MODE, SCAN_MODE_ACTIVE, 0x00 };
	static const uint8_t sense_on[3] = { FTS_CMD_SCAN_MODE, SCAN_MODE_ACTIVE, 0x01 };
	uint8_t ier = IER_ENABLE;
	uint32_t poll_us = 8000;
	unsigned idle = 0;

	if (!bring_up()) {
		say("fts: no touch screen\n");
		thread_terminate(current_thread());
		return;
	}
	fts_drain("init");
	fts_reg_write(ADDR_IER, &ier, 1);
	fts_command(sense_off, sizeof(sense_off));
	sleep_ms(50);
	fts_command(sense_on, sizeof(sense_on));
	sleep_ms(20);
	fts_drain("sense on");
	PE_parse_boot_argn("fts_poll_us", &poll_us, sizeof(poll_us));
	if (poll_us < 1000 || poll_us > 100000) {
		poll_us = 8000;
	}
	say("fts: touch screen ready (layout %u, range %u x %u, flip %u); interrupt line %s, looked at every %u us\n",
	    layout, max_x, max_y, flip, gpio_get(PIN_INT) ? "high" : "low", poll_us);
	for (unsigned tick = 1;; tick++) {
		seen.polls++;
		/* the line is low while events wait; look anyway every 80 ms in case it is missed */
		if (!gpio_get(PIN_INT) || ++idle >= 80000 / poll_us) {
			idle = 0;
			fts_drain("touch");
		}
		if (tick % (30 * (1000000 / poll_us)) == 0) {
			say("fts: so far %u events in %u looks (%u errors), %u finger positions, the last raw at %u, %u; line %s\n",
			    seen.events, seen.polls, seen.bad, seen.touches, seen.last_x, seen.last_y, gpio_get(PIN_INT) ? "high" : "low");
		}
		sleep_us(poll_us);
	}
}

static void
fts_start(__unused thread_call_param_t p0, __unused thread_call_param_t p1)
{
	thread_t thread;

	if (kernel_thread_start(fts_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}

__startup_func
static void
fts_init(void)
{
	uint32_t enabled = 0, delay_s = 5;
	uint64_t deadline;

	if (!PE_parse_boot_argn("fts_touch", &enabled, sizeof(enabled)) || !enabled) {
		return;
	}
	layout = 1;                     /* this panel's: 16-bit little-endian, 14400 x 32000 (seen on the phone) */
	PE_parse_boot_argn("fts_layout", &layout, sizeof(layout));
	layout = layout == 1 ? 1 : 0;
	max_x = layout == 1 ? 14400 : 1440;
	max_y = layout == 1 ? 32000 : 3200;
	PE_parse_boot_argn("fts_xmax", &max_x, sizeof(max_x));
	PE_parse_boot_argn("fts_ymax", &max_y, sizeof(max_y));
	if (max_x == 0 || max_y == 0) {
		max_x = 1440;
		max_y = 3200;
	}
	PE_parse_boot_argn("fts_flip", &flip, sizeof(flip));
	PE_parse_boot_argn("fts_delay", &delay_s, sizeof(delay_s));
	tlmm = ml_io_map(TLMM_PHYS, TLMM_SIZE);
	gcc = ml_io_map(GCC_PHYS, GCC_SIZE);
	se = ml_io_map(SE_PHYS, SE_SIZE);
	rsc = ml_io_map(RSC_PHYS, RSC_SIZE);
	cmd_db = ml_io_map_wcomb(CMD_DB_PHYS, CMD_DB_SIZE);      /* memory, not registers: no alignment rules */
	if (!tlmm || !gcc || !se || !rsc || !cmd_db) {
		say("fts: could not map the registers; off\n");
		return;
	}
	say("fts: the touch screen in %u s (fts_touch=1)\n", delay_s);
	clock_interval_to_deadline(delay_s > 60 ? 60 : delay_s, NSEC_PER_SEC, &deadline);
	thread_call_enter_delayed(thread_call_allocate(fts_start, NULL), deadline);
}
STARTUP(EARLY_BOOT, STARTUP_RANK_LAST, fts_init);
