#include "../internal.h"
#include "../include/smp_hw.h"

namespace acpi {

	// legge un byte all'indirizzo fisico addr
	static natb read8(paddr addr)
	{
		return *ptr_cast<const natb>(addr);
	}

	// Lunghezza minima di una struttura della MADT, secondo il tipo.
    // Per gli altri tipi bastano i 2 byte di tipo e lunghezza: è il
    // minimo che fa avanzare la scansione.
	static natl lung_minima(natl type)
	{
		switch (type) {
		case MADT_TYPE_LAPIC:	return LENGTH_LAPIC;
		case MADT_TYPE_IOAPIC:	return LENGTH_IOAPIC;
		case MADT_TYPE_ISO:		return LENGTH_ISO;
		case MADT_TYPE_LAPIC_OVR:	return LENGTH_LAPIC_OVR;
		case MADT_TYPE_X2APIC:	return LENGTH_X2APIC;
		default:		return 2;
		}
	}

	bool leggi_madt(paddr madt, natb apic_id[], natl capacity, info_madt& info)
	{
		info = info_madt{};

		// campi fissi della MADT: la revisione si registra ma non si controlla
		natl table_length = read32(madt + HDR_LENGTH);
		info.revision = read8(madt + HDR_REVISION);
		info.lapic_addr = read32(madt + MADT_LAPIC_ADDR);
		info.flags = read32(madt + MADT_FLAGS);

		// Le strutture seguono i campi fissi, una dopo l'altra, e ognuna
		// comincia con il tipo (byte 0) e la lunghezza (byte 1): per passare
		// alla successiva basta sommare la lunghezza, anche se il tipo è
		// sconosciuto.
		paddr fine = madt + table_length;
		paddr p = madt + MADT_STRUCT; // indirizzo fisico della prima struttura della MADT
		while (p < fine) {
			natl off = static_cast<natl>(p - madt);	// per i messaggi

			// servono almeno i 2 byte di tipo e lunghezza
			if (fine - p < 2) {
				flog(LOG_WARN, "acpi: MADT troncata all'offset %u", off);
				return false;
			}
			natb type = read8(p);
			natb length = read8(p + 1);
			// La lunghezza deve bastare per i campi del tipo e non uscire
			// dalla tabella: così non si legge mai oltre la MADT. Poiché
			// il minimo è almeno 2, p cresce a ogni giro e il ciclo
			// termina anche con una tabella corrotta.
			if (length < lung_minima(type) || length > fine - p) {
				flog(LOG_WARN, "acpi: MADT, struttura di tipo %u all'offset %u: "
					"lunghezza %u non valida", type, off, length);
				return false;
			}

			switch (type) {
			case MADT_TYPE_LAPIC: {
				// UID, APIC ID e flag
				natb uid = read8(p + 2);
				natb apic = read8(p + 3);
				natl flags = read32(p + 4);

				flog(LOG_DEBUG, "acpi: LAPIC uid=%u apic_id=%u flags=%x", uid, apic, flags);

				if (flags & LAPIC_ENABLED) {
					// FFh è la destinazione "tutte le CPU" e non può
					// identificarne una
					if (apic == 0xFF) {
						flog(LOG_WARN, "acpi: LAPIC con APIC ID FFh (uid %u) ignorato", uid);
						break;
					}
					// si conta anche quando il vettore è pieno, in questo modo
					// il chiamante saprà quante CPU non ha potuto copiare
					info.n_lapic++;
					// l'ordine della MADT è quello in cui la specifica
					// chiede di avviare le CPU, con il BSP per primo
					if (info.n_copiati < capacity)
						apic_id[info.n_copiati++] = apic;
				} else if (flags & LAPIC_ONLINE_CAPABLE) {
					// una CPU che si può abilitare durante il funzionamento si
					// conta soltanto
					info.n_hotplug++;
				}
				// Se non è né Enabled né Online Capable, la CPU non è utilizzabile
				// e la struttura va ignorata
				break;
			}
			case MADT_TYPE_IOAPIC: {
				// un I/O APIC: ID, indirizzo e primo GSI
				natl ioapic_addr = read32(p + 4);
				
				// si registra l'indirizzo del primo
				if (info.n_ioapic++ == 0)
					info.ioapic_addr = ioapic_addr;

				flog(LOG_DEBUG, "acpi: IOAPIC id=%u a %x, GSI base %u", read8(p + 2), ioapic_addr, read32(p + 8));
				break;
			}
			case MADT_TYPE_ISO: {
				// l'IRQ "source" del bus "bus" (0 = ISA) arriva al GSI
				// indicato. Interessa l'IRQ 0 (timer)
				natb bus = read8(p + 2);
				natb irq = read8(p + 3);
				natl gsi = read32(p + 4);

				if (bus == 0 && irq == 0)
					info.gsi_irq0 = gsi;

				// i Flags sono 2 byte all'offset 8
				flog(LOG_DEBUG, "acpi: override IRQ %u -> GSI %u, flags %x",
					irq, gsi, read8(p + 8) | read8(p + 9) << 8);
				break;
			}
			case MADT_TYPE_LAPIC_OVR:{
				// indirizzo a 64 bit dei Local APIC, che sostituisce quello
				// all'offset 36. Ce n'è al più una
				info.lapic_addr = read64(p + 4);
				info.override_lapic = true;

				flog(LOG_DEBUG, "acpi: override dell'indirizzo dei LAPIC: %llx",
					static_cast<unsigned long long>(info.lapic_addr));
				break;
			}
			case MADT_TYPE_X2APIC:{
				// CPU con ID a 32 bit (x2APIC): si usa solo il modo xAPIC, 
				// quindi si contano soltanto per un possibile uso futuro
				if (read32(p + 8) & LAPIC_ENABLED)
					info.n_x2apic++;
				flog(LOG_DEBUG, "acpi: x2APIC id=%u ignorato", read32(p + 4));
				break;
			}
			default:
				// strutture che non servono: si saltano
				flog(LOG_DEBUG, "acpi: struttura di tipo %u (lunghezza %u) ignorata",
					type, length);
				break;
			}
			p += length; // struttura successiva
		}
		return true;
	}

}
