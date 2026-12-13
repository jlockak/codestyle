'use strict';

const fs = require('node:fs');
const path = require('node:path');
const vscode = require('vscode');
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
} = require('./formatter');

const SUPPORTED_SELECTOR = [
  { language: 'c', scheme: 'file' },
  { language: 'c', scheme: 'untitled' },
  { language: 'cpp', scheme: 'file' },
  { language: 'cpp', scheme: 'untitled' },
  { language: 'cuda-cpp', scheme: 'file' },
  { language: 'cuda-cpp', scheme: 'untitled' },
];

function workspaceDirFor(document) {
  const folder = document ? vscode.workspace.getWorkspaceFolder(document.uri) : null;
  if (folder) {
    return folder.uri.fsPath;
  }
  const first = vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0];
  return first ? first.uri.fsPath : '';
}

function workingDirFor(document, workspaceDir) {
  if (document && document.uri.scheme === 'file') {
    return path.dirname(document.uri.fsPath);
  }
  return workspaceDir || undefined;
}

function getConfig(document) {
  const cfg = vscode.workspace.getConfiguration('cstyle', document ? document.uri : undefined);
  const workspaceDir = workspaceDirFor(document);
  return {
    workspaceDir,
    executable: resolveExecutable(cfg.get('executablePath', 'cstyle'), workspaceDir),
    style: cfg.get('style', ''),
    configPath: cfg.get('configPath', ''),
    strict: cfg.get('strict', false),
    extraArgs: cfg.get('extraArgs', []),
    showRefusalDiagnostics: cfg.get('showRefusalDiagnostics', true),
  };
}

function activate(context) {
  const output = vscode.window.createOutputChannel('CStyle');
  const diagnostics = vscode.languages.createDiagnosticCollection('cstyle');
  let warnedMissingBinary = false;

  const notifyError = async (message) => {
    const action = await vscode.window.showErrorMessage(message, 'Show Log');
    if (action === 'Show Log') {
      output.show(true);
    }
  };

  const formatWithOptionalRange = async (document, range, token) => {
    const language = languageForId(document.languageId);
    if (!language) {
      return [];
    }
    const settings = getConfig(document);
    const lineRange = range
      ? toOneBasedLineRange(
          range.start.line,
          range.start.character,
          range.end.line,
          range.end.character,
        )
      : null;
    const stdinFilename = document.uri.scheme === 'file' ? document.uri.fsPath : '';
    const args = buildArgs({
      stdinFilename,
      language,
      style: settings.style,
      configPath: settings.configPath,
      strict: settings.strict,
      extraArgs: settings.extraArgs,
      workspaceDir: settings.workspaceDir,
      lineRange,
    });
    const cwd = workingDirFor(document, settings.workspaceDir);
    const original = document.getText();
    const controller = new AbortController();
    const cancelSub = token.onCancellationRequested(() => controller.abort());

    try {
      const result = await runCstyle({
        executable: settings.executable,
        args,
        cwd,
        input: original,
        signal: controller.signal,
      });
      if (result.cancelled || token.isCancellationRequested) {
        return [];
      }
      if (result.exitCode === 0) {
        diagnostics.delete(document.uri);
        const edit = computeMinimalEdit(original, result.stdout);
        if (!edit) {
          return [];
        }
        const editRange = new vscode.Range(
          document.positionAt(edit.startOffset),
          document.positionAt(edit.endOffset),
        );
        return [vscode.TextEdit.replace(editRange, edit.newText)];
      }

      if (result.stderr) {
        output.appendLine(`[${document.fileName}] (${result.exitCode}) ${result.stderr.trim()}`);
      }
      if (result.exitCode === 3 && settings.showRefusalDiagnostics) {
        const parsed = parseDiagnostics(result.stderr).map((item) => {
          const lineIdx = Math.max(0, Math.min(item.line - 1, document.lineCount - 1));
          const colIdx = Math.max(0, item.column - 1);
          const pos = new vscode.Position(lineIdx, colIdx);
          const diag = new vscode.Diagnostic(
            new vscode.Range(pos, pos),
            item.message,
            vscode.DiagnosticSeverity.Warning,
          );
          diag.source = 'cstyle';
          return diag;
        });
        diagnostics.set(document.uri, parsed);
      } else if (result.exitCode === 2) {
        void notifyError(`CStyle configuration error: ${result.stderr.trim() || 'check output log'}`);
      }
      return [];
    } catch (err) {
      output.appendLine(`Failed to run ${settings.executable}: ${err.message}`);
      if (err.code === 'ENOENT' && !warnedMissingBinary) {
        warnedMissingBinary = true;
        void notifyError(
          `CStyle executable "${settings.executable}" was not found. Configure "cstyle.executablePath".`,
        );
      }
      return [];
    } finally {
      cancelSub.dispose();
    }
  };

  const docFormatter = vscode.languages.registerDocumentFormattingEditProvider(SUPPORTED_SELECTOR, {
    provideDocumentFormattingEdits(document, _options, token) {
      return formatWithOptionalRange(document, null, token);
    },
  });

  const rangeFormatter = vscode.languages.registerDocumentRangeFormattingEditProvider(
    SUPPORTED_SELECTOR,
    {
      provideDocumentRangeFormattingEdits(document, range, _options, token) {
        return formatWithOptionalRange(document, range, token);
      },
    },
  );

  const generateConfigCmd = vscode.commands.registerCommand('cstyle.generateConfig', async () => {
    const settings = getConfig(vscode.window.activeTextEditor?.document);
    const cwd = settings.workspaceDir || undefined;
    try {
      const styles = await listStyles({ executable: settings.executable, cwd });
      const picked = await vscode.window.showQuickPick(styles, {
        placeHolder: 'Select a CStyle preset to generate .cstyle',
      });
      if (!picked) {
        return;
      }
      const contents = await generateConfig({ executable: settings.executable, style: picked, cwd });
      if (settings.workspaceDir) {
        const target = path.join(settings.workspaceDir, '.cstyle');
        if (fs.existsSync(target)) {
          const overwrite = await vscode.window.showWarningMessage(
            '.cstyle already exists in this workspace. Overwrite it?',
            'Overwrite',
            'Open in Editor',
          );
          if (!overwrite) {
            return;
          }
          if (overwrite === 'Open in Editor') {
            const doc = await vscode.workspace.openTextDocument({ content: contents, language: 'ini' });
            await vscode.window.showTextDocument(doc);
            return;
          }
        }
        fs.writeFileSync(target, contents, 'utf8');
        const doc = await vscode.workspace.openTextDocument(target);
        await vscode.window.showTextDocument(doc);
      } else {
        const doc = await vscode.workspace.openTextDocument({ content: contents, language: 'ini' });
        await vscode.window.showTextDocument(doc);
      }
    } catch (err) {
      output.appendLine(`Failed to generate config: ${err.message}`);
      void notifyError(`CStyle: ${err.message}`);
    }
  });

  const selectStyleCmd = vscode.commands.registerCommand('cstyle.selectStyle', async () => {
    const settings = getConfig(vscode.window.activeTextEditor?.document);
    const cwd = settings.workspaceDir || undefined;
    try {
      const styles = await listStyles({ executable: settings.executable, cwd });
      const items = [
        { label: '$(file) Use .cstyle config discovery', style: '' },
        ...styles.map((style) => ({ label: style, style })),
      ];
      const picked = await vscode.window.showQuickPick(items, {
        placeHolder: 'Select CStyle preset (or .cstyle discovery)',
      });
      if (!picked) {
        return;
      }
      const target = vscode.workspace.workspaceFolders
        ? vscode.ConfigurationTarget.Workspace
        : vscode.ConfigurationTarget.Global;
      await vscode.workspace.getConfiguration('cstyle').update('style', picked.style, target);
    } catch (err) {
      output.appendLine(`Failed to list styles: ${err.message}`);
      void notifyError(`CStyle: ${err.message}`);
    }
  });

  const showOutputCmd = vscode.commands.registerCommand('cstyle.showOutput', () => {
    output.show(true);
  });

  const closeSub = vscode.workspace.onDidCloseTextDocument((doc) => {
    diagnostics.delete(doc.uri);
  });

  context.subscriptions.push(
    output,
    diagnostics,
    docFormatter,
    rangeFormatter,
    generateConfigCmd,
    selectStyleCmd,
    showOutputCmd,
    closeSub,
  );
}

function deactivate() {}

module.exports = { activate, deactivate };
