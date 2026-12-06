/*
 * Derived from wasm/machine.h in Ruby (https://github.com/ruby/ruby), as of
 * commit 0ea5c13bc6c4707aa8d2dce9b0c5af7513fb5f66.
 * zeroperl's copy renames the rb_wasm identifiers to asyncjmp and changes
 * the code.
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

#ifndef ASYNCJMP_SUPPORT_MACHINE_H
#define ASYNCJMP_SUPPORT_MACHINE_H

// Function pointer used as scan callbacks
typedef void (*asyncjmp_scan_func)(void *, void *);

// Scan WebAssembly locals in the whole call stack (like registers) spilled by Asyncify.
// Nothing in zeroperl calls this.
void asyncjmp_scan_locals(asyncjmp_scan_func scan);

// Get base address of userland C-stack memory space in WebAssembly
void *asyncjmp_stack_get_base(void);

// Get the current stack pointer
void *asyncjmp_get_stack_pointer(void);

// Set the current stack pointer
void asyncjmp_set_stack_pointer(void *sp);

// Returns the Asyncify buffer of next rewinding if unwound for spilling locals.
// Used by the top level Asyncify handling in stubs/runtime.c
void *asyncjmp_handle_scan_unwind(void);

#endif