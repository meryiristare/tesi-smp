// restituisce in %rax il contenuto di RFLAGS
	.global readRFLAGS
readRFLAGS:
	.cfi_startproc
	pushfq
	.cfi_adjust_cfa_offset 8
	popq %rax
	.cfi_adjust_cfa_offset -8
	retq
	.cfi_endproc
