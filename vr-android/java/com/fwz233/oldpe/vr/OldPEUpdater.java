package com.fwz233.oldpe.vr;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.provider.Settings;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/**
 * GitHub Releases updater invoked via JNI from VrUpdater.cpp.
 * Uses Android's built-in HttpsURLConnection + org.json + ContentProvider installer.
 */
public class OldPEUpdater {
    private static volatile long sDownloadedBytes = 0;
    private static volatile long sTotalBytes = 0;
    private static volatile int sPercent = 0;

    public static int getDownloadPercent() {
        return sPercent;
    }

    public static long getDownloadedBytes() {
        return sDownloadedBytes;
    }

    public static long getTotalBytes() {
        return sTotalBytes;
    }

    private static String normalizeVersion(String raw) {
        if (raw == null) return "";
        String s = raw.trim();
        if (s.startsWith("vr-v") || s.startsWith("VR-v") || s.startsWith("VR-V")) {
            s = s.substring(4);
        } else if (s.startsWith("vr-") || s.startsWith("VR-")) {
            s = s.substring(3);
        } else if (s.startsWith("v") || s.startsWith("V")) {
            s = s.substring(1);
        }
        int dash = s.indexOf('-');
        if (dash > 0) s = s.substring(0, dash);
        return s.trim();
    }

    private static int compareVersions(String a, String b) {
        String[] pa = normalizeVersion(a).split("\\.");
        String[] pb = normalizeVersion(b).split("\\.");
        int n = Math.max(pa.length, pb.length);
        for (int i = 0; i < n; i++) {
            int va = 0;
            int vb = 0;
            try {
                if (i < pa.length && !pa[i].isEmpty()) va = Integer.parseInt(pa[i].replaceAll("[^0-9]", ""));
            } catch (Exception ignored) {}
            try {
                if (i < pb.length && !pb[i].isEmpty()) vb = Integer.parseInt(pb[i].replaceAll("[^0-9]", ""));
            } catch (Exception ignored) {}
            if (va != vb) return va > vb ? 1 : -1;
        }
        return 0;
    }

    private static String sanitizeAsciiLine(String raw, int maxLen) {
        if (raw == null) return "";
        StringBuilder sb = new StringBuilder();
        boolean prevSpace = false;
        for (int i = 0; i < raw.length() && sb.length() < maxLen; i++) {
            char c = raw.charAt(i);
            if (c == '\r' || c == '\n' || c == '\t') c = ' ';
            if (c >= 0x20 && c <= 0x7E) {
                if (c == ' ') {
                    if (!prevSpace && sb.length() > 0) sb.append(' ');
                    prevSpace = true;
                } else {
                    sb.append(c);
                    prevSpace = false;
                }
            }
        }
        return sb.toString().trim();
    }

    private static HttpURLConnection openWithRedirects(String urlStr, String userAgent, String accept, int timeoutMs) throws Exception {
        String cur = urlStr;
        for (int hop = 0; hop < 8; hop++) {
            URL u = new URL(cur);
            HttpURLConnection conn = (HttpURLConnection) u.openConnection();
            conn.setInstanceFollowRedirects(false);
            conn.setConnectTimeout(timeoutMs);
            conn.setReadTimeout(timeoutMs);
            conn.setRequestProperty("User-Agent", userAgent);
            if (accept != null && !accept.isEmpty()) {
                conn.setRequestProperty("Accept", accept);
            }
            int code = conn.getResponseCode();
            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                String loc = conn.getHeaderField("Location");
                conn.disconnect();
                if (loc == null || loc.isEmpty()) {
                    throw new Exception("Redirect without Location");
                }
                cur = new URL(u, loc).toString();
                continue;
            }
            return conn;
        }
        throw new Exception("Too many redirects");
    }

    public static String checkLatestRelease(String repo, String currentVersion) {
        JSONObject out = new JSONObject();
        HttpURLConnection conn = null;
        try {
            String apiUrl = "https://api.github.com/repos/" + repo + "/releases?per_page=10";
            String ua = "OldPE-VR/" + (currentVersion != null ? currentVersion : "1.0.0");
            conn = openWithRedirects(apiUrl, ua, "application/vnd.github+json", 12000);
            int code = conn.getResponseCode();
            if (code != 200) {
                out.put("ok", false);
                out.put("error", "GitHub API HTTP " + code);
                return out.toString();
            }
            InputStream is = conn.getInputStream();
            ByteArrayOutputStream baos = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = is.read(buf)) > 0) {
                baos.write(buf, 0, n);
            }
            is.close();

            JSONArray arr = new JSONArray(baos.toString("UTF-8"));
            JSONObject bestRelease = null;
            JSONObject bestAsset = null;
            for (int i = 0; i < arr.length(); i++) {
                JSONObject rel = arr.optJSONObject(i);
                if (rel == null || rel.optBoolean("draft", false)) continue;
                JSONArray assets = rel.optJSONArray("assets");
                if (assets == null) continue;
                JSONObject foundApk = null;
                for (int j = 0; j < assets.length(); j++) {
                    JSONObject a = assets.optJSONObject(j);
                    if (a == null) continue;
                    String aname = a.optString("name", "").toLowerCase();
                    if (aname.endsWith(".apk") && !aname.contains("x86_64")) {
                        foundApk = a;
                        break;
                    }
                }
                if (foundApk != null) {
                    bestRelease = rel;
                    bestAsset = foundApk;
                    break;
                }
            }

            if (bestRelease == null || bestAsset == null) {
                out.put("ok", true);
                out.put("hasUpdate", false);
                out.put("latest", normalizeVersion(currentVersion));
                return out.toString();
            }

            String tag = bestRelease.optString("tag_name", "");
            String latest = normalizeVersion(tag);
            String curNorm = normalizeVersion(currentVersion);
            boolean hasUpdate = !latest.isEmpty() && compareVersions(latest, curNorm) > 0;
            String title = sanitizeAsciiLine(bestRelease.optString("name", tag), 64);
            if (title.isEmpty()) title = tag;
            String apkUrl = bestAsset.optString("browser_download_url", "");
            long apkSize = bestAsset.optLong("size", 0);

            out.put("ok", true);
            out.put("hasUpdate", hasUpdate);
            out.put("tag", tag);
            out.put("latest", latest);
            out.put("title", title);
            out.put("apkUrl", apkUrl);
            out.put("apkSize", apkSize);
            return out.toString();
        } catch (Exception e) {
            try {
                out.put("ok", false);
                String msg = sanitizeAsciiLine(e.getMessage(), 72);
                out.put("error", msg.isEmpty() ? e.getClass().getSimpleName() : msg);
            } catch (Exception ignored) {}
            return out.toString();
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    public static String downloadApk(Activity activity, String apkUrl, long expectedSize) {
        sDownloadedBytes = 0;
        sTotalBytes = expectedSize > 0 ? expectedSize : 0;
        sPercent = 0;
        if (activity == null || apkUrl == null || apkUrl.isEmpty()) {
            return "ERR:Invalid download URL";
        }
        HttpURLConnection conn = null;
        File target = ApkProvider.getUpdateApkFile(activity);
        File tmp = new File(target.getParentFile(), ApkProvider.APK_NAME + ".tmp");
        try {
            conn = openWithRedirects(apkUrl, "OldPE-VR-Updater", "application/octet-stream", 20000);
            int code = conn.getResponseCode();
            if (code != 200) {
                return "ERR:Download HTTP " + code;
            }
            long clen = conn.getContentLengthLong();
            if (clen > 0) sTotalBytes = clen;

            InputStream is = conn.getInputStream();
            FileOutputStream fos = new FileOutputStream(tmp);
            byte[] buf = new byte[32768];
            long total = 0;
            int n;
            try {
                while ((n = is.read(buf)) > 0) {
                    fos.write(buf, 0, n);
                    total += n;
                    sDownloadedBytes = total;
                    if (sTotalBytes > 0) {
                        int p = (int) ((total * 100L) / sTotalBytes);
                        if (p > 100) p = 100;
                        sPercent = p;
                    }
                }
                fos.flush();
            } finally {
                try { fos.close(); } catch (Exception ignored) {}
                try { is.close(); } catch (Exception ignored) {}
            }

            if (total < 1024 * 1024) {
                tmp.delete();
                return "ERR:APK file too small";
            }
            if (clen > 0 && total != clen) {
                tmp.delete();
                return "ERR:Incomplete APK download";
            }
            // Verify ZIP/APK magic bytes ("PK\x03\x04")
            byte[] hdr = new byte[4];
            FileInputStream fis = new FileInputStream(tmp);
            int hr = fis.read(hdr);
            fis.close();
            if (hr != 4 || hdr[0] != 0x50 || hdr[1] != 0x4B || hdr[2] != 0x03 || hdr[3] != 0x04) {
                tmp.delete();
                return "ERR:Invalid APK archive";
            }

            if (target.exists()) target.delete();
            if (!tmp.renameTo(target)) {
                return "ERR:Failed to save APK";
            }
            sPercent = 100;
            return "OK";
        } catch (Exception e) {
            tmp.delete();
            String msg = sanitizeAsciiLine(e.getMessage(), 64);
            return "ERR:" + (msg.isEmpty() ? e.getClass().getSimpleName() : msg);
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    public static String installDownloadedApk(Activity activity) {
        if (activity == null) return "ERR:No activity";
        File target = ApkProvider.getUpdateApkFile(activity);
        if (!target.isFile() || target.length() < 1024 * 1024) {
            return "ERR:Update APK missing";
        }
        try {
            if (Build.VERSION.SDK_INT >= 26 && !activity.getPackageManager().canRequestPackageInstalls()) {
                Intent perm = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                        Uri.parse("package:" + activity.getPackageName()));
                perm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                activity.startActivity(perm);
                return "NEED_PERMISSION";
            }
            Uri uri = ApkProvider.getUpdateApkUri(activity);
            Intent intent = new Intent(Intent.ACTION_VIEW);
            intent.setDataAndType(uri, "application/vnd.android.package-archive");
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
            activity.startActivity(intent);
            return "INSTALLING";
        } catch (Exception e) {
            String msg = sanitizeAsciiLine(e.getMessage(), 64);
            return "ERR:" + (msg.isEmpty() ? e.getClass().getSimpleName() : msg);
        }
    }
}
