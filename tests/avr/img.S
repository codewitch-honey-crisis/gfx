; the test image in flash. One object this large can't be a C array on AVR
; (size_t is 16 bits), so big assets are linked in from assembly; gfx reaches
; them through GFX_PROGMEM_ADDRESS. IMG_BIN is the path of img.bin.
    .section .progmemx.gfx_img,"a",@progbits
    .global img
    .type img, @object
img:
    .incbin IMG_BIN
    .size img, 67200
