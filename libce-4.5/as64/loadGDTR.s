// carica il registro GDTR dai 10 byte puntati da %rdi (primo argomento): in
// IA-32e mode lgdt legge il limite (16 bit) e poi la base (64 bit)
// [SPEC SDM3 §2.4.1, §3.5.1 Fig. 3-11]
	.global loadGDTR
loadGDTR:
	.cfi_startproc
	lgdt (%rdi)
	retq
	.cfi_endproc

