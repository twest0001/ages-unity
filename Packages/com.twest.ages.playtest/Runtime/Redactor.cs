// Copyright (c) Tanner West. SPDX-License-Identifier: MIT
using System;
using System.Text.RegularExpressions;

namespace Ages.Playtest
{
    /// <summary>Removes what identifies the tester or the machine from text that goes into a report: the user name, home folders, the machine name and e-mail addresses.</summary>
    public static class Redactor
    {
        static readonly Regex s_homeUnix = new Regex(@"(/" + "home/|/Users/|/var/" + "home/)[^/\\s\"':]+", RegexOptions.Compiled);
        static readonly Regex s_homeWin = new Regex(@"([A-Za-z]:[\\/]+Users[\\/]+)[^\\/\s""':]+", RegexOptions.Compiled | RegexOptions.IgnoreCase);
        static readonly Regex s_email = new Regex(@"[A-Za-z0-9._%+\-]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}", RegexOptions.Compiled);
        static readonly Regex s_webhook = new Regex(@"https?://[^\s""']*/(api/)?webhooks/\d+/[\w\-]+", RegexOptions.Compiled);
        static readonly Regex s_bearer = new Regex(@"(?i)(bearer|token)[ =:]+[A-Za-z0-9._\-]{12,}", RegexOptions.Compiled);

        static string s_user;
        static string s_home;
        static string s_host;

        public static string Scrub(string text)
        {
            if (string.IsNullOrEmpty(text)) return text;
            if (s_user == null)
            {
                try { s_user = Environment.UserName ?? ""; } catch { s_user = ""; }
                try { s_home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile) ?? ""; } catch { s_home = ""; }
                try { s_host = Environment.MachineName ?? ""; } catch { s_host = ""; }
            }
            text = s_webhook.Replace(text, "<webhook>");
            text = s_bearer.Replace(text, "$1 <token>");
            text = s_homeUnix.Replace(text, "$1<user>");
            text = s_homeWin.Replace(text, "$1<user>");
            if (s_home.Length > 3) text = text.Replace(s_home, "<home>").Replace(s_home.Replace('\\', '/'), "<home>");
            if (s_user.Length > 2) text = Regex.Replace(text, @"\b" + Regex.Escape(s_user) + @"\b", "<user>", RegexOptions.IgnoreCase);
            if (s_host.Length > 2) text = Regex.Replace(text, @"\b" + Regex.Escape(s_host) + @"\b", "<host>", RegexOptions.IgnoreCase);
            return s_email.Replace(text, "<email>");
        }

        /// <summary>For tests: use a known user name and home folder.</summary>
        public static void ForTests(string user, string home, string host = "") { s_user = user; s_home = home; s_host = host; }
    }
}
