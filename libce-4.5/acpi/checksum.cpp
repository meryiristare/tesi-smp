#include "../internal.h"

namespace acpi {

	bool checksum(paddr addr, natl n)
	{
		// Checksum ACPI: la somma di tutti i byte, campo Checksum compreso,
		// deve valere 0 modulo 256. La somma in un natb si riduce da sola 
		// modulo 256.
		const natb* p = ptr_cast<const natb>(addr);
		natb s = 0;
		for (natl i = 0; i < n; i++)
			s += p[i];
		return s == 0;
	}

}
