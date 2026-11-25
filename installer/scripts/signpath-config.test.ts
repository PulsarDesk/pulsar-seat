// SPDX-License-Identifier: GPL-3.0-only
// SignPath Foundation signing of the x64 seat-idd package (docs/release/code-signing-policy.md):
// the workflow, the artifact configuration the maintainer pastes into SignPath and the
// DLL's version resource must agree. SignPath enforces the product name / version
// restrictions only at signing time, so a drift would surface as a refused signing request
// on a release day; this test catches it on every commit.
import { describe, expect, it } from 'bun:test';
import { lintWorkflow } from './lint-ci';

const root = new URL('../../', import.meta.url);
const read = (rel: string) => Bun.file(new URL(rel, root)).text();

type Obj = Record<string, unknown>;
const isObj = (v: unknown): v is Obj => typeof v === 'object' && v !== null && !Array.isArray(v);

async function workflow() {
  const text = await read('.github/workflows/signpath.yml');
  const doc = Bun.YAML.parse(text) as Obj;
  const job = (doc.jobs as Obj)['seat-idd-x64'] as Obj;
  const steps = job.steps as Obj[];
  return { text, doc, job, steps };
}

describe('signpath workflow', () => {
  it('passes the workflow lint', async () => {
    const { text } = await workflow();
    expect(lintWorkflow(text)).toEqual([]);
  });

  it('runs only on tags or a manual dispatch, read-only token', async () => {
    const { doc } = await workflow();
    const on = doc.on as Obj;
    expect(Object.keys(on).sort()).toEqual(['push', 'workflow_dispatch']);
    expect((on.push as Obj).branches).toBeUndefined();
    expect((on.push as Obj).tags).toEqual(['v*']);
    expect(doc.permissions).toEqual({ contents: 'read', actions: 'read' });
  });

  it('runs every job on a GitHub-hosted runner (SignPath origin verification)', async () => {
    const { doc } = await workflow();
    for (const [id, j] of Object.entries(doc.jobs as Obj)) {
      const runsOn = String((j as Obj)['runs-on']);
      expect({ id, runsOn }).toEqual({ id, runsOn: expect.stringMatching(/^(windows|ubuntu|macos)-[\w.-]+$/) });
    }
  });

  it('pins the SignPath action by full commit SHA and skips it without configuration', async () => {
    const { steps } = await workflow();
    const sp = steps.filter((s) => String(s.uses ?? '').toLowerCase().startsWith('signpath/'));
    expect(sp.length).toBe(1);
    expect(String(sp[0].uses)).toMatch(/^signpath\/github-action-submit-signing-request@[0-9a-f]{40}$/);
    expect(sp[0].if).toBe("steps.cfg.outputs.ready == 'true'");
    const w = sp[0].with as Obj;
    expect(w['api-token']).toBe('${{ secrets.SIGNPATH_API_TOKEN }}');
    expect(w['github-artifact-id']).toBe('${{ steps.upload-unsigned.outputs.artifact-id }}');
    // Every step after the signing request that touches the signed output is gated too.
    const after = steps.slice(steps.indexOf(sp[0]) + 1);
    expect(after.length).toBeGreaterThan(0);
    for (const s of after) expect(s.if).toBe("steps.cfg.outputs.ready == 'true'");
  });

  it('uses no secret outside the configuration check and the signing step', async () => {
    const { steps } = await workflow();
    const withSecrets = steps.filter((s) => JSON.stringify(s).includes('secrets.')).map((s) => s.id);
    expect(withSecrets.sort()).toEqual(['cfg', 'signpath']);
  });
});

describe('signpath artifact configuration', () => {
  it('signs exactly seat-idd.dll (restricted) and seat-idd.cat inside the artifact zip', async () => {
    const xml = await read('.signpath/artifact-configurations/seat-idd-x64.xml');
    expect(xml).toContain('xmlns="http://signpath.io/artifact-configuration/v1"');
    expect(xml).toMatch(/<parameter name="version" required="true" \/>/);
    expect(xml).toMatch(/<zip-file>\s*<pe-file path="seat-idd\.dll" product-name="Pulsar Seat" product-version="\$\{version\}">\s*<authenticode-sign \/>\s*<\/pe-file>/);
    expect(xml).toMatch(/<catalog-file path="seat-idd\.cat">\s*<authenticode-sign \/>\s*<\/catalog-file>\s*<\/zip-file>/);
    const body = xml.replace(/<!--[\s\S]*?-->/g, '');
    expect(body.match(/<(pe|catalog|msi|cab)-file\b/g)).toEqual(['<pe-file', '<catalog-file']);
  });

  it('matches the files the workflow stages', async () => {
    const { steps } = await workflow();
    const stage = steps.find((s) => s.id === 'stage');
    expect(isObj(stage)).toBe(true);
    expect(String(stage!.run)).toContain('foreach ($n in "seat-idd.inf", "seat-idd.dll", "seat-idd.cat")');
  });
});

describe('seat-idd version resource', () => {
  it('names the product and the Cargo workspace version', async () => {
    const rc = await read('drivers/seat-idd/seat-idd.rc');
    const toml = await read('Cargo.toml');
    const ws = /\[workspace\.package\][^[]*?^version\s*=\s*"([^"]+)"/ms.exec(toml);
    expect(ws).not.toBeNull();
    const version = ws![1];
    expect(rc).toMatch(/VALUE "ProductName", "Pulsar Seat"/);
    expect(rc).toMatch(/VALUE "ProductVersion", SEAT_IDD_VERSION_STR/);
    expect(rc).toContain(`#define SEAT_IDD_VERSION_STR "${version}"`);
    const bin = version.split('.').concat(['0', '0', '0', '0']).slice(0, 4).join(',');
    expect(rc).toContain(`#define SEAT_IDD_VERSION_BIN ${bin}`);
    const proj = await read('drivers/seat-idd/seat-idd.vcxproj');
    expect(proj).toContain('<ResourceCompile Include="seat-idd.rc" />');
  });
});
