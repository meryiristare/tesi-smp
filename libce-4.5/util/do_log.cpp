#include "../internal.h"
extern int MAX_LOG;
struct des_proc {
	natw id;
};
// processo in esecuzione: il nucleo restituisce quello della CPU corrente,
// gli altri programmi usano la versione di riserva in bare/esecuzione.cpp
extern "C" des_proc* get_esecuzione();
extern "C" void do_log(log_sev sev, const char* buf, natl quanti)
{
	const char* lev[] = { "DBG", "INF", "WRN", "ERR", "USR" };
	if (sev > MAX_LOG) {
		flog(LOG_WARN, "Livello di log errato: %d", sev);
		sev = LOG_INFO;
	}
	const char* l = lev[sev];
	while (*l)
		serial::out1(*l++);
	serial::out1('\t');
	char idbuf[10];
	des_proc* p = get_esecuzione();
	if (!p) {
		serial::out1('?');
	} else if (p->id == 0xFFFF) {
		serial::out1('-');
	} else {
		snprintf(idbuf, 10, "%d", p->id);
		l = idbuf;
		while (*l)
			serial::out1(*l++);
	}
	serial::out1('\t');

	for (natl i = 0; i < quanti; i++)
		serial::out1(buf[i]);
	serial::out1('\n');
}
