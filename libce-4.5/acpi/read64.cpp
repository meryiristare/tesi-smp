#include "../internal.h"

namespace acpi {

	natq read64(paddr addr)
	{
		// due metà little endian, prima la parte bassa 
		// le voci dell'XSDT iniziano all'offset 36
		return read32(addr) | static_cast<natq>(read32(addr + 4)) << 32;
	}

}
