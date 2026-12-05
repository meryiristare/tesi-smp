/*! @file smp_hw.h
 *  @brief Supporto hardware per il multiprocessore: Local APIC, tabelle ACPI
 *  e avvio degli AP.
 *
 *  Va incluso dopo libce.h.
 */

//////////////////////////////////////////////////////////////////////////////
/// @addtogroup libsmp SMP: Local APIC, tabelle ACPI e avvio degli AP
///
/// Funzioni di basso livello con cui il nucleo scopre ed avvia le CPU della 
/// macchina e accede al Local APIC (gruppo *Supporto multiprocessore (SMP)*
/// della documentazione del nucleo).
/// @{
//////////////////////////////////////////////////////////////////////////////

//////////////////////////////////////////////////////////////////////////////
/// @addtogroup liblapic Local APIC
///
/// Accesso ai registri del Local APIC in modo xAPIC. I registri sono mappati
/// in memoria a partire da lapic::BASE, uno ogni 16 byte, e si leggono e
/// scrivono solo con accessi a 32 bit. Ogni CPU vede all'indirizzo 
/// lapic::BASE il proprio Local APIC: le funzioni agiscono sempre sul Local
/// APIC della CPU che le esegue.
///
/// Le funzioni vanno chiamate a livello sistema, con la finestra sulla memoria
/// fisica attiva: il boot loader mappa la zona dei registri con PCD e PWT.
/// @{
//////////////////////////////////////////////////////////////////////////////

/// namespace per le risorse legate al Local APIC
namespace lapic {

/// @name Indirizzo e offset dei registri
/// @{

/// indirizzo fisico dei registri del Local APIC (valore dopo il reset)
static const natq BASE = 0xFEE00000;
/// Local APIC ID (l'ID sta nei bit 31:24)
static const natl OFF_ID = 0x020;
/// Task Priority Register
static const natl OFF_TPR = 0x080;
/// Spurious Interrupt Vector Register
static const natl OFF_SVR = 0x0F0;
/// Interrupt Command Register, bit 31:0 (scriverlo invia l'IPI)
static const natl OFF_ICR_L = 0x300;
/// Interrupt Command Register, bit 63:32 (destinazione nei bit 63:56)
static const natl OFF_ICR_H = 0x310;
/// @}

/// @name Bit dei registri
/// @{

/// SVR: abilitazione software del Local APIC (bit 8)
static const natl SVR_ENABLE = 1U << 8;
/// ICR: Delivery Status (bit 12), vale 1 finché l'IPI precedente non è partita
static const natl ICR_PENDING = 1U << 12;
/// @}

/// @name MSR IA32_APIC_BASE
/// @{

/// numero dell'MSR IA32_APIC_BASE
static const natl MSR_APIC_BASE = 0x1B;
/// IA32_APIC_BASE: indica se la CPU è il bootstrap processor (bit 8)
static const natl APIC_BASE_BSP = 1U << 8;
/// IA32_APIC_BASE: Local APIC in modo x2APIC (bit 10, EXTD)
static const natl APIC_BASE_EXTD = 1U << 10;
/// IA32_APIC_BASE: abilita o disabilita il Local APIC a livello globale (bit 11)
static const natl APIC_BASE_EN = 1U << 11;
/// @}

/*! @brief Legge un registro del Local APIC.
 *
 * @param off	offset del registro rispetto a lapic::BASE: una delle
 * 		costanti OFF_* 
 * @return	contenuto del registro
 * @note L'allineamento a 16 byte chiesto dall'SDM non è controllato: basta
 *   passare una delle costanti OFF_*, che sono tutte multiple di 16.
 */
natl read_reg(natl off);

/*! @brief Scrive un registro del Local APIC.
 *
 * @param off	offset del registro, come per read_reg()
 * @param val	valore da scrivere
 * @note Non va usata su OFF_ID: l'SDM sconsiglia di cambiare l'APIC ID.
 * @note L'allineamento a 16 byte chiesto dall'SDM non è controllato: basta
 *   passare una delle costanti OFF_*, che sono tutte multiple di 16.
 */
void write_reg(natl off, natl val);

/*! @brief Restituisce l'APIC ID della CPU che la esegue.
 *
 * @return	bit 31:24 del registro OFF_ID
 */
natb get_id();

/// @brief numero massimo di letture dell'ICR fatte da wait_icr()
///
/// Il valore conta letture, non microsecondi.
static const natl ICR_MAX_LETTURE = 100000;

/*! @brief Attende che il Local APIC abbia inviato l'IPI precedente.
 *
 * Legge l'ICR finché il bit ICR_PENDING non torna a zero, al più
 * ICR_MAX_LETTURE volte.
 *
 * @return	true se il bit è a zero, cioè il Local APIC può accettare una
 * 		nuova IPI, false se è rimasto a 1 per ICR_MAX_LETTURE letture
 * @note Il bit dice solo che l'IPI è partita dal Local APIC di questa CPU,
 * 	 non che la CPU destinataria l'abbia ricevuta.
 */
bool wait_icr();

/*! @brief Invia una IPI a una CPU, indicata con il suo APIC ID.
 *
 * Attende con wait_icr() che l'IPI precedente sia partita, scrive la
 * destinazione nella parte alta dell'ICR e poi il comando nella parte
 * bassa: è questa scrittura a far partire l'IPI.
 *
 * @param dest	APIC ID della CPU destinataria (diverso da 0xFF, che in
 * 		modo fisico indica tutte le CPU)
 * @param cmd	valore dei bit 31:0 dell'ICR, con il bit 11 (Destination
 * 		Mode) a 0
 * @return	true se l'IPI è stata scritta nell'ICR, false se l'IPI
 * 		precedente non è partita entro ICR_MAX_LETTURE letture
 * @note Va chiamata con le interruzioni disabilitate: un gestore che
 * 	 inviasse un'altra IPI fra le due scritture cambierebbe la
 * 	 destinazione.
 */
bool send_ipi(natb dest, natl cmd);

}

/*! @brief Legge un Model Specific Register.
 *
 * @param msr	numero dell'MSR
 * @return	contenuto dell'MSR
 */
extern "C" natq readMSR(natl msr);

/// @}

//////////////////////////////////////////////////////////////////////////////
/// @addtogroup libavvio Avvio degli AP (trampolino e INIT-SIPI-SIPI)
///
/// Funzioni con cui il bootstrap processor (BSP) prepara l'avvio degli
/// altri processori (AP). Ogni AP deve arrivare a 64 bit con gli stessi
/// registri di controllo, la stessa IA32_EFER e le stesse tabelle dei
/// descrittori (GDT e IDT) del BSP. loadGDTR() e loadTR() caricano una nuova
/// GDT e il registro TR, per esempio per dare a ogni CPU il proprio TSS.
///
/// Il trampolino (as64/trampolino.s) è il codice che l'AP esegue dopo la
/// Startup IPI: parte in modo reale a 16 bit, passa per il modo protetto a
/// 32 bit, attiva la paginazione con le tabelle del BSP, arriva a 64 bit,
/// carica IDT e GDT del BSP e salta a una funzione d'entrata con la propria
/// pila. lapic::send_init_sipi() invia all'AP la sequenza INIT, Startup IPI,
/// Startup IPI che lo fa partire dalla pagina del trampolino.
///
/// Mappa della pagina:
///
/// offset  |byte  contenuto								 |
/// --------+------------------------------------------------+
/// 0x000   │ CODICE: 16 bit → 32 bit → 64 bit               │
///         │                                                │
///         +------------------------------------------------+
/// 0x100   │ GDT temporanea (4 descrittori da 8 byte)       │
///         │   0x00 nullo         0x08 codice 64 bit        │
///         │   0x10 dati          0x18 codice 32 bit        │
///         +------------------------------------------------+
/// 0x122   │ 6   limite e base della GDT (per lgdtl)        │
/// 0x128   │ 6   far jump a 32 bit (offset, selettore)      │
/// 0x130   │ 6   far jump a 64 bit (offset, selettore)      │
///         +------------------------------------------------+
/// 0x138   │ 4   CR0                 -+                     │
/// 0x13C   │ 4   CR4                  │ copiati             │
/// 0x140   │ 8   CR3                  │ dal BSP             │
/// 0x148   │ 8   IA32_EFER            │                     │
/// 0x150   │ 10  GDTR                 │                     │
/// 0x160   │ 10  IDTR                -+                     │
///         +------------------------------------------------+
/// 0x170   │ 8   funzione d'entrata   comune a tutti        │
/// 0x178   │ 8   cima della pila      | cambiano            │
/// 0x180   │ 8   argomento (indice)   | per ogni AP         │
/// 0x188   │ 1   passo raggiunto      scritto dall'AP       │
///         +------------------------------------------------+
/// 0x189   │     non usato                                  │
///  ...    │                                                │
/// 0xFFF   +------------------------------------------------+
/// 
/// @{
//////////////////////////////////////////////////////////////////////////////

/// namespace per le risorse legate al trampolino di avvio degli AP
namespace trampolino {

/// @name Bit dei registri di controllo e di IA32_EFER
/// @{

/// numero dell'MSR IA32_EFER (lo stesso usato dal boot loader)
static const natl MSR_EFER = 0xC0000080;
/// IA32_EFER: IA-32e mode abilitato (bit 8, LME)
static const natq EFER_LME = 1ULL << 8;
/// IA32_EFER: IA-32e mode attivo (bit 10, LMA), in sola lettura
static const natq EFER_LMA = 1ULL << 10;
/// CR0: paginazione abilitata (bit 31, PG)
static const natq CR0_PG = 1ULL << 31;
/// CR4: Physical Address Extension (bit 5, PAE)
static const natq CR4_PAE = 1ULL << 5;
/// CR4: identificatori di contesto dei processi abilitati (bit 17, PCIDE)
static const natq CR4_PCIDE = 1ULL << 17;
/// @}

/// @name Passi del trampolino (valori restituiti da get_step())
/// @{

/// l'AP non ha ancora eseguito il trampolino
static const natb STEP_NONE = 0;
/// l'AP è nel trampolino, in modo reale
static const natb STEP_REAL = 1;
/// l'AP è in modo protetto a 32 bit
static const natb STEP_PROTECTED = 2;
/// l'AP è a 64 bit, con la paginazione del BSP
static const natb STEP_64 = 3;
/// l'AP ha caricato IDT, GDT e pila e salta alla funzione d'entrata
static const natb STEP_ENTRY = 4;
/// @}

}

/*! @brief Contenuto del registro GDTR o IDTR (pseudo-descrittore).
 *
 * In IA-32e mode sgdt e sidt scrivono in memoria 10 byte: il limite a 16
 * bit e poi la base a 64 bit. La struttura è packed perché la base segue
 * il limite senza riempimento.
 */
struct pseudo_descriptor {
	/// dimensione della tabella in byte, meno 1
	natw limit;
	/// indirizzo del byte 0 della tabella
	natq base;
} __attribute__((packed));

static_assert(sizeof(pseudo_descriptor) == 10, "pseudo_descriptor deve essere lungo 10 byte");

/*! @brief Legge il registro RFLAGS.
 *
 * @return	contenuto di RFLAGS
 */
extern "C" natq readRFLAGS();

/*! @brief Esegue l'istruzione pause, per i cicli di attesa attiva.
 */
extern "C" void cpu_pause();

/*! @brief Legge il registro di controllo CR0.
 *
 * @return	contenuto di CR0 (i bit 63:32 sono riservati)
 */
extern "C" natq readCR0();

/*! @brief Legge il registro di controllo CR4.
 *
 * @return	contenuto di CR4
 */
extern "C" natq readCR4();

/*! @brief Copia il registro GDTR in memoria (istruzione sgdt).
 *
 * @param[out] dst	dove scrivere i 10 byte di limite e base
 */
extern "C" void readGDTR(pseudo_descriptor* dst);

/*! @brief Carica il registro GDTR (istruzione lgdt).
 *
 * @param[in] src	limite e base della nuova GDT (10 byte)
 * @note La tabella deve essere mappata e valida.
 */
extern "C" void loadGDTR(const pseudo_descriptor* src);

/*! @brief Carica il registro TR (istruzione ltr).
 *
 * Il processore copia nella parte nascosta di TR base, limite e attributi
 * del descrittore di TSS indicato, e marca il descrittore busy.
 *
 * @param sel	selettore di un descrittore di TSS nella GDT corrente
 * @note Il descrittore deve essere disponibile (non busy): un secondo ltr
 * 	 sullo stesso descrittore causa un'eccezione di protezione generale.
 */
extern "C" void loadTR(natw sel);

/*! @brief Copia il registro IDTR in memoria (istruzione sidt).
 *
 * @param[out] dst	dove scrivere i 10 byte di limite e base
 */
extern "C" void readIDTR(pseudo_descriptor* dst);

namespace trampolino {

/*! @brief Copia il trampolino nella pagina e ne scrive le celle comuni.
 *
 * Controlla la pagina e i registri del BSP, copia il blocco del trampolino
 * all'inizio della pagina e scrive le celle uguali per tutti gli AP: base
 * della GDT temporanea, destinazioni dei due far jump, CR0, CR3, CR4 e
 * IA32_EFER (con LMA azzerato), GDTR e IDTR del BSP, funzione d'entrata.
 *
 * @param pagina	indirizzo fisico della pagina, allineato a DIM_PAGINA,
 * 			con pagina + DIM_PAGINA ≤ A0000h
 * @param entrata	funzione che ogni AP esegue a 64 bit con l'argomento
 * 			scritto da set_ap_stack(); se ritorna, l'AP si ferma in cli; hlt
 * @return		false se la pagina non va bene o se il BSP non è nello stato
 * 			atteso (bit alti di CR0, CR3 o CR4 non nulli, PCIDE attivo, 
 * 			paginazione IA-32e non attiva)
 * @note Va chiamata sul BSP quando nessun AP sta eseguendo la pagina. Il
 * 	 vettore della Startup IPI è pagina >> 12.
 */
bool setup(paddr pagina, void (*entrata)(natq));

/*! @brief Scrive nella pagina la pila e l'argomento di un AP.
 *
 * Azzera anche la cella del passo. Le scritture sono in memoria prima di
 * ogni scrittura successiva nell'ICR, cioè prima della Startup IPI.
 *
 * @param pagina	pagina già preparata con setup()
 * @param stack_top	indirizzo della cima della pila, allineato a 16 byte
 * @param arg		argomento della funzione d'entrata (per il nucleo,
 * 			l'indice logico dell'AP)
 * @note Va chiamata quando nessun AP sta eseguendo la pagina.
 */
void set_ap_stack(paddr pagina, vaddr stack_top, natq arg);

/*! @brief Restituisce l'ultimo passo del trampolino raggiunto da un AP.
 *
 * @param pagina	pagina preparata con setup()
 * @return		uno dei valori STEP_*
 */
natb get_step(paddr pagina);

}

namespace lapic {

/// @name Comandi dell'ICR per l'avvio degli AP
/// @{

/// INIT in modo fisico: Delivery Mode 101, Level = 1, fronte
static const natl ICR_INIT = 0x00004500;
/// Startup IPI in modo fisico: Delivery Mode 110, Level = 1, fronte; il
/// vettore (bit 7:0) è il numero della pagina da cui l'AP parte
static const natl ICR_SIPI = 0x00004600;
/// @}

/*! @brief Avvia un AP con la sequenza INIT, Startup IPI, Startup IPI.
 *
 * Dopo ogni IPI attende che il Local APIC l'abbia inviata. 
 * Se l'AP è già partito con la prima Startup IPI, ignora la seconda.
 *
 * @param dest		APIC ID dell'AP
 * @param vector	numero della pagina da cui l'AP parte in modo reale
 * @return		true se le tre IPI sono partite, false se il vettore è
 * 			riservato o se un'IPI non è partita entro
 * 			ICR_MAX_LETTURE letture
 */
bool send_init_sipi(natb dest, natb vector);

}

/// @}

//////////////////////////////////////////////////////////////////////////////
/// @addtogroup libacpi Tabelle ACPI (MADT)
///
/// Ricerca delle tabelle ACPI lungo la catena RSDP, RSDT o XSDT, tabella
/// cercata. Le tabelle si leggono all'indirizzo fisico, attraverso la finestra
/// sulla memoria fisica, e solo se stanno in [DIM_PAGINA, 4 GiB). Una tabella
/// si accetta solo se firma, lunghezza e checksum sono corrette.
/// @{
//////////////////////////////////////////////////////////////////////////////

/// namespace per le risorse legate alle tabelle ACPI
namespace acpi {

/// @name RSDP
/// @{

/// byte coperti dalla prima checksum (struttura della versione 1.0)
static const natl RSDP_CHECKSUM_V1 = 20;
/// offset di Revision (0 per ACPI 1.0, 2 dalla versione 2.0)
static const natl RSDP_REVISION = 15;
/// offset di RsdtAddress (indirizzo a 32 bit della RSDT)
static const natl RSDP_RSDT = 16;
/// offset di Length (solo se Revision >= 2)
static const natl RSDP_LENGTH = 20;
/// offset di XsdtAddress (indirizzo a 64 bit dell'XSDT, solo se Revision >= 2)
static const natl RSDP_XSDT = 24;
/// lunghezza minima della struttura se Revision >= 2
static const natl RSDP_DIM_V2 = 36;
/// @}

/// @name Header comune delle tabelle
/// @{

/// offset di Length (lunghezza della tabella, header compreso)
static const natl HDR_LENGTH = 4;
/// offset di Revision
static const natl HDR_REVISION = 8;
/// lunghezza dell'header
static const natl HDR_DIM = 36;
/// @brief lunghezza massima accettata per una tabella (limite di libce, non
/// della specifica)
static const natl LUNG_MAX = 64 * KiB;
/// @}

/// @name MADT
/// @{

/// offset di Local Interrupt Controller Address
static const natl MADT_LAPIC_ADDR = 36;
/// offset di Flags (bit 0: PCAT_COMPAT)
static const natl MADT_FLAGS = 40;
/// offset della prima struttura
static const natl MADT_STRUCT = 44;
/// @}

/// @name Tipi delle strutture della MADT
/// @{

/// Processor Local APIC
static const natl MADT_TYPE_LAPIC = 0;
/// I/O APIC
static const natl MADT_TYPE_IOAPIC = 1;
/// Interrupt Source Override
static const natl MADT_TYPE_ISO = 2;
/// Local APIC Address Override
static const natl MADT_TYPE_LAPIC_OVR = 5;
/// Processor Local x2APIC
static const natl MADT_TYPE_X2APIC = 9;
/// @}

/// @name Lunghezza minima delle strutture della MADT
/// @{

/// struttura Processor Local APIC
static const natl LENGTH_LAPIC = 8;
/// struttura I/O APIC
static const natl LENGTH_IOAPIC = 12;
/// struttura Interrupt Source Override
static const natl LENGTH_ISO = 10;
/// struttura Local APIC Address Override
static const natl LENGTH_LAPIC_OVR = 12;
/// struttura Processor Local x2APIC
static const natl LENGTH_X2APIC = 16;
/// @}

/// @name Flag delle strutture Processor Local APIC
/// @{

/// la CPU è abilitata
static const natl LAPIC_ENABLED = 1U << 0;
/// la CPU è disabilitata, ma si può abilitare durante il funzionamento
static const natl LAPIC_ONLINE_CAPABLE = 1U << 1;
/// @}

/// Riassunto della MADT, scritto da leggi_madt()
struct info_madt {
	/// @brief indirizzo fisico dei registri dei Local APIC (offset 36, o il
	/// valore della struttura Local APIC Address Override)
	paddr lapic_addr;
	/// campo Flags della MADT (bit 0: PCAT_COMPAT)
	natl flags;
	/// campo Revision: indica la versione del formato della MADT
	natb revision;
	/// @brief strutture Processor Local APIC abilitate e con ID valido,
	/// comprese quelle che non sono entrate nel vettore degli ID
	natl n_lapic;
	/// ID scritti nel vettore del chiamante (al più la sua capacità)
	natl n_copiati;
	/// strutture Processor Local APIC disabilitate ma Online Capable
	natl n_hotplug;
	/// strutture Processor Local x2APIC abilitate
	natl n_x2apic;
	/// strutture I/O APIC
	natl n_ioapic;
	/// indirizzo fisico del primo I/O APIC
	paddr ioapic_addr;
	/// @brief GSI su cui arriva l'IRQ 0 ISA (0 se non c'è un Interrupt
	/// Source Override)
	natl gsi_irq0;
	/// la MADT contiene una struttura Local APIC Address Override
	bool override_lapic;
};

/*! @brief Cerca la RSDP (Root System Description Pointer).
 *
 * Cerca a passi di 16 byte, prima in [0x9FC00, 0xA0000) (l'ultimo KiB sotto
 * 640 KiB, al posto dell'EBDA) e poi nella ROM del BIOS, [0xE0000, 0x100000).
 * Accetta il primo candidato con la firma "RSD PTR " e la checksum dei primi
 * 20 byte nulla.
 *
 * @return	indirizzo fisico della RSDP, o 0 se non c'è
 */
paddr trova_rsdp();

/*! @brief Controlla una tabella ACPI con l'header standard.
 *
 * @param addr		indirizzo fisico della tabella
 * @param signature	firma attesa
 * @param min_length	lunghezza minima accettata, header compreso
 * @return		true se l'header è nella finestra FM, la firma è
 * 			quella attesa, la lunghezza è compresa fra min_length e
 * 			LUNG_MAX, la tabella intera è nella finestra FM e la
 * 			somma dei suoi byte vale 0
 */
bool tabella_valida(paddr addr, const char* signature, natl min_length);

/*! @brief Cerca una tabella ACPI a partire dalla RSDP.
 *
 * Usa l'XSDT se la RSDP ha Revision >= 2 e l'XSDT è valida, altrimenti la
 * RSDT. Restituisce la prima tabella elencata che ha la firma data e supera
 * tabella_valida().
 *
 * @param rsdp		indirizzo della RSDP
 * @param signature	firma della tabella cercata
 * @param min_length	lunghezza minima accettata per la tabella
 * @return		indirizzo fisico della tabella, o 0 se non c'è
 */
paddr trova_tabella(paddr rsdp, const char* signature, natl min_length);

/*! @brief Legge le strutture della MADT.
 *
 * Scorre le strutture che seguono i campi fissi della MADT. Copia in apic_id,
 * nell'ordine della tabella, l'APIC ID di ogni CPU abilitata fino a capacity
 * elementi.
 *
 * @param madt		indirizzo fisico della MADT
 * @param apic_id	vettore in cui scrivere gli APIC ID
 * @param capacity	numero di elementi di apic_id
 * @param[out] info	riassunto della MADT
 * @return		true se tutte le strutture hanno una lunghezza valida,
 * 			false se una è troncata o ha una lunghezza non valida
 */
bool leggi_madt(paddr madt, natb apic_id[], natl capacity, info_madt& info);

/*! @brief Elenca le CPU abilitate descritte dalla MADT.
 *
 * Segue la catena RSDP, RSDT o XSDT, MADT e poi legge la MADT con leggi_madt().
 *
 * @param apic_id	vettore in cui scrivere gli APIC ID
 * @param capacity	numero di elementi di apic_id
 * @param[out] info	riassunto della MADT
 * @return		true se RSDP, RSDT o XSDT e MADT sono valide
 */
bool trova_cpu(natb apic_id[], natl capacity, info_madt& info);

}
/// @}
/// @}
