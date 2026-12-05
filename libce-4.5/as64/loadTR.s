// carica il registro TR con il selettore in %di (primo argomento, 16 bit): il
// processore copia base, limite e attributi del descrittore di TSS nella
// parte nascosta di TR e marca il descrittore busy
// [SPEC SDM3 §2.4.4, §10.2.4, §12.8.4]
	.global loadTR
loadTR:
	.cfi_startproc
	ltr %di
	retq
	.cfi_endproc

