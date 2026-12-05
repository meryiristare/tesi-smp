#include "../internal.h"
#include "../include/smp_hw.h"

namespace lapic {

	void write_reg(natl off, natl val)
	{
		// stesso indirizzo e stesso puntatore volatile di read_reg(): una sola
		// scrittura a 32 bit.
		volatile natl* r = ptr_cast<volatile natl>(BASE + off);
		*r = val;
	}

}
