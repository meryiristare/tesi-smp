// Trampolino per l'avvio degli AP (Application Processor).
//
// Il blocco [tramp_start, tramp_end) non si esegue mai da qui. trampolino::setup()
// lo copia all'inizio di una pagina sotto A0000h, di indirizzo fisico
// tramp_addr, e ne scrive le celle dati.
// Dopo la Startup IPI un AP lo esegue dalla copia, partendo in modo reale con
// CS = tramp_addr / 16 e IP = 0: l'indirizzo fisico è CS × 16 + IP, quindi la
// prima istruzione eseguita è quella all'indirizzo tramp_addr.
//
// Il blocco è assemblato e collegato nell'immagine del nucleo, a indirizzi
// fissi, ma gli AP lo eseguono dalla copia che setup() fa in tramp_addr, un
// indirizzo noto solo a runtime. Un'istruzione con l'indirizzo assoluto di
// un'etichetta del blocco (per esempio tramp_step) punterebbe quindi
// all'originale e non alla copia. Per questo il codice non usa mai indirizzi
// assoluti di ciò che sta nella pagina e li ricava da tramp_addr:
// - a 16 bit gli accessi usano DS = CS (base tramp_addr) e gli offset del blocco;
// - a 32 bit i segmenti hanno base 0 e gli accessi usano EBX = tramp_addr;
// - a 64 bit tramp_addr si ricalcola in RBX relativo a RIP (la distanza fra due
//   etichette del blocco è la stessa nella copia);
// - i due far jump sono indiretti, attraverso celle che setup()
//   scrive con tramp_addr + offset: i byte del codice non si modificano mai.
// Gli unici indirizzi assoluti puntano fuori dalla pagina e la copia non li
// cambia: tramp_park (nell'immagine originale), la funzione d'entrata e
// le tabelle del BSP. Nella parte a 64 bit non si usa l'indirizzamento
// relativo a RIP verso simboli fuori dal blocco.
// In sintesi, tutto ciò che sta dentro la pagina si indirizza a partire da
// tramp_addr, e ciò che sta fuori ha un indirizzo assoluto che la copia non cambia.
//
// La descrizione completa della mappa è nel gruppo libavvio di smp_hw.h.
#include "../include/libce.h"

// offset di un'etichetta del blocco rispetto all'inizio della pagina
#define OFF(x) ((x) - tramp_start)

// selettori della GDT temporanea (tramp_gdt)
.set TRAMP_SEL_CODE64, 0x08
.set TRAMP_SEL_DATA, 0x10
.set TRAMP_SEL_CODE32, 0x18

// Dopo lgdt della GDT del BSP l'AP resta con CS = 0x08: il selettore deve
// essere quello del codice di sistema a 64 bit anche nella GDT di libce
.if SEL_CODICE_SISTEMA != TRAMP_SEL_CODE64
.error "il codice a 64 bit della GDT temporanea deve usare SEL_CODICE_SISTEMA"
.endif

// valori di tramp_step: gli stessi di trampolino::STEP_* in smp_hw.h
.set STEP_REAL, 1
.set STEP_PROTECTED, 2
.set STEP_64, 3
.set STEP_ENTRY, 4

// numero dell'MSR IA32_EFER
.set MSR_EFER, 0xC0000080

	.text
	.global tramp_start
tramp_start:

//////////////////////////////////////////////////////////////////////////////
// modo reale, 16 bit
//////////////////////////////////////////////////////////////////////////////
	.code16
	// Nessuna interruzione durante i cambi di modo, altrimenti durante i
	// cambi di modo un'interruzione troverebbe una IDT e dei segmenti non
	// pronti.
	cli
	cld
	// Copia CS in DS. Dopo la SIPI CS vale trump_addr >> 4, quindi ora DS ha
	// la stessa base. In modo reale l'indirizzo di un dato è DS × 16 + offset,
	// per cui OFF(x), cioè la distanza di x dall'inizio del blocco, indirizza
	// la cella x della copia.
	movw %cs, %ax	// CS = tramp_addr >> 4
	movw %ax, %ds	// DS = CS: OFF(x) è l'indirizzo della cella x
	movb $STEP_REAL, OFF(tramp_step)
	// In EBX ricava tramp_addr. Prima estende CS a 32 bit, poi lo moltiplica
	// per 16. Serve più avanti, quando in modo protetto servirà l'indirizzo
	// completo della pagina.
	movzwl %ax, %ebx
	shll $4, %ebx	// EBX = tramp_addr, base fisica della pagina
	// Carica il registro GDTR con la GDT temporanea che sta nella pagina.
	// tramp_gdtr contiene limite e base, e il suffisso l con il prefisso 66h
	// dice di usare una base a 32 bit. Va fatto prima di attivare il modo
	// protetto.
	lgdtl OFF(tramp_gdtr)	// la GDT va caricata prima di PE
	// Legge CR0, mette a 1 il bit 0 (PE, Protection Enable) e lo riscrive: da
	// questo momento la CPU è in modo protetto. Gli altri bit restano quelli
	// lasciati dopo l'INIT.
	movl %cr0, %eax
	orl $1, %eax	// abilita PE. CD e NW restano quelli rimasti dopo INIT
	movl %eax, %cr0
	// far jump indiretto: subito dopo mov CR0, nessuna istruzione in mezzo
	ljmpl *OFF(tramp_jump32)

//////////////////////////////////////////////////////////////////////////////
// modo protetto, 32 bit, segmenti piatti (base 0)
//////////////////////////////////////////////////////////////////////////////
	.code32
	.global tramp_32
tramp_32:
	// Carica in tutti i registri di segmento dei dati il selettore 0x10, che
	// nella GDT temporanea è un segmento dati a 32 bit con base 0 e limite 4
	// GiB. Si fa prima di tutto perché DS ha ancora il valore del modo reale
	// (base tramp_addr) e OFF(x)(%ebx) indirizzerebbe tramp_addr due volte.
	// Con base 0 l'indirizzo è semplicemente EBX + OFF(x), cioè quello giusto.
	movw $TRAMP_SEL_DATA, %ax
	movw %ax, %ds
	movw %ax, %es
	movw %ax, %ss
	movw %ax, %fs
	movw %ax, %gs
	movb $STEP_PROTECTED, OFF(tramp_step)(%ebx)
	// l'ordine CR4, CR3, IA32_EFER, CR0 è imposto dall'architettura
	movl OFF(tramp_cr4)(%ebx), %eax
	movl %eax, %cr4		// PAE prima di PG
	movl OFF(tramp_cr3)(%ebx), %eax
	movl %eax, %cr3		// solo 32 bit: radice sotto 4 GiB
	// scrive il registro IA32_EFE
	movl $MSR_EFER, %ecx
	movl OFF(tramp_efer)(%ebx), %eax	// bit 31:0 del valore da scrivere
	movl OFF(tramp_efer)+4(%ebx), %edx	// bit 63:32 del valore da scrivere
	wrmsr			// EFER <- edx:eax, LME = 1 (LMA = 0 nella cella)
	movl OFF(tramp_cr0)(%ebx), %eax
	movl %eax, %cr0		// PG = 1 (attivs la paginazione)
	// Il processore porta LMA a 1. Questa istruzione e la successiva stanno
	// in una pagina mappata su sé stessa (finestra FM), perché appena la
	// paginazione è attiva l'indirizzo dell'istruzione successiva passa dalle
	// tabelle.

	// far jump indiretto a tramp_64
	ljmp *OFF(tramp_jump64)(%ebx)

//////////////////////////////////////////////////////////////////////////////
// 64 bit
//////////////////////////////////////////////////////////////////////////////
	.code64
	.global tramp_64
tramp_64:
	// EBX conteneva già tramp_addr, ma attraverso il cambio di modalità non conviene
	// fidarsi dei 32 bit alti di RBX, quindi lo si ricalcola per intero.
	leaq tramp_start(%rip), %rbx	// RBX = tramp_addr
	movb $STEP_64, OFF(tramp_step)(%rbx)
	// Carica per primo il registro IDTR con la IDT: finora un'eccezione avrebbe
	// usato la IDT del reset e avrebbe portato a un triple fault.
	lidt OFF(tramp_idtr64)(%rbx)
	// Carica GDTR con la GDT del BSP: da qui la GDT temporanea nella pagina
	// non serve più
	lgdt OFF(tramp_gdtr64)(%rbx)
	// Mette a zero tutti i registri di segmento dei dati, così come li lascia
	// il boot loader. Nel modo a 64 bit le basi di questi segmenti vengono
	// ignorate, ma i selettori devono comunque essere validi nella nuova GDT,
	// e il selettore nullo lo è sempre.
	xorl %eax, %eax
	movw %ax, %ds
	movw %ax, %es
	movw %ax, %ss
	movw %ax, %fs
	movw %ax, %gs
	// Carica in RSP la pila dell'AP che il BSP aveva messo in tramp_stack con
	// set_ap_stack()
	movq OFF(tramp_stack)(%rbx), %rsp
	pushq $2
	popfq	// RFLAGS: IF = 0, DF = 0
	// Carica in RDI l'argomento della funzione d'entrata
	movq OFF(tramp_arg)(%rbx), %rdi
	// Mette sulla pila come indirizzo di ritorno tramp_park, fuori dalla pagina.
	// Se la funzione d'entrata ritorna, il suo ret finisce in tramp_park.
	movabsq $tramp_park, %rax
	pushq %rax
	movb $STEP_ENTRY, OFF(tramp_step)(%rbx)
	// Salta all'indirizzo contenuto in tramp_entry, cioè ap_main
	jmpq *OFF(tramp_entry)(%rbx)

	// se il codice supera 0x100 byte l'assembler si ferma qui
	.org tramp_start + 0x100

//////////////////////////////////////////////////////////////////////////////
// dati: le celle a 0 le scrivono setup() e set_ap_stack()
//////////////////////////////////////////////////////////////////////////////

	// 0x100: GDT temporanea, con i bit Accessed già a 1 come nella GDT
	// del boot loader
	.global tramp_gdt
tramp_gdt:
	.quad 0				// 0x00 nullo
	.quad 0x00AF9B000000FFFF	// 0x08 codice a 64 bit (L = 1, D = 0)
	.quad 0x00CF93000000FFFF	// 0x10 dati a 32 bit, base 0 e limite 4 GiB
	.quad 0x00CF9B000000FFFF	// 0x18 codice a 32 bit, base 0 e limite 4 GiB
tramp_gdt_end:
	.word 0				// riempimento (base allineata a 4)

	// 0x122: operando di lgdtl (limite, poi base)
tramp_gdtr:
	.word tramp_gdt_end - tramp_gdt - 1
	.global tramp_gdtr_base
tramp_gdtr_base:
	.long 0				// 0x124: tramp_addr + 0x100
	.balign 8, 0

	// 0x128, 0x130: operandi m16:32 dei far jump (offset, selettore)
	.global tramp_jump32
tramp_jump32:
	.long 0				// tramp_addr + OFF(tramp_32)
	.word TRAMP_SEL_CODE32
	.balign 8, 0
	.global tramp_jump64
tramp_jump64:
	.long 0				// tramp_addr + OFF(tramp_64)
	.word TRAMP_SEL_CODE64
	.balign 8, 0

	// 0x138-0x14F: registri del BSP
	.global tramp_cr0
tramp_cr0:
	.long 0
	.global tramp_cr4
tramp_cr4:
	.long 0
	.global tramp_cr3
tramp_cr3:
	.quad 0
	.global tramp_efer
tramp_efer:
	.quad 0				// con LMA azzerato

	// 0x150, 0x160: GDTR e IDTR del BSP (10 byte ciascuno)
	.balign 16, 0
	.global tramp_gdtr64
tramp_gdtr64:
	.space 10, 0
	.balign 16, 0
	.global tramp_idtr64
tramp_idtr64:
	.space 10, 0
	.balign 16, 0

	// 0x170-0x187: funzione d'entrata, pila e argomento dell'AP
	.global tramp_entry
tramp_entry:
	.quad 0
	.global tramp_stack
tramp_stack:
	.quad 0
	.global tramp_arg
tramp_arg:
	.quad 0

	// 0x188: ultimo passo raggiunto dall'AP
	.global tramp_step
tramp_step:
	.byte 0
	.global tramp_end
tramp_end:

//////////////////////////////////////////////////////////////////////////////
// fuori dal blocco: resta nell'immagine originale e non viene copiato
//////////////////////////////////////////////////////////////////////////////

	// Stato dell'AP quando la funzione d'entrata ritorna: cli; hlt.
	// Da HLT lo risvegliano solo INIT, NMI e SMI. Dopo un NMI torna a fermarsi.
	.balign 16, 0
	.global tramp_park
tramp_park:
	.cfi_startproc
	.cfi_undefined rip
	cli
	hlt
	jmp tramp_park
	.cfi_endproc
