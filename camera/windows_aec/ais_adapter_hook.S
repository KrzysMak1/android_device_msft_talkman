.syntax unified
.thumb
.text
.p2align 2
.global talkman_ais_cmd
.type talkman_ais_cmd,%function
.thumb_func
talkman_ais_cmd:
 push {r4,lr}
 mov r1,r6
 mov r2,lr
 bl talkman_aec_ais_dispatch
 pop {r4,pc}
.size talkman_ais_cmd,.-talkman_ais_cmd
.section .note.GNU-stack,"",%progbits
