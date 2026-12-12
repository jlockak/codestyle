'use strict';

const { spawn } = require('node:child_process');
const fs = require('node:fs');
const path = require('node:path');

function languageForId(languageId) {
  if (languageId === 'c') {
    return 'c';
  }
  if (languageId === 'cpp' || languageId === 'cuda-cpp') {
    return 'cpp';
  }
  return null;
}

function expandWorkspaceVar(value, workspaceDir) {
  if (!value || !workspaceDir) {
    return value || '';
  }
  return value.replace(/\$\{workspaceFolder\}/g, workspaceDir);
}

function resolveExecutable(configuredPath, workspaceDir) {
  const expanded = expandWorkspaceVar((configuredPath || '').trim(), workspaceDir);
  if (expanded && expanded !== 'cstyle') {
    return expanded;
  }
  if (workspaceDir) {
    const candidates = [
      path.join(workspaceDir, 'build', 'cstyle.exe'),
      path.join(workspaceDir, 'build', 'cstyle'),
      path.join(workspaceDir, 'build', 'Debug', 'cstyle.exe'),
      path.join(workspaceDir, 'build', 'Release', 'cstyle.exe'),
    ];
    for (const candidate of candidates) {
      if (fs.existsSync(candidate)) {
        return candidate;
      }
    }
  }
  return 'cstyle';
}

function toOneBasedLineRange(startLine, startChar, endLine, endChar) {
  const start = startLine + 1;
  const end = endChar === 0 && endLine > startLine ? endLine : endLine + 1;
  return { startLine: start, endLine: Math.max(start, end) };
}

function buildArgs(options) {
  const args = ['--stdin', '--language', options.language];
  const style = (options.style || '').trim();
  const configPath = expandWorkspaceVar((options.configPath || '').trim(), options.workspaceDir);
  if (style) {
    args.push('--style', style);
  } else {
    if (configPath) {
      args.push('--config', configPath);
    }
    if (options.strict) {
      args.push('--strict');
    }
  }
  if (options.lineRange) {
    args.push('--lines', `${options.lineRange.startLine}:${options.lineRange.endLine}`);
  }
  if (Array.isArray(options.extraArgs)) {
    for (const arg of options.extraArgs) {
      if (typeof arg === 'string' && arg.length > 0) {
        args.push(arg);
      }
    }
  }
  return args;
}

function parseDiagnostics(stderr) {
  const diagnostics = [];
  for (const rawLine of (stderr || '').split(/\r?\n/)) {
    const match = rawLine.match(/^(?:<stdin>|[^:\r\n]+):(\d+):(\d+):\s*(.+)$/);
    if (match) {
      diagnostics.push({
        line: Number.parseInt(match[1], 10),
        column: Number.parseInt(match[2], 10),
        message: match[3].trim(),
      });
    }
  }
  return diagnostics;
}

function computeMinimalEdit(original, formatted) {
  if (original === formatted) {
    return null;
  }
  const minLength = Math.min(original.length, formatted.length);
  let prefix = 0;
  while (prefix < minLength && original.charCodeAt(prefix) === formatted.charCodeAt(prefix)) {
    prefix += 1;
  }
  let suffix = 0;
  while (
    suffix < minLength - prefix &&
    original.charCodeAt(original.length - 1 - suffix) ===
      formatted.charCodeAt(formatted.length - 1 - suffix)
  ) {
    suffix += 1;
  }
  return {
    startOffset: prefix,
    endOffset: original.length - suffix,
    newText: formatted.slice(prefix, formatted.length - suffix),
  };
}

function runCstyle({ executable, args, cwd, input = '', signal }) {
  return new Promise((resolve, reject) => {
    const child = spawn(executable, args, {
      cwd: cwd || undefined,
      windowsHide: true,
    });
    const stdoutChunks = [];
    const stderrChunks = [];
    let settled = false;

    const onAbort = () => {
      if (!settled) {
        child.kill();
      }
    };
    if (signal) {
      if (signal.aborted) {
        child.kill();
      } else {
        signal.addEventListener('abort', onAbort, { once: true });
      }
    }

    child.stdout.on('data', (chunk) => stdoutChunks.push(chunk));
    child.stderr.on('data', (chunk) => stderrChunks.push(chunk));
    child.on('error', (err) => {
      if (settled) {
        return;
      }
      settled = true;
      if (signal) {
        signal.removeEventListener('abort', onAbort);
      }
      reject(err);
    });
    child.on('close', (code) => {
      if (settled) {
        return;
      }
      settled = true;
      if (signal) {
        signal.removeEventListener('abort', onAbort);
      }
      resolve({
        exitCode: code === null ? -1 : code,
        stdout: Buffer.concat(stdoutChunks).toString('utf8'),
        stderr: Buffer.concat(stderrChunks).toString('utf8'),
        cancelled: Boolean(signal && signal.aborted),
      });
    });

    child.stdin.end(Buffer.from(input, 'utf8'));
  });
}

async function listStyles({ executable, cwd }) {
  const result = await runCstyle({ executable, args: ['--list-styles'], cwd });
  if (result.exitCode !== 0) {
    throw new Error(result.stderr.trim() || `cstyle --list-styles exited with code ${result.exitCode}`);
  }
  return result.stdout
    .split(/\r?\n/)
    .map((line) => line.trim())
    .filter(Boolean);
}

async function generateConfig({ executable, style, cwd }) {
  const args = style ? ['--style', style, '--generate-config'] : ['--generate-config'];
  const result = await runCstyle({ executable, args, cwd });
  if (result.exitCode !== 0) {
    throw new Error(result.stderr.trim() || `cstyle --generate-config exited with code ${result.exitCode}`);
  }
  return result.stdout;
}

module.exports = {
  buildArgs,
  computeMinimalEdit,
  expandWorkspaceVar,
  generateConfig,
  languageForId,
  listStyles,
  parseDiagnostics,
  resolveExecutable,
  runCstyle,
  toOneBasedLineRange,
};
