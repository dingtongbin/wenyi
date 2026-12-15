# Issues and pull requests

Thank you for helping improve wenyi. Keep reports reproducible and pull
requests focused.

## Reporting an issue

Open an issue through the repository issue templates:

- **Bug report** — incorrect behavior, build failure, rendering/input/ABI
  defect.
- **Feature request** — a proposed capability or API/architecture change.

Include:

```text
wenyi version (0.1.0 unless you built another commit)
platform and architecture (currently Windows x64)
compiler/toolchain and CMake preset
exact commands to reproduce
minimal code or scene
expected result and actual result
complete error/status or diagnostic output when available
screenshots, tree/display/event dumps or capture artifacts when relevant
```

For rendering or input bugs, a minimal reproducer and a deterministic headless
capture/tree/event dump are usually more useful than a description alone.

Do not include secrets, credentials, personal data or unrelated application
source in public issues. Redact values from logs and captures.

### Security and conduct reports

- Security vulnerabilities: follow [SECURITY.md](../SECURITY.md). Do not open a
  public issue with exploit details.
- Code-of-conduct reports: follow [CODE_OF_CONDUCT.md](../CODE_OF_CONDUCT.md).

## Before opening a pull request

1. Search existing issues and pull requests for related work.
2. For a bug fix, add a regression test that fails before the change and passes
   after it.
3. For a public API/ABI change, read [c-abi.md](c-abi.md) and update the public
   contract artifacts and tests deliberately. Do not update
   `abi/wenyi.api.lock.json` from CI or as an incidental change.
4. Keep the change focused. Do not mix unrelated refactoring with a fix.
5. Read [CONTRIBUTING.md](../CONTRIBUTING.md) for build, test and coding rules.

## Pull request checklist

- [ ] The branch is up to date with the target branch.
- [ ] The change is described: what problem it solves and why this approach was
      chosen.
- [ ] Tests are added or updated for behavior changes.
- [ ] Relevant local test commands and results are listed in the PR.
- [ ] Public API/ABI changes include an intentional lock/schema update and
      updated documentation if applicable.
- [ ] Documentation in `manual/` is updated when user-visible behavior changes.
- [ ] Comments and public declarations follow the project style.
- [ ] No unrelated generated files, build outputs or local documents are
      committed.
- [ ] A Developer Certificate of Origin sign-off is included:

  ```text
  Signed-off-by: Your Name <you@example.com>
  ```

The PR template in `.github/PULL_REQUEST_TEMPLATE.md` lists the same points for
quick use.

## Review and merging

Maintainers review changes for correctness, tests, ABI/API impact,
documentation and maintainability. A maintainer may request a smaller change,
additional tests or a design discussion for significant architecture or public
API changes. See [GOVERNANCE.md](../GOVERNANCE.md) for decision and escalation
rules.

## Good first contributions

Useful contribution areas include:

- reproducing and minimizing bugs;
- adding tests for edge cases;
- improving examples and integration documentation;
- improving diagnostics output and schema validation;
- improving Windows tooling and package checks;
- fixing defects in existing components and the C++ client.

## License

By contributing, you agree that your contributions are licensed under the
Apache License 2.0. See [LICENSE](../LICENSE).
