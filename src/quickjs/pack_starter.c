#ifdef LOKMA_PACK_STARTER
__asm__(".section .rodata.lokma_pack_starter,\"a\",@progbits\n"
        ".balign 16\n"
        ".globl lokma_pack_starter\n"
        ".hidden lokma_pack_starter\n"
        "lokma_pack_starter:\n"
        ".incbin \"" LOKMA_PACK_STARTER "\"\n"
        ".globl lokma_pack_starter_end\n"
        ".hidden lokma_pack_starter_end\n"
        "lokma_pack_starter_end:\n"
        ".previous\n");
#else
__asm__(".section .rodata.lokma_pack_starter,\"a\",@progbits\n"
        ".globl lokma_pack_starter\n"
        ".hidden lokma_pack_starter\n"
        ".globl lokma_pack_starter_end\n"
        ".hidden lokma_pack_starter_end\n"
        "lokma_pack_starter:\n"
        "lokma_pack_starter_end:\n"
        ".previous\n");
#endif
