package com.fwz233.oldpe.vr;

import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicInteger;

import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLPeerUnverifiedException;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

/**
 * TLS transport bridge invoked via JNI from OldPENet.cpp.
 * Uses Android's system Conscrypt/BoringSSL trust store for HTTPS API requests
 * and WSS (TLS + HTTP/1.1 WebSocket) streams with SNI and hostname verification.
 */
public class OldPENetBridge {
    private static final String TAG = "OldPENetBridge";

    private static final class TlsConn {
        final SSLSocket socket;
        final InputStream in;
        final OutputStream out;
        final Object writeLock = new Object();

        TlsConn(SSLSocket s) throws Exception {
            this.socket = s;
            this.in = s.getInputStream();
            this.out = s.getOutputStream();
        }

        void closeQuietly() {
            try {
                socket.close();
            } catch (Throwable ignored) {
            }
        }
    }

    private static final ConcurrentHashMap<Integer, TlsConn> sConns = new ConcurrentHashMap<Integer, TlsConn>();
    private static final AtomicInteger sNextHandle = new AtomicInteger(1);

    private static void logWarn(String msg) {
        try {
            Log.w(TAG, msg);
        } catch (Throwable ignored) {
        }
    }

    /**
     * Blocking HTTP/HTTPS request. Returns "<status>\n<body>" (status 0 on network/TLS error).
     */
    public static String httpRequest(String urlStr, String method, String jsonBody, String bearerToken) {
        HttpURLConnection conn = null;
        try {
            String curUrl = urlStr;
            String curMethod = (method != null && !method.isEmpty()) ? method : "GET";
            for (int hop = 0; hop < 6; hop++) {
                URL u = new URL(curUrl);
                conn = (HttpURLConnection) u.openConnection();
                conn.setInstanceFollowRedirects(false);
                conn.setConnectTimeout(8000);
                conn.setReadTimeout(12000);
                conn.setRequestMethod(curMethod);
                conn.setRequestProperty("User-Agent", "OldPE-VR/1.0 (Android)");
                conn.setRequestProperty("Accept", "application/json");
                conn.setRequestProperty("Connection", "close");
                if (bearerToken != null && !bearerToken.isEmpty()) {
                    conn.setRequestProperty("Authorization", "Bearer " + bearerToken);
                }
                boolean sendBody = !"GET".equals(curMethod) && !"HEAD".equals(curMethod);
                if (sendBody) {
                    byte[] payload = (jsonBody != null ? jsonBody : "").getBytes(StandardCharsets.UTF_8);
                    conn.setDoOutput(true);
                    conn.setRequestProperty("Content-Type", "application/json; charset=utf-8");
                    conn.setRequestProperty("Content-Length", String.valueOf(payload.length));
                    OutputStream os = conn.getOutputStream();
                    try {
                        os.write(payload);
                        os.flush();
                    } finally {
                        try { os.close(); } catch (Throwable ignored) {}
                    }
                }
                int code = conn.getResponseCode();
                if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                    String loc = conn.getHeaderField("Location");
                    conn.disconnect();
                    conn = null;
                    if (loc == null || loc.isEmpty()) {
                        return "0\n";
                    }
                    curUrl = new URL(u, loc).toString();
                    if (code == 303 || ((code == 301 || code == 302) && "POST".equals(curMethod))) {
                        curMethod = "GET";
                    }
                    continue;
                }
                InputStream is = (code >= 400) ? conn.getErrorStream() : conn.getInputStream();
                ByteArrayOutputStream baos = new ByteArrayOutputStream();
                if (is != null) {
                    try {
                        byte[] buf = new byte[8192];
                        int n;
                        int total = 0;
                        while ((n = is.read(buf)) > 0) {
                            baos.write(buf, 0, n);
                            total += n;
                            if (total > 4 * 1024 * 1024) break;
                        }
                    } finally {
                        try { is.close(); } catch (Throwable ignored) {}
                    }
                }
                return code + "\n" + baos.toString("UTF-8");
            }
            return "0\n";
        } catch (Throwable t) {
            logWarn("httpRequest failed (" + urlStr + "): " + t.getClass().getSimpleName() + ": " + t.getMessage());
            return "0\n";
        } finally {
            if (conn != null) {
                try { conn.disconnect(); } catch (Throwable ignored) {}
            }
        }
    }

    /**
     * Opens a TLS socket with TCP_NODELAY, SNI, ALPN http/1.1, and HTTPS hostname verification.
     * Returns handle > 0 on success, or -1 on failure.
     */
    public static int tlsConnect(String host, int port, int connectTimeoutMs, int readTimeoutMs) {
        Socket raw = null;
        SSLSocket ssl = null;
        try {
            raw = new Socket();
            raw.setTcpNoDelay(true);
            raw.connect(new InetSocketAddress(host, port), connectTimeoutMs);

            SSLSocketFactory factory = (SSLSocketFactory) SSLSocketFactory.getDefault();
            ssl = (SSLSocket) factory.createSocket(raw, host, port, true);
            ssl.setTcpNoDelay(true);
            ssl.setSoTimeout(readTimeoutMs);

            SSLParameters params = ssl.getSSLParameters();
            params.setEndpointIdentificationAlgorithm("HTTPS");
            params.setApplicationProtocols(new String[]{"http/1.1"});
            ssl.setSSLParameters(params);

            ssl.startHandshake();
            if (!ssl.getSession().isValid()) {
                throw new SSLPeerUnverifiedException("Invalid TLS session for " + host);
            }

            TlsConn tc = new TlsConn(ssl);
            int handle = sNextHandle.getAndIncrement();
            if (handle <= 0) {
                sNextHandle.set(1);
                handle = sNextHandle.getAndIncrement();
            }
            sConns.put(handle, tc);
            return handle;
        } catch (Throwable t) {
            logWarn("tlsConnect failed (" + host + ":" + port + "): " + t.getClass().getSimpleName() + ": " + t.getMessage());
            if (ssl != null) {
                try { ssl.close(); } catch (Throwable ignored) {}
            } else if (raw != null) {
                try { raw.close(); } catch (Throwable ignored) {}
            }
            return -1;
        }
    }

    public static void tlsSetReadTimeout(int handle, int readTimeoutMs) {
        TlsConn tc = sConns.get(handle);
        if (tc == null) return;
        try {
            tc.socket.setSoTimeout(readTimeoutMs);
        } catch (Throwable ignored) {
        }
    }

    /**
     * Reads up to maxLen bytes. Returns >0 bytes read, 0 on EOF, -1 on error/timeout/close.
     */
    public static int tlsRead(int handle, byte[] dst, int maxLen) {
        if (dst == null || maxLen <= 0) return -1;
        TlsConn tc = sConns.get(handle);
        if (tc == null) return -1;
        try {
            int cap = Math.min(maxLen, dst.length);
            int n = tc.in.read(dst, 0, cap);
            return (n < 0) ? 0 : n;
        } catch (Throwable t) {
            return -1;
        }
    }

    /**
     * Writes len bytes and flushes. Thread-safe with concurrent tlsRead.
     */
    public static boolean tlsWrite(int handle, byte[] src, int len) {
        if (src == null || len < 0 || len > src.length) return false;
        if (len == 0) return true;
        TlsConn tc = sConns.get(handle);
        if (tc == null) return false;
        try {
            synchronized (tc.writeLock) {
                tc.out.write(src, 0, len);
                tc.out.flush();
            }
            return true;
        } catch (Throwable t) {
            return false;
        }
    }

    /**
     * Closes the TLS socket immediately (wakes any blocked tlsRead) and releases handle.
     */
    public static void tlsClose(int handle) {
        if (handle <= 0) return;
        TlsConn tc = sConns.remove(handle);
        if (tc != null) {
            tc.closeQuietly();
        }
    }
}
