# Contributing

Thanks for your interest. AL-AM-AMINE is small on purpose, so a few rules keep it that way:

- **Plain C, static, no new dependencies.** If a library is needed, it is vendored in `third_party/` with its license.
- **Never block a frame.** Disk, sockets and daemons go on a worker thread. Measure with `ALM_TRACE=1` (see
  [docs/BUILD.md](docs/BUILD.md)) and keep `frame draw=` under 16 ms.
- **Security first.** Secrets live in `mlock`ed memory and are wiped after use. Crypto goes through Monocypher.
  New listening sockets are off by default.
- **No Samsung/Android files in the repo.** Take them from the user's own phone at build time.
- Run `bash tools/build.sh && bash tools/build.sh check` before opening a pull request, and test on a real
  GT-S7262 if you can. Say in the PR what you tested on the device.
- Keep text in the UI large and short. The screen is 480×800.
