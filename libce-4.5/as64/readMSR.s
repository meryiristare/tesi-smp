// legge un Model Specific Register: riceve il numero dell'MSR in %edi e
// restituisce il contenuto, a 64 bit, in %rax
	.global readMSR
readMSR:
	.cfi_startproc
	movl %edi, %ecx		// rdmsr vuole il numero dell'MSR in %ecx
	rdmsr				// %edx:%eax <- contenuto dell'MSR
	shlq $32, %rdx		// parte alta nei bit 63:32 di %rdx
	movl %eax, %eax		// azzera i bit 63:32 di %rax
	orq %rdx, %rax		// %rax <- %edx:%eax
	retq
	.cfi_endproc
