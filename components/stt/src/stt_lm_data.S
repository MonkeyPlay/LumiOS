// STT_LM_FILE is set by the build
#ifdef __APPLE__
    .const
#else
    .section .rodata.stt_lm, "a"
#endif
    .balign 4
    .global stt_lm_data
stt_lm_data:
    .incbin STT_LM_FILE
    .global stt_lm_end
stt_lm_end:
    .byte 0
