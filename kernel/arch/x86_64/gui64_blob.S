/* M2: charOS 64-bit i3 masaustu blob'lari (eski wlcomp64 kaldirildi). */
.section .rodata64, "a"
.global k64_i3comp_blob_start
.global k64_i3comp_blob_end
k64_i3comp_blob_start:
.incbin "build/gui64/i3comp64.blob"
k64_i3comp_blob_end:

.global k64_wldemo_blob_start
.global k64_wldemo_blob_end
k64_wldemo_blob_start:
.incbin "build/gui64/wldemo64.blob"
k64_wldemo_blob_end:

.global k64_wlterm_blob_start
.global k64_wlterm_blob_end
k64_wlterm_blob_start:
.incbin "build/gui64/wlterm64.blob"
k64_wlterm_blob_end:

.global k64_i3msg_blob_start
.global k64_i3msg_blob_end
k64_i3msg_blob_start:
.incbin "build/gui64/i3msg64.blob"
k64_i3msg_blob_end:

.global k64_i3event_blob_start
.global k64_i3event_blob_end
k64_i3event_blob_start:
.incbin "build/gui64/i3event64.blob"
k64_i3event_blob_end:

.global k64_wsh_blob_start
.global k64_wsh_blob_end
k64_wsh_blob_start:
.incbin "build/gui64/wsh64.blob"
k64_wsh_blob_end:

.global k64_wecho_blob_start
.global k64_wecho_blob_end
k64_wecho_blob_start:
.incbin "build/gui64/wecho64.blob"
k64_wecho_blob_end:

.global k64_wcat_blob_start
.global k64_wcat_blob_end
k64_wcat_blob_start:
.incbin "build/gui64/wcat64.blob"
k64_wcat_blob_end:

.global k64_wptytest_blob_start
.global k64_wptytest_blob_end
k64_wptytest_blob_start:
.incbin "build/gui64/wptytest64.blob"
k64_wptytest_blob_end:

.global k64_wshtest_blob_start
.global k64_wshtest_blob_end
k64_wshtest_blob_start:
.incbin "build/gui64/wshtest64.blob"
k64_wshtest_blob_end:

.global k64_wjobtest_blob_start
.global k64_wjobtest_blob_end
k64_wjobtest_blob_start:
.incbin "build/gui64/wjobtest64.blob"
k64_wjobtest_blob_end:

.global k64_wltray_blob_start
.global k64_wltray_blob_end
k64_wltray_blob_start:
.incbin "build/gui64/wltray64.blob"
k64_wltray_blob_end:
