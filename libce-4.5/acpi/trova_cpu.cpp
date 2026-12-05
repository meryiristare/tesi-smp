#include "../internal.h"
#include "../include/smp_hw.h"

namespace acpi {

	bool trova_cpu(natb apic_id[], natl capacity, info_madt& info)
	{
		// primo anello della catena: la RSDP
		paddr rsdp = trova_rsdp();

		if (rsdp == 0) {
			flog(LOG_WARN, "acpi: RSDP non trovata");
			return false;
		}

		flog(LOG_DEBUG, "acpi: RSDP a %llx, revisione %u", 
			 static_cast<unsigned long long>(rsdp),
			*ptr_cast<const natb>(rsdp + RSDP_REVISION));

		// la MADT ha la firma "APIC" ed è lunga almeno quanto l'header e i
		// suoi campi fissi (44 byte)
		paddr madt = trova_tabella(rsdp, "APIC", MADT_STRUCT);

		if (madt == 0) {
			flog(LOG_WARN, "acpi: MADT non trovata o non valida");
			return false;
		}
		
		flog(LOG_DEBUG, "acpi: MADT a %llx, lunghezza %u, revisione %u, LAPIC a %x",
			static_cast<unsigned long long>(madt), read32(madt + HDR_LENGTH),
			*ptr_cast<const natb>(madt + HDR_REVISION),
			read32(madt + MADT_LAPIC_ADDR));

		// trova_tabella ha già controllato la MADT con tabella_valida,
		// come leggi_madt richiede
		return leggi_madt(madt, apic_id, capacity, info);
	}

}
