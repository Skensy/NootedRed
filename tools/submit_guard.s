// 提交守卫：在 -[GFX9AMD_MtlCmdQueue submitCommandBuffers:count:] 入口执行。
// 仅把“已用尾”之后、不超过窗口（默认 4 KiB）且不越过容量尾的空闲区填成 PM4 filler (0x80000000)。
// 不解析或改写已用区；若同批其他命令缓冲起点落在空闲区内，则在那里停止。
// 随后执行原方法前 15 字节并跳回。不调用任何外部函数。
// 参数：rdi=self, rsi=_cmd, rdx=buffers, rcx=count。
.text
.globl _submit_guard
_submit_guard:
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    pushq %rdi
    pushq %rsi
    pushq %rdx
    pushq %rcx
    movq %rdx, %r12             // buffers
    movq %rcx, %r13             // count
    xorl %r14d, %r14d           // i
Lloop:
    cmpq %r13, %r14
    jae Ldone
    movq (%r12,%r14,8), %r10    // buffers[i]
    testq %r10, %r10
    je Lnext
    movq 776(%r10), %r10        // m_members 记录
    testq %r10, %r10
    je Lnext
    movq 8(%r10), %r11          // 起点（CPU）
    movq 16(%r10), %rbx         // 容量尾
    movq 24(%r10), %r15         // 已用尾
    testq %r11, %r11
    je Lnext
    testq $3, %r15              // 记录指针应对齐，异常记录直接跳过
    jne Lnext
    testq $3, %rbx
    jne Lnext
    cmpq %r11, %r15
    jb Lnext
    cmpq %rbx, %r15
    jae Lnext
    movq %rbx, %rax
    subq %r11, %rax             // 块容量
    cmpq $0x100000, %rax        // 超过 1 MiB 的记录视为异常
    ja Lnext
    movq %rbx, %r9              // 填充终点，先取容量尾
    movq %r15, %rdi             // First byte not occupied by an overlapping stream.
    cmpq $1, %r13
    je Lscan_tail
    xorl %r8d, %r8d             // j
Loverlap:
    cmpq %r13, %r8
    jae Loverlap_done
    cmpq %r14, %r8
    je Loverlap_next
    movq (%r12,%r8,8), %rax
    testq %rax, %rax
    je Loverlap_next
    movq 776(%rax), %rax
    testq %rax, %rax
    je Loverlap_next
    movq 8(%rax), %rdx          // 同批另一命令缓冲的起点
    testq %rdx, %rdx
    je Loverlap_next
    cmpq %r11, %rdx
    je Loverlap_prefix          // Aliases of the same allocation can have different used ends.
    cmpq %r15, %rdx
    jb Loverlap_prefix
    cmpq %r9, %rdx
    jae Loverlap_next           // 已越过当前终点
    movq %rdx, %r9              // 不覆盖它的命令流
    jmp Loverlap_next
Loverlap_prefix:
    // An earlier stream may still have live commands inside this tail.
    movq 24(%rax), %rax
    cmpq %rax, %rdi
    cmovbq %rax, %rdi
Loverlap_next:
    incq %r8
    jmp Loverlap
Loverlap_done:
    // Only complete words between the two protected boundaries may be filled.
    andq $-4, %r9
    cmpq %r9, %rdi
    jae Lnext
    addq $3, %rdi
    andq $-4, %rdi
Lscan_tail:
    movq %r9, %rax
    subq %rdi, %rax
    je Lnext
    // The driver submits every stream with its exact dword length, so only the area the CP may
    // prefetch past the used end matters. The immediate is the window; -NRedGuardFull raises it.
    movl $0x1000, %ecx
    cmpq %rcx, %rax
    jbe Lin_window
    movq %rcx, %rax
    leaq (%rdi,%rcx), %r9
Lin_window:
    movabsq $0x8000000080000000, %rdx
    cmpq $128, %rax
    jb Lscalar
    // Reused buffers often start with stale data. Enter the fill directly in that case.
    cmpq %rdx, (%rdi)
    jne Lfill_suffix
    // SSE2 is part of the user-space x86-64 ABI. Keep every load within this tail.
    pcmpeqd %xmm0, %xmm0
    pslld $31, %xmm0
Lcheck_vector:
    movdqu (%rdi), %xmm1
    movdqu 16(%rdi), %xmm2
    movdqu 32(%rdi), %xmm3
    movdqu 48(%rdi), %xmm4
    pcmpeqd %xmm0, %xmm1
    pcmpeqd %xmm0, %xmm2
    pcmpeqd %xmm0, %xmm3
    pcmpeqd %xmm0, %xmm4
    pand %xmm2, %xmm1
    pand %xmm4, %xmm3
    pand %xmm3, %xmm1
    pmovmskb %xmm1, %ecx
    cmpl $65535, %ecx
    jne Lfill_suffix
    addq $64, %rdi
    subq $64, %rax
    cmpq $64, %rax
    jae Lcheck_vector
    testq %rax, %rax
    je Lnext
Lscalar:
    cmpq $32, %rax
    jb Lcheck_word
Lcheck_block:
    cmpq %rdx, (%rdi)
    jne Lfill_suffix
    cmpq %rdx, 8(%rdi)
    jne Lfill_suffix
    cmpq %rdx, 16(%rdi)
    jne Lfill_suffix
    cmpq %rdx, 24(%rdi)
    jne Lfill_suffix
    addq $32, %rdi
    subq $32, %rax
    cmpq $32, %rax
    jae Lcheck_block
    // At most seven complete words remain.
    cmpq %r9, %rdi
    je Lnext
Lcheck_word:
    cmpl %edx, (%rdi)
    jne Lfill_words
    addq $4, %rdi
    cmpq %r9, %rdi
    jb Lcheck_word
    jmp Lnext
Lfill_words:
    movl %edx, (%rdi)
    addq $4, %rdi
    cmpq %r9, %rdi
    jb Lfill_words
    jmp Lnext
Lfill_suffix:
    // Start at the first unverified block. Use direct stores for short suffixes.
    cmpq $512, %rax
    jae Lfill_bulk
Lfill_block:
    movq %rdx, (%rdi)
    movq %rdx, 8(%rdi)
    movq %rdx, 16(%rdi)
    movq %rdx, 24(%rdi)
    addq $32, %rdi
    subq $32, %rax
    cmpq $32, %rax
    jae Lfill_block
    testq %rax, %rax
    jne Lfill_words
    jmp Lnext
Lfill_bulk:
    // Bulk-store pairs, then store the last word if the suffix length is odd.
    movq %rax, %rcx
    shrq $3, %rcx
    movq %rdx, %rax
    rep stosq
    cmpq %r9, %rdi
    je Lnext
    movl %eax, (%rdi)
Lnext:
    incq %r14
    jmp Lloop
Ldone:
    popq %rcx
    popq %rdx
    popq %rsi
    popq %rdi
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    // 原方法前 15 字节：push rbp; mov rbp,rsp; sub rsp,0x10; lea -0x10(rbp),rax; mov rdi,(rax)
    pushq %rbp
    movq %rsp, %rbp
    subq $0x10, %rsp
    leaq -0x10(%rbp), %rax
    movq %rdi, (%rax)
    // 安装时把占位符替换为 方法+15。必须用 r11：原方法前导的
    // lea -0x10(%rbp),%rax 结果会在方法+15 处被下一条指令继续使用。
    movabsq $0x1122334455667788, %r11
    jmpq *%r11
