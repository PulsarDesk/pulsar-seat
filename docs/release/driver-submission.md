# Driver submission (attestation / WHQL)

How our own drivers get a Microsoft signature, from the build to the signed package the
MSI stages. Owner of every account step: the **maintainer** (identity, EV certificate,
agreements). Everything up to the unsigned CAB is scripted and runs in CI. Status of the
drivers themselves: `drivers/README.md`; release order: [checklist.md](checklist.md) §5.

Sources (read 2026-11-17, Microsoft Learn): "Attestation signing a kernel driver for public
release", "Create a new hardware submission", "Driver signing offerings", "Get started
with the hardware program", "Windows Hardware Lab Kit". Steps that only the dashboard can
confirm are marked HYPOTHESIS.

## Which drivers

| Driver | Package | Binary | Kind | Notes |
| --- | --- | --- | --- | --- |
| `seat-input-filter` | `seat-input-filter.inf` | `seatinput.sys` | KMDF filter | keyboard / mouse class upper filter |
| `seat-idd` | `seat-idd.inf` | `seat-idd.dll` | UMDF IddCx | local and remote roles in one package |
| `seat-storage-filter` | `seat-storage-filter.inf` | `pulsarseatstoragegate.sys` | FS minifilter | needs a Microsoft altitude first ([minifilter-altitude-request.md](minifilter-altitude-request.md)); maintainer exception |
| `seat-wfp` | `seat-wfp.inf` | `seatwfp.sys` | KMDF WFP callout | per-seat source IP |
| `split-pad` | `split_pad.inf` | `split_pad.dll` | UMDF (Rust) | remote seats' pads |

Every package is built for **x64 and ARM64** by `installer/scripts/build-drivers.ps1`
(unsigned; never loaded on the dev PC).

## Route: attestation first, WHQL later

| | Attestation | WHQL (HLK) |
| --- | --- | --- |
| Tests | none at Microsoft (our own static + dynamic checks, checklist §7) | the Hardware Lab Kit playlist for the driver's features, run by us on lab machines |
| Signs for | Windows 10 / 11 **client** (x64, ARM64) | client and Server; Windows Update distribution possible |
| Input | one CAB per submission, EV-signed | `.hlkx` package from HLK Studio, EV-signed |
| Cost | dashboard account + EV certificate | the same plus lab machines (an HLK controller on Windows Server and one test client per architecture) |

Pulsar Seat targets client Windows, so **attestation** is the route for the first
release. WHQL is needed only for Windows Server seats (Remote Desktop Session Host) or
distribution through Windows Update; the same driver folders are used (see "WHQL" below).

Exception (maintainer, 2026-11-25): the **x64 `seat-idd` package** (UMDF, user mode) may
instead carry a SignPath Foundation release signature, free for open-source projects; see
"SignPath Foundation (x64 seat-idd)" below. Everything else keeps the Microsoft route.

## 1. Build and package (scripted)

```powershell
# both platforms, Release (+ Debug), zero warnings, infverif, ApiValidator, PE machine
powershell -ExecutionPolicy Bypass -File installer\scripts\build-drivers.ps1
# static analysis (checklist §5.2 / §7.1)
powershell -ExecutionPolicy Bypass -File installer\scripts\build-drivers.ps1 -Configurations Release -Analyze -SkipInfVerif -OutRoot target\drivers-analyze
# one CAB per driver, both platforms inside
bun installer/scripts/driver-cab.ts
```

`driver-cab.ts` writes `target\driver-submission\<driver>.cab` + `.ddf` and
`manifest.json` (SHA-256 of every file and CAB). Layout inside each CAB (no file at the
root; one sub-folder per package, which is what the dashboard expects):

```text
seat-wfp\ARM64\seat-wfp.inf
seat-wfp\ARM64\seatwfp.sys
seat-wfp\ARM64\seatwfp.pdb
seat-wfp\x64\seat-wfp.inf
seat-wfp\x64\seatwfp.sys
seat-wfp\x64\seatwfp.pdb
```

Checks before a CAB is written: one INF per package with `DriverVer` and `CatalogFile`,
every `[SourceDisksFiles]` entry present, PE machine per platform, a PDB for every binary
(Microsoft asks for symbols; they are not shipped to users), unsigned `.cat` left out
(Microsoft generates and signs the catalog), and the storage filter's altitude must not be
the `UNALLOCATED` placeholder (`--allow-unallocated-altitude` builds it anyway, for
inspection only; CI passes it and records it in `manifest.json`). After `makecab` the
CAB's own file table is read back and must match the plan exactly.

`--platforms ARM64` (or `x64`) makes `<driver>-<Platform>.cab`: CI's drivers job builds
each platform in its own job and uploads `driver-submission-<Platform>`. HYPOTHESIS: the
dashboard accepts one multi-architecture CAB per driver as well as one CAB per
architecture; if it rejects the combined CAB, submit the per-platform ones.

Before packaging a release: bump `DriverVer` in the INF (stampinf does it for
`split-pad`), rebuild, and keep the CAB's `manifest.json` with the release notes.

## 2. Sign the CAB (maintainer, signing machine)

The dashboard accepts only CABs signed with the **EV code-signing certificate** registered
to the account:

```powershell
powershell -ExecutionPolicy Bypass -File installer\scripts\sign-authenticode.ps1 `
  -Path target\driver-submission\seat-wfp.cab -Thumbprint <EV certificate SHA-1> `
  -TimestampUrl <the CA's RFC 3161 URL>
```

(`sign-authenticode.ps1` refuses a test certificate outside `target\sign-dryrun\`.)

## 3. Dashboard account (maintainer, once)

1. Partner Center → Hardware program: register (organisation or individual developer as
   the program allows; HYPOTHESIS: the program needs an organisation identity verified
   through the EV certificate's subject).
2. Upload a file signed with the EV certificate to associate it with the account.
3. Accept the Windows Hardware program agreements (attestation and, for WHQL, the
   compatibility program).

## 4. Submit for attestation

Per driver, in Partner Center → Hardware → "Submit new hardware":

- **Product name:** `Pulsar Seat <driver> <version>` (for example `Pulsar Seat seat-wfp 0.1.0`).
- **Package:** the signed CAB.
- **Requested signatures:** Windows 11 client x64, Windows 11 client ARM64 (and the
  Windows 10 client x64 / ARM64 entries the dashboard offers for 19045 support).
- **Test signing:** off. **Driver testing (HLK):** none (attestation).
- **Distribution:** none at first (download the signed package only).

When the submission is finished, download the signed package: the same folders with a
Microsoft-signed catalog ("Microsoft Windows Hardware Compatibility Publisher") and
Microsoft-signed binaries.

## 5. Use the signed package

1. Unpack per architecture into `drivers-signed\<arch>\<package>\` (not tracked).
2. Check: `signtool verify /pa /c <cat> <sys>` for each binary; the MSI build does the same.
3. `build-installer.ps1 -Arch <arch> -SignedDrivers drivers-signed\<arch>`: it stages the
   package only when the catalog verifies, is signed by the Microsoft hardware publisher
   and every `.sys` / `.dll` is a catalog member (or embedded-signed by that publisher).
4. Pin `DRIVER_BLOCKLIST_SHA256` in `ci.yml` (checklist §5 item 8).
5. Dynamic checks on the test VMs with Memory Integrity on (checklist §7.2), then the
   hardware plans in each driver's README.

## WHQL (later, only if needed)

1. Lab: HLK controller (Windows Server, HLK Controller + Studio of the matching Windows
   release) and one test client per architecture (x64 PC, ARM64 PC or VM where the kit
   allows; HYPOTHESIS for ARM64 VMs).
2. Install the driver on each client from the folder of the CAB (`driver-cab.ts` output,
   unpacked) with test signing or a pre-production attestation signature, as the kit's
   instructions say for the target.
3. HLK Studio: create a project, add the clients, select the device / driver, run the
   playlist the kit selects for its features (filter drivers, IddCx display, WFP callout,
   minifilter), fix every failure, then "Package" with the driver folders added (the same
   `<driver>\<Platform>\` folders) and sign the `.hlkx` with the EV certificate.
4. Submit the `.hlkx` in Partner Center instead of the CAB.

None of the HLK steps can run on the dev laptop; they need lab hardware the project does
not have yet.

## SignPath Foundation (x64 seat-idd)

Goal (maintainer, 2026-11-25): the **x64** `seat-idd` package (UMDF IddCx, user mode)
installs on a normal PC with Secure Boot on and no test signing, signed for free through
the SignPath Foundation open-source programme. The ARM64 packages and every kernel driver
keep the Microsoft route above.

Sources (read 2026-11-25):

- SignPath Foundation terms: <https://signpath.org/terms> (eligibility, code signing
  policy page, roles, MFA, build origin, metadata restrictions); application form:
  <https://signpath.org/apply>; home: <https://signpath.org/>.
- SignPath GitHub integration: <https://docs.signpath.io/trusted-build-systems/github>
  (trusted build system "GitHub.com", SignPath GitHub App, GitHub-hosted runners for OSS,
  pipeline policies, ZIP handling of workflow artifacts).
- Artifact configuration: <https://docs.signpath.io/artifact-configuration/reference>
  (`<catalog-file>` = Windows catalog files, `<pe-file>`, `<zip-file>`, metadata
  restrictions) and <https://docs.signpath.io/artifact-configuration/syntax> (parameters).
- The action: <https://github.com/SignPath/github-action-submit-signing-request>
  (`action.yml`; tag `v3.2` = commit `a2c5b60d9c75f073142b653c354b632eedce097b`,
  2026-11-20, latest on 2026-11-25).
- Microsoft Learn: "Driver Signing Policy"
  (<https://learn.microsoft.com/windows-hardware/drivers/install/kernel-mode-code-signing-policy--windows-vista-and-later->),
  "PnP Device Installation Signing Requirements"
  (<https://learn.microsoft.com/windows-hardware/drivers/install/pnp-device-installation-signing-requirements--windows-vista-and-later->).
- Precedent: Virtual-Display-Driver (an open-source IddCx driver) ships SignPath Foundation
  signed releases and notes that ARM64 on Windows 11 24H2 may need test signing
  (<https://github.com/VirtualDrivers/Virtual-Display-Driver>, README).
- Open question to SignPath about kernel attestation (no answer on 2026-11-25):
  <https://github.com/SignPath/fdn-website/issues/28>.

### What it can and cannot do

| | x64 `seat-idd` (UMDF) | ARM64 `seat-idd` | kernel drivers (any arch) |
| --- | --- | --- | --- |
| SignPath Foundation signature enough? | **yes** (see below; HYPOTHESIS until the test in step 9) | **no** | **no** |
| Why | The Microsoft-signature requirement since Windows 10 1607 with Secure Boot on is for **kernel-mode** drivers ("Driver Signing Policy"). For PnP installation the catalog must be signed by WHQL **or by a third-party release certificate** ("PnP Device Installation Signing Requirements"). | Same Microsoft page: "editions for architectures other than x86 and amd64 require catalog files for driver packages signed for release to have been signed by WHQL". | Kernel-mode code needs a signature from the Hardware Dev Center (attestation / WHQL) with Secure Boot on. |
| Route | this section | attestation / WHQL (above) | attestation / WHQL (above) |

What SignPath signs: SignPath lists `.cat` "Windows catalog files" (`<catalog-file>`) and PE
files (`<pe-file>`) among the file types it signs with Authenticode, so a UMDF package can
be signed as a whole: release signature on `seat-idd.cat` (what PnP checks) plus an
embedded signature on `seat-idd.dll`. The catalog stores the DLL's Authenticode hash, which
leaves the signature out, so the order does not matter. SignPath's reference also says
"Driver signing not available for Code Signing Starter" (under `<opc-sign>`): that is a
paid commercial plan, not the Foundation's OSS subscription (HYPOTHESIS: confirm in the
application that the OSS subscription signs a driver catalog; nothing on signpath.org
excludes drivers, and the precedent above ships one).

Consequences for a SignPath-signed package (HYPOTHESIS until step 9):

- The publisher Windows shows is **SignPath Foundation**, not Pulsar Seat.
- The catalog is not WHQL-signed, so PnP treats it as a third-party release signature:
  an interactive install asks "Would you like to install this device software?" unless
  the publisher's certificate is in `TrustedPublisher`. Ticking "Always trust" there would
  trust **every** SignPath Foundation project on that PC; Pulsar Seat must never import
  that certificate itself (docs/agents/rules.md). How a non-interactive install from the
  service behaves is part of step 9.
- Our own gates still accept only "Microsoft Windows Hardware Compatibility Publisher"
  (`seat_compat::drivers::ACCEPTED_SIGNERS`, `build-installer.ps1 -SignedDrivers`). The
  installer stages a SignPath-signed package only after a code change that accepts that
  signer for `seat-idd` on x64 alone (follow-up, needs the maintainer's OK; not done).

### Eligibility (signpath.org/terms) against this repository

| Condition | State |
| --- | --- |
| OSI licence, no commercial dual licensing, for all components | GPL-3.0-only (`LICENSE`); third-party parts and their licences are listed in `installer/licenses/NOTICES.md` (check each is OSI-approved before applying). |
| No proprietary components (system libraries allowed) | none in the repository; the remote payload's third-party packages are open source and keep their own signatures. |
| Actively maintained; already released in the form to be signed; functionality documented on the download page | **Open**: no public release exists yet. HYPOTHESIS: a first unsigned release (or pre-release) with release notes may be needed before SignPath accepts; ask in the application. |
| Signing team owns the repository; only own binaries signed | yes: `seat-idd` is built from this repository only. |
| No hacking tools (nothing that bypasses security measures) | **Ask**: the experimental client-SKU wrapper (`experimental-client-sku`, termsrv wrapper, off by default, x64) changes how Windows allows concurrent sessions. Disclose it in the application; it is not part of the signed driver package. |
| User privacy, system changes, uninstall | privacy statement in [code-signing-policy.md](code-signing-policy.md); system changes are opt-in and journaled, uninstall reverts them (`installer/README.md`). |
| Roles: Authors, Reviewers, Approvers | [code-signing-policy.md](code-signing-policy.md) (MAINTAINER placeholders). |
| "Code signing policy" on the home and download pages, attribution sentence, privacy link | `README.md` section "Code signing policy" + the policy page; every GitHub release's notes must link it too (step 10). |
| MFA for every team member on GitHub and SignPath | step 2. |
| Metadata restrictions: product name = project name, same product version | `seat-idd.dll` has a version resource (`drivers/seat-idd/seat-idd.rc`: ProductName "Pulsar Seat", ProductVersion = Cargo workspace version); the artifact configuration restricts both. |
| Every release approved by hand | the signing policy's Approvers (step 6). |

### In the repository (done)

- `.github/workflows/signpath.yml`: job `seat-idd-x64` on `windows-2025` (GitHub-hosted),
  only on `v*` tags or a manual run. Builds the x64 package (`build-drivers.ps1 -Platforms
  x64 -Configurations Release -Projects seat-idd`: zero warnings, infverif, ApiValidator,
  PE machine), checks the DLL's ProductVersion against `Cargo.toml`, uploads
  `seat-idd-x64-unsigned` (INF + DLL + CAT at the zip root), then, only when the SignPath
  configuration exists, submits the signing request
  (`signpath/github-action-submit-signing-request@a2c5b60…`, v3.2), waits up to one hour
  for the approval, verifies the result (`signtool verify /pa` on the catalog, DLL catalog
  membership and its embedded signature, signer subject "SignPath Foundation", timestamp
  present, INF unchanged) and uploads `seat-idd-x64-signpath`. Without the configuration
  the signing steps are skipped with a notice; no secret is printed.
- `.signpath/artifact-configurations/seat-idd-x64.xml`: the artifact configuration to
  paste into SignPath (SignPath keeps it in the project, not in the repository).
- `installer/scripts/signpath-config.test.ts`: workflow, artifact configuration and the
  DLL's version resource agree; the action is pinned by SHA; only the configuration check
  and the signing step see a secret; every job runs on a GitHub-hosted runner.
- [code-signing-policy.md](code-signing-policy.md) + README section.

### Maintainer checklist (in order)

1. [ ] **Decide what else to sign later** (MSI, setup, exe / dll): the application can name
       the driver package only, or the whole product. Answers below assume the driver
       package first.
2. [ ] **MFA**: GitHub two-factor authentication on for every person in the roles table
       (already required for the PulsarDesk org? check Settings → Authentication
       security). SignPath account with MFA once invited.
3. [ ] **Fill the placeholders** in [code-signing-policy.md](code-signing-policy.md) (roles;
       further network services in the privacy section), commit, push (your go).
4. [ ] **First public release** if SignPath asks for one (eligibility table: "already
       released"): release notes that describe what Pulsar Seat does, link the code signing
       policy, and say the driver package is not signed yet.
5. [ ] **Apply** at <https://signpath.org/apply>. What to answer:
       - Project / repository: `https://github.com/PulsarDesk/pulsar-seat` (primary, public).
       - Licence: GPL-3.0-only, `LICENSE` at the root; no dual licensing.
       - Download page: `https://github.com/PulsarDesk/pulsar-seat/releases`; free.
       - Description: free open-source multi-seat for Windows (README first paragraph);
         artefacts to sign: the x64 UMDF IddCx display driver package (`.cat` catalog +
         `.dll`), built by GitHub Actions on GitHub-hosted runners; later possibly the MSI
         and its binaries.
       - Code signing policy URL:
         `https://github.com/PulsarDesk/pulsar-seat/blob/main/docs/release/code-signing-policy.md`.
       - Say clearly: it is a **driver catalog** (ask them to confirm the OSS subscription
         signs `.cat`), ARM64 and kernel drivers go to Microsoft, and the experimental
         client-SKU wrapper exists (off by default, not in the signed package).
6. [ ] **After approval**, in SignPath (per their onboarding mail):
       - Organisation: add the trusted build system **GitHub.com** and link it to the
         project.
       - Install the **SignPath GitHub App** on `PulsarDesk/pulsar-seat` (repository
         access only).
       - Project slug (for example `pulsar-seat`) and a release-signing policy (for example
         `release-signing`) with the Foundation certificate; Approvers = the roles table.
       - Artifact configuration: paste `.signpath/artifact-configurations/seat-idd-x64.xml`
         (default configuration, or a named one: then set its slug in step 7).
       - Pipeline policy for the signing policy: `github-build-policies` with
         `runners: require_github_hosted: true` (and `disallow_reruns: true` if wanted);
         `github-scm-policies` ruleset constraints only if the `main` ruleset below has them.
       - A CI user / API token for the signing request (submitter role only).
7. [ ] **GitHub repository settings** (Settings → Secrets and variables → Actions); never
       paste the token anywhere else:
       - secret `SIGNPATH_API_TOKEN` (the CI user's API token);
       - variables `SIGNPATH_ORGANIZATION_ID`, `SIGNPATH_PROJECT_SLUG`,
         `SIGNPATH_SIGNING_POLICY_SLUG`, optional `SIGNPATH_ARTIFACT_CONFIGURATION_SLUG`
         (empty = the project's default configuration).
8. [ ] **Branch protection** on `main` (Settings → Rules → Rulesets), as SignPath's SCM
       policy can require: block force pushes (`non_fast_forward`), and if SignPath asks
       for reviews, require pull requests with approvals for non-maintainers. Note: a
       required review on every change conflicts with the current "commit on main" flow
       for a one-person team; agree the rule set with SignPath before enabling
       `required_approving_review_count` in their policy.
9. [ ] **First signing run**: Actions → `signpath` → Run workflow on `main` (sign = true).
       Approve the request in SignPath. Download `seat-idd-x64-signpath`. Then on the x64
       test PC, **Secure Boot on, Memory Integrity on, no test signing**, with your OK for
       that machine:
       - `signtool verify /pa /v seat-idd.cat` and `Get-AuthenticodeSignature` (Valid,
         SignPath Foundation, timestamp);
       - `pnputil /add-driver seat-idd.inf /install` from an elevated prompt: note the
         publisher prompt, then the root devnode (`drivers/seat-idd/README.md`) and that
         WUDFHost loads `seat-idd.dll` (Device Manager status, `setupapi.dev.log`);
       - the same install non-interactively (from the service path) to see whether it
         needs the publisher in `TrustedPublisher`;
       - record the results here and in `drivers/seat-idd/README.md`; drop the HYPOTHESIS
         marks that the run confirms.
10. [ ] **Release use**: tag `v<x.y.z>` runs the workflow; approve; attach or bundle the
        signed package only after the follow-up code change that accepts the signer in
        `seat_compat::drivers` and `build-installer.ps1` for x64 `seat-idd` (decision +
        review). Every release page links the code signing policy.

## What is not automated and why

- The dashboard account, the EV certificate and the upload need the maintainer's identity
  and money (out of scope for agents).
- Nothing is uploaded, signed with a real certificate, installed or loaded by the scripts.
