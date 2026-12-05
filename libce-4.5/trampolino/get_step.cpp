#include "../internal.h"
#include "../include/smp_hw.h"

namespace trampolino {

	natb get_step(paddr pagina)
	{
		return *tramp_cell<natb>(pagina, tramp_step);
	}

}
