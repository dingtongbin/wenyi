# Support

Release line: **0.1.0**.

## Documentation

- [README](README.md) — project overview, build and examples.
- [Integration manual](manual/README.md) — build, C ABI, C++ client,
  components, runtime, diagnostics and language-binding guidance.
- [Issues and pull requests](manual/issues-and-prs.md) — how to report bugs,
  request features and submit changes.
- [CONTRIBUTING](CONTRIBUTING.md) — development and review process.
- [GOVERNANCE](GOVERNANCE.md) — roles and decision process.
- [RELEASES](RELEASES.md) — versioning and release policy.
- [MAINTAINERS](MAINTAINERS.md) — current maintainers and areas.
- [SECURITY](SECURITY.md) — private vulnerability reporting.
- [CODE_OF_CONDUCT](CODE_OF_CONDUCT.md) — community behavior and enforcement.

## Bugs and feature requests

Use the GitHub issue templates in `.github/ISSUE_TEMPLATE/`. Include:

- wenyi version (`0.1.0` unless you built another commit);
- platform and architecture (currently Windows x64);
- compiler/toolchain and CMake preset;
- exact commands to reproduce;
- minimal code or scene;
- expected and actual behavior;
- tree/display/event/capture/stats artifacts when available.

Security issues must follow [SECURITY.md](SECURITY.md), not a public issue.
Conduct issues must follow [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md), not a public
issue.

## Platform scope

The current implemented platform is Windows x64. Other platforms are listed in
[manual/platforms.md](manual/platforms.md) but are not yet implemented or
supported. Do not assume a feature is available on an unimplemented platform.
