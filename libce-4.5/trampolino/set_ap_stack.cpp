#include "../internal.h"
#include "../include/smp_hw.h"

namespace trampolino {

	void set_ap_stack(paddr pagina, vaddr stack_top, natq arg)
	{
		*tramp_cell<natq>(pagina, tramp_stack) = stack_top;
		*tramp_cell<natq>(pagina, tramp_arg) = arg;
		*tramp_cell<volatile natb>(pagina, tramp_step) = STEP_NONE;
		// Le celle devono essere in memoria prima che l'AP le legga, cioè
		// prima della scrittura nell'ICR che manda la Startup IPI. Il
		// processore non riordina le scritture fra loro, in questo modo si
		// impedisce al compilatore di spostarle dopo.
		__atomic_thread_fence(__ATOMIC_RELEASE);
	}

}
