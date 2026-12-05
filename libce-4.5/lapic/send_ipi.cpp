#include "../internal.h"
#include "../include/smp_hw.h"

namespace lapic {

	bool send_ipi(natb dest, natl cmd)
	{
		// l'ICR contiene una sola richiesta alla volta: prima di un nuovo
		// invio il bit Delivery Status deve essere a 0. Se resta a 1 non si
		// scrive nulla e si restituisce false: decide il chiamante se
		// riprovare o rinunciare.
		if (!wait_icr())
			return false;
		// prima la parte alta: la destinazione è l'APIC ID, nei bit 63:56
		// dell'ICR, cioè nei bit 31:24 della dword alta
		write_reg(OFF_ICR_H, static_cast<natl>(dest) << 24);
		// poi la parte bassa: è questa scrittura a far partire l'IPI
		write_reg(OFF_ICR_L, cmd);
		return true;
	}

}
