# Rx runtime for RV32IM / ILP32.
# Precompiled from compiler/src/ir/runtime.c.
# This fallback is used when clang-22 is absent during OJ BUILD.
    .text
    .globl __rx_alloc
__rx_alloc:
    addi sp, sp, -16
    sw ra, 12(sp)
    call malloc
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

    .globl __rx_vec_new
__rx_vec_new:
    addi sp, sp, -16
    sw ra, 12(sp)
    li a0, 12
    call malloc
    sw zero, 0(a0)
    sw zero, 4(a0)
    sw zero, 8(a0)
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

    .globl __rx_vec_push
__rx_vec_push:
    addi sp, sp, -32
    sw ra, 28(sp)
    sw s0, 24(sp)
    sw s1, 20(sp)
    sw s2, 16(sp)
    sw s3, 12(sp)
    sw s4, 8(sp)
    mv s0, a0
    lw a0, 4(a0)
    lw a3, 8(s0)
    mv s1, a2
    bne a0, a3, .Lrx_push_has_capacity
    mv s4, a1
    bnez a0, .Lrx_push_grow_nonempty
    li s3, 4
    j .Lrx_push_allocate
.Lrx_push_has_capacity:
    lw s2, 0(s0)
    j .Lrx_push_copy
.Lrx_push_grow_nonempty:
    slli s3, a0, 1
.Lrx_push_allocate:
    mul a0, s3, s1
    call malloc
    lw a2, 4(s0)
    mv s2, a0
    beqz a2, .Lrx_push_no_old_elements
    lw a1, 0(s0)
    mul a2, a2, s1
    mv a0, s2
    call memcpy
    lw a0, 4(s0)
    j .Lrx_push_update_header
.Lrx_push_no_old_elements:
    li a0, 0
.Lrx_push_update_header:
    mv a1, s4
    sw s2, 0(s0)
    sw s3, 8(s0)
.Lrx_push_copy:
    mul a0, a0, s1
    add a0, s2, a0
    mv a2, s1
    call memcpy
    lw a0, 4(s0)
    addi a0, a0, 1
    sw a0, 4(s0)
    lw ra, 28(sp)
    lw s0, 24(sp)
    lw s1, 20(sp)
    lw s2, 16(sp)
    lw s3, 12(sp)
    lw s4, 8(sp)
    addi sp, sp, 32
    ret

    .globl __rx_vec_remove
__rx_vec_remove:
    addi sp, sp, -32
    sw ra, 28(sp)
    sw s0, 24(sp)
    sw s1, 20(sp)
    sw s2, 16(sp)
    sw s3, 12(sp)
    mv s0, a0
    lw s2, 0(a0)
    mv s1, a3
    mv a0, a2
    mv s3, a1
    mul a1, a3, a1
    add s2, s2, a1
    mv a1, s2
    mv a2, a3
    call memcpy
    lw a0, 4(s0)
    not a2, s3
    add a2, a0, a2
    beqz a2, .Lrx_remove_finish
    add a1, s2, s1
    mul a2, a2, s1
    mv a0, s2
    call memmove
    lw a0, 4(s0)
.Lrx_remove_finish:
    addi a0, a0, -1
    sw a0, 4(s0)
    lw ra, 28(sp)
    lw s0, 24(sp)
    lw s1, 20(sp)
    lw s2, 16(sp)
    lw s3, 12(sp)
    addi sp, sp, 32
    ret

    .globl get_i32
get_i32:
    addi sp, sp, -16
    sw ra, 12(sp)
    lui a0, %hi(.Lrx_fmt_i32)
    addi a0, a0, %lo(.Lrx_fmt_i32)
    addi a1, sp, 8
    call scanf
    lw a0, 8(sp)
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

    .globl print_i32
print_i32:
    addi sp, sp, -16
    sw ra, 12(sp)
    mv a1, a0
    lui a0, %hi(.Lrx_fmt_i32)
    addi a0, a0, %lo(.Lrx_fmt_i32)
    call printf
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

    .globl println_i32
println_i32:
    addi sp, sp, -16
    sw ra, 12(sp)
    mv a1, a0
    lui a0, %hi(.Lrx_fmt_i32_newline)
    addi a0, a0, %lo(.Lrx_fmt_i32_newline)
    call printf
    lw ra, 12(sp)
    addi sp, sp, 16
    ret

    .section .rodata
.Lrx_fmt_i32:
    .asciz "%d"
.Lrx_fmt_i32_newline:
    .asciz "%d\n"
