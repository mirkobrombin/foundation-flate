/* Deflate streams through zlib, in the three containers that carry them:
 * none (RFC 1951), zlib (RFC 1950) and gzip (RFC 1952).
 *
 * A stream keeps the bytes it made until the caller takes them. Every
 * call returns 0 on success, 1 for an input of the wrong shape, 2 for a
 * damaged stream, 3 when the output would pass the limit, and 4 when
 * zlib fails. */

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <zlib.h>

#include "foundation/library.h"

enum {
    FLATE_OK = 0,
    FLATE_INVALID = 1,
    FLATE_CORRUPT = 2,
    FLATE_TOO_LARGE = 3,
    FLATE_FAILED = 4
};

enum { FLATE_RAW = 0, FLATE_ZLIB = 1, FLATE_GZIP = 2 };

typedef struct {
    z_stream stream;
    gz_header header;
    int inflating;
    int format;
    int ended;
    uint64_t limit;
    uint64_t made;
    uint8_t *out;
    size_t used;
    size_t room;
} flate_state;

uint8_t *flate_buffer(uint64_t size) {
    return fdn_alloc(size > 0 ? (size_t)size : 1);
}

void flate_release(uint8_t *buffer) {
    fdn_dealloc(buffer);
}

static int flate_bits(int format) {
    if (format == FLATE_RAW) {
        return -15;
    }
    return format == FLATE_GZIP ? 31 : 15;
}

/* Opens a stream. A compressor takes a level from -1, zlib's default,
 * to 9. A decompressor stops making output at `limit` bytes when
 * `limit` is not 0: with `cut` set it ends there quietly, as a reader
 * that wants only that much, otherwise it fails. */
int32_t flate_open(int32_t inflating, int32_t format, int32_t level, uint64_t limit,
                   uint64_t *handle) {
    flate_state *state;
    int code;
    *handle = 0;
    if (format < FLATE_RAW || format > FLATE_GZIP || level < -1 || level > 9) {
        return FLATE_INVALID;
    }
    state = fdn_alloc(sizeof(*state));
    memset(state, 0, sizeof(*state));
    state->inflating = inflating != 0;
    state->format = format;
    state->limit = limit;
    if (state->inflating) {
        code = inflateInit2(&state->stream, flate_bits(format));
    } else {
        code = deflateInit2(&state->stream, level, Z_DEFLATED, flate_bits(format), 8,
                            Z_DEFAULT_STRATEGY);
        if (code == Z_OK && format == FLATE_GZIP) {
            /* Go writes 255, an unknown system, and no time. */
            state->header.os = 255;
            code = deflateSetHeader(&state->stream, &state->header);
        }
    }
    if (code != Z_OK) {
        fdn_dealloc(state);
        return FLATE_FAILED;
    }
    *handle = (uint64_t)(uintptr_t)state;
    return FLATE_OK;
}

void flate_close(uint64_t handle) {
    flate_state *state = (flate_state *)(uintptr_t)handle;
    if (state == NULL) {
        return;
    }
    if (state->inflating) {
        inflateEnd(&state->stream);
    } else {
        deflateEnd(&state->stream);
    }
    if (state->out != NULL) {
        fdn_dealloc(state->out);
    }
    fdn_dealloc(state);
}

static int flate_grow(flate_state *state, size_t wanted) {
    uint8_t *bigger;
    size_t room = state->room > 0 ? state->room : 4096;
    if (state->room - state->used >= wanted) {
        return 1;
    }
    while (room - state->used < wanted) {
        if (room > SIZE_MAX / 2) {
            return 0;
        }
        room *= 2;
    }
    bigger = fdn_alloc(room);
    if (state->used > 0) {
        memcpy(bigger, state->out, state->used);
    }
    if (state->out != NULL) {
        fdn_dealloc(state->out);
    }
    state->out = bigger;
    state->room = room;
    return 1;
}

static int flate_deflate(flate_state *state, int finish) {
    for (;;) {
        int code;
        size_t before;
        if (!flate_grow(state, 16384)) {
            return FLATE_TOO_LARGE;
        }
        before = state->room - state->used;
        state->stream.next_out = state->out + state->used;
        state->stream.avail_out = (uInt)(before > UINT32_MAX ? UINT32_MAX : before);
        before = state->stream.avail_out;
        code = deflate(&state->stream, finish ? Z_FINISH : Z_NO_FLUSH);
        state->used += before - state->stream.avail_out;
        if (code == Z_STREAM_END) {
            state->ended = 1;
            return FLATE_OK;
        }
        if (code != Z_OK && code != Z_BUF_ERROR) {
            return FLATE_FAILED;
        }
        if (state->stream.avail_in == 0 && state->stream.avail_out != 0) {
            return FLATE_OK;
        }
    }
}

static int flate_inflate(flate_state *state, int cut) {
    for (;;) {
        int code;
        size_t space;
        size_t before;
        if (state->ended) {
            return FLATE_OK;
        }
        if (!flate_grow(state, 16384)) {
            return FLATE_TOO_LARGE;
        }
        space = state->room - state->used;
        if (state->limit > 0) {
            const uint64_t left = state->limit - state->made;
            if (left == 0) {
                if (cut) {
                    state->ended = 1;
                    return FLATE_OK;
                }
                /* One byte more would pass the limit: look for it. */
                space = 1;
            } else if (space > left) {
                space = (size_t)left;
            }
        }
        state->stream.next_out = state->out + state->used;
        state->stream.avail_out = (uInt)(space > UINT32_MAX ? UINT32_MAX : space);
        before = state->stream.avail_out;
        code = inflate(&state->stream, Z_NO_FLUSH);
        before -= state->stream.avail_out;
        if (state->limit > 0 && state->made + before > state->limit) {
            return FLATE_TOO_LARGE;
        }
        state->used += before;
        state->made += before;
        if (code == Z_STREAM_END) {
            if (state->format == FLATE_GZIP && state->stream.avail_in > 0) {
                /* Go reads gzip members one after another as one stream. */
                if (inflateReset(&state->stream) != Z_OK) {
                    return FLATE_FAILED;
                }
                continue;
            }
            state->ended = 1;
            return FLATE_OK;
        }
        if (code == Z_DATA_ERROR || code == Z_NEED_DICT) {
            return FLATE_CORRUPT;
        }
        if (code == Z_MEM_ERROR) {
            return FLATE_FAILED;
        }
        if (code == Z_BUF_ERROR || (state->stream.avail_in == 0 && state->stream.avail_out != 0)) {
            if (state->limit > 0 && state->made == state->limit && cut) {
                continue;
            }
            return FLATE_OK;
        }
    }
}

/* Gives a stream the next bytes. A compressor ends its stream when
 * `finish` is set; a decompressor stops at the end of its stream and
 * ignores what follows. */
int32_t flate_push(uint64_t handle, const uint8_t *data, uint64_t size, int32_t finish,
                   int32_t cut) {
    flate_state *state = (flate_state *)(uintptr_t)handle;
    int code = FLATE_OK;
    if (state == NULL) {
        return FLATE_INVALID;
    }
    if (state->ended) {
        return FLATE_OK;
    }
    while (code == FLATE_OK) {
        const uint64_t part = size > UINT32_MAX ? UINT32_MAX : size;
        state->stream.next_in = (Bytef *)data;
        state->stream.avail_in = (uInt)part;
        if (state->inflating) {
            code = flate_inflate(state, cut);
        } else {
            code = flate_deflate(state, finish && part == size);
        }
        data += part - state->stream.avail_in;
        size -= part - state->stream.avail_in;
        if (size == 0 || state->ended) {
            break;
        }
    }
    state->stream.next_in = NULL;
    state->stream.avail_in = 0;
    return code;
}

/* Tells how many bytes wait to be taken. */
uint64_t flate_pending(uint64_t handle) {
    flate_state *state = (flate_state *)(uintptr_t)handle;
    return state == NULL ? 0 : (uint64_t)state->used;
}

/* Tells whether the stream reached its end. */
int32_t flate_ended(uint64_t handle) {
    flate_state *state = (flate_state *)(uintptr_t)handle;
    return state != NULL && state->ended;
}

/* Copies the waiting bytes out and forgets them. */
void flate_take(uint64_t handle, uint8_t *out) {
    flate_state *state = (flate_state *)(uintptr_t)handle;
    if (state == NULL || state->used == 0) {
        return;
    }
    memcpy(out, state->out, state->used);
    state->used = 0;
}
