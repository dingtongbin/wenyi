# Third-party code

- `stb_truetype.h`: Sean Barrett, dual-licensed MIT / public domain. The full license text is embedded at the end
  of the header. Used only for the ASCII fallback text rasterizer; it is not a 2D renderer dependency.
- `term/third_party/libvterm`: vendored libvterm fork (neovim/libvterm commit
  `934bc2fbf21800ac3458a499df8820ca5fb45fd3`, from
  `https://codeload.github.com/neovim/libvterm/tar.gz/934bc2fbf21800ac3458a499df8820ca5fb45fd3`),
  MIT licensed; see `term/third_party/libvterm/LICENSE` and `LICENSES/MIT-libvterm.txt`.
  It is compiled only into the private `wenyi_term_vterm` object library for the built-in Term
  component (type 27). No libvterm header or type appears in public headers, the app C ABI or the
  installed client. Vendored size is about 208 KB across 22 files. The fork is pinned; updates
  require a fresh license/size/security review, public-header/ABI checks and Term tests.
