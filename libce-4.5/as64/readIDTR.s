// copia il registro IDTR nei 10 byte puntati da %rdi
	.global readIDTR
readIDTR:
	.cfi_startproc
	sidt (%rdi)
	retq
	.cfi_endproc
