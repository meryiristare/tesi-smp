#include "../internal.h"
#include "../include/smp_hw.h"

namespace trampolino {

	bool setup(paddr pagina, void (*entrata)(natq))
	{
		// Il blocco deve stare nella pagina: il codice è limitato a 0x100
		// byte da .org nel .s, i dati lo seguono.
		natq dim = tramp_off(tramp_end);
		if (dim > DIM_PAGINA) {
			flog(LOG_WARN, "trampolino: blocco di %llu byte, più di una pagina",
				 static_cast<unsigned long long>(dim));
			return false;
		}

		// La Startup IPI fa partire l'AP da VV000h, con VV a 8 bit: pagina
		// allineata, nel primo MiB, con VV fuori da A0h-BFh, che sono
		// riservati. Sotto A0000h valgono entrambe.
		if (pagina % DIM_PAGINA != 0 || pagina < DIM_PAGINA || pagina + DIM_PAGINA > 0xA0000) {
			flog(LOG_WARN, "trampolino: pagina %llx non utilizzabile",
				 static_cast<unsigned long long>(pagina));
			return false;
		}

		// 1. L'AP carica CR4, CR3 e CR0 in modo a 32 bit, quindi i bit alti
		// devono essere nulli;
		// 2. PCIDE si può attivare solo in IA-32e mode;
		// 3. il BSP deve avere la paginazione IA-32e attiva, che l'AP copia.
		natq cr0 = readCR0(), cr3 = readCR3(), cr4 = readCR4();
		natq efer = readMSR(MSR_EFER);
		if ((cr0 >> 32) || (cr3 >> 32) || (cr4 >> 32) || (cr4 & CR4_PCIDE) || !(cr0 & CR0_PG) || !(cr4 & CR4_PAE) || !(efer & EFER_LME)) {
			flog(LOG_WARN, "trampolino: registri del BSP non adatti (cr0=%llx cr3=%llx cr4=%llx efer=%llx)",
				static_cast<unsigned long long>(cr0), static_cast<unsigned long long>(cr3),
				static_cast<unsigned long long>(cr4), static_cast<unsigned long long>(efer));
			return false;
		}

		// Il codice si copia una volta sola e poi non si tocca: si
		// scrivono solo le celle dati.
		memcpy(voidptr_cast(pagina), tramp_start, dim);
		// indirizzi dentro la pagina, che dipendono da dove sta
		*tramp_cell<natl>(pagina, tramp_gdtr_base) = static_cast<natl>(pagina + tramp_off(tramp_gdt));
		*tramp_cell<natl>(pagina, tramp_jump32) = static_cast<natl>(pagina + tramp_off(tramp_32));
		*tramp_cell<natl>(pagina, tramp_jump64) = static_cast<natl>(pagina + tramp_off(tramp_64));
		// registri del BSP. LMA è in sola lettura e lo imposta il processore
		*tramp_cell<natl>(pagina, tramp_cr0) = static_cast<natl>(cr0);
		*tramp_cell<natl>(pagina, tramp_cr4) = static_cast<natl>(cr4);
		*tramp_cell<natq>(pagina, tramp_cr3) = cr3;
		*tramp_cell<natq>(pagina, tramp_efer) = efer & ~EFER_LMA;
		// tabelle del BSP, che l'AP carica appena arriva a 64 bit
		readGDTR(tramp_cell<pseudo_descriptor>(pagina, tramp_gdtr64));
		readIDTR(tramp_cell<pseudo_descriptor>(pagina, tramp_idtr64));
		
		*tramp_cell<natq>(pagina, tramp_entry) = reinterpret_cast<natq>(entrata);
		*tramp_cell<natq>(pagina, tramp_stack) = 0;
		*tramp_cell<natq>(pagina, tramp_arg) = 0;
		*tramp_cell<natb>(pagina, tramp_step) = STEP_NONE;
		return true;
	}

}
