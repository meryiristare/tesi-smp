#include "../internal.h"
#include "../include/smp_hw.h"

namespace lapic {

	natl read_reg(natl off)
	{
		// Il registro sta all'indirizzo fisico BASE + off, che la finestra
		// FM mappa su sé stesso, con PCD e PWT (memoria non cacheable).
		volatile natl* r = ptr_cast<volatile natl>(BASE + off);
		return *r;
	}

}
