/*
 * Derived from wasm/machine_core.S in Ruby (https://github.com/ruby/ruby), as of
 * commit 0ea5c13bc6c4707aa8d2dce9b0c5af7513fb5f66.
 * zeroperl's copy renames the rb_wasm identifiers to asyncjmp.
 *
 * Copyright (C) 1993-2013 Yukihiro Matsumoto. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

	# extern int __stack_pointer;
	.globaltype __stack_pointer, i32

	# NOTE: Implement this in raw assembly to avoid stack pointer
	#       operations in C-prologue and epilogue.

	# void *asyncjmp_get_stack_pointer(void);
	.section	.text.asyncjmp_get_stack_pointer,"",@
	.globl	asyncjmp_get_stack_pointer
	.type	asyncjmp_get_stack_pointer,@function
asyncjmp_get_stack_pointer:
	.functype	asyncjmp_get_stack_pointer () -> (i32)
	global.get	__stack_pointer
	end_function

	# void asyncjmp_set_stack_pointer(void *sp);
	.section	.text.asyncjmp_set_stack_pointer,"",@
	.globl	asyncjmp_set_stack_pointer
	.type	asyncjmp_set_stack_pointer,@function
asyncjmp_set_stack_pointer:
	.functype	asyncjmp_set_stack_pointer (i32) -> ()
	local.get	0
	global.set	__stack_pointer
	end_function
