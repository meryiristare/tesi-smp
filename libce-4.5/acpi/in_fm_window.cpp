#include "../internal.h"

namespace acpi {

	bool in_fm_window(paddr addr, natq n)
	{
		// La finestra FM mappa [DIM_PAGINA, 4 GiB): la pagina 0 non è
		// mappata, per intercettare i puntatori nulli, e oltre 4 GiB non
		// c'è nulla. Leggere fuori da qui causerebbe un page fault.
		// La condizione non calcola addr + n, che con un valore letto da una
		// tabella corrotta potrebbe traboccare.
		return addr >= DIM_PAGINA && n <= 4*GiB && addr <= 4*GiB - n;
	}

}
