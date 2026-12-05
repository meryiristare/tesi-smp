/// @file smp.cpp
/// @brief Supporto multiprocessore: strutture per CPU, scoperta e avvio delle
/// CPU.
#include <costanti.h>
#include <libce.h>
#include <boot.h>
#include <vm.h>
#include <smp_hw.h>
#include <smp.h>

// Valori ammessi per MAX_CPU: almeno il BSP, e al più 255 CPU, perché in
// modo xAPIC fisico le destinazioni vanno da 00h a FEh e FFh indica tutte le
// CPU.
static_assert(MAX_CPU >= 1 && MAX_CPU <= 255, "MAX_CPU deve stare fra 1 e 255");

// Le macro lette dall'assembler devono coincidere con il layout vero di
// des_cpu: se un campo si sposta o la struttura cresce oltre una riga di
// cache, la compilazione si ferma qui invece di produrre accessi sbagliati.
static_assert(__builtin_offsetof(des_cpu, esecuzione) == CPU_ESECUZIONE,
	"CPU_ESECUZIONE non coincide con l'offset di des_cpu::esecuzione");
static_assert(__builtin_offsetof(des_cpu, tss_rsp0) == CPU_TSS_RSP0,
	"CPU_TSS_RSP0 non coincide con l'offset di des_cpu::tss_rsp0");
static_assert(sizeof(des_cpu) == DIM_CPU, "des_cpu non è lunga DIM_CPU byte");
static_assert((1 << LOG2_DIM_CPU) == DIM_CPU, "LOG2_DIM_CPU non è log2(DIM_CPU)");


des_cpu cpu[MAX_CPU];
natl ncpu = 1; // 1 fin dall'inizio: prima della scoperta delle CPU il nucleo ne usa una sola
natl ncpu_online = 1; // solo il BSP è online finché smp_avvia_ap() non avvia gli AP

/// @brief la scoperta ha lasciato fuori almeno una CPU della MADT, abilitata
/// od Online Capable
///
/// Un'IPI con lo shorthand All Excluding Self la raggiungerebbe. La scrive
/// smp_init().
static bool cpu_ignorate = false;
/// @brief lo shorthand All Excluding Self raggiunge esattamente le CPU online
///
/// La scrive smp_avvia_ap(), la legge smp_check_preemption().
static bool shorthand_ok = false;

/// @addtogroup sistema
/// @{
/// @addtogroup smp
/// @{
/// @addtogroup smpinit
/// @{

/// @brief capacità del vettore di APIC ID
///
/// Tutti i valori di un ID xAPIC a 8 bit. Così il BSP si trova anche se la MADT lo elenca dopo la
/// posizione MAX_CPU.
static const natl NUM_ID_XAPIC = 256;

/*! @brief Controlla il Local APIC del BSP e ne legge l'APIC ID.
 *
 * Il Local APIC deve essere abilitato, in modo xAPIC, alla base standard
 * FEE00000h (l'unica mappata dalla finestra FM e usata da libce), e la CPU
 * deve essere il BSP.
 *
 * @param[out] id_bsp	APIC ID del BSP (scritto solo se il risultato è true)
 * @return		true se il Local APIC è utilizzabile
 */
static bool controlla_lapic(natb& id_bsp)
{
	// IA32_APIC_BASE: bit 8 BSP, bit 10 modo x2APIC, bit 11 abilitazione
	// globale, bit 12 e seguenti la base dei registri
	natq v = readMSR(lapic::MSR_APIC_BASE);

	if (!(v & lapic::APIC_BASE_EN) || !(v & lapic::APIC_BASE_BSP) || (v & ~0xFFFULL) != lapic::BASE) {
		flog(LOG_WARN, "smp: LAPIC del BSP non utilizzabile (IA32_APIC_BASE=%llx)",
			 static_cast<unsigned long long>(v));
		return false;
	}

	// Il modo x2APIC non viene gestito
	if (v & lapic::APIC_BASE_EXTD) {
		flog(LOG_WARN, "smp: LAPIC del BSP in modo x2APIC (IA32_APIC_BASE=%llx), non gestito",
			 static_cast<unsigned long long>(v));
		return false;
	}

	id_bsp = lapic::get_id();

	// SVR, bit 8: abilitazione software
	natl svr = lapic::read_reg(lapic::OFF_SVR);
	flog(LOG_DEBUG, "smp: BSP apic_id=%u, SVR=%x", id_bsp, svr);
	
	if (!(svr & lapic::SVR_ENABLE))
		flog(LOG_WARN, "smp: LAPIC del BSP sospeso (SVR=%x)", svr);

	return true;
}

/*! @brief Assegna gli indici logici alle CPU elencate dalla MADT.
 *
 * Il BSP ha già l'indice 0 (cpu[0]), mentre le altre CPU ricevono gli
 * indici 1, 2, ... nell'ordine della MADT, fino a MAX_CPU.
 *
 * @param id_madt	APIC ID delle CPU abilitate, nell'ordine della MADT
 * @param n		numero di elementi di id_madt
 * @param id_bsp	APIC ID del BSP
 * @return		false se il BSP non compare in id_madt
 */
static bool assegna_indici(const natb id_madt[], natl n, natb id_bsp)
{
	bool bsp_trovato = false;
	natl eccedenti = 0; // numero di cpu oltre il limite MAX_CPU

	ncpu = 1;
	for (natl k = 0; k < n; k++) {
		natb id = id_madt[k];
		// Gli APIC ID devono essere unici: un ID già visto si scarta
		bool doppio = (id == id_bsp) && bsp_trovato;

		for (natl i = 1; i < ncpu && !doppio; i++) {
			doppio = (cpu[i].apic_id == id);
		}

		if (doppio) {
			flog(LOG_WARN, "smp: APIC ID %u duplicato nella MADT, ignorato", id);
			continue;
		}

		// la MADT non marca il BSP: lo si riconosce dal suo ID
		if (id == id_bsp) {
			bsp_trovato = true;
			continue;
		}

		// le CPU oltre MAX_CPU non ricevono un indice
		if (ncpu == MAX_CPU) {
			eccedenti++;
			continue;
		}

		// primo indice libero, nell'ordine della MADT
		cpu[ncpu].apic_id = id;
		ncpu++;
	}
	// Un ID duplicato oltre MAX_CPU non è memorizzato e si conta due volte
	if (eccedenti > 0)
		flog(LOG_WARN, "smp: %u CPU oltre MAX_CPU=%lu ignorate", eccedenti, MAX_CPU);

	// se il BSP non c'è, la MADT non descrive la macchina su cui giriamo
	if (!bsp_trovato) {
		flog(LOG_WARN, "smp: il BSP (apic_id=%u) non compare tra le CPU abilitate della MADT", id_bsp);
		return false;
	}
	return true;
}

void smp_init()
{
	// tutte le variabili all'inizio: i goto non possono saltare una
	// dichiarazione con inizializzatore
	natb id_bsp = 0; // indice logico del BSP
	natb id_madt[NUM_ID_XAPIC];	// sulla pila di init (16 KiB): nessuna allocazione
	acpi::info_madt info; // struttura dati che viene riempita con le informazioni
						  // ricavate dalla MADT

	// 1. stato di ripiego: solo il BSP e il nucleo prosegue come la versione a una CPU
	ncpu = 1;
	cpu[0].apic_id = 0;
	cpu[0].ready = true;
	cpu[0].online = true;
	// Il dummy del BSP è init. Va scritto qui, prima del primo ingresso nel
	// nucleo (cedi_controllo(main_io)) perché quando main_io termina la coda pronti
	// è vuota, e schedulatore() deve trovare init come dummy.
	cpu[0].dummy = get_esecuzione();
	// il BSP usa il TSS preparato dal boot loader: carica_stato ne aggiorna
	// l'RSP0 attraverso cpu[0].tss_rsp0. Non si usa ptr_cast perché il
	// campo RSP0 sta all'offset 4 del TSS e non è allineato a 8
	cpu[0].tss_rsp0 = reinterpret_cast<natq*>(tss_punt_nucleo);
	// il boot loader ha caricato in TR il selettore SEL_SYS_TSS: il BSP
	// deve risultare la CPU di indice 0
	flog(LOG_DEBUG, "smp: indice da TR del BSP %u", cpu_corrente());

	// 2. Local APIC del BSP
	if (!controlla_lapic(id_bsp))
		goto ripiego;
	cpu[0].apic_id = id_bsp;	// il BSP ha indice 0 qualunque sia il suo ID

	// 3. APIC ID delle CPU abilitate, nell'ordine della MADT
	if (!acpi::trova_cpu(id_madt, NUM_ID_XAPIC, info))
		goto ripiego;

	// 4. la finestra FM mappa solo i registri a FEE00000h
	if (info.lapic_addr != lapic::BASE) {
		flog(LOG_WARN, "smp: la MADT indica i LAPIC a %llx invece di FEE00000",
			 static_cast<unsigned long long>(info.lapic_addr));
		goto ripiego;
	}

	// 5. indici logici
	if (!assegna_indici(id_madt, info.n_copiati, id_bsp))
		goto ripiego;

	// 6. avvisi
	if (info.n_x2apic > 0)
		flog(LOG_WARN, "smp: %u CPU x2APIC (tipo 9) ignorate", info.n_x2apic);

	if (info.n_lapic > info.n_copiati)
		flog(LOG_WARN, "smp: la MADT elenca %u CPU, lette solo %u",
			 info.n_lapic, info.n_copiati);

	// Le CPU abilitate della MADT senza indice in cpu[] (x2APIC, oltre
	// MAX_CPU, ID duplicati, non lette) e quelle Online Capable non vengono
	// avviate, ma un'IPI con lo shorthand All Excluding Self arriverebbe
	// anche a loro: se ce n'è almeno una, smp_check_preemption() manda
	// un'IPI per CPU. La somma basta, perché ncpu non supera mai n_lapic.
	cpu_ignorate = info.n_lapic + info.n_x2apic + info.n_hotplug > ncpu;

	// la v8.4 usa un solo I/O APIC, a FEC00000h, e il timer sul piedino 2
	if (info.n_ioapic != 1 || info.ioapic_addr != 0xFEC00000)
		flog(LOG_WARN, "smp: %u I/O APIC, il primo a %llx (la v8.4 usa solo FEC00000)",
			 info.n_ioapic, static_cast<unsigned long long>(info.ioapic_addr));

	if (info.gsi_irq0 != 2)
		flog(LOG_WARN, "smp: IRQ 0 collegato al GSI %u (il timer della v8.4 usa il piedino 2)",
			 info.gsi_irq0);

	// 7. log finale
	for (natl i = 0; i < ncpu; i++){
		flog(LOG_DEBUG, "smp: cpu[%u] apic_id=%u", i, cpu[i].apic_id);
	}
	flog(LOG_INFO, "smp: %u CPU (BSP apic_id=%u), %u IOAPIC", ncpu, id_bsp, info.n_ioapic);
	return;

ripiego:
	// si prosegue con il solo BSP, come la versione a una CPU
	ncpu = 1;
	flog(LOG_WARN, "smp: ripiego su 1 CPU");
	flog(LOG_INFO, "smp: 1 CPU (BSP apic_id=%u)", cpu[0].apic_id);
}

/// @}

/// @addtogroup smpcpu
/// @{

extern "C" void set_esecuzione(des_proc* p_elem)
{
	cpu[cpu_corrente()].esecuzione = p_elem;
}

extern "C" des_proc* get_esecuzione()
{
	return cpu[cpu_corrente()].esecuzione;
}

/// @brief segmento TSS a 64 bit
///
/// Il formato lo fissa il processore: quando un'interruzione arriva mentre
/// la CPU esegue a livello utente, la CPU passa al livello 0 e prende la
/// nuova pila dal campo RSP0, all'offset 4 del TSS indicato da TR.
///
/// Con packed i campi stanno uno dopo l'altro, senza riempimento.
struct des_tss {
	/// riservato (offset 0)
	natl reserved;
	/// @brief pila del livello 0 (offset 4)
	///
	/// La usa il processore quando un'interruzione arriva a livello utente e
	/// la scrive carica_stato a ogni cambio di processo.
	natq rsp0;
	/// @brief RSP1, RSP2, IST1-IST7 e campi riservati (offset 12-101)
	///
	/// Il nucleo non li usa, serve solo a lasciare iomap_base all'offset 102.
	natb unused[90];
	/// @brief offset della bitmap di I/O dall'inizio del TSS (offset 102)
	natw iomap_base;
} __attribute__((packed));

// Il layout deve coincidere con quello del processore: se un campo si
// sposta, la compilazione si ferma qui
static_assert(sizeof(des_tss) == DIM_TSS, "des_tss non è lungo DIM_TSS byte");
static_assert(__builtin_offsetof(des_tss, rsp0) == 4, "rsp0 deve stare all'offset 4");
static_assert(__builtin_offsetof(des_tss, iomap_base) == 102, "iomap_base deve stare all'offset 102");

/// TSS delle CPU, per indice logico
static des_tss tss[MAX_CPU];

/// @brief GDT del nucleo, condivisa da tutte le CPU
///
/// Righe da 8 byte. Le prime quattro (SEL_SYS_TSS byte) sono copiate dalla
/// GDT del boot loader: descrittore nullo, codice sistema, codice utente,
/// dati utente. Seguono i descrittori dei TSS, uno per CPU, di 16 byte
/// ciascuno, cioè due righe: la CPU i ha le righe 4 + 2i e 5 + 2i, al
/// selettore sel_tss(i). La base è allineata a 16 (l'SDM consiglia almeno 8).
alignas(16) static natq gdt[SEL_SYS_TSS / DIM_GDT_ENTRY + 2 * MAX_CPU];

/// @brief vero dopo che smp_init_gdt() ha caricato la GDT del nucleo e il
/// TSS del BSP
///
/// La legge smp_avvia_ap(), che senza la GDT del nucleo non avvia gli AP, e
/// la stessa smp_init_gdt(), che non deve ripetere ltr.
static bool gdt_ready = false;

// Le prime quattro righe si copiano così come sono solo se la GDT del boot
// loader ha il TSS per ultimo, all'entrata ID_SYS_TSS, e se SEL_SYS_TSS ha
// RPL 0 (quindi coincide con l'offset del descrittore). La GDT del nucleo,
// con MAX_CPU descrittori di TSS, deve stare nel limite di 16 bit di GDTR.
static_assert(SEL_SYS_TSS == ID_SYS_TSS * DIM_GDT_ENTRY && (SEL_SYS_TSS & 7) == 0,
	"il TSS del boot loader deve essere l'entrata ID_SYS_TSS, con RPL 0");
static_assert(DIM_GDT_ENTRY * NUM_GDT_ENTRIES == SEL_SYS_TSS + 16,
	"la GDT del boot loader deve finire con il descrittore di TSS");
static_assert(SEL_SYS_TSS + 16 * MAX_CPU - 1 <= 0xFFFF, "la GDT supera i 64 KiB");

/// @brief scrive in gdt[] il descrittore del TSS della CPU i
///
/// In IA-32e mode un descrittore di TSS occupa 16 byte, cioè due righe della
/// GDT. La prima riga ha lo stesso formato di un descrittore a 32 bit (limite,
/// base 31:0, tipo, DPL, P, G); la seconda contiene i bit 63:32 della base, e
/// il resto deve essere zero.
static void write_tss_descriptor(natl i)
{
	natq base = int_cast<natq>(&tss[i]);	// indirizzo del TSS della CPU i
	natq limit = DIM_TSS - 1;		// offset dell'ultimo byte: 0x67
	natq low = (limit & 0xFFFF)		// limite, 16 bit bassi (bit 15:0)
		| (base & 0xFFFF) << 16		// base 15:0 (bit 31:16)
		| ((base >> 16) & 0xFF) << 32	// base 23:16 (bit 39:32)
		// bit 47:40 = 0x89: P = 1 (presente), DPL = 0, S = 0 (descrittore
		// di sistema), tipo 1001b = TSS a 64 bit disponibile, cioè non busy
		| 0x89ULL << 40
		// bit 51:48: limite 19:16 (zero); bit 55:52: G, D/B, L e AVL a
		// zero, quindi il limite si misura in byte
		| ((limit >> 16) & 0xF) << 48
		| ((base >> 24) & 0xFF) << 56;	// bit 63:56: base 31:24
	// bit 31:0 della seconda riga corrispondono a base 63:32. I bit 63:32
	// restano a zero, compresi i bit 12:8 della doppia parola alta, che devono esserlo
	natq high = base >> 32;
	gdt[sel_tss(i) / DIM_GDT_ENTRY] = low;		// riga 4 + 2i
	gdt[sel_tss(i) / DIM_GDT_ENTRY + 1] = high;	// riga 5 + 2i
}

void smp_init_gdt()
{
	// Una seconda chiamata rifarebbe ltr sul TSS del BSP, che il primo ltr
	// ha già marcato busy, altrimenti il processore genererebbe un'eccezione
	// di protezione 
	if (gdt_ready)
		return;

	// Legge la GDT in uso, quella del boot loader. Va fatto prima di
	// loadGDTR: dopo, sgdt restituirebbe la GDT nuova
	pseudo_descriptor boot_gdtr;
	readGDTR(&boot_gdtr);
	// Il limite atteso è quello di NUM_GDT_ENTRIES righe (0x2f): i quattro
	// descrittori di segmento e il TSS. Con una GDT diversa le prime quattro
	// righe potrebbero non essere quelle da copiare. In tal caso si resta su
	// GDT e TSS del boot loader, e smp_avvia_ap() non avvierà gli AP
	if (boot_gdtr.limit != DIM_GDT_ENTRY * NUM_GDT_ENTRIES - 1) {
		flog(LOG_WARN, "smp: GDT del boot loader inattesa (limite %x), resta quella", boot_gdtr.limit);
		return;
	}

	// Copia le prime quattro righe: nullo, codice sistema, codice utente,
	// dati utente, cioè i descrittori che CS, SS e gli altri registri di
	// segmento stanno già usando. Il descrittore del TSS del boot loader
	// invece non si copia: è busy, perché il boot loader ha già eseguito
	// ltr, e un descrittore di TSS non va creato busy
	memcpy(gdt, voidptr_cast(boot_gdtr.base), SEL_SYS_TSS);

	// Un TSS e un descrittore per ogni CPU accettata dalla scoperta, anche
	// per quelle che poi non si avviano
	for (natl i = 0; i < ncpu; i++) {
		// tutto a zero: RSP0 lo scriverà carica_stato, gli altri campi non
		// si usano
		memset(&tss[i], 0, sizeof(tss[i]));
		// iomap_base oltre il limite del TSS: nessuna bitmap di I/O, come nel
		// TSS del boot loader
		tss[i].iomap_base = DIM_TSS;
		write_tss_descriptor(i);
	}

	// Il BSP passa al TSS nuovo con lo stesso RSP0 che aveva nel TSS del boot
	// loader. tss_punt_nucleo, scritta all'avvio da libce, contiene
	// l'indirizzo di quel campo.
	natq rsp0;
	memcpy(&rsp0, voidptr_cast(tss_punt_nucleo), sizeof(rsp0));
	tss[0].rsp0 = rsp0;

	// Pseudo-descriptor della GDT nuova. Il limite è il numero di byte usati
	// meno 1: le quattro righe copiate più due righe per CPU, cioè
	// sel_tss(ncpu) - 1
	pseudo_descriptor gdtr;
	gdtr.limit = sel_tss(ncpu) - 1;
	gdtr.base = int_cast<natq>(gdt);
	// lgdt cambia solo GDTR: i registri di segmento tengono i descrittori già
	// caricati, e quando verranno ricaricati (per esempio da iretq verso il
	// livello utente) troveranno nella GDT nuova gli stessi descrittori
	loadGDTR(&gdtr);
	// Il BSP carica in TR il proprio TSS: il processore copia base e limite
	// nella parte nascosta di TR e marca busy il descrittore. Da qui le
	// interruzioni del BSP prendono la pila da tss[0]
	loadTR(sel_tss(0));
	// Ogni CPU trova in cpu[i].tss_rsp0 l'indirizzo del campo RSP0 del
	// proprio TSS: carica_stato lo usa per aggiornare la pila di sistema a
	// ogni cambio di processo. Fino alla fine del ciclo cpu[0].tss_rsp0
	// punta ancora al TSS del boot loader, ma con le interruzioni disabilitate
	// nessun carica_stato può cadere nel mezzo
	for (natl i = 0; i < ncpu; i++)
		cpu[i].tss_rsp0 = reinterpret_cast<natq*>(int_cast<natq>(&tss[i]) + __builtin_offsetof(des_tss, rsp0));
	gdt_ready = true;
	flog(LOG_DEBUG, "smp: GDT a %llx, limite %x, %u TSS",
		static_cast<unsigned long long>(gdtr.base), gdtr.limit, ncpu);
}

/// @}

/// @addtogroup smpavvio
/// @{

/// @brief vettore degli interrupt spuri del Local APIC
///
/// Libero: il timer usa 0xFE, l'IPI di preemption 0xFD (IPI_PRE), gli handler
/// da 0x50 a 0xFC, e activate_pe() non arriva oltre 0xFE.
static const natb VETT_SPURIO = 0xFF;

/// @brief numero massimo di attese di des_cpu::ready per ogni AP
///
/// Non è un tempo: ogni attesa è una lettura e una pause.
static const natl ATTESA_PRONTA_MAX = 1000000;

/// indirizzo fisico della pagina in cui si copia il trampolino, 0 se non
/// riservata
static paddr tramp_addr = 0;

/// @brief stato di una CPU dopo l'avvio
///
/// Per un AP lo scrive l'AP in ap_main() prima di dichiararsi pronto, e lo
/// legge il BSP dopo, così solo il BSP scrive nel log.
struct stato_cpu {
	/// APIC ID letto dalla CPU stessa
	natb apic_id;
	/// SVR dopo l'abilitazione del Local APIC
	natl svr;
	/// registro CR0
	natq cr0;
	/// registro CR3
	natq cr3;
	/// registro CR4
	natq cr4;
	/// MSR IA32_EFER
	natq efer;
	/// @brief indice in cpu[] ricavato dal selettore in TR (cpu_corrente())
	///
	/// Dopo ltr deve coincidere con l'indice della CPU.
	natl tr_index;
	/// @brief contenuto di GDTR: limite e base della GDT in uso
	///
	/// Deve essere la GDT del nucleo, la stessa per tutte le CPU.
	pseudo_descriptor gdtr;
};

/// stato delle CPU, per indice logico
static stato_cpu stato[MAX_CPU]; // stato[0] è il BSP

/// gestore del vettore spurio (sistema/smp.s)
extern "C" void a_spurio();

/// legge lo stato della CPU che la esegue
static void read_cpu_state(stato_cpu& s)
{
	s.apic_id = lapic::get_id();
	s.svr = lapic::read_reg(lapic::OFF_SVR);
	s.cr0 = readCR0();
	s.cr3 = readCR3();
	s.cr4 = readCR4();
	s.efer = readMSR(trampolino::MSR_EFER);
	// indice ricavato da TR e GDT in uso: il BSP li confronta con quelli
	// attesi in check_ap_state()
	s.tr_index = cpu_corrente();
	readGDTR(&s.gdtr);
}

/*! @brief Funzione d'entrata degli AP.
 *
 * L'AP la esegue a 64 bit dopo il trampolino, con le tabelle del BSP, la
 * propria pila e le interruzioni disabilitate. Carica in TR il proprio
 * TSS, abilita il proprio Local APIC, registra il proprio stato in
 * stato[i] e segnala di essere pronto. Da lì l'AP è il proprio dummy, che
 * il BSP ha scritto in cpu[i].esecuzione prima dell'INIT-SIPI, e non
 * ritorna più: aspetta in halt() un'interruzione. Ritorna al trampolino,
 * che lo lascia in cli; hlt, solo con un indice non valido.
 *
 * @param i	indice logico dell'AP in cpu[]
 */
static void ap_main(natq i)
{
	// indice non valido: cpu[] e stato[] non si toccano, e TR resta 0
	if (i == 0 || i >= ncpu)
		return;

	// Per prima cosa l'AP carica in TR il proprio TSS. Dopo l'INIT TR vale 0
	// e finché non c'è ltr, cpu_corrente() su questo AP darebbe 0, l'indice
	// del BSP, e un'eccezione che arrivasse qui verrebbe attribuita alla CPU 0.
	natw sel = sel_tss(i);

	loadTR(sel);

	// Dopo l'INIT il Local APIC è sospeso (SVR = FFh): ogni CPU lo abilita
	// da sé
	lapic::write_reg(lapic::OFF_SVR, lapic::SVR_ENABLE | VETT_SPURIO);
	lapic::write_reg(lapic::OFF_TPR, 0);
	read_cpu_state(stato[i]);

	// Rilascio: stato[i] è visibile al BSP prima di ready.
	__atomic_store_n(&cpu[i].ready, true, __ATOMIC_RELEASE);

	// Da qui l'AP esegue il proprio dummy e fa quello che fa init alla fine
	// di main(): aspetta con halt().
	for (;;)
		halt();
}

/// scrive nel log lo stato di una CPU
static void log_cpu_state(natl i)
{
	const stato_cpu& s = stato[i];
	flog(LOG_DEBUG, "smp: cpu[%u] apic_id=%u svr=%x cr0=%llx cr3=%llx cr4=%llx efer=%llx",
		i, s.apic_id, s.svr, static_cast<unsigned long long>(s.cr0), static_cast<unsigned long long>(s.cr3),
		static_cast<unsigned long long>(s.cr4), static_cast<unsigned long long>(s.efer));
}

/// scrive lo stato di un AP pronto e lo confronta con quello del BSP
static void check_ap_state(natl i)
{
	const stato_cpu& s = stato[i];
	const stato_cpu& b = stato[0];
	log_cpu_state(i);
	if (s.apic_id != cpu[i].apic_id)
		flog(LOG_WARN, "smp: cpu[%u] ha apic_id %u invece di %u", i, s.apic_id, cpu[i].apic_id);
	// stessi registri e stesse tabelle del BSP
	// IA32_EFER uguale perché LMA lo rimette a 1 il processore
	if (s.svr != b.svr || s.cr0 != b.cr0 || s.cr3 != b.cr3 || s.cr4 != b.cr4 || s.efer != b.efer)
		flog(LOG_WARN, "smp: cpu[%u] ha SVR o registri diversi dal BSP", i);
	// Indice da TR e GDT in una riga a parte: quella di log_cpu_state() resta
	// la stessa per tutte le CPU, BSP compreso
	flog(LOG_DEBUG, "smp: cpu[%u] indice da TR %u, gdtr=%llx/%x",
		i, s.tr_index, static_cast<unsigned long long>(s.gdtr.base), s.gdtr.limit);
	// L'AP deve aver caricato il proprio TSS. Con un indice diverso cpu_corrente()
	// su quell'AP darebbe un'altra CPU, e due CPU potrebbero usare lo stesso TSS.
	if (s.tr_index != i)
		flog(LOG_WARN, "smp: cpu[%u] ha il TR di cpu[%u]", i, s.tr_index);
	// la GDT deve essere quella del BSP, che il trampolino ha copiato
	if (s.gdtr.base != b.gdtr.base || s.gdtr.limit != b.gdtr.limit)
		flog(LOG_WARN, "smp: cpu[%u] ha una GDT diversa dal BSP", i);
}

/// restituisce la pagina del trampolino allo heap
static void libera_pagina()
{
	dealloc(voidptr_cast(tramp_addr));
	tramp_addr = 0;
}

/*! @brief Attende che un AP segnali di essere pronto.
 *
 * @param i		indice dell'AP
 * @param[out] attese	numero di attese fatte
 * @return		true se cpu[i].ready è diventato vero entro
 * 			ATTESA_PRONTA_MAX attese
 */
static bool wait_ready(natl i, natl& attese)
{
	attese = 0;
	while (!__atomic_load_n(&cpu[i].ready, __ATOMIC_ACQUIRE) && attese < ATTESA_PRONTA_MAX) {
		cpu_pause();
		attese++;
	}
	return __atomic_load_n(&cpu[i].ready, __ATOMIC_ACQUIRE);
}

void smp_prepara_avvio()
{
	// con una sola CPU non c'è nulla da avviare
	if (ncpu == 1) return;

	// Finché lo heap è solo il primo MiB lasciato dal boot loader, la
	// pagina sta sotto A0000h, dove la Startup IPI la può raggiungere.
	// Il controllo resta comunque come difesa.
	void* p = alloc_aligned(DIM_PAGINA, std::align_val_t{DIM_PAGINA});
	paddr b = int_cast<paddr>(p); // indirizzo della pagina

	if (!p || b + DIM_PAGINA > 0xA0000) {
		flog(LOG_WARN, "smp: pagina per il trampolino non disponibile (%llx)",
			static_cast<unsigned long long>(b));
		dealloc(p);
		flog(LOG_WARN, "smp: AP non avviati, si continua con 1 CPU");
		return;
	}
	tramp_addr = b;
	flog(LOG_DEBUG, "smp: pagina del trampolino a %llx (vettore %llx)",
		static_cast<unsigned long long>(b), static_cast<unsigned long long>(b >> 12));
}

// definita in sistema.cpp
des_proc* crea_dummy(natl i);

void smp_avvia_ap()
{
	if (ncpu == 1 || tramp_addr == 0) return;

	// Le IPI vanno inviate con le interruzioni disabilitate: un gestore fra
	// le due scritture dell'ICR cambierebbe la destinazione.
	// Il controllo protegge da uno spostamento della chiamata in un punto
	// dove IF = 1.
	if (readRFLAGS() & BIT_IF) {
		flog(LOG_WARN, "smp: interruzioni abilitate, gli AP non si possono avviare");
		libera_pagina();
		flog(LOG_WARN, "smp: AP non avviati, si continua con 1 CPU");
		return;
	}

	// Gli AP vanno avviati con il lock del nucleo libero. Un AP che non ha
	// ancora eseguito ltr ha TR = 0, e cpu_corrente() lo vede come CPU 0: se
	// prendesse un'eccezione mentre il BSP tiene il lock, spinlock_acquire
	// lo scambierebbe per il BSP che rientra nel nucleo, e lo lascerebbe
	// entrare insieme al BSP. main() chiama questa funzione fuori dal
	// nucleo, dove il lock è libero. Anche in questo caso il controllo
	// protegge da uno spostamento della chiamata.
	if (nucleo_lock != 0) {
		flog(LOG_WARN, "smp: lock del nucleo tenuto, gli AP non si possono avviare");
		libera_pagina();
		flog(LOG_WARN, "smp: AP non avviati, si continua con 1 CPU");
		return;
	}

	// Gli AP partono con le tabelle del BSP: il trampolino copia il GDTR del
	// BSP e ogni AP lo carica con lgdt. Il GDTR deve quindi essere già quello
	// della GDT del nucleo, l'unica che contiene i descrittori dei TSS degli
	// AP: con la GDT del boot loader il loro ltr fallirebbe con un'eccezione
	// di protezione
	pseudo_descriptor gdtr;
	readGDTR(&gdtr);
	if (!gdt_ready || gdtr.base != int_cast<natq>(gdt)) {
		flog(LOG_WARN, "smp: GDT per CPU non pronta, gli AP non si possono avviare");
		libera_pagina();
		flog(LOG_WARN, "smp: AP non avviati, si continua con 1 CPU");
		return;
	}

	// Il gestore dell'interrupt spurio va installato prima di scrivere il
	// vettore in SVR, altrimenti il Local APIC può consegnarlo in qualsiasi
	// momento, e con il gate vuoto la CPU genererebbe un'eccezione. Se il gate
	// è già occupato non lo si sovrascrive.
	if (gate_present(VETT_SPURIO)) {
		flog(LOG_WARN, "smp: gate %x già occupato", VETT_SPURIO);
		libera_pagina();
		flog(LOG_WARN, "smp: AP non avviati, si continua con 1 CPU");
		return;
	}
	gate_init(VETT_SPURIO, a_spurio, false, LIV_SISTEMA);

	// Local APIC del BSP abilitato via software con il vettore spurio,
	// nessuna classe di priorità bloccata.
	lapic::write_reg(lapic::OFF_SVR, lapic::SVR_ENABLE | VETT_SPURIO);
	lapic::write_reg(lapic::OFF_TPR, 0);

	void (*entrata)(natq) = ap_main;

	// Copia del trampolino e celle comuni a tutti gli AP: controlla anche
	// che i registri del BSP siano nello stato atteso.
	if (!trampolino::setup(tramp_addr, entrata)) {
		libera_pagina();
		flog(LOG_WARN, "smp: AP non avviati, si continua con 1 CPU");
		return;
	}

	// stato del BSP, con cui si confronta quello di ogni AP
	read_cpu_state(stato[0]);
	flog(LOG_DEBUG, "smp: gate %x presente %d, trampolino pronto", VETT_SPURIO, gate_present(VETT_SPURIO));
	log_cpu_state(0);

	// Avvia un AP alla volta: tutti usano la stessa pagina e le celle per AP
	// (pila, indice) si riscrivono solo quando il precedente non le legge
	// più. Ogni AP tiene il proprio indice, anche se non si avvia.
	natb vettore = tramp_addr >> 12;
	natl n_online = 1;
	// indica se alla fine la pagina del trampolino può essere restituita allo heap
	bool pagina_libera = true; 

	for (natl i = 1; i < ncpu; i++) {
		natb id = cpu[i].apic_id;
		// una pila da 16 KiB per AP, allineata a 16 byte
		void* pila = alloc_aligned(DIM_PILA_AP, std::align_val_t{16});
		if (!pila) {
			// lo heap è esaurito e mancherebbe anche per le CPU seguenti
			flog(LOG_WARN, "smp: pila per cpu[%u] non allocata", i);
			break;
		}
		// Il dummy dell'AP viene scritto sia in dummy sia in esecuzione.
		// L'AP lo diventa alla fine di ap_main(), e da quel momento cpu[i].esecuzione
		// non è mai nullo. L'AP la legge solo entrando nel nucleo, in salva_stato, e
		// la trova scritta così come trova la pila che set_ap_stack() scrive qui
		// sotto: il BSP fa entrambe le scritture prima di mandare l'INIT-SIPI.
		des_proc* d = crea_dummy(i);
		if (!d) {
			// heap o id esauriti: mancherebbero anche per le CPU seguenti
			flog(LOG_WARN, "smp: dummy per cpu[%u] non creato", i);
			dealloc(pila);
			break;
		}
		cpu[i].dummy = d;
		cpu[i].esecuzione = d;
		trampolino::set_ap_stack(tramp_addr, int_cast<vaddr>(pila) + DIM_PILA_AP, i);
		// si usa l'APIC ID come destinazione delle IPI
		bool ok = lapic::send_init_sipi(id, vettore);
		natl attese = 0;
		if (ok && wait_ready(i, attese)) {
			// il verdetto lo scrive solo il BSP
			cpu[i].online = true;
			n_online++;
			flog(LOG_INFO, "smp: cpu[%u] avviata (apic_id=%u)", i, id);
			flog(LOG_DEBUG, "smp: cpu[%u] pronta dopo %u attese", i, attese);
			check_ap_state(i);
			continue;
		}
		// L'AP non è partito o non ha risposto. Prima di scrivere nel log
		// lo si ferma con un INIT, che lo riporta in wait-for-SIPI. Resta
		// in cpu[] con online falso, tiene il suo dummy e la sua pila non
		// si libera.
		natb step = trampolino::get_step(tramp_addr);
		bool fermata = lapic::send_ipi(id, lapic::ICR_INIT) && lapic::wait_icr();
		flog(LOG_WARN, "smp: cpu[%u] (apic_id=%u) esclusa (%s, passo %u)%s", i, id,
			ok ? "nessuna risposta" : "IPI non inviata", step, fermata ? "" : ", INIT non inviato");
		// Si prosegue solo se nessun AP usa più le celle del trampolino, cioè se
		// l'IPI è stata inviata, l'INIT di arresto è stato inviato e l'AP non si è
		// fermato a metà del trampolino (non è partito, oppure ne è già uscito).
		// Altrimenti ci si ferma e la pagina non si libera.
		bool fuori = step == trampolino::STEP_NONE || step == trampolino::STEP_ENTRY;
		if (!ok || !fermata || !fuori) {
			pagina_libera = false;
			break;
		}
	}
	
	ncpu_online = n_online;
	// Lo shorthand All Excluding Self si può usare solo se raggiunge
	// esattamente le CPU online: tutte quelle di cpu[] sono partite, e la
	// scoperta non ne ha lasciata fuori nessuna
	shorthand_ok = (n_online == ncpu) && !cpu_ignorate;
	if (n_online < ncpu)
		flog(LOG_WARN, "smp: %u CPU attive su %u", n_online, ncpu);
	// Nessun AP usa più la pagina: chi è partito ha caricato la GDT del BSP
	// ed esegue il proprio dummy in ap_main(), fuori dalla pagina, mentre chi
	// è stato fermato è in wait-for-SIPI.
	if (pagina_libera)
		libera_pagina();
	flog(LOG_INFO, "smp: %u AP avviati", n_online - 1);
}

/// @}

/// @addtogroup smpscheduling
/// @{

// Definiti in sistema.cpp. smp.cpp conosce des_proc solo per nome: la
// precedenza di un processo si legge con precedenza().
extern des_proc* pronti;
natl precedenza(const des_proc* p);
extern "C" void inspronti();
extern "C" void schedulatore();

extern "C" void c_ipi_pre()
{
	// Le interruzioni restano comunque disabilitate fino all'iretq, quindi
	// scriverlo qui invece che alla fine non cambia che cosa viene consegnato.
	apic_send_EOI();
	// Si cambia processo solo se il processo in testa alla coda pronti è più
	// importante di quello in esecuzione su questa CPU. A pari priorità non si
	// cambia, come nella versione a una CPU. Se la CPU esegue il suo dummy,
	// inspronti() non lo mette in coda.
	if (pronti && precedenza(pronti) > precedenza(get_esecuzione())) {
		inspronti();
		schedulatore();
	}
}

/// comando ICR dell'IPI di preemption con lo shorthand All Excluding Self
/// (bit 19:18 = 11): la destinazione viene ignorata
static const natl ICR_PRE_ALTRE = 0x000C4000 | IPI_PRE;
/// comando ICR dell'IPI di preemption senza shorthand: va alla CPU indicata
/// nella destinazione
static const natl ICR_PRE_UNA = 0x00004000 | IPI_PRE;

extern "C" void smp_check_preemption()
{
	// Con una sola CPU online non c'è nessuno da avvisare, e con la coda
	// vuota nessuna CPU può essere indietro: in questi casi si esce subito.
	if (ncpu_online < 2 || !pronti)
		return;
	// Una CPU è indietro se esegue un processo meno importante della testa
	// della coda.
	natl me = cpu_corrente();
	natl testa = precedenza(pronti);
	bool indietro = false;
	for (natl k = 0; k < ncpu && !indietro; k++)
		if (k != me && cpu_online(k) && precedenza(cpu[k].esecuzione) < testa)
			indietro = true;
	if (!indietro)
		return;
	// Si avvisano tutte le altre CPU online. Lo shorthand fa partire un'IPI
	// sola e si usa solo se arriva esattamente alle CPU online: un Local
	// APIC disabilitato, come quello di una CPU non avviata, non deve
	// ricevere IPI.
	// Se send_ipi() fallisce, lo stato resta quello di adesso e la prossima
	// uscita dal nucleo, di qualunque CPU, ripete il controllo.
	if (shorthand_ok) {
		// destinazione ignorata con lo shorthand
		lapic::send_ipi(0, ICR_PRE_ALTRE);
	} else {
		for (natl k = 0; k < ncpu; k++) {
			if (k == me || !cpu_online(k))
				continue;
			lapic::send_ipi(cpu[k].apic_id, ICR_PRE_UNA);
		}
	}
}

/// @}
/// @}
/// @}
