using System;
using System.Linq;
using CStyle.VisualStudio.Core;
using Microsoft.VisualStudio;
using Microsoft.VisualStudio.ComponentModelHost;
using Microsoft.VisualStudio.Editor;
using Microsoft.VisualStudio.Shell;
using Microsoft.VisualStudio.Text;
using Microsoft.VisualStudio.Text.Editor;
using Microsoft.VisualStudio.Text.Operations;
using Microsoft.VisualStudio.TextManager.Interop;

namespace CStyle.VisualStudio
{
    internal sealed class CapturedEditorDocument
    {
        public CapturedEditorDocument(
            IWpfTextView view,
            ITextBuffer buffer,
            ITextSnapshot snapshot,
            string documentKey,
            string? filePath,
            string language,
            string text,
            int caretPosition,
            int firstVisibleLine,
            double firstVisibleOffset,
            double viewportLeft,
            LineSelection? lineSelection)
        {
            View = view;
            Buffer = buffer;
            Snapshot = snapshot;
            DocumentKey = documentKey;
            FilePath = filePath;
            Language = language;
            Text = text;
            CaretPosition = caretPosition;
            FirstVisibleLine = firstVisibleLine;
            FirstVisibleOffset = firstVisibleOffset;
            ViewportLeft = viewportLeft;
            LineSelection = lineSelection;
        }

        public IWpfTextView View { get; }
        public ITextBuffer Buffer { get; }
        public ITextSnapshot Snapshot { get; }
        public string DocumentKey { get; }
        public string? FilePath { get; }
        public string Language { get; }
        public string Text { get; }
        public int CaretPosition { get; }
        public int FirstVisibleLine { get; }
        public double FirstVisibleOffset { get; }
        public double ViewportLeft { get; }
        public LineSelection? LineSelection { get; }
    }

    internal static class EditorSession
    {
        public static IWpfTextView? GetActiveWpfTextView(IServiceProvider serviceProvider)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            if (serviceProvider.GetService(typeof(SVsTextManager)) is not IVsTextManager textManager)
            {
                return null;
            }

            if (textManager.GetActiveView(1, null, out IVsTextView activeView) != VSConstants.S_OK || activeView is null)
            {
                return null;
            }

            if (serviceProvider.GetService(typeof(SComponentModel)) is not IComponentModel componentModel)
            {
                return null;
            }

            IVsEditorAdaptersFactoryService adapterFactory = componentModel.GetService<IVsEditorAdaptersFactoryService>();
            return adapterFactory?.GetWpfTextView(activeView);
        }

        public static string? TryGetDocumentPath(IServiceProvider serviceProvider, ITextBuffer buffer)
        {
            if (serviceProvider.GetService(typeof(SComponentModel)) is not IComponentModel componentModel)
            {
                return null;
            }

            ITextDocumentFactoryService docFactory = componentModel.GetService<ITextDocumentFactoryService>();
            if (docFactory != null && docFactory.TryGetTextDocument(buffer, out ITextDocument document))
            {
                return document.FilePath;
            }

            return null;
        }

        public static bool TryCapture(
            IServiceProvider serviceProvider,
            IWpfTextView view,
            bool selectionOnly,
            out CapturedEditorDocument? captured,
            out string? errorMessage)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            captured = null;
            errorMessage = null;

            ITextBuffer buffer = view.TextBuffer;
            ITextSnapshot snapshot = view.TextSnapshot;
            string? filePath = TryGetDocumentPath(serviceProvider, buffer);
            string? language = TextRangeTranslator.LanguageForContentType(buffer.ContentType?.TypeName, filePath);
            if (language is null)
            {
                errorMessage = "CStyle: Active document is not recognized as C or C++.";
                return false;
            }

            LineSelection? lineSelection = null;
            if (selectionOnly)
            {
                ITextSelection selection = view.Selection;
                int spanCount = selection.SelectedSpans.Count;
                SnapshotPoint startPoint = selection.Start.Position;
                SnapshotPoint endPoint = selection.End.Position;
                ITextSnapshotLine startLine = startPoint.GetContainingLine();
                ITextSnapshotLine endLine = endPoint.GetContainingLine();

                SelectionTranslation translated = TextRangeTranslator.TranslateSelection(
                    selection.Mode == TextSelectionMode.Box ? 2 : spanCount,
                    selection.IsEmpty,
                    startLine.LineNumber,
                    startPoint.Position - startLine.Start.Position,
                    endLine.LineNumber,
                    endPoint.Position - endLine.Start.Position);

                if (!translated.Valid || !translated.Range.HasValue)
                {
                    errorMessage = translated.ErrorMessage;
                    return false;
                }

                lineSelection = translated.Range.Value;
            }

            string key = !string.IsNullOrEmpty(filePath)
                ? filePath!
                : $"buffer:{buffer.GetHashCode()}";

            int firstVisibleLine = 0;
            double firstVisibleOffset = 0.0;
            if (view.TextViewLines?.FirstVisibleLine != null)
            {
                firstVisibleLine = view.TextViewLines.FirstVisibleLine.Start.GetContainingLine().LineNumber;
                firstVisibleOffset = view.TextViewLines.FirstVisibleLine.Top - view.ViewportTop;
            }

            captured = new CapturedEditorDocument(
                view,
                buffer,
                snapshot,
                key,
                filePath,
                language,
                snapshot.GetText(),
                view.Caret.Position.BufferPosition.Position,
                firstVisibleLine,
                firstVisibleOffset,
                view.ViewportLeft,
                lineSelection);
            return true;
        }

        public static bool IsBufferReadOnly(ITextBuffer buffer)
        {
            return buffer.IsReadOnly(new Span(0, buffer.CurrentSnapshot.Length));
        }

        public static bool ApplyMinimalEdit(
            IServiceProvider serviceProvider,
            CapturedEditorDocument captured,
            string formattedText,
            bool cancelled,
            out string? rejectionReason)
        {
            ThreadHelper.ThrowIfNotOnUIThread();
            rejectionReason = null;

            string? currentPath = TryGetDocumentPath(serviceProvider, captured.Buffer);
            string currentKey = !string.IsNullOrEmpty(currentPath)
                ? currentPath!
                : $"buffer:{captured.Buffer.GetHashCode()}";

            ITextSnapshot currentSnapshot = captured.Buffer.CurrentSnapshot;
            bool isReadOnly = IsBufferReadOnly(captured.Buffer);
            if (!FormatCoordinator.CanApplyEdit(
                captured.DocumentKey,
                captured.Snapshot.Version.VersionNumber,
                currentKey,
                currentSnapshot.Version.VersionNumber,
                captured.View.IsClosed,
                isReadOnly,
                cancelled))
            {
                rejectionReason = isReadOnly
                    ? "Buffer is read-only; no edits were applied."
                    : "Document changed or closed before formatting completed; stale output discarded.";
                return false;
            }

            MinimalEdit? edit = MinimalEdit.Compute(captured.Text, formattedText);
            if (edit is null)
            {
                return true;
            }

            ITextUndoHistory? undoHistory = null;
            if (serviceProvider.GetService(typeof(SComponentModel)) is IComponentModel componentModel)
            {
                ITextUndoHistoryRegistry undoRegistry = componentModel.GetService<ITextUndoHistoryRegistry>();
                undoRegistry?.TryGetHistory(captured.Buffer, out undoHistory);
            }

            int savedFirstLine = captured.FirstVisibleLine;
            double savedFirstOffset = captured.FirstVisibleOffset;
            double savedLeft = captured.View.ViewportLeft;
            int savedCaret = captured.CaretPosition;
            int editEnd = edit.StartOffset + edit.Length;
            int lengthDelta = edit.NewText.Length - edit.Length;

            using (ITextUndoTransaction? transaction = undoHistory?.CreateTransaction("CStyle Format"))
            {
                using ITextEdit textEdit = captured.Buffer.CreateEdit();
                textEdit.Replace(edit.StartOffset, edit.Length, edit.NewText);
                textEdit.Apply();
                transaction?.Complete();
            }

            ITextSnapshot updated = captured.Buffer.CurrentSnapshot;
            int newCaretOffset = savedCaret <= edit.StartOffset
                ? savedCaret
                : savedCaret >= editEnd
                    ? savedCaret + lengthDelta
                    : edit.StartOffset + edit.NewText.Length;
            newCaretOffset = Math.Max(0, Math.Min(newCaretOffset, updated.Length));

            var targetPoint = new SnapshotPoint(updated, newCaretOffset);
            captured.View.Caret.MoveTo(targetPoint);

            int clampedLine = Math.Max(0, Math.Min(savedFirstLine, updated.LineCount - 1));
            ITextSnapshotLine restoreLine = updated.GetLineFromLineNumber(clampedLine);
            captured.View.DisplayTextLineContainingBufferPosition(restoreLine.Start, savedFirstOffset, ViewRelativePosition.Top);
            if (captured.View.ViewportLeft != savedLeft)
            {
                captured.View.ViewportLeft = savedLeft;
            }
            return true;
        }
    }
}
