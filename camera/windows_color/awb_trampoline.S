.syntax unified
.thumb
.text
.global bridge_start,bridge_got_delta,bridge_add_pc,bridge_original,bridge_return
.thumb_func
bridge_start:
    adr.w r3, bridge_original
    orr r3,r3,#1
    ldr.w ip,bridge_got_delta
bridge_add_pc:
    add ip,pc
    ldr.w ip,[ip]
    bx ip
    .balign 4
bridge_got_delta:
    .word 0x12345678
.thumb_func
bridge_original:
    push {r4,r5,r6,r7,lr}
    mov r7,r1
    sub sp,#0x14
bridge_return:
    nop.w
