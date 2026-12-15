# Contributing

wenyi is a retained-mode, self-drawn 2D GUI framework. The public C headers are
the source of truth for the ABI; the C++ client is a convenience layer over
the same C ABI.

Release line: **0.1.0**. The implemented platform is **Windows x64**.

## Ways to contribute

- Report a reproducible bug through the issue templates.
- Propose a feature or architecture change through the feature-request template.
- Improve the integration manual in `manual/`, examples, tests or diagnostics.
- Submit a focused pull request.
- Review pull requests in your area of expertise.
- Report security issues privately through [SECURITY.md](SECURITY.md).
- Report conduct issues privately through [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).

For significant architecture or public API changes, open an issue first. See
[GOVERNANCE.md](GOVERNANCE.md) for the decision process.

## Before changing code

1. Read the relevant public headers and the integration manual in `manual/`.
2. For a public API/ABI change, read [manual/c-abi.md](manual/c-abi.md) and
   `abi/README.md`. Public changes are versioned and reviewed deliberately.
3. Keep application UI code on the public ABI and C++ client. Do not add private
   framework headers or private internal structures to a public surface.
4. Do not add a runtime dependency on Skia, Chromium, WebView, ThorVG or another
   2D renderer.
5. Do not add a global theme, theme tokens or ambient theme state to wenyi core
   or the C++ client. Design systems are separate component kits with local
   styles.
6. Do not add build outputs, local notes or internal development documents to a
   pull request.

## Build and test

Day-to-day iteration:

```sh
cmake --preset dev-fast
cmake --build --preset dev-fast --target wenyi_cpp_client_demo
cmake --build --preset dev-fast --target wenyi_cpp_client_tests
ctest --preset dev-fast -R "wenyi_cpp_client"
```

Full default verification:

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
```

Additional matrices:

```sh
cmake --preset cpp20
cmake --build --preset cpp20
ctest --preset cpp20

cmake --preset werror
cmake --build --preset werror
ctest --preset werror
```

Useful repository checks when Python 3 is available:

```sh
python tools/check_comments.py
python tools/check_spdx.py
python tools/check_public_headers.py
python tools/check_runtime_dependencies.py
python tools/check_architecture.py
python tools/check_api_freeze.py --layout-probe build/dev/wenyi_layout_probe.exe
```

Run the checks relevant to your change. If a toolchain or host feature is
unavailable, say what was not run and why; do not claim an unrun check.

## Pull requests

- Keep commits focused and use an imperative subject of at most 72 characters.
- Explain why the change is needed, what changed, risk and verification.
- Add or update tests for behavior changes.
- Update `manual/` when user-visible behavior changes.
- Update the public API/ABI lock/schema only for intentional public contract
  changes.
- Do not update the ABI lock from CI.
- Include a Developer Certificate of Origin sign-off:

  ```text
  Signed-off-by: Your Name <you@example.com>
  ```

The submitting account supplies the sign-off and is responsible for the change.

Use the pull request template in `.github/PULL_REQUEST_TEMPLATE.md` and see
[manual/issues-and-prs.md](manual/issues-and-prs.md) for issue and PR guidance.

## Coding notes

- Follow the formatting and style configured by `.clang-format` and
  `.clang-tidy`.
- Keep comments concise, factual and in English.
- Do not include unrelated formatting churn.
- Preserve public ABI compatibility unless the PR is explicitly a versioned
  contract change.
- Keep C ABI callbacks safe with respect to exceptions, lifetime and thread
  ownership.

## License

Contributions are licensed under the Apache License 2.0. See
[LICENSE](LICENSE).
