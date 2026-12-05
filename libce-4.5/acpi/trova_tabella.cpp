#include "../internal.h"
#include "../include/smp_hw.h"

namespace acpi {

	paddr trova_tabella(paddr rsdp, const char* signature, natl min_length)
	{
		paddr root = 0;	// indirizzo della RSDT o dell'XSDT
		natl dim_entry = 4;	// byte per entry: 4 nella RSDT, 8 nell'XSDT
		const char* nome = "RSDT";

		// i primi 20 byte della RSDP si leggono sempre: devono stare
		// nella finestra FM (per esempio, rsdp = 0 è nella pagina 0)
		if (!in_fm_window(rsdp, RSDP_CHECKSUM_V1)) {
			flog(LOG_WARN, "acpi: RSDP a %llx fuori dalla finestra FM", static_cast<unsigned long long>(rsdp));
			return 0;
		}
		// dalla revisione 2 la RSDP contiene anche l'indirizzo a 64 bit
		// dell'XSDT, da preferire alla RSDT se c'è
		if (*ptr_cast<const natb>(rsdp + RSDP_REVISION) >= 2 && in_fm_window(rsdp, RSDP_DIM_V2)) {
			paddr xsdt = read64(rsdp + RSDP_XSDT); // legge l'indirizzo a 64 bit dell'XSDT
			if (xsdt != 0) {
				if (tabella_valida(xsdt, "XSDT", HDR_DIM)) {
					root = xsdt;
					dim_entry = 8;
					nome = "XSDT";
				} else {
					// Si ripiega sulla RSDT
					flog(LOG_WARN, "acpi: XSDT non valida, uso la RSDT");
				}
			}
		}

		// altrimenti la RSDT, il cui indirizzo è a 32 bit all'offset 16
		if (root == 0) {
			root = read32(rsdp + RSDP_RSDT); // legge l'indirizzo a 32 bit della RSDT
			if (!tabella_valida(root, "RSDT", HDR_DIM))
				return 0;
		}

		// Le entry seguono l'header.
		// tabella_valida ha già controllato che Length sia almeno HDR_DIM
		// e che tutta la tabella sia accessibile.
		natl n_entry = (read32(root + HDR_LENGTH) - HDR_DIM) / dim_entry; // numero di entry
		flog(LOG_DEBUG, "acpi: %s a %llx, %u voci", nome, static_cast<unsigned long long>(root), n_entry);

		for (natl i = 0; i < n_entry; i++) {
			paddr entry = root + HDR_DIM + i * dim_entry; // indirizzo della entry i-esima
			paddr table = (dim_entry == 8) ? read64(entry) : read32(entry);
			// una entry nella pagina 0 o oltre 4 GiB non si può leggere
			if (!in_fm_window(table, HDR_DIM)) {
				flog(LOG_WARN, "acpi: voce %u della %s (%llx) fuori dalla finestra FM, ignorata",
					i, nome, static_cast<unsigned long long>(table));
				continue;
			}
			// le tabelle con un'altra firma si saltano
			if (!check_signature(table, signature, 4))
				continue;
			if (tabella_valida(table, signature, min_length))
				return table;
			// firma giusta ma tabella non valida: si prova la entry successiva
		}
		return 0;
	}

}
