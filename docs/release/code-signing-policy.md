# Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by
[SignPath Foundation](https://signpath.org/).

> **Status (2026-11-25): application not sent yet.** Nothing of Pulsar Seat is signed by
> SignPath Foundation today. This page is the policy the project commits to when it applies
> to the SignPath Foundation free open-source programme
> ([docs/release/driver-submission.md](driver-submission.md), "SignPath Foundation"). The
> attribution line above stays only once the programme accepts the project; until then
> it describes the plan. Lines marked **MAINTAINER** are placeholders that only the
> maintainer can fill.

## What is signed

| Artefact | Built by | Signature |
| --- | --- | --- |
| `seat-idd` driver package for **x64** (`seat-idd.inf`, `seat-idd.dll`, `seat-idd.cat`; UMDF IddCx virtual display) | `.github/workflows/signpath.yml`, job `seat-idd-x64`, on a GitHub-hosted runner of [PulsarDesk/pulsar-seat](https://github.com/PulsarDesk/pulsar-seat) | SignPath Foundation (Authenticode on the catalog and the DLL, RFC 3161 timestamp) |

Not signed through this programme:

- The ARM64 driver packages and every kernel-mode driver (`seat-input-filter`,
  `seat-storage-filter`, `seat-wfp`) and `split-pad`: Windows needs a Microsoft signature
  for them (attestation or WHQL; [driver-submission.md](driver-submission.md)).
- Third-party files shipped with remote seats (`installer/remote/`): they keep their
  upstream signatures; SignPath Foundation signs only binaries built from this repository.
- The MSI, setup program and other binaries: not yet decided
  ([checklist.md](checklist.md) §3). If they are added, this table lists them first.

Every signed file comes from an automated build of a commit of this repository on a
GitHub-hosted runner; SignPath verifies the origin of the build. Build scripts and CI
configuration (`.github/workflows/`, `installer/scripts/`, `drivers/`) are reviewed like
source code. Each signing request is approved by hand by an Approver (below) before
SignPath signs it.

## Team roles

<!-- MAINTAINER: confirm each list. Use GitHub user names or a GitHub team link. Every
     person listed must use multi-factor authentication on GitHub and on SignPath. -->

| Role | Who | What they do |
| --- | --- | --- |
| Authors (committers) | [duruer](https://github.com/duruer) — **MAINTAINER: confirm; add any other committer** | write code and commit to `main` |
| Reviewers | [duruer](https://github.com/duruer) — **MAINTAINER: confirm** | review every change from a contributor who is not a committer before it is merged |
| Approvers | [duruer](https://github.com/duruer) — **MAINTAINER: confirm** | approve each signing request in SignPath |

Contributions from people outside these lists come in as pull requests and are merged only
after a Reviewer approved them ([CONTRIBUTING.md](../../CONTRIBUTING.md)).

## Privacy policy

Pulsar Seat does not transfer any information to other networked systems unless the user
or the person installing or operating it asks for it. In detail:

- No telemetry, no accounts, no activation.
- Update check: off by default. When an administrator turns it on, the Pulsar Seat service
  asks `api.github.com` (GitHub) for the latest release and downloads installers from
  GitHub; no information about the PC is sent beyond what any HTTPS request carries
  ([installer/README.md](../../installer/README.md), "Updates"). GitHub's privacy
  statement applies to those requests: <https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement>.
- Remote seats: picture, sound and input are streamed only to the client devices the
  operator pairs, over the network the operator chooses.
- **MAINTAINER:** list any further third-party service a release contacts (for example a
  relay used by the remote backend) with a link to its privacy policy, or confirm that
  there is none.

## Reporting

Report a wrongly signed file, or a signed file that does not match its source, as a
security issue ([SECURITY.md](../../SECURITY.md)). SignPath Foundation can be reached
through <https://signpath.org/>.
