package org.application.shikiapp.auth.webview;

import com.fleeksoft.ksoup.Ksoup;
import com.fleeksoft.ksoup.nodes.Element;
import java.io.StringReader;
import java.net.CookieManager;
import java.net.URI;
import java.net.URISyntaxException;
import java.net.URL;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.time.Duration;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Consumer;
import javax.swing.JEditorPane;
import javax.swing.JScrollPane;
import javax.swing.SwingUtilities;
import javax.swing.event.HyperlinkEvent;
import javax.swing.text.html.FormSubmitEvent;
import javax.swing.text.html.HTMLDocument;
import javax.swing.text.html.HTMLEditorKit;

final class DesktopAuthBrowser implements AutoCloseable {
    private static final String BLANK = "";
    private static final String HTTP = "http";
    private static final String HTTPS = "https";
    private static final String ACCEPT = "Accept";
    private static final String CONTENT_TYPE = "Content-Type";
    private static final String LOCATION = "Location";
    private static final String TEXT_HTML = "text/html";
    private static final String APPLICATION_XHTML_XML = "application/xhtml+xml";
    private static final String FORM_URLENCODED = "application/x-www-form-urlencoded";
    private static final String ACCEPT_HTML = TEXT_HTML + "," + APPLICATION_XHTML_XML;

    private final HTMLEditorKit kit = new HTMLEditorKit();
    private final JEditorPane editor = new JEditorPane();
    private final AtomicBoolean closed = new AtomicBoolean();
    private final Consumer<String> onCallback;
    private final Runnable onError;
    private final HttpClient client;
    private final JScrollPane panel;
    private URI page;
    private final String callbackUrl;
    private boolean loading;

    DesktopAuthBrowser(String url, String redirectUri, Integer proxyPort, Consumer<String> onCallback, Runnable onError) {
        URI startUrl = URI.create(url);
        callbackUrl = callbackAddress(redirectUri);
        this.onCallback = onCallback;
        this.onError = onError;

        HttpClient.Builder builder = HttpClient.newBuilder()
                .cookieHandler(new CookieManager())
                .connectTimeout(Duration.ofSeconds(15))
                .followRedirects(HttpClient.Redirect.NEVER);

        if (proxyPort != null) {
            builder.proxy(new AuthProxySelector(startUrl, proxyPort));
        }

        client = builder.build();

        kit.setAutoFormSubmission(false);
        editor.setEditorKit(kit);
        editor.setEditable(false);
        editor.addHyperlinkListener(this::activate);
        panel = new JScrollPane(editor);

        SwingUtilities.invokeLater(() -> navigate(startUrl, null, 0));
    }

    JScrollPane getPanel() {
        return panel;
    }

    @Override
    public void close() {
        stop();
    }

    private boolean stop() {
        if (!closed.compareAndSet(false, true)) {
            return false;
        }
        client.shutdownNow();
        return true;
    }

    private void activate(HyperlinkEvent event) {
        URI current = page;
        if (current == null || event.getEventType() != HyperlinkEvent.EventType.ACTIVATED || loading || closed.get()) {
            return;
        }

        URI target;
        try {
            URL url = event.getURL();
            String description = event.getDescription();
            if (url == null && description == null) {
                return;
            }
            target = url == null ? current.resolve(description) : url.toURI();
        } catch (IllegalArgumentException | URISyntaxException ignored) {
            return;
        }

        String post = event instanceof FormSubmitEvent form
                && form.getMethod() == FormSubmitEvent.MethodType.POST
                ? form.getData()
                : null;

        if ((post != null && !sameOrigin(current, target)) || isHttpsDowngrade(current, target)) {
            return;
        }

        navigate(target, post, 0);
    }

    private void navigate(URI target, String post, int redirects) {
        if (closed.get()) {
            return;
        }

        String address = target.toString();
        if (callbackAddress(address).equals(callbackUrl)) {
            if (stop()) {
                onCallback.accept(address);
            }
            return;
        }

        String scheme = target.getScheme();
        if ((!isHttps(target) && !HTTP.equalsIgnoreCase(scheme))
                || target.getHost() == null || target.getUserInfo() != null || redirects > 15) {
            fail();
            return;
        }

        loading = true;
        try {
            HttpRequest.Builder request = HttpRequest.newBuilder(target)
                    .timeout(Duration.ofSeconds(30))
                    .header(ACCEPT, ACCEPT_HTML);

            if (post != null) {
                request.header(CONTENT_TYPE, FORM_URLENCODED)
                        .POST(HttpRequest.BodyPublishers.ofString(post));
            }

            client.sendAsync(request.build(), HttpResponse.BodyHandlers.ofString())
                    .thenAcceptAsync(response -> {
                        if (!closed.get()) {
                            showResponse(target, response, post, redirects);
                        }
                    })
                    .exceptionally(_ -> {
                        SwingUtilities.invokeLater(this::fail);
                        return null;
                    });
        } catch (Exception ignored) {
            fail();
        }
    }

    private void showResponse(URI source, HttpResponse<String> response, String post, int redirects) {
        int status = response.statusCode();
        switch (status) {
            case 301, 302, 303, 307, 308 -> {
                URI target = source.resolve(response.headers().firstValue(LOCATION).orElseThrow());
                String redirectedPost = status == 307 || status == 308 ? post : null;
                if ((redirectedPost != null && !sameOrigin(source, target)) || isHttpsDowngrade(source, target)) {
                    SwingUtilities.invokeLater(this::fail);
                    return;
                }
                SwingUtilities.invokeLater(() -> navigate(target, redirectedPost, redirects + 1));
                return;
            }
            default -> {}
        }

        String contentType = response.headers().firstValue(CONTENT_TYPE).orElse(BLANK);
        int separator = contentType.indexOf(';');
        String type = (separator >= 0 ? contentType.substring(0, separator) : contentType).trim();

        if (!TEXT_HTML.equalsIgnoreCase(type) && !APPLICATION_XHTML_XML.equalsIgnoreCase(type)) {
            SwingUtilities.invokeLater(this::fail);
            return;
        }

        Element content = prepareHtml(response.body());
        if ((status < 200 || status >= 300) && content.selectFirst("form") == null) {
            SwingUtilities.invokeLater(this::fail);
            return;
        }

        String html = content.html();
        SwingUtilities.invokeLater(() -> showPage(source, html));
    }

    private void showPage(URI source, String html) {
        if (closed.get()) {
            return;
        }

        try (StringReader input = new StringReader(html)) {
            HTMLDocument document = (HTMLDocument) kit.createDefaultDocument();
            document.setBase(source.toURL());
            document.setPreservesUnknownTags(false);
            kit.read(input, document, 0);

            editor.setDocument(document);
            editor.setCaretPosition(0);
            page = source;
            loading = false;
        } catch (Exception ignored) {
            fail();
        }
    }

    private static Element prepareHtml(String html) {
        Element body = Ksoup.INSTANCE.parse(html, BLANK).body();
        Element content = body.selectFirst("section.l-page, main");
        if (content == null) {
            content = body;
        }
        content.select("style, link, img, iframe, frame, frameset, object, embed, base, meta, svg, input[type=file]").remove();
        content.select("[style], [background], [src]")
                .removeAttr("style")
                .removeAttr("background")
                .removeAttr("src");

        content.select("input[type=image]").attr("type", "submit");

        for (Element button : content.select("button")) {
            String type = button.attr("type");
            if (!type.isEmpty() && !"submit".equalsIgnoreCase(type)) {
                button.remove();
                continue;
            }

            String value = button.attr("value");
            Element submit = new Element("input")
                    .attr("type", "submit")
                    .attr("value", value.isEmpty() ? button.text() : value);

            if (button.hasAttr("name")) {
                submit.attr("name", button.attr("name"));
            }
            if (button.hasAttr("disabled")) {
                submit.attr("disabled", BLANK);
            }

            button.replaceWith(submit);
        }

        return content;
    }

    private void fail() {
        if (stop()) {
            onError.run();
        }
    }

    private static boolean isHttpsDowngrade(URI source, URI target) {
        return isHttps(source) && HTTP.equalsIgnoreCase(target.getScheme());
    }

    private static boolean isHttps(URI uri) {
        return HTTPS.equalsIgnoreCase(uri.getScheme());
    }

    private static boolean sameOrigin(URI first, URI second) {
        return first.getScheme().equalsIgnoreCase(second.getScheme())
                && first.getHost().equalsIgnoreCase(second.getHost())
                && getPort(first) == getPort(second);
    }

    private static int getPort(URI uri) {
        int explicitPort = uri.getPort();
        return explicitPort >= 0 ? explicitPort : (isHttps(uri) ? 443 : 80);
    }

    private static String callbackAddress(String address) {
        int end = address.length();
        int query = address.indexOf('?');
        int fragment = address.indexOf('#');
        if (query >= 0) {
            end = query;
        }
        if (fragment >= 0) {
            end = Math.min(end, fragment);
        }
        return address.substring(0, end);
    }
}
