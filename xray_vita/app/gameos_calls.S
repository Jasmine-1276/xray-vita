/* What the game calls of GameOS's loader plugin (ur0:tai/gameos_loader.skprx, github.com/shoui520/PSP2-GameOS): only its numbers.
   Weak (8): without the plugin the game starts all the same, and these words stay as they are (app/gameos.cpp looks at them). */
	.arch armv7a
	.section .vitalink.fstubs.GameosLoader,"ax",%progbits
.macro CALL name, number
	.align 4
	.global \name
	.type \name, %function
\name:
	.word 0x00000008
	.word 0x914F6F80
	.word \number
	.align 4
.endm
	CALL gameosLoaderBoot,         0x65D37B4F
	CALL gameosLoaderCheckProfile, 0x0001214A
	CALL gameosLoaderGetStatus,    0xE9F99A09
	CALL gameosLoaderWriteBootCfg, 0xD379386F
