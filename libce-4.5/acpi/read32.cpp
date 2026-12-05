#include "../internal.h"

namespace acpi {

	natl read32(paddr addr)
	{
		// I campi delle tabelle ACPI sono little endian: il primo byte è
		// il meno significativo
		const natb* p = ptr_cast<const natb>(addr);
		// il cast del quarto byte evita che lo spostamento di 24 posti
		// avvenga su un int con segno
		return p[0] | p[1] << 8 | p[2] << 16 | static_cast<natl>(p[3]) << 24;
	}

}
