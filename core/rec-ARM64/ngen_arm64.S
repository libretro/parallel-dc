.hidden ngen_LinkBlock_cond_Branch_stub	
.globl ngen_LinkBlock_cond_Branch_stub		
ngen_LinkBlock_cond_Branch_stub:		
    mov w1, #1							
    b ngen_LinkBlock_Shared_stub		

.hidden ngen_LinkBlock_cond_Next_stub	
.globl ngen_LinkBlock_cond_Next_stub	
ngen_LinkBlock_cond_Next_stub:			
    mov w1, #0							
    b ngen_LinkBlock_Shared_stub		

.hidden ngen_LinkBlock_Generic_stub	
.globl ngen_LinkBlock_Generic_stub	
ngen_LinkBlock_Generic_stub:			
    mov w1, w29							// djump/pc -> in case we need it ..
    //b ngen_LinkBlock_Shared_stub		

.hidden ngen_LinkBlock_Shared_stub	
.globl ngen_LinkBlock_Shared_stub	
ngen_LinkBlock_Shared_stub:			
    sub x0, lr, #4							// go before the call
    bl rdv_LinkBlock							// returns an RX addr
    br x0

.hidden ngen_FailedToFindBlock_nommu	
.globl ngen_FailedToFindBlock_nommu	
ngen_FailedToFindBlock_nommu:			
    mov w0, w29						
    bl rdv_FailedToFindBlock			
    br x0								

.hidden ngen_FailedToFindBlock_mmu	
.globl ngen_FailedToFindBlock_mmu	
ngen_FailedToFindBlock_mmu:			
    bl rdv_FailedToFindBlock_pc		
    br x0								

.hidden ngen_blockcheckfail		
.globl ngen_blockcheckfail			
ngen_blockcheckfail:					
    bl rdv_BlockCheckFail				
    br x0

#if defined(HAVE_LIBNX) || defined(SWITCH_HOST_TEST)
/* void nx_resume(const ThreadExceptionDump *): goes on where a fault was.
 * Everything is as it was there but x17: a branch needs a register. */
.hidden nx_resume
.globl nx_resume
nx_resume:
    ldr w1, [x0, #800]          // pstate
    msr nzcv, x1
    add x1, x0, #288            // fpu_gprs
    ldp q0, q1, [x1], #32
    ldp q2, q3, [x1], #32
    ldp q4, q5, [x1], #32
    ldp q6, q7, [x1], #32
    ldp q8, q9, [x1], #32
    ldp q10, q11, [x1], #32
    ldp q12, q13, [x1], #32
    ldp q14, q15, [x1], #32
    ldp q16, q17, [x1], #32
    ldp q18, q19, [x1], #32
    ldp q20, q21, [x1], #32
    ldp q22, q23, [x1], #32
    ldp q24, q25, [x1], #32
    ldp q26, q27, [x1], #32
    ldp q28, q29, [x1], #32
    ldp q30, q31, [x1], #32
    ldr x17, [x0, #272]         // pc
    ldr x1, [x0, #264]          // sp
    mov sp, x1
    ldp x29, x30, [x0, #248]
    ldp x2, x3, [x0, #32]
    ldp x4, x5, [x0, #48]
    ldp x6, x7, [x0, #64]
    ldp x8, x9, [x0, #80]
    ldp x10, x11, [x0, #96]
    ldp x12, x13, [x0, #112]
    ldp x14, x15, [x0, #128]
    ldr x16, [x0, #144]
    ldp x18, x19, [x0, #160]
    ldp x20, x21, [x0, #176]
    ldp x22, x23, [x0, #192]
    ldp x24, x25, [x0, #208]
    ldp x26, x27, [x0, #224]
    ldr x28, [x0, #240]
    ldp x0, x1, [x0, #16]
    br x17
#endif
