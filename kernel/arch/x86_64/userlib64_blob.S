/* 31AD: C ile derlenmis 64-bit kullanici kutuphanesi + test programi blob'u
 * build/user64/lib64test.bin -> cekirdek .rodata64'e gomulur. */
.section .rodata64, "a"
.global k64_ulib_blob_start
.global k64_ulib_blob_end
k64_ulib_blob_start:
.incbin "build/user64/lib64test.bin"
k64_ulib_blob_end:
