// restituisce in %rax il contenuto di CR4
	.global readCR4
readCR4:
	.cfi_startproc
	movq %cr4, %rax
	retq
	.cfi_endproc
