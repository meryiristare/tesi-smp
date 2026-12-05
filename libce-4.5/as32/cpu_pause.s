// istruzione PAUSE, da usare nei cicli di attesa attiva
	.global cpu_pause
cpu_pause:
	.cfi_startproc
	pause
	ret
	.cfi_endproc
