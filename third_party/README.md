# Third-party code

| Library | Version | License | Used for |
|---|---|---|---|
| [Monocypher](https://monocypher.org) | 4.x API | BSD-2-Clause **or** CC0-1.0 | Argon2i, XChaCha20-Poly1305, BLAKE2b, wiping |
| [stb_truetype](https://github.com/nothings/stb) | 1.28 | MIT **or** public domain | TrueType glyph rasterising |

The license text of each is at the top or bottom of its source file. No Samsung or Android code or data is in
this repository: `tools/build-boot.sh` takes `init`, `adbd` and `ueventd` from your own phone's boot image, and the
fallback fonts stay on your phone's `/system`.
