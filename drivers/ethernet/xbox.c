#include "etherboot.h"
#include "include/consts.h"
#include "lib/time/timeManagement.h"

extern uint8_t PciReadByte(unsigned int bus, unsigned int dev, unsigned int func, unsigned int reg_off);
extern uint32_t PciReadDword(unsigned int bus, unsigned int dev, unsigned int func, unsigned int reg_off);
extern void PciWriteByte(unsigned int bus, unsigned int dev, unsigned int func, unsigned int reg_off, uint8_t value);

#define PCI_VENDOR_ID		0x00
#define PCI_LATENCY_TIMER	0x0d
#define NFORCE_ETHERNET		0x01C310DE /* Device ID, vendor ID */

const unsigned long virt_offset = 0;

/* The card is always at the same place. BootPciPeripheralInitialization() enables it and sets
 * its address. Returns 0 if it isn't there.
 */
int find_card(void)
{
	if (PciReadDword(BUS_0, DEV_4, FUNC_0, PCI_VENDOR_ID) != NFORCE_ETHERNET)
		return 0;

	if (PciReadByte(BUS_0, DEV_4, FUNC_0, PCI_LATENCY_TIMER) < 32)
		PciWriteByte(BUS_0, DEV_4, FUNC_0, PCI_LATENCY_TIMER, 32);
	return 1;
}

static __inline uint32_t IoInputDword(uint16_t wAds) {
  uint32_t _v;

  __asm__ __volatile__ ("inl %w1,%0":"=a" (_v):"Nd" (wAds));
  return _v;
}
unsigned long currticks(void)
{
	return IoInputDword(0x8008);
}

void udelay(unsigned int usecs)
{
	wait_us_blocking(usecs);
}
