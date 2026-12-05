#include "../internal.h"
#include "../include/smp_hw.h"

namespace acpi {

	paddr trova_rsdp()
	{
		// Zone di ricerca, nell'ordine della specifica: prima l'EBDA, poi
		// la ROM del BIOS. L'indirizzo dell'EBDA è scritto nella word a 
		// 0x40E, che sta nella pagina 0, non mappata: al suo posto si usa 
		// l'ultimo KiB sotto 640 KiB, che in QEMU è l'EBDA.
		static const paddr zone[][2] = {{ 0x9FC00, 0xA0000 }, { 0xE0000, 0x100000 },};

		for (natl z = 0; z < sizeof(zone) / sizeof(zone[0]); z++) {
			// passi di 16 byte
			// il candidato deve avere nella zona almeno i 20 byte della 
			// versione 1.0
			for (paddr a = zone[z][0]; a + RSDP_CHECKSUM_V1 <= zone[z][1]; a += 16) {
				// firma di 8 byte, con lo spazio finale
				if (!check_signature(a, "RSD PTR ", 8))
					continue;
				// la firma da sola potrebbe essere un dato qualunque: anche
				// i primi 20 byte devono sommare a 0
				if (!checksum(a, RSDP_CHECKSUM_V1))
					continue;
				// dalla revisione 2 la struttura è più lunga e ha una
				// seconda checksum su tutta la lunghezza
				if (*ptr_cast<const natb>(a + RSDP_REVISION) >= 2) {
					natl l = read32(a + RSDP_LENGTH);
					if (l < RSDP_DIM_V2 || l > LUNG_MAX || !in_fm_window(a, l) || !checksum(a, l))
						continue;
				}
				return a;
			}
		}
		return 0;
	}

}
