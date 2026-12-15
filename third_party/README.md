# Third-party code

- `stb_truetype.h`: Sean Barrett, dual-licensed MIT / public domain. The full license text is embedded at the end
  of the header. Used only for the ASCII fallback text rasterizer; it is not a 2D renderer dependency.
The terminal's libvterm backend is no longer vendored here. It lives only in
the standalone `wenyi-term` project, which is not built, installed, exported or
tested by wenyi.
