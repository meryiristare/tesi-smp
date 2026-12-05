// restituisce in %rax il contenuto di CR0
	.global readCR0
readCR0:
	.cfi_startproc
	movq %cr0, %rax
	retq
	.cfi_endproc
