
## c2dec (Codec 2 3200 decoder)

`t_c2dec enc.bit ref.raw [out.raw]` compares with libcodec2 (build: research_thirdparty/openx6x00_latest
.../freedv codec2 sources, c2ref enc/dec 3200). Result 2026-12-02: parameters identical; with random phases pinned in both
(`-DC2DEC_TEST_NORAND`, reference with codec2_rand = 0) 37.2 dB SNR; with random phases per-packet energy median
0.05 dB apart.

JPEG (sstv24): `gcc -O2 -o t_jpeg t_jpeg.c && python3 jpeg_check.py ./t_jpeg /tmp/jc` checks ../jpeg_dec.h,
../jpeg_enc.h and ../imgscale.h against Pillow (used only as an external oracle): decode, scale / crop, encode,
Annex K tables, refusals. Fuzz: build with `-fsanitize=address,undefined` and feed mutated files
(docs/rewrite/sstv24.md).
