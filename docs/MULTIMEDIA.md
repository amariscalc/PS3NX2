# Sound and video decoding

`source/media.inc` implements cellAdec and cellVdec. The decoders are those of FFmpeg 7.1.1, built from the official release under LGPL-2.1 or later by `tools/build_ffmpeg.sh` with nothing else enabled: no encoder, container, filter, GPL or non-free part. `source/codec.c` is the only file that knows FFmpeg.

| Library | Formats | State |
| --- | --- | --- |
| cellAdec | LPCM, AC-3, ATRAC3, ATRAC3plus, MP3, AAC | Open, sequences, access units, items, PCM as float |
| cellVdec | H.264, MPEG-2 | Open, sequences, access units, display order, four picture formats: ARGB, RGBA, UYVY and planar YUV 4:2:0 |

Access units are decoded on a host thread. A hidden guest thread per decoder makes the callbacks of the title in the order of the console: unit done, then each output, then sequence done. In virtual time decoding happens at once, so runs are repeatable.

A build without FFmpeg answers every request for a decoder with the error for "not supported" and names the format in the report. Aurora shows the same.

## Checks

`adectest` and `vdectest` of PSL1GHT were written for the console and check themselves: both report PASS, the first with the frequency of the decoded tone (440 and 1,000 Hz), the second after checking the order, size and stream parameters of every picture. It does not compare pixels; The conversion to RGB has no reference to compare with yet.

## Not implemented

cellDmux, cellPamf, cellAtrac, cellVpost, CELP, WMA, DTS, TrueHD and MPEG audio layer 2, hardware decoding. A title that calls one of these libraries stops with its name.
