# Project governance

Release line: **0.1.0**.

This document describes how decisions are made for the wenyi repository:
issues, pull requests, releases, security response and community spaces.

## Principles

- Open participation: anyone may report bugs, propose changes, review code and
  participate in design discussion.
- Merit-based responsibility: review, merge and release responsibility is earned
  through sustained, high-quality contributions and demonstrated judgment.
- One architecture, one contract: public changes are made through the public
  headers, schema and documented compatibility process rather than ad-hoc forks
  of the API.
- Evidence over assertion: technical decisions are supported by code, tests,
  measurements or documented design records.
- Security and user trust first: a security or data-loss issue may override the
  normal process. Revert first, investigate second, re-land with tests.

## Roles

### Users

Anyone who uses wenyi or depends on its public API may report bugs, request
features and participate in design discussion.

### Contributors

Anyone whose work is accepted into the project may submit issues, pull requests,
documentation, tests, benchmarks and design proposals.

### Reviewers

Contributors trusted to review changes in an area may approve pull requests but
do not merge them. Reviewers are nominated by a maintainer and listed in
[MAINTAINERS.md](MAINTAINERS.md).

### Maintainers

Maintainers triage issues, review and merge changes, enforce the project rules
and participate in release and security work. The authoritative list is
[MAINTAINERS.md](MAINTAINERS.md); `.github/CODEOWNERS` routes review requests to
the same people.

### Project Lead

The Project Lead is the final decision maker for deadlocks and the release and
security response lead. The current lead is listed in
[MAINTAINERS.md](MAINTAINERS.md). The lead's authority resolves blockers and
protects public compatibility; it does not replace public discussion or normal
review.

## Decisions

- Ordinary changes are decided through public pull-request review and lazy
  consensus.
- Significant changes to the public ABI, architecture, dependencies, release
  policy or governance should start with a public issue and a written decision
  record (an ADR or a design note in the pull request/issue).
- If consensus cannot be reached, the Project Lead decides and records the
  reason in the issue or pull request.
- The Lead must not bypass security review, the code of conduct or the public
  compatibility promises in [RELEASES.md](RELEASES.md).

## Releases

A release is prepared from a reviewable branch or commit, with a version that
matches the public headers, package files and changelog. Release artifacts must
be reproducible from the source tree and pass the tests applicable to the
supported platform.

## Changes to this document

Governance changes should be proposed publicly and left open for review before
merging. When multiple maintainers are active, changes require their agreement.

## Contact

Use GitHub issues and pull requests for technical discussion. Use GitHub
Security Advisories for vulnerabilities and private conduct reports as
described in [SECURITY.md](SECURITY.md) and
[CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).
