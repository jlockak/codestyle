'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const {
  buildArgs,
  computeMinimalEdit,
  generateConfig,
  languageForId,
  listStyles,
  parseDiagnostics,
  resolveExecutable,
  runCstyle,
  toOneBasedLineRange,
} = require('../formatter');

const repoRoot = path.resolve(__dirname, '..', '..', '..');
const cliPath = process.env.CSTYLE_CLI || resolveExecutable('cstyle', repoRoot);

test('languageForId maps C and C++ VS Code language IDs', () => {
  assert.equal(languageForId('c'), 'c');
  assert.equal(languageForId('cpp'), 'cpp');
  assert.equal(languageForId('cuda-cpp'), 'cpp');
  assert.equal(languageForId('python'), null);
});

test('toOneBasedLineRange handles full-line selections ending at column 0', () => {
  assert.deepEqual(toOneBasedLineRange(0, 0, 2, 0), { startLine: 1, endLine: 2 });
  assert.deepEqual(toOneBasedLineRange(1, 3, 1, 8), { startLine: 2, endLine: 2 });
  assert.deepEqual(toOneBasedLineRange(4, 0, 4, 0), { startLine: 5, endLine: 5 });
});

test('buildArgs respects --style precedence over --config and --strict', () => {
  assert.deepEqual(
    buildArgs({
      language: 'cpp',
      style: 'jsf',
      configPath: '${workspaceFolder}/.cstyle',
      strict: true,
      workspaceDir: '/repo',
      lineRange: { startLine: 3, endLine: 7 },
    }),
    ['--stdin', '--language', 'cpp', '--style', 'jsf', '--lines', '3:7'],
  );

  assert.deepEqual(
    buildArgs({
      language: 'c',
      style: '',
      configPath: '${workspaceFolder}/team.cstyle',
      strict: true,
      workspaceDir: '/repo',
      extraArgs: ['--diff'],
    }),
    ['--stdin', '--language', 'c', '--config', '/repo/team.cstyle', '--strict', '--diff'],
  );
});

test('parseDiagnostics parses CStyle <stdin>:line:col messages', () => {
  const diags = parseDiagnostics('<stdin>:12:4: incomplete statement before closing brace\r\n');
  assert.deepEqual(diags, [
    { line: 12, column: 4, message: 'incomplete statement before closing brace' },
  ]);
});

test('computeMinimalEdit isolates changed span', () => {
  assert.equal(computeMinimalEdit('int x = 1;\n', 'int x = 1;\n'), null);
  const before = 'int a = 1;\nint b=2;\nint c = 3;\n';
  const after = 'int a = 1;\nint b = 2;\nint c = 3;\n';
  const edit = computeMinimalEdit(before, after);
  assert.deepEqual(edit, { startOffset: 16, endOffset: 17, newText: ' = ' });
  assert.equal(before.slice(0, edit.startOffset) + edit.newText + before.slice(edit.endOffset), after);
});

test('integration: formats document, range, lists styles, generates config, and reports refusals', async () => {
  assert.ok(fs.existsSync(cliPath), `Expected cstyle executable at ${cliPath}`);

  const styles = await listStyles({ executable: cliPath, cwd: repoRoot });
  assert.ok(styles.includes('allman') && styles.includes('jsf') && styles.includes('google'));

  const generated = await generateConfig({ executable: cliPath, style: 'jsf', cwd: repoRoot });
  assert.ok(generated.includes('lambdas = break\n'));

  const source = 'void f()\n{\nint x=1+2;\nint y=3+4;\n}\n';
  const ranged = await runCstyle({
    executable: cliPath,
    args: buildArgs({
      language: 'cpp',
      style: 'allman',
      lineRange: { startLine: 3, endLine: 3 },
    }),
    cwd: repoRoot,
    input: source,
  });
  assert.equal(ranged.exitCode, 0);
  assert.equal(ranged.stdout, 'void f()\n{\n    int x = 1 + 2;\nint y=3+4;\n}\n');

  const refused = await runCstyle({
    executable: cliPath,
    args: buildArgs({ language: 'cpp', style: 'allman' }),
    cwd: repoRoot,
    input: 'int bad() { return 1 +; }\n',
  });
  assert.equal(refused.exitCode, 3);
  assert.equal(parseDiagnostics(refused.stderr).length, 1);

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'cstyle-vscode-'));
  try {
    const cfgError = await runCstyle({
      executable: cliPath,
      args: buildArgs({ language: 'cpp', strict: true }),
      cwd: tmpDir,
      input: 'int ok() { return 0; }\n',
    });
    assert.equal(cfgError.exitCode, 2);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
