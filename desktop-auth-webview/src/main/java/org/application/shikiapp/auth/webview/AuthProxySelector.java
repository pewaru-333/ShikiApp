package org.application.shikiapp.auth.webview;

import java.io.IOException;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.ProxySelector;
import java.net.SocketAddress;
import java.net.URI;
import java.util.Collections;
import java.util.List;
import java.util.Objects;

final class AuthProxySelector extends ProxySelector {
    private final String host;
    private final List<Proxy> proxy;
    private final ProxySelector fallback;

    AuthProxySelector(URI url, int port) {
        host = Objects.requireNonNull(url.getHost());
        proxy = Collections.singletonList(new Proxy(Proxy.Type.HTTP, new InetSocketAddress("127.0.0.1", port)));
        fallback = ProxySelector.getDefault();
    }

    @Override
    public List<Proxy> select(URI uri) {
        return usesAuthProxy(uri) ? proxy :
                fallback == null ? Collections.singletonList(Proxy.NO_PROXY) : fallback.select(uri);
    }

    @Override
    public void connectFailed(URI uri, SocketAddress address, IOException error) {
        if (fallback != null && !usesAuthProxy(uri)) {
            fallback.connectFailed(uri, address, error);
        }
    }

    private boolean usesAuthProxy(URI uri) {
        String scheme = uri.getScheme();
        return ("http".equalsIgnoreCase(scheme) || "https".equalsIgnoreCase(scheme))
                && host.equalsIgnoreCase(uri.getHost());
    }
}