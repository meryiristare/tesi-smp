/// @file smp.s
/// @brief Supporto multiprocessore: parte assembler.
/// @addtogroup sistema
/// @{
/// @addtogroup smp
/// @{
/// @addtogroup smpavvio
/// @{

/// @brief Gestore degli interrupt spuri del Local APIC (vettore 0xFF).
///
/// Non invia l'EOI: la consegna di un interrupt spurio non imposta alcun
/// bit nell'ISR, e un EOI terminerebbe per errore un'altra interruzione in
/// servizio. Non salva lo stato e non tocca strutture del nucleo.
	.global a_spurio
a_spurio:
	.cfi_startproc
	.cfi_def_cfa_offset 40
	.cfi_offset rip, -40
	.cfi_offset rsp, -16
	iretq
	.cfi_endproc

/// @}
/// @}
/// @}
