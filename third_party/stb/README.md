# stb_image and stb_truetype

The first decodes the image files the `Image` module loads (ADR-0020, section 6). The second draws the letters of the `UI` module
(ADR-0029, section 7). Copied as is: do not edit them.

| | `stb_image.h` | `stb_truetype.h` |
|---|---|---|
| Version | 2.34 | 1.28 |
| Source | https://github.com/nothings/stb, commit `1da9ade1e66195252114f5da497f244704a6c58d` (2026-11-19) | the same, commit `9f755b604db3492df2cbeb39bf84b81e3e3932e3` (2026-11-12) |
| License | MIT or public domain, see `LICENSE` | the same |

Neither is made for files that come from a stranger: only open the ones of the game.

To update one, replace it and `LICENSE` with those of a newer commit, then change this table.
