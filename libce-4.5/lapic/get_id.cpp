#include "../internal.h"
#include "../include/smp_hw.h"

namespace lapic {

	natb get_id()
	{
		// in modo xAPIC l'APIC ID occupa i bit 31:24 del registro OFF_ID,
		// i bit 23:0 sono riservati.
		return static_cast<natb>(read_reg(OFF_ID) >> 24);
	}

}
