# flate

Deflate compression for Foundation programs on Linux, done by zlib through a small C file, in the
three containers that carry it: bare (RFC 1951), zlib (RFC 1950) and gzip (RFC 1952).

| Use | Functions |
| --- | --- |
| Whole buffers | `Compress`, `Decompress`, `DecompressPrefix` |
| A piece at a time | `NewCompressor`, `Compressor.Write`, `Compressor.Finish`, `NewDecompressor`, `Decompressor.Feed`, `Decompressor.Ended` |
| Levels | `BestSpeed`, `BestCompression`, `DefaultCompression` |
| Checksum | `Crc32`, `UpdateCrc32` (the CRC-32 of zlib, gzip and PNG) |

Reading follows Go's `compress` readers: bytes after the end of a stream are ignored, gzip members
that follow one another read as one stream, and a stream that stops early is `Corrupt`.
`DecompressPrefix` fills a buffer of a given size the way `io.ReadFull` does, without looking past
it. `Decompress` takes a limit and refuses a stream that would make more than that.

Streams made here and by Go are not byte for byte the same, as two compressors rarely are, but
each reads what the other writes. `testdata/vectors.txt` holds streams Go made; the tests read them
and write what this package makes to `$TMPDIR/flate-report.txt`, which `cd gen && go run . check` reads
back with Go.

## Use

```
dependency flate ^0.1.0 registry foundation
```

```foundation
import flate
import std.bytes

fn packed(data bytes.Bytes) Result<own bytes.Bytes, flate.Error> {
    flate.Compress(.Gzip, flate.BestCompression(), data)
}
```

## License

MIT OR Apache-2.0.
