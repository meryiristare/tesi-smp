/// @file smp.h
/// @brief Supporto multiprocessore: strutture per CPU, scoperta e avvio
/// delle CPU, lock del nucleo, scheduling su più CPU, regole delle
/// interruzioni dei dispositivi e di terminazione, panic e spegnimento.

/// @addtogroup sistema
/// @{

//////////////////////////////////////////////////////////////////////////////
/// @addtogroup smp Supporto multiprocessore (SMP)
///
/// Estensione del nucleo a più CPU. La scoperta e l'avvio delle CPU usano le
/// funzioni di basso livello di libce (@ref libsmp).
///
/// Punti di aggancio nel resto del nucleo: main() chiama smp_init(),
/// smp_init_gdt() e smp_prepara_avvio() prima di init_frame(), e
/// smp_avvia_ap() alla fine dell'inizializzazione, prima di cedere il
/// controllo al processo main utente. Gli ingressi di sistema.s prendono e
/// rilasciano il lock del nucleo (@ref smpspinlock). inspronti() e
/// schedulatore() tengono fuori dalla coda pronti il dummy di ogni CPU e
/// lasciano i processi esterni al BSP; init_idt carica il gate di IPI_PRE, e
/// carica_stato chiama smp_check_preemption() a ogni uscita dal nucleo
/// (@ref smpscheduling). Le interruzioni dei dispositivi e il modulo I/O
/// restano quelli della versione a una CPU: le condizioni che li rendono
/// corretti con più CPU sono descritte in @ref smpinterruzioni. Anche la
/// terminazione dei processi, panic() e lo spegnimento restano quelli della
/// versione a una CPU, tranne exc_nmi, che non chiama più salva_stato: le
/// condizioni e i limiti sono descritti in @ref smparresto.
/// @{
//////////////////////////////////////////////////////////////////////////////

/// @addtogroup smpcpu Strutture per CPU
///
/// Un descrittore per ogni CPU accettata dalla scoperta (smp_init()),
/// indicizzato con l'indice logico: il BSP ha indice 0, le altre CPU
/// seguono nell'ordine della MADT. Una CPU che non si avvia resta in cpu[]
/// con des_cpu::online falso, e il resto del nucleo la riconosce con cpu_online().
///
/// Ogni CPU ha il proprio TSS, in una GDT del nucleo condivisa da tutte.
/// @{

/// @name Layout di des_cpu, condiviso con l'assembler
/// @{

/// offset di des_cpu::esecuzione
#define CPU_ESECUZIONE		0
/// offset di des_cpu::tss_rsp0
#define CPU_TSS_RSP0		8
/// dimensione di des_cpu in byte (una cacheline)
#define DIM_CPU				64
/// log2(DIM_CPU): cpu[i] si trova (i << LOG2_DIM_CPU) byte dopo l'inizio di cpu
#define LOG2_DIM_CPU		6
/// @}

#ifndef __ASSEMBLER__
struct des_proc;

/// @brief Descrittore di CPU
///
/// Ogni descrittore occupa una caheline: due CPU che aggiornano il proprio
/// descrittore non si contendono la stessa cacheline.
struct alignas(DIM_CPU) des_cpu {
	/// @brief processo in esecuzione su questa CPU
	///
	/// Non è mai nullo su una CPU che esegue codice. Per il BSP main() vi
	/// scrive init prima del primo ingresso nel nucleo. Per un AP la scrive
	/// il BSP in smp_avvia_ap(), con il dummy dell'AP, prima dell'INIT-SIPI:
	/// è l'unico caso in cui una CPU scrive la riga di un'altra, perché
	/// set_esecuzione() scrive solo quella della CPU che la esegue. Resta
	/// nullo solo per un AP a cui il BSP non ha mandato l'INIT-SIPI.
	des_proc* esecuzione;
	/// @brief indirizzo del campo RSP0 del TSS di questa CPU (punt_nucleo)
	///
	/// carica_stato vi scrive la pila di sistema del processo che riparte.
	/// Dopo smp_init_gdt() punta al TSS della CPU nella GDT del nucleo;
	/// prima, per il BSP, punta al TSS del boot loader.
	natq* tss_rsp0;
	/// Local APIC ID: identifica la CPU come destinazione delle IPI
	natb apic_id;
	/// @brief la CPU ha completato l'avvio (scritto dall'AP, letto dal BSP)
	///
	/// Lo scrive l'AP e lo legge il BSP in un ciclo di attesa, quindi due CPU
	/// lo accedono in parallelo.
	bool ready;
	/// @brief la CPU è avviata e fa parte del sistema (scritto solo dal BSP)
	///
	/// Il BSP lo scrive una sola volta per CPU: vero per sé stesso in
	/// smp_init(), vero per un AP in smp_avvia_ap() dopo averne visto ready
	/// in tempo. Un AP entra nel nucleo, solo dopo che il BSP ha finito 
	/// l'avvio degli AP e ha rilasciato il lock almeno una volta.
	bool online;
	/// @brief processo dummy di questa CPU: la CPU lo esegue quando non c'è
	/// nessun processo pronto
	///
	/// Non entra mai nella coda pronti: inspronti() non lo inserisce, e
	/// schedulatore() lo sceglie solo quando la coda è vuota. Così ogni dummy
	/// resta sulla sua CPU. Per il BSP è init, cioè main(). Per un AP lo crea
	/// crea_dummy(), e smp_avvia_ap() lo scrive qui e in esecuzione prima 
	/// dell'INIT-SIPI: l'AP lo diventa alla fine di ap_main().
	/// Un AP escluso lo tiene, resta nullo solo per un AP a cui il BSP non ha
	/// mandato l'INIT-SIPI. Vedi @ref smpscheduling.
	des_proc* dummy;
};

/// descrittori delle CPU, per indice logico. cpu[0] è il BSP
extern des_cpu cpu[MAX_CPU];
/// @brief numero di descrittori validi in cpu[]: le CPU accettate dalla
/// scoperta
///
/// Vale 1 finché smp_init() non ne trova altre. Non tutte sono avviate:
/// vedi ncpu_online e cpu_online().
extern natl ncpu;
/// numero di CPU online, BSP compreso (1 finché smp_avvia_ap() non avvia AP)
extern natl ncpu_online;

/*! @brief Dice se la CPU di indice i fa parte del sistema.
 *
 * Va usata in ogni ciclo sulle CPU: cpu[] contiene anche le CPU che non si
 * sono avviate.
 *
 * @param i	indice logico
 * @return	true se i < ncpu e la CPU è stata avviata
 */
static inline bool cpu_online(natl i)
{
	return i < ncpu && cpu[i].online;
}

/*! @brief Restituisce l'indice in cpu[] della CPU che la esegue.
 *
 * Ricava l'indice dal selettore contenuto nel registro TR (istruzione
 * str): la CPU di indice i usa il TSS di selettore SEL_SYS_TSS + 16 * i.
 *
 * @return	indice logico della CPU corrente, 0 se TR vale meno di
 * 		SEL_SYS_TSS (un AP che non ha ancora eseguito ltr ha TR = 0)
 */
extern "C" natl cpu_corrente();

/*! @brief Scrive cpu[i].esecuzione della CPU i che la esegue.
 *
 * @param p_elem	descrittore del processo che va in esecuzione
 * @note Va chiamata dentro il nucleo, oppure da main() sul BSP.
 */
extern "C" void set_esecuzione(des_proc* p_elem);

/*! @brief Restituisce il processo in esecuzione sulla CPU corrente.
 *
 * @return	cpu[i].esecuzione della CPU i che la esegue, nullptr se la CPU
 * 		non ha ancora un processo
 */
extern "C" des_proc* get_esecuzione();

/*! @brief Selettore del descrittore di TSS della CPU di indice i.
 *
 * Nella GDT del nucleo i descrittori di TSS seguono i quattro descrittori
 * di segmento e occupano 16 byte ciascuno: la CPU i usa SEL_SYS_TSS + 16 * i.
 * indice_cpu (sistema.s) fa il calcolo inverso, i = (TR - SEL_SYS_TSS) / 16.
 *
 * @param i	indice logico (al più ncpu)
 * @return	selettore da caricare in TR con loadTR()
 */
static inline natw sel_tss(natl i)
{
	return SEL_SYS_TSS + 16 * i;
}

/*! @brief Costruisce la GDT del nucleo, con un TSS per CPU, e sposta il BSP
 * sul proprio TSS.
 *
 * Copia dalla GDT del boot loader i descrittori nullo, codice sistema,
 * codice utente e dati utente, e aggiunge un descrittore di TSS per ognuna
 * delle ncpu CPU. Poi carica la nuova GDT, carica in TR il TSS della
 * CPU 0 (il BSP) e scrive in cpu[i].tss_rsp0 l'indirizzo del campo RSP0 di ogni TSS.
 * Se la GDT del boot loader non è quella attesa, restano GDT e TSS del
 * boot loader, e smp_avvia_ap() non avvia gli AP.
 *
 * @note Va chiamata da main(), sul BSP, con le interruzioni disabilitate,
 * 	 dopo smp_init() (che fissa ncpu) e prima di smp_avvia_ap(): il
 * 	 trampolino copia negli AP il GDTR del BSP.
 */
void smp_init_gdt();
#endif
/// @}

/// @addtogroup smpinit Scoperta delle CPU
///
/// Eseguita una sola volta, all'avvio, dal BSP: legge la MADT tramite libce
/// e riempie cpu[] e ncpu. In caso di errore il nucleo continua con la sola
/// CPU che sta eseguendo.
/// @{
#ifndef __ASSEMBLER__
/*! @brief Scopre le CPU della macchina e assegna gli indici logici.
 *
 * Controlla il Local APIC del BSP, legge la MADT con acpi::trova_cpu() e
 * riempie cpu[] e ncpu: il BSP ha indice 0, le altre CPU lo seguono
 * nell'ordine della MADT, fino a MAX_CPU. Se qualcosa non va, ripiega su una
 * sola CPU, e il nucleo prosegue come la versione a una CPU.
 *
 * @note Va chiamata da main(), sul BSP, con le interruzioni disabilitate e
 * 	 prima di init_frame(): le tabelle ACPI stanno in cima alla RAM, e dopo
 * 	 init_frame() i loro frame possono essere riusati.
 */
void smp_init();
#endif
/// @}

/// @addtogroup smpavvio Avvio degli AP
///
/// Eseguito una sola volta, all'avvio, dal BSP: riserva nel primo MiB la
/// pagina del trampolino di libce (@ref libavvio), installa il gestore del
/// vettore spurio, abilita il Local APIC del BSP e avvia gli AP uno alla
/// volta. Ogni AP arriva a 64 bit con le tabelle del BSP, compresa la GDT
/// del nucleo (smp_init_gdt()), carica in TR il proprio TSS, abilita il
/// proprio Local APIC e si dichiara pronto in des_cpu::ready. Da lì esegue
/// il proprio dummy, che il BSP ha creato e scritto in des_cpu::dummy e
/// des_cpu::esecuzione prima dell'INIT-SIPI, e aspetta in halt() con le
/// interruzioni abilitate. Il BSP ne controlla lo stato e lo segna in
/// des_cpu::online. Con una sola CPU non fa nulla.
/// @{
#ifndef __ASSEMBLER__
/// pila di ogni AP e del suo dummy (come la pila di init)
static const natq DIM_PILA_AP = 16 * KiB;

/*! @brief Riserva la pagina del trampolino.
 *
 * Con più di una CPU chiede allo heap una pagina allineata. Finché lo heap
 * è solo il primo MiB lasciato dal boot loader, la pagina sta sotto
 * A0000h, come richiede la Startup IPI. Se la pagina manca, il nucleo
 * prosegue con una sola CPU.
 *
 * @note Va chiamata da main(), sul BSP, dopo smp_init() e prima di
 * 	 heap_init(): dopo, lo heap comprende anche il secondo MiB.
 */
void smp_prepara_avvio();

/*! @brief Avvia gli AP.
 *
 * Installa il gestore del vettore spurio, abilita il Local APIC del BSP
 * (SVR e TPR) e prepara il trampolino. Poi avvia gli AP uno alla volta: per
 * ognuno alloca una pila di DIM_PILA_AP byte, crea il dummy con
 * crea_dummy() e lo scrive in des_cpu::dummy e des_cpu::esecuzione, invia
 * INIT-SIPI-SIPI al suo APIC ID e attende des_cpu::ready con un limite. Un
 * AP che non risponde viene fermato con un INIT e resta in cpu[] con online
 * falso e con il suo dummy. Si passa al successivo tranne quando manca la
 * pila o il dummy, un'IPI non è partita o l'AP si è fermato dentro il
 * trampolino. Alla fine ncpu_online è il numero di CPU
 * avviate, BSP compreso. La pagina torna allo heap se nessun AP può più 
 * usarla.
 *
 * @note main() la chiama alla fine dell'inizializzazione, così gli AP non
 *   possono incontrare codice di inizializzazione in corso.
 * @note Richiede che smp_init_gdt() abbia caricato la GDT del nucleo.
 */
void smp_avvia_ap();
#endif
/// @}

/// @addtogroup smpspinlock Spinlock del nucleo
///
/// Con più CPU il nucleo resta una sezione critica unica: ogni ingresso nel
/// nucleo prende un lock prima di salva_stato e lo rilascia dopo carica_stato,
/// subito prima di iretq, così che nel nucleo lavori una sola CPU alla volta.
///
/// spinlock_acquire è la prima istruzione delle funzioni di interfaccia e
/// spinlock_release l'ultima prima di iretq.
/// Nelle routine che ricevono un codice d'errore spinlock_acquire viene prima
/// di pop exc_error, perché exc_error è una variabile globale. Fanno
/// eccezione:
/// - exc_nmi, che non prende il lock: un NMI può arrivare mentre la stessa
///   CPU lo tiene già, o mentre un'altra CPU lo tiene senza più
///   rilasciarlo, e c_nmi deve comunque poter arrivare a panic();
/// - a_spurio (smp.s) e le primitive del modulo I/O, che non sono ingressi
///   nel nucleo: non chiamano salva_stato e non toccano dati del nucleo.
///
/// Il lock tenuto per tutto l'ingresso, e mai rilasciato a metà, rende
/// valide anche le variabili globali esecuzione_precedente e
/// ultimo_terminato, che servono a un solo ingresso alla volta.
///
/// Il lock usa due variabili, da sole in una cacheline:
/// - nucleo_lock: il bit 0 vale 1 se il lock è preso;
/// - nucleo_lock_owner: chi tiene il lock (indice della CPU + 1, 0 se
///   nessuno). Serve a riconoscere una CPU che rientra nel nucleo mentre
///   tiene già il lock.
///
/// Regole per il resto del nucleo:
/// - con il lock tenuto le interruzioni restano disabilitate: nel nucleo mai
///   halt() né sti, altrimenti un'interruzione rientrerebbe nel nucleo e la
///   sua routine rilascerebbe il lock in anticipo;
/// - panic() non prende mai il lock: la può chiamare anche chi lo tiene;
/// - smp_avvia_ap() va chiamata senza il lock: un AP che non ha ancora
///   caricato TR risulta la CPU 0, e scambierebbe il lock del BSP per il
///   proprio;
/// - il C++ non scrive mai nucleo_lock e nucleo_lock_owner.
/// @{
#ifndef __ASSEMBLER__
/// @brief lock del nucleo: il bit 0 vale 1 se una CPU è nel nucleo
extern "C" volatile natq nucleo_lock;

/// @brief CPU che tiene il lock del nucleo: indice + 1, 0 se nessuna.
extern "C" volatile natq nucleo_lock_owner;
#endif
/// @}

/// @addtogroup smpscheduling Scheduling su più CPU
///
/// Tutte le CPU prendono i processi dalla stessa coda pronti, protetta dal
/// lock del nucleo. Ogni CPU ha un processo dummy che non entra mai in coda
/// e che la CPU esegue quando la coda è vuota: per il BSP è init, per un AP
/// lo crea crea_dummy().
/// I processi esterni girano solo sul BSP, che riceve tutte le interruzioni
/// dei dispositivi, e quelli interrotti vengono inseriti in una coda a parte,
/// pronti_esterni, che solo il BSP può svuotare.
///
/// Quando una CPU mette in coda un processo più importante di quello che
/// un'altra CPU sta eseguendo, quest'ultima va avvisata. Il controllo si fa
/// in un punto solo, all'uscita dal nucleo: carica_stato chiama per prima
/// cosa smp_check_preemption(), che manda un'IPI di vettore IPI_PRE a tutte
/// le altre CPU online se almeno una è rimasta indietro. La CPU che la
/// riceve entra nel nucleo con a_ipi_pre, e c_ipi_pre() cambia processo solo
/// se la testa della coda è più importante di quello che esegue.
/// @{
#ifndef __ASSEMBLER__
/// @brief Parte C++ della routine dell'IPI di preemption
///
/// Scrive l'EOI, poi confronta il processo in testa alla coda pronti con
/// quello in esecuzione su questa CPU: se la testa è più importante, rimette
/// in coda il processo corrente e sceglie la testa.
extern "C" void c_ipi_pre();
/// @brief Controllo all'uscita dal nucleo: avvisa le altre CPU se una è
/// rimasta indietro
///
/// La chiama carica_stato per prima cosa, a ogni uscita dal nucleo e con il
/// lock tenuto. Se in coda pronti c'è almeno un processo e almeno un'altra
/// CPU online esegue un processo meno importante della testa, manda un
/// IPI_PRE a tutte le altre CPU online: con lo shorthand All Excluding Self
/// se raggiunge esattamente le CPU online, altrimenti un'IPI per CPU. Con
/// una sola CPU online non fa nulla.
extern "C" void smp_check_preemption();
#endif
/// @}

/// @addtogroup smpinterruzioni Interruzioni e I/O
///
/// Le interruzioni esterne e il modulo I/O funzionano con più CPU senza
/// nessuna modifica al loro codice, perché valgono le condizioni che seguono.
///
/// - Tutte le interruzioni dei dispositivi arrivano al BSP. Il boot
///   loader di libce, con apic::init(), scrive in ogni riga della tabella di
///   redirezione dell'I/O APIC la destinazione 0 in modo fisico, e il nucleo
///   cambia solo il vettore e la maschera. La destinazione 0 è il BSP solo
///   se il BSP ha APIC ID 0, come succede sempre in QEMU.
///
/// - Un processo esterno arriva alla sua wfi() sulla CPU che ha ricevuto
///   l'interruzione. L'EOI che a_wfi scrive va al Local APIC della CPU che
///   la esegue. Il processo esterno parte da handler_N sul BSP e se viene
///   tolto dalla CPU prima della wfi() aspetta in pronti_esterni, che solo il
///   BSP svuota. Un EOI scritto da un'altra CPU lascerebbe il vettore in
///   servizio sul BSP, e quel dispositivo, insieme a tutti quelli di
///   priorità uguale o minore, non interromperebbe più.
///
/// - Il tempo lo conta solo il BSP. Il timer è il PIT, sul piedino 2
///   dell'I/O APIC, e arriva anche lui solo al BSP: c_driver_td() gira solo
///   lì.
///
/// @see pronti_esterni, smpscheduling

/// @addtogroup smparresto Terminazione, panic e spegnimento
///
/// La terminazione dei processi, il panic e lo spegnimento funzionano con più
/// CPU con due sole modifiche rispetto alla versione a una CPU: exc_nmi non
/// chiama più salva_stato, e panic() trova il processo in esecuzione con
/// get_esecuzione() invece che con esecuzione_precedente. Valgono le
/// condizioni e i limiti che seguono.
///
/// - Non serve invalidare il TLB delle altre CPU. Ogni processo ha la
///   propria tabella radice, e una CPU che smette di eseguirlo carica in CR3
///   quella di un altro processo, cosa che cancella dal suo TLB tutte le
///   traduzioni non globaliS. Le traduzioni di un processo che termina
///   possono stare solo nel TLB della CPU che lo esegue, e quella CPU cambia
///	  CR3 prima di liberarne i frame.
///
/// - exc_nmi non prende il lock, così arriva a panic() anche se un'altra CPU lo
///   tiene per sempre, e non chiama salva_stato, che scriverebbe senza lock
///   esecuzione_precedente mentre un'altra CPU la usa per rinviare la distruzione
///   della pila.
///
/// - Lo spegnimento lo fa il BSP. init, si accorge che non ci sono più processi 
///   da eseguire, scrive «Shutdown» e ritorna da main(). Gli AP in quel momento
///	  eseguono il proprio dummy e non scrivono più nel log.
///
/// @see panic(), c_nmi(), distruggi_processo(), smpspinlock
/// @}
/// @}
