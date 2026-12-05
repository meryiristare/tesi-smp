#include "../internal.h"
#include "../include/smp_hw.h"

namespace acpi {

	bool tabella_valida(paddr addr, const char* signature, natl min_length)
	{
		// l'header comune (36 byte) si legge prima di conoscere la
		// lunghezza: deve stare nella finestra FM, altrimenti la 
		// lettura causerebbe un page fault
		if (!in_fm_window(addr, HDR_DIM)) {
			flog(LOG_WARN, "acpi: tabella %.4s a %llx: fuori dalla finestra FM",
				signature, static_cast<unsigned long long>(addr));
			return false;
		}
		// Signature: 4 caratteri ASCII all'offset 0
		if (!check_signature(addr, signature, 4)) {
			flog(LOG_WARN, "acpi: tabella %.4s a %llx: firma errata", signature, static_cast<unsigned long long>(addr));
			return false;
		}
		// Length comprende l'header. LUNG_MAX evita di sommare milioni 
		// di byte se il campo è corrotto.
		// La tabella intera deve stare nella finestra FM.
		natl l = read32(addr + HDR_LENGTH); // legge la lunghezza della tabella
		if (l < min_length || l < HDR_DIM || l > LUNG_MAX || !in_fm_window(addr, l)) {
			flog(LOG_WARN, "acpi: tabella %.4s a %llx: lunghezza %u non valida", signature, static_cast<unsigned long long>(addr), l);
			return false;
		}
		
		// Controlla il checksum
		if (!checksum(addr, l)) {
			flog(LOG_WARN, "acpi: tabella %.4s a %llx: checksum errata",
				signature, static_cast<unsigned long long>(addr));
			return false;
		}
		return true;
	}

}
