using System;
using System.Collections.Generic;
using System.Threading;

namespace CStyle.VisualStudio.Core
{
    public sealed class FormatCoordinator
    {
        private readonly object _gate = new object();
        private readonly Dictionary<string, CancellationTokenSource> _inFlight = new Dictionary<string, CancellationTokenSource>(StringComparer.OrdinalIgnoreCase);
        private readonly HashSet<string> _savingDocuments = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        public CancellationToken BeginRequest(string documentKey)
        {
            lock (_gate)
            {
                if (_inFlight.TryGetValue(documentKey, out CancellationTokenSource? existing))
                {
                    existing.Cancel();
                    existing.Dispose();
                }

                var cts = new CancellationTokenSource();
                _inFlight[documentKey] = cts;
                return cts.Token;
            }
        }

        public void CancelDocument(string documentKey)
        {
            lock (_gate)
            {
                if (_inFlight.TryGetValue(documentKey, out CancellationTokenSource? existing))
                {
                    existing.Cancel();
                    existing.Dispose();
                    _inFlight.Remove(documentKey);
                }
            }
        }

        public void EndRequest(string documentKey, CancellationToken token)
        {
            lock (_gate)
            {
                if (_inFlight.TryGetValue(documentKey, out CancellationTokenSource? existing)
                    && existing.Token == token)
                {
                    _inFlight.Remove(documentKey);
                    existing.Dispose();
                }
            }
        }

        public bool TryEnterSave(string documentKey)
        {
            lock (_gate)
            {
                return _savingDocuments.Add(documentKey);
            }
        }

        public void ExitSave(string documentKey)
        {
            lock (_gate)
            {
                _savingDocuments.Remove(documentKey);
            }
        }

        public static bool CanApplyEdit(
            string expectedDocumentKey,
            int expectedVersionNumber,
            string currentDocumentKey,
            int currentVersionNumber,
            bool isBufferClosed,
            bool isReadOnly,
            bool cancelled)
        {
            if (cancelled || isBufferClosed || isReadOnly)
            {
                return false;
            }

            if (!string.Equals(expectedDocumentKey, currentDocumentKey, StringComparison.OrdinalIgnoreCase))
            {
                return false;
            }

            return expectedVersionNumber == currentVersionNumber;
        }
    }
}
