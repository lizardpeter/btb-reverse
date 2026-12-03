# Retail Pets Corner x87 arithmetic differential

The optional GNU/Clang x86-64 diagnostic replays the recovered x87
arithmetic of the verified retail image: heading helper 00415D70 and
movement blocks 00416C45 / 00416DCE. It uses raw original constants,
FPATAN, FSIN, FCOS and single-precision stores. The bounded integer
quadrant arithmetic and truncation are reproduced separately.

The test covers every integer delta in [-1280,1280] x [-880,880]
and every heading 0..359 with a grid of 13 representative float
positions per axis and nine original speed values. It compares
headings, float32 position bits, integer positions, facing and speed
updates, and prints the first mismatches. Linux CI runs it as a
required gate, not as an ignored diagnostic.

```sh
g++-14 -std=c++2c -O2 -Iinclude tools/verify_retail_herding_x87.cpp -o /tmp/btb-herding-x87
/tmp/btb-herding-x87
```

This is a bounded arithmetic replay, not full retail PE execution,
a proof over all IEEE-754 values, or Windows device/ABI certification.
No result is claimed until the diagnostic actually runs.
