// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;

namespace Ages.AssetFetch.EditorTools
{
    public sealed class HttpReply
    {
        public int Status;
        public string Text = "";
        public string Error = "";
        public bool Ok => Status >= 200 && Status < 300;
    }

    /// <summary>Network access for the sources. Tests replace <see cref="AgesHttp.Current"/> with a fake. Never receives or logs more than a URL and headers.</summary>
    public interface IAgesHttp
    {
        Task<HttpReply> GetString(string url, IDictionary<string, string> headers, CancellationToken ct);
        Task<byte[]> GetBytes(string url, IDictionary<string, string> headers, CancellationToken ct);
        /// <summary>Saves the answer to a file (a temp name, then moved). Throws on a non-success status.</summary>
        Task<long> Download(string url, string file, IDictionary<string, string> headers, Action<long, long> progress, CancellationToken ct);
    }

    public static class AgesHttp
    {
        /// <summary>Sent with every request: sources ask clients to identify themselves.</summary>
        public const string UserAgent = "AGES-AssetFetch/0.1 (Unity editor tool)";
        public static IAgesHttp Current = new RealHttp();
    }

    sealed class RealHttp : IAgesHttp
    {
        static readonly HttpClient s_client = Make();

        static HttpClient Make()
        {
            var c = new HttpClient { Timeout = Timeout.InfiniteTimeSpan };
            c.DefaultRequestHeaders.UserAgent.ParseAdd(AgesHttp.UserAgent);
            return c;
        }

        static HttpRequestMessage Request(string url, IDictionary<string, string> headers)
        {
            var req = new HttpRequestMessage(HttpMethod.Get, url);
            if (headers != null)
                foreach (var h in headers) req.Headers.TryAddWithoutValidation(h.Key, h.Value);
            return req;
        }

        static CancellationTokenSource Limit(CancellationToken ct, int seconds)
        {
            var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
            cts.CancelAfter(TimeSpan.FromSeconds(seconds));
            return cts;
        }

        public async Task<HttpReply> GetString(string url, IDictionary<string, string> headers, CancellationToken ct)
        {
            try
            {
                using (var cts = Limit(ct, 60))
                using (var res = await s_client.SendAsync(Request(url, headers), cts.Token).ConfigureAwait(false))
                {
                    string body = await res.Content.ReadAsStringAsync().ConfigureAwait(false);
                    return new HttpReply { Status = (int)res.StatusCode, Text = body };
                }
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
            catch (Exception e) { return new HttpReply { Status = 0, Error = Describe(e) }; }
        }

        public async Task<byte[]> GetBytes(string url, IDictionary<string, string> headers, CancellationToken ct)
        {
            using (var cts = Limit(ct, 120))
            using (var res = await s_client.SendAsync(Request(url, headers), cts.Token).ConfigureAwait(false))
            {
                res.EnsureSuccessStatusCode();
                return await res.Content.ReadAsByteArrayAsync().ConfigureAwait(false);
            }
        }

        public async Task<long> Download(string url, string file, IDictionary<string, string> headers, Action<long, long> progress, CancellationToken ct)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file));
            string temp = file + ".part";
            using (var cts = Limit(ct, 3600))
            using (var res = await s_client.SendAsync(Request(url, headers), HttpCompletionOption.ResponseHeadersRead, cts.Token).ConfigureAwait(false))
            {
                if (!res.IsSuccessStatusCode) throw new HttpRequestException("The server answered " + (int)res.StatusCode + " " + res.ReasonPhrase);
                long total = res.Content.Headers.ContentLength ?? -1;
                long done = 0;
                using (var src = await res.Content.ReadAsStreamAsync().ConfigureAwait(false))
                using (var dst = File.Create(temp))
                {
                    var buf = new byte[81920];
                    int n;
                    while ((n = await src.ReadAsync(buf, 0, buf.Length, cts.Token).ConfigureAwait(false)) > 0)
                    {
                        dst.Write(buf, 0, n);
                        done += n;
                        progress?.Invoke(done, total);
                    }
                }
                if (File.Exists(file)) File.Delete(file);
                File.Move(temp, file);
                return done;
            }
        }

        static string Describe(Exception e) => e is TaskCanceledException ? "The request timed out." : e.GetBaseException().Message;
    }
}
