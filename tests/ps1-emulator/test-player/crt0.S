    .section .text.startup, "ax", @progbits
    .set noreorder
    .global _start
_start:
    la      $sp, 0x801FFF00
    move    $fp, $zero

    la      $t0, __bss_start
    la      $t1, __bss_end
1:
    beq     $t0, $t1, 2f
    nop
    sw      $zero, 0($t0)
    addiu   $t0, $t0, 4
    j       1b
    nop
2:
    jal     main
    nop
3:
    j       3b
    nop
