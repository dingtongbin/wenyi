# Release policy

Current version: **0.1.0**. This is the initial release line.

## Versioning

wenyi uses Semantic Versioning for the product version:

```text
MAJOR.MINOR.PATCH
```

- `MAJOR` changes for incompatible public API/ABI changes after 1.0.
- `MINOR` changes for backward-compatible functionality.
- `PATCH` changes for backward-compatible fixes.

wenyi is built and released as one unit. The product version macros
(`WY_VERSION_*`, `WY_VERSION_PACKED`), `wy_version()`, every public C ABI
identity/version query and the ABI lock report the same wenyi version. Non-ABI
data-format versions such as JSON schemas and the debug protocol keep their
own format version numbers.

## Branches and tags

- `main` is the development branch and is expected to build and pass tests.
- Release candidates are tagged `vMAJOR.MINOR.PATCH-rc.N`.
- Final releases are tagged `vMAJOR.MINOR.PATCH`.
- Tags are immutable. A bad release is superseded by a new patch release, never
  by moving an existing tag.

A release tag must agree with the public version macros, `wy_version()` and
package version files.

## Release criteria

A release is published only when:

1. the applicable test presets pass for each supported platform;
2. public headers, ABI lock/layout checks and schema checks pass;
3. the support and package files are present and agree on the version;
4. the changelog and integration documentation describe user-visible changes;
5. real-window or real-device checks required for the supported platform are
   recorded.

Skipped tests are not treated as passes. Unsupported platforms are listed as
unsupported and are not implied by a Windows pass.

## Compatibility

After a public release line is established, additive C ABI changes are allowed;
removing or changing existing exported functions, structure layouts or stable
numeric constants requires a versioned compatibility decision. The public C
headers are the contract. C++ client headers are source-level convenience
wrappers and do not form a stable C++ binary ABI.

## Deprecation

When an API is deprecated, documentation identifies the replacement and the
planned removal version. Pre-1.0 releases may still make incompatible changes
with a clear changelog entry, but published additive ABI rules should be
followed where possible.

## Security releases

Critical security fixes may be released outside the normal feature cadence. See
[SECURITY.md](SECURITY.md).

## Support

Supported platforms, versions and known limitations are documented in
[manual/platforms.md](manual/platforms.md) and [README.md](README.md). There is
no guaranteed support window for pre-1.0 releases beyond the latest patch of
the current release line.
