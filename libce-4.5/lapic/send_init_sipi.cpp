#include "../internal.h"
#include "../include/smp_hw.h"

namespace lapic {

	// Attesa di circa n microsecondi: ogni scrittura sulla porta 0x80 (usata
	// dal BIOS per i codici di diagnostica), a cui non risponde nessun
	// dispositivo, e dura circa 1 us. Il tempo è approssimato. L'SDM consiglia
	// di misurarlo con un timer, ma in questo caso basta così perché il codice
	// su QEMU gli AP partono anche senza queste attese.
	static void attendi_circa_us(natl n)
	{
		for (natl k = 0; k < n; k++)
			outputb(0, 0x80);
	}

	bool send_init_sipi(natb dest, natb vector)
	{
		// i vettori A0h-BFh sono riservati
		if (vector >= 0xA0 && vector <= 0xBF)
			return false;
		// INIT: l'AP passa nello stato wait-for-SIPI, l'unico in cui
		// accetta una Startup IPI. INIT e SIPI non vengono ritrasmessi:
		// dopo ognuna si controlla che sia partita.
		if (!send_ipi(dest, ICR_INIT) || !wait_icr())
			return false;
		attendi_circa_us(10000); // 10 ms

		// Due Startup IPI: la seconda viene inviata sempre perché se la prima
		// si perde non viene ritrasmessa e se l'AP è già partito, ignora la
		// seconda.
		for (natl n = 0; n < 2; n++) {
			if (!send_ipi(dest, ICR_SIPI | vector) || !wait_icr())
				return false;
			attendi_circa_us(200); // 200 µs
		}
		return true;
	}

}
