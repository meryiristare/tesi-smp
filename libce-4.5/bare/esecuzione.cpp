#include "../internal.h"

// finto descrittore di processo, usato dai programmi 'bare' diversi dal
// nucleo, in modo che flog() possa essere la stessa per tutti
struct des_proc {
	natw id;
} fake_process = { 0xFFFF };

// versione di riserva di get_esecuzione(), usata da do_log(): il nucleo la
// sostituisce con la propria, che restituisce il processo in esecuzione
// sulla CPU corrente
extern "C" des_proc* get_esecuzione()
{
	return &fake_process;
}
