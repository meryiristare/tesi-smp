// copia il registro GDTR nei 10 byte puntati da %rdi
	.global readGDTR
readGDTR:
	.cfi_startproc
	sgdt (%rdi)
	retq
	.cfi_endproc
