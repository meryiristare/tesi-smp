#include "../internal.h"

namespace acpi {

	bool check_signature(paddr addr, const char* signature, natl n)
	{
		// confronto byte per byte (libce non ha memcmp)
		const natb* p = ptr_cast<const natb>(addr);
		for (natl i = 0; i < n; i++)
			if (p[i] != static_cast<natb>(signature[i]))
				return false;
		return true;
	}

}
