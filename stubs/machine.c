/*
 * Derived from wasm/machine.c in Ruby (https://github.com/ruby/ruby), as of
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

#include "machine.h"
#include "asyncify.h"
#include <stdint.h>
#include <stdlib.h>

#ifndef WASM_SCAN_STACK_BUFFER_SIZE
#define WASM_SCAN_STACK_BUFFER_SIZE 6144
#endif

struct asyncify_buf
{
    void *top;
    void *end;
    uint8_t buffer[WASM_SCAN_STACK_BUFFER_SIZE];
};

static void init_asyncify_buf(struct asyncify_buf *buf)
{
    buf->top = &buf->buffer[0];
    buf->end = &buf->buffer[WASM_SCAN_STACK_BUFFER_SIZE];
}

static void *_asyncjmp_active_scan_buf = NULL;

void asyncjmp_scan_locals(asyncjmp_scan_func scan)
{
    static struct asyncify_buf buf;
    static int spilling = 0;
    if (!spilling)
    {
        spilling = 1;
        init_asyncify_buf(&buf);
        _asyncjmp_active_scan_buf = &buf;
        asyncify_start_unwind(&buf);
    }
    else
    {
        asyncify_stop_rewind();
        spilling = 0;
        _asyncjmp_active_scan_buf = NULL;
        scan(buf.top, buf.end);
    }
}

static void *asyncjmp_stack_base = NULL;

__attribute__((constructor)) int asyncjmp_record_stack_base(void)
{
    asyncjmp_stack_base = asyncjmp_get_stack_pointer();
    return 0;
}

void *asyncjmp_stack_get_base(void) { return asyncjmp_stack_base; }

void *asyncjmp_handle_scan_unwind(void) { return _asyncjmp_active_scan_buf; }