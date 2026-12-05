#include "../internal.h"
#include "../include/smp_hw.h"

namespace lapic {

	bool wait_icr()
	{
		// Il bit Delivery Status (12) dell'ICR vale 1 finché il Local APIC
		// non ha inviato l'IPI precedente, ed è in sola lettura.
		// L'attesa è limitata: per INIT e SIPI la specifica chiede di
		// controllare il bit e ammette di rinunciare se l'IPI non parte.
		// Qui il limite è un numero di letture, non un tempo.
		for (natl k = 0; k < ICR_MAX_LETTURE; k++) {
			if (!(read_reg(OFF_ICR_L) & ICR_PENDING)) return true;
			// Intel consiglia PAUSE in ogni ciclo di attesa attiva
			cpu_pause();
		}
		return false;
	}

}
