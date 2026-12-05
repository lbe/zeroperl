/*
 * Derived from wasm/runtime.c in Ruby (https://github.com/ruby/ruby), as of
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

#include "asyncify.h"
#include "machine.h"
#include "setjmp.h"
#include <stdlib.h>

int asyncjmp_rt_start(int(main)(int argc, char **argv), int argc, char **argv)
{
    int result = 0;
    void *asyncify_buf = NULL;

    while (1)
    {
        result = main(argc, argv);

         extern void *pl_asyncify_unwind_buf;
        // Exit Asyncify loop if there is no unwound buffer, which
        // means that main function has returned normally.
        if (pl_asyncify_unwind_buf == NULL) {
          break;
        }

        // NOTE: it's important to call 'asyncify_stop_unwind' here instead in
        // asyncjmp_handle_jmp_unwind because unless that, Asyncify inserts another
        // unwind check here and it unwinds to the root frame.
        asyncify_stop_unwind();

        asyncify_buf = asyncjmp_handle_jmp_unwind();
        if (asyncify_buf != NULL)
        {
            asyncify_start_rewind(asyncify_buf);
            continue;
        }
        asyncify_buf = asyncjmp_handle_scan_unwind();
        if (asyncify_buf != NULL)
        {
            asyncify_start_rewind(asyncify_buf);
            continue;
        }

        break;
    }
    return result;
}
