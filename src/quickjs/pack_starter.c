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
#elif defined(__APPLE__)
__asm__(".section __TEXT,__const\n"
        ".globl _lokma_pack_starter\n"
        ".private_extern _lokma_pack_starter\n"
        ".globl _lokma_pack_starter_end\n"
        ".private_extern _lokma_pack_starter_end\n"
        "_lokma_pack_starter:\n"
        "_lokma_pack_starter_end:\n"
        ".byte 0\n");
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
